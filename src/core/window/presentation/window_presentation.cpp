#include "gui_forms/diagnostics/shadow_frames/shadow_frames.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"

#include "../../scheduler/request/scheduled_frame_request.hpp"
#include "gui_forms/paint_framebuffer.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "../../diagnostics/blend_study/count_display_blend.hpp"
#include "../../display/chunk/display_chunk.hpp"
#include "../../display/recording_painter/recording_painter.hpp"
#include "../../display/replay/replay_display_chunk.hpp"
#include "../../engine/primitives/material/material_raster.hpp"
#include "../../image/png_scale.hpp"
#include "../../image/png_writer.hpp"
#include "../../failure/fail_fast.hpp"
#include "../../theme_language/diagnostics/theme_diagnostics.hpp"
#include "../overlay/overlay_attachment.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {
namespace detail {
struct LiveSurfaceIdleWake final {
    explicit LiveSurfaceIdleWake(std::function<void()> callback) : handler(std::move(callback)) {}
    std::atomic<bool> waiting{false};
    const std::function<void()> handler;
};

class WakeIdleLiveSurface final {
public:
    explicit WakeIdleLiveSurface(const std::shared_ptr<LiveSurfaceIdleWake>& state) : state_(state) {}
    void operator()() const noexcept {
        const std::shared_ptr<LiveSurfaceIdleWake> state = state_.lock();
        if (!state || !(*state).waiting.exchange(false, std::memory_order_acq_rel)) return;
        // The handler re-arms the host's drain. It is the host's callback (set
        // only when non-empty), so its exception is a defect, reported and
        // stopped at the fail-fast gate (STXC A5, class (b)).
        call_object_failing_fast("live_surface.idle_wake", (*state).handler);
    }
private:
    std::weak_ptr<LiveSurfaceIdleWake> state_{};
};

// Posted to the window's dispatcher when a live surface's frame was
// presented unpaired: tells the control's listener on the window's thread,
// after the present, unless the control released it first.
class NoticePairingMissed final {
public:
    NoticePairingMissed(std::weak_ptr<LiveSurfacePairingListener> listener, std::uint64_t content_tag) noexcept
        : listener_(std::move(listener)), content_tag_(content_tag) {}
    void operator()() const {
        const std::shared_ptr<LiveSurfacePairingListener> listener = listener_.lock();
        if (!listener) return;
        (*listener).live_surface_pairing_missed(content_tag_);
    }

private:
    std::weak_ptr<LiveSurfacePairingListener> listener_;
    std::uint64_t content_tag_{};
};

// Posted to the window's dispatcher when a framebuffer painter was attached:
// tells the control's listener on the window's thread, after the host's
// attach call, unless the control released it first.
class NoticeFramebufferAvailable final {
public:
    explicit NoticeFramebufferAvailable(std::weak_ptr<LiveSurfacePairingListener> listener) noexcept
        : listener_(std::move(listener)) {}
    void operator()() const {
        const std::shared_ptr<LiveSurfacePairingListener> listener = listener_.lock();
        if (!listener) return;
        (*listener).live_surface_framebuffer_available();
    }

private:
    std::weak_ptr<LiveSurfacePairingListener> listener_;
};

// The window rectangle in which a live surface's newest frame may differ
// from the frame its presenter last sampled. Only the next generation of the
// sampled epoch can be narrowed to the frame's own damage, because the damage
// of skipped generations is not retained here; anything else is the whole
// destination. The damage widens by one surface pixel, as a filtered, scaled
// draw also changes neighbours that sample a changed pixel.
Rect live_change_in_window(const LiveSurface& surface,
                           const std::uint64_t next_epoch,
                           const std::uint64_t next_generation,
                           const bool next_of_sampled,
                           const Rect destination) {
    if (!next_of_sampled) return destination;
    const LiveSurfaceFrame frame = surface.acquire_latest();
    if (!frame || frame.epoch() != next_epoch ||
        frame.generation() != next_generation || frame.damage().empty() ||
        frame.width() == 0U || frame.height() == 0U) {
        return destination;
    }
    const double width = static_cast<double>(frame.width());
    const double height = static_cast<double>(frame.height());
    const Rect damage = frame.damage();
    const Rect widened = Rect::intersection(
        {damage.x - 1.0, damage.y - 1.0, damage.width + 2.0, damage.height + 2.0},
        {0.0, 0.0, width, height});
    const double horizontal = destination.width / width;
    const double vertical = destination.height / height;
    const Rect changed{destination.x + widened.x * horizontal,
                       destination.y + widened.y * vertical,
                       widened.width * horizontal, widened.height * vertical};
    return changed;
}
// Replaces `bgra` with the framebuffer's pixels as tightly packed
// premultiplied BGRA rows of width * 4 bytes, the image registry's layout,
// row by row: the framebuffer is BGRA already. False, leaving
// `bgra` empty, for an empty framebuffer or one whose pixel span is shorter
// than its rows. The framebuffer is only read.
bool copy_framebuffer_bgra(PaintFramebuffer& framebuffer, std::vector<std::byte>& bgra) {
    bgra.clear();
    const std::size_t width = framebuffer.width();
    const std::size_t height = framebuffer.height();
    const std::size_t source_row = framebuffer.row_bytes();
    const std::span<std::byte> pixels = framebuffer.pixels();
    const std::size_t row = width * 4U;
    if (width == 0U || height == 0U || source_row < row || pixels.size() < source_row * height) return false;
    bgra.resize(row * height);
    for (std::size_t y = 0; y < height; ++y) {
        const std::byte* const from = pixels.data() + y * source_row;
        std::copy(from, from + row, bgra.data() + y * row);
    }
    return true;
}
} // namespace detail

void SurfaceRoot::set_framebuffer_painter(Painter* const painter) {
    require_root_thread("set_framebuffer_painter");
    framebuffer_painter_ = painter;
    // The backplane replay's framebuffer belongs to the previous renderer.
    backplane_framebuffer_.reset();
    backplane_framebuffer_scale_ = 0.0;
    // A sub-surface configured before the painter came (a macOS view attaches
    // and its fonts load after the tree is laid out) got no framebuffer;
    // its host sends the configuration again on this notice, not on a resize.
    if (painter != nullptr && presenting_window_ == this) (*presenting_window_).notice_framebuffer_available();
}

void Window::notice_framebuffer_available() {
    for (const LiveSurfaceRegistrationMap::value_type& entry : live_surface_registrations_) {
        const LiveSurfaceRegistration& registration = entry.second;
        if (registration.pairing_listener.expired()) continue;
        // Posted: the listener runs after the host's call, never inside it
        // (a closed dispatcher refuses the post).
        static_cast<void>(dispatcher().begin_invoke(detail::NoticeFramebufferAvailable(registration.pairing_listener)));
    }
}

SurfaceRoot::CapturePaintLease::CapturePaintLease(SurfaceRoot& root, const double capture_scale) noexcept
    : root_(root) {
    root_.in_paint_ = true;
    root_.transient_recording_scale_ = capture_scale != root_.scale_ ? capture_scale : 0.0;
}

SurfaceRoot::CapturePaintLease::~CapturePaintLease() {
    root_.in_paint_ = false;
    root_.transient_recording_scale_ = 0.0;
    // Fills an image atlas deferred during the capture, then the input
    // deferred during it, as paint's end does (neither throws).
    if (root_.resources_) (*root_.resources_).apply_deferred_image_fills();
    root_.schedule_deferred_input_drain();
}

// Four stages: validate the request; record the subtree's planes into one
// display chunk; replay that chunk into an offscreen framebuffer; copy the
// pixels into the image registry as premultiplied BGRA.
stxlib::Optional<ControlSnapshot> SurfaceRoot::snapshot_control(const Control::Ptr& control, const double scale) {
    require_root_thread("snapshot_control");
    if (in_paint_ || framebuffer_painter_ == nullptr || !control) return stxlib::Optional<ControlSnapshot>::none();
    if (!(*control).is_alive() || (*control).surface_root_ != this || !(*control).effectively_visible()) return stxlib::Optional<ControlSnapshot>::none();
    if (!std::isfinite(scale) || scale <= 0.0 || scale > 8.0) return stxlib::Optional<ControlSnapshot>::none();
    const Rect bounds = absolute_bounds_of(*control);
    if (bounds.empty() || !bounds.finite()) return stxlib::Optional<ControlSnapshot>::none();
    const Size logical{bounds.width, bounds.height};
    const std::unique_ptr<PaintFramebuffer> framebuffer = create_framebuffer(logical, scale);
    if (!framebuffer) return stxlib::Optional<ControlSnapshot>::none();
    // Record: the subtree's planes, each in order, into one command list in
    // the subtree's own coordinates, its materials baked at the snapshot's
    // scale.
    // Painting from here to the return, as paint is for its pass.
    const CapturePaintLease painting(*this, scale);
    detail::RecordingPainter candidate(text_metrics_provider_, DeviceScale{scale});
    std::uint64_t visited_nodes = 0;
    std::uint64_t painted_controls = 0;
    std::uint64_t consumed_invalidations = 0;
    std::uint64_t chunks_rebuilt = 0;
    std::uint64_t chunks_reused = 0;
    std::uint64_t commands_replayed = 0;
    candidate.save();
    candidate.translate({-bounds.x, -bounds.y});
    for (std::size_t index = 0; index < paint_plane_count; ++index) {
        const PaintPlane plane = static_cast<PaintPlane>(index);
        paint_recursive(control, parent_frame_of(*control), candidate, bounds, plane, visited_nodes, painted_controls, consumed_invalidations,
                        chunks_rebuilt, chunks_reused, commands_replayed);
    }
    // The overlays the subtree owns, over it (gathered before any paints:
    // a paint callback may close one, which the liveness check skips).
    std::vector<Control::Ptr> owned_overlays;
    gather_owned_overlays(*control, owned_overlays);
    for (const Control::Ptr& overlay : owned_overlays) {
        if (!(*overlay).is_alive() || (*overlay).surface_root_ != this) continue;
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const PaintPlane plane = static_cast<PaintPlane>(index);
            paint_recursive(overlay, parent_frame_of(*overlay), candidate, bounds, plane, visited_nodes,
                            painted_controls, consumed_invalidations, chunks_rebuilt, chunks_reused,
                            commands_replayed);
        }
    }
    candidate.restore();
    const Rect local{0.0, 0.0, logical.width, logical.height};
    const std::shared_ptr<const detail::DisplayChunk> recorded =
        candidate.finish(display_generation_, PaintPlane::control, local);
    // Rebuilt chunks consumed their paint dirt without reaching the screen:
    // damage over the area, as capture_window.
    if (consumed_invalidations > 0U) add_damage_all_planes(bounds);
    // Replay into the offscreen raster.
    if (!(*framebuffer).begin(image_resources(), local)) return stxlib::Optional<ControlSnapshot>::none();
    static_cast<void>(detail::replay_display_chunk(*recorded, (*framebuffer).painter()));
    (*framebuffer).end();
    // Register the pixels in the registry's layout.
    std::vector<std::byte> bgra;
    if (!detail::copy_framebuffer_bgra(*framebuffer, bgra)) return stxlib::Optional<ControlSnapshot>::none();
    const std::uint32_t width = (*framebuffer).width();
    const std::uint32_t height = (*framebuffer).height();
    const std::uint64_t row = static_cast<std::uint64_t>(width) * 4U;
    const ImageLoadResult loaded = (*resources_).registry().load_bgra32_premultiplied(width, height, row, bgra);
    if (!loaded) return stxlib::Optional<ControlSnapshot>::none();
    ControlSnapshot snapshot{};
    snapshot.image = loaded.image;
    snapshot.logical_size = logical;
    snapshot.scale = scale;
    snapshot.pixel_width = width;
    snapshot.pixel_height = height;
    const stxlib::Optional<ControlSnapshot> result = stxlib::Optional<ControlSnapshot>::of(snapshot);
    return result;
}

bool SurfaceRoot::release_control_snapshot(ImageId image) {
    require_root_thread("release_control_snapshot");
    // The repainting removal: a stamp that showed the picture may still be
    // in a retained chunk.
    const bool removed = (*resources_).remove_image(image);
    return removed;
}

// The sequence paint() presents, over the whole window and without its
// damage bookkeeping: the backplane, the content's planes, the overlays'
// planes, then the band; replayed offscreen and copied out.
std::optional<WindowCapture> SurfaceRoot::capture_window(const WindowCaptureOptions& options) {
    require_root_thread("capture_window");
    if (in_paint_ || framebuffer_painter_ == nullptr || !root_ || !(*root_).is_alive()) return std::nullopt;
    const double scale = options.scale == 0.0 ? scale_ : options.scale;
    if (!std::isfinite(scale) || scale <= 0.0 || scale > 8.0) return std::nullopt;
    ensure_layout(true);
    if (!(*root_).is_alive()) return std::nullopt;
    const Size logical = client_size_;
    const Rect window_bounds{0.0, 0.0, logical.width, logical.height};
    if (window_bounds.empty() || !window_bounds.finite()) return std::nullopt;
    const std::unique_ptr<PaintFramebuffer> framebuffer = create_framebuffer(logical, scale);
    if (!framebuffer) return std::nullopt;
    // Painting from here to the return, as paint is for its pass.
    const CapturePaintLease painting(*this, scale);
    detail::RecordingPainter candidate(text_metrics_provider_, DeviceScale{scale});
    std::uint64_t visited_nodes = 0;
    std::uint64_t painted_controls = 0;
    std::uint64_t consumed_invalidations = 0;
    std::uint64_t chunks_rebuilt = 0;
    std::uint64_t chunks_reused = 0;
    std::uint64_t commands_replayed = 0;
    ControlVisualContext backplane_context;
    backplane_context.surface = active_ ? ControlSurfaceState::normal : ControlSurfaceState::deactivated;
    backplane_context.high_contrast = presentation_settings_.high_contrast;
    backplane_context.dark = presentation_settings_.colour_scheme == ColourScheme::dark;
    const SurfaceMaterial backplane = backplane_base(backplane_context);
    const bool starts_clear = backdrop_grant_.granted != WindowBackdrop::opaque;
    // The automation's sign (the wash, the veil and the band) only when
    // asked: by default a capture shows the program without it (MCP round
    // 2).
    const bool wash = options.include_model_sign && begin_content_wash(candidate, window_bounds);
    paint_backplane_rectangle(candidate, window_bounds, backplane, starts_clear);
    for (std::size_t index = 0; index < paint_plane_count; ++index) {
        const PaintPlane plane = static_cast<PaintPlane>(index);
        paint_recursive(root_, parent_frame_of(*root_), candidate, window_bounds, plane, visited_nodes, painted_controls,
                        consumed_invalidations, chunks_rebuilt, chunks_reused, commands_replayed);
    }
    if (wash) candidate.end_group();
    if (options.include_model_sign) {
        const std::array<Rect, 1> veiled{window_bounds};
        paint_model_veil(candidate, veiled);
    }
    // The overlay roots, gathered before any paints: a paint callback may
    // close one, which the liveness check below then skips.
    std::vector<Control::Ptr> overlay_roots;
    if (options.include_overlays) {
        overlay_roots.reserve(overlays_.size());
        for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
            overlay_roots.push_back((*overlay).overlay());
        }
    }
    for (const Control::Ptr& overlay : overlay_roots) {
        if (!overlay || !(*overlay).is_alive() || (*overlay).surface_root_ != this) continue;
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const PaintPlane plane = static_cast<PaintPlane>(index);
            paint_recursive(overlay, parent_frame_of(*overlay), candidate, window_bounds, plane, visited_nodes, painted_controls,
                            consumed_invalidations, chunks_rebuilt, chunks_reused, commands_replayed);
        }
    }
    if (options.include_model_sign) {
        const std::array<Rect, 1> whole{window_bounds};
        paint_band(candidate, whole);
    }
    const std::shared_ptr<const detail::DisplayChunk> recorded =
        candidate.finish(display_generation_, PaintPlane::control, window_bounds);
    // Rebuilt chunks consumed their paint dirt without reaching the screen.
    // They are what the next paint would record (a capture at another scale
    // records transiently and consumes none), so the screen owes only their
    // presentation: damage, which take_damage hands to the host and a paint
    // discharges.
    if (consumed_invalidations > 0U) add_damage_all_planes(window_bounds);
    if (!(*framebuffer).begin(image_resources(), window_bounds)) return std::nullopt;
    static_cast<void>(detail::replay_display_chunk(*recorded, (*framebuffer).painter()));
    (*framebuffer).end();
    WindowCapture capture{};
    if (!detail::copy_framebuffer_bgra(*framebuffer, capture.bgra)) return std::nullopt;
    capture.logical_size = logical;
    capture.scale = scale;
    capture.pixel_width = (*framebuffer).width();
    capture.pixel_height = (*framebuffer).height();
    return capture;
}

// capture_window's sequence over one subtree: validate; record the
// backplane under the area and the subtree's planes; replay offscreen; copy
// the pixels out.
std::optional<WindowCapture> SurfaceRoot::capture_control(const Control::Ptr& control,
                                                         const ControlCaptureOptions& options) {
    require_root_thread("capture_control");
    if (in_paint_ || framebuffer_painter_ == nullptr || !control) return std::nullopt;
    const double scale = options.scale == 0.0 ? scale_ : options.scale;
    if (!std::isfinite(scale) || scale <= 0.0 || scale > 8.0) return std::nullopt;
    if (!std::isfinite(options.margin) || options.margin < 0.0) return std::nullopt;
    ensure_layout(true);
    if (!(*control).is_alive() || (*control).surface_root_ != this || !(*control).effectively_visible()) return std::nullopt;
    const Rect bounds = absolute_bounds_of(*control);
    if (bounds.empty() || !bounds.finite()) return std::nullopt;
    // The control's bounds grown by the margin, clipped to the window.
    const double left = std::max(0.0, bounds.x - options.margin);
    const double top = std::max(0.0, bounds.y - options.margin);
    const double right = std::min(client_size_.width, bounds.x + bounds.width + options.margin);
    const double bottom = std::min(client_size_.height, bounds.y + bounds.height + options.margin);
    if (right <= left || bottom <= top) return std::nullopt;
    const Rect area{left, top, right - left, bottom - top};
    const Size logical{area.width, area.height};
    const std::unique_ptr<PaintFramebuffer> framebuffer = create_framebuffer(logical, scale);
    if (!framebuffer) return std::nullopt;
    // Painting from here to the return, as paint is for its pass.
    const CapturePaintLease painting(*this, scale);
    detail::RecordingPainter candidate(text_metrics_provider_, DeviceScale{scale});
    std::uint64_t visited_nodes = 0;
    std::uint64_t painted_controls = 0;
    std::uint64_t consumed_invalidations = 0;
    std::uint64_t chunks_rebuilt = 0;
    std::uint64_t chunks_reused = 0;
    std::uint64_t commands_replayed = 0;
    candidate.save();
    candidate.translate({-area.x, -area.y});
    if (options.include_backplane) {
        ControlVisualContext backplane_context;
        backplane_context.surface = active_ ? ControlSurfaceState::normal : ControlSurfaceState::deactivated;
        backplane_context.high_contrast = presentation_settings_.high_contrast;
        backplane_context.dark = presentation_settings_.colour_scheme == ColourScheme::dark;
        const SurfaceMaterial backplane = backplane_base(backplane_context);
        const bool starts_clear = backdrop_grant_.granted != WindowBackdrop::opaque;
        paint_backplane_rectangle(candidate, area, backplane, starts_clear);
    }
    for (std::size_t index = 0; index < paint_plane_count; ++index) {
        const PaintPlane plane = static_cast<PaintPlane>(index);
        paint_recursive(control, parent_frame_of(*control), candidate, area, plane, visited_nodes, painted_controls,
                        consumed_invalidations, chunks_rebuilt, chunks_reused, commands_replayed);
    }
    // The AI-mode veil only when asked, as capture_window draws it.
    if (options.include_model_sign) {
        const std::array<Rect, 1> veiled{area};
        paint_model_veil(candidate, veiled);
    }
    // The overlays the subtree owns, over it (exhibit gap E3).
    std::vector<Control::Ptr> owned_overlays;
    if (options.include_overlays) gather_owned_overlays(*control, owned_overlays);
    for (const Control::Ptr& overlay : owned_overlays) {
        if (!(*overlay).is_alive() || (*overlay).surface_root_ != this) continue;
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const PaintPlane plane = static_cast<PaintPlane>(index);
            paint_recursive(overlay, parent_frame_of(*overlay), candidate, area, plane, visited_nodes,
                            painted_controls, consumed_invalidations, chunks_rebuilt, chunks_reused,
                            commands_replayed);
        }
    }
    candidate.restore();
    const Rect local{0.0, 0.0, logical.width, logical.height};
    const std::shared_ptr<const detail::DisplayChunk> recorded =
        candidate.finish(display_generation_, PaintPlane::control, local);
    // Rebuilt chunks consumed their paint dirt without reaching the screen:
    // damage over the area, as capture_window.
    if (consumed_invalidations > 0U) add_damage_all_planes(area);
    if (!(*framebuffer).begin(image_resources(), local)) return std::nullopt;
    static_cast<void>(detail::replay_display_chunk(*recorded, (*framebuffer).painter()));
    (*framebuffer).end();
    WindowCapture capture{};
    if (!detail::copy_framebuffer_bgra(*framebuffer, capture.bgra)) return std::nullopt;
    capture.logical_size = logical;
    capture.scale = scale;
    capture.pixel_width = (*framebuffer).width();
    capture.pixel_height = (*framebuffer).height();
    return capture;
}

void SurfaceRoot::gather_owned_overlays(const Control& subtree, std::vector<Control::Ptr>& roots) const {
    roots.clear();
    for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
        const Control::Ptr owner = (*overlay).owner();
        const Control::Ptr root = (*overlay).overlay();
        if (!owner || !root) continue;
        // The owner's ancestor chain, bounded by maximum_control_tree_depth
        // (the tree refuses deeper attachments).
        bool inside = false;
        for (const Control* current = owner.get(); current != nullptr; current = (*current).parent_link_) {
            if (current == &subtree) {
                inside = true;
                break;
            }
        }
        if (inside) roots.push_back(root);
    }
}

bool encode_window_capture_png(const WindowCapture& capture, std::vector<std::byte>& png) {
    png.clear();
    const std::uint64_t row = static_cast<std::uint64_t>(capture.pixel_width) * 4U;
    const std::uint64_t needed = row * capture.pixel_height;
    if (capture.pixel_width == 0U || capture.pixel_height == 0U || capture.bgra.size() < needed) return false;
    image::PngEncodeInput input;
    input.width = capture.pixel_width;
    input.height = capture.pixel_height;
    input.row_bytes = row;
    input.pixels = std::span<const std::byte>(capture.bgra.data(), static_cast<std::size_t>(needed));
    input.order = image::PngChannelOrder::bgra;
    input.alpha = image::PngSourceAlpha::premultiplied;
    const bool encoded = image::encode_png(input, png);
    if (!encoded) {
        png.clear();
        return false;
    }
    // The capture opens at its real size: its density is its scale.
    static_cast<void>(image::mark_png_scale(png, capture.scale));
    return true;
}

std::unique_ptr<PaintFramebuffer> SurfaceRoot::create_framebuffer(const Size logical_size, const double scale) {
    require_root_thread("create_framebuffer");
    std::unique_ptr<PaintFramebuffer> result{};
    if (framebuffer_painter_ != nullptr) {
        result = (*framebuffer_painter_).create_framebuffer(logical_size, scale);
    }
    return result;
}

// Audit C1: a paint records a checkpoint only where it replaces a chunk
// (paint_recursive), not for every control of the tree. Restored newest
// first, so a control rebuilt twice in one pass gets its chunk from before
// the pass; only those controls are paint-dirty again, and only their
// ancestor chains are summarised.
void SurfaceRoot::abandon_paint(std::uint64_t generation_before) {
    paint_checkpointing_ = false;
    for (PaintControlCheckpointList::reverse_iterator checkpoint = paint_checkpoints_.rbegin();
         checkpoint != paint_checkpoints_.rend(); ++checkpoint) {
        const Control::Ptr& control = (*checkpoint).control;
        if (!control || !(*control).is_alive()) continue;
        (*control).display_chunk_ = (*checkpoint).chunk;
        // Only the control's own flag: refresh_ancestor_summaries below
        // carries it up, and stops early where a summary already holds it.
        (*control).dirty_ |= Dirty::paint;
    }
    for (const PaintControlCheckpoint& checkpoint : paint_checkpoints_) {
        if (!checkpoint.control || !(*checkpoint.control).is_alive() ||
            (*checkpoint.control).surface_root_ != this) {
            continue;
        }
        refresh_ancestor_summaries(*checkpoint.control);
    }
    paint_checkpoints_.clear();
    // The chunks came back wholesale; count them again once.
    recount_display_cache();
    const std::span<const Rect> painted_rectangles = painted_rectangles_;
    display_generation_ = generation_before;
    for (std::size_t index = 0; index < painted_rectangles.size(); ++index) {
        add_damage_all_planes(painted_rectangles[index]);
    }
    dirty_after_render_ = true;
    in_paint_ = false;
    ++paint_leases_abandoned_;
    // Fills an image atlas deferred during the pass (never throws).
    if (resources_) (*resources_).apply_deferred_image_fills();
    update_display_cache_metrics();
    if (!root_ || !(*root_).is_alive()) {
        abandon_deferred_input();
    } else {
        schedule_deferred_input_drain();
    }
}

namespace {

// `rect` grown outward to whole device pixels at `scale`. A painted
// rectangle covers whole pixels, so every drawing under its clip repaints
// each pixel it touches entirely: a part raster's composite and an
// anti-aliased fill agree there, and no partly covered pixel blends the new
// frame with the old one.
Rect device_aligned(Rect rect, double scale) noexcept {
    if (rect.empty() || !std::isfinite(scale) || scale <= 0.0) return rect;
    const double left = std::floor(rect.x * scale) / scale;
    const double top = std::floor(rect.y * scale) / scale;
    const double right = std::ceil((rect.x + rect.width) * scale) / scale;
    const double bottom = std::ceil((rect.y + rect.height) * scale) / scale;
    const Rect aligned{left, top, right - left, bottom - top};
    return aligned;
}

} // namespace

Rect SurfaceRoot::plane_paint_bounds(std::size_t index, Rect rectangle,
                                bool explicit_request) const {
    if (explicit_request) return rectangle;
    // Plane damage grows to whole device pixels like the painted rectangle
    // it is clipped to, so no plane paints part of a pixel it covers.
    const Rect damage = device_aligned(plane_damage_[index].bounds(), scale_);
    const Rect plane = Rect::intersection(damage, rectangle);
    return plane;
}

bool SurfaceRoot::has_plane_damage() const noexcept {
    for (const DamageRegion& damage : plane_damage_) {
        if (!damage.empty()) return true;
    }
    return false;
}

bool SurfaceRoot::paint_pending() const noexcept {
    if (dirty_after_render_) return true;
    if (control_table_.pending(detail::DirtyKind::paint) || !pending_local_damage_.empty() ||
        !pending_content_gathers_.empty()) {
        return true;
    }
    const bool damaged = has_plane_damage();
    return damaged;
}

namespace {

// Rectangles closer than this, in logical units, paint as one: replaying a
// hairline gap costs less than replaying the chunks that straddle it twice.
constexpr double damage_merge_distance = 2.0;

bool nearly_touch(Rect left, Rect right) noexcept {
    const Rect grown{left.x - damage_merge_distance, left.y - damage_merge_distance,
                     left.width + damage_merge_distance * 2.0,
                     left.height + damage_merge_distance * 2.0};
    const bool touching = !Rect::intersection(grown, right).empty();
    return touching;
}

// Whether two nearly touching rectangles are better painted as one: their
// union covers little more than the two do (a quarter of the smaller one's
// area at most). Strips meeting at a corner, such as the band's four edges,
// stay apart: their union is the whole window (MCP round 4: the band's
// glint painted the whole window at 30 frames a second).
bool worth_merging(Rect left, Rect right) noexcept {
    if (!nearly_touch(left, right)) return false;
    // Overlapping rectangles always merge: painted apart, their overlap
    // would be painted twice, and translucent content blends twice there
    // (resize_damage_equivalence_tests).
    if (!Rect::intersection(left, right).empty()) return true;
    const double covered = left.area() + right.area() - Rect::intersection(left, right).area();
    const double waste = Rect::united(left, right).area() - covered;
    const bool worth = waste <= std::min(left.area(), right.area()) * 0.25;
    return worth;
}

// Clips `input` to `window_bounds`, each grown to whole device pixels at
// `scale`, merges rectangles that overlap, or nearly touch where their
// union wastes little (worth_merging), until none do, and fills `merged`.
// A set larger than the damage region's capacity collapses to its bounds,
// as DamageRegion does.
void merge_paint_rectangles(std::span<const Rect> input, Rect window_bounds, double scale,
                            std::vector<Rect>& merged) {
    merged.clear();
    merged.reserve(input.size());
    for (std::size_t index = 0; index < input.size(); ++index) {
        const Rect clipped = Rect::intersection(input[index], window_bounds);
        if (clipped.empty()) continue;
        const Rect aligned = Rect::intersection(device_aligned(clipped, scale), window_bounds);
        merged.push_back(aligned);
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t first = 0; first < merged.size() && !changed; ++first) {
            for (std::size_t second = first + 1U; second < merged.size(); ++second) {
                if (!worth_merging(merged[first], merged[second])) continue;
                merged[first] = Rect::united(merged[first], merged[second]);
                merged.erase(merged.begin() + static_cast<std::ptrdiff_t>(second));
                changed = true;
                break;
            }
        }
    }
    if (merged.size() > DamageRegion::maximum_rectangles) {
        Rect bounds = merged.front();
        for (std::size_t index = 1; index < merged.size(); ++index) {
            bounds = Rect::united(bounds, merged[index]);
        }
        merged.clear();
        merged.push_back(bounds);
    }
}

bool covered_by(Rect pending, std::span<const Rect> painted) noexcept {
    for (std::size_t index = 0; index < painted.size(); ++index) {
        if (painted[index].contains(pending)) return true;
    }
    return false;
}

} // namespace

void SurfaceRoot::note_inline_with_theme(const Control& control) {
    if (inline_with_theme_reported_) return;
    inline_with_theme_reported_ = true;
    theme_language::ThemeDiagnostic warning{};
    warning.code = theme_language::DiagnosticCode::inline_with_theme;
    warning.file = "inline:" + std::string(control.stable_id().value());
    theme_language::ThemeDiagnosticList list{};
    list.add(std::move(warning));
    theme_language::write_theme_diagnostics(list, stderr);
}

stxlib::Optional<PartRecordHandle> SurfaceRoot::note_engine_part(const Control& control, const PartKey& key,
                                                         AnatomyStateSet states) {
    const PartRecordAcquisition acquired = engine_parts_.acquire(control.stable_id().value(), key);
    if (acquired.created) metrics_.record_engine_part_created(key.index_fallback(), engine_parts_.record_count());
    if (acquired.evicted > 0U) metrics_.record_engine_parts_evicted(acquired.evicted, engine_parts_.record_count());
    EnginePartRecord* const record = engine_parts_.record(acquired.handle);
    if (record == nullptr) return stxlib::Optional<PartRecordHandle>::none();
    // time_in_state counts from the paint that first shows new states.
    if (acquired.created || !((*record).states == states)) (*record).state_entered = motion_clock_.now();
    (*record).states = states;
    // The paint in progress, counted as the paints completed before it.
    (*record).last_painted = paint_leases_completed_;
    const stxlib::Optional<PartRecordHandle> result = stxlib::Optional<PartRecordHandle>::of(acquired.handle);
    return result;
}

PartRasterResult SurfaceRoot::engine_part_raster(PartRecordHandle handle, const PartRasterRequest& request) {
    const PartRasterResult result = engine_parts_.raster_for(handle, request, paint_leases_completed_);
    // A procedural pattern it asked for is generated in an idle frame (E10).
    if (engine_parts_.patterns_waiting()) arm_engine_idle();
    return result;
}

std::shared_ptr<const PartRaster> SurfaceRoot::engine_finish_tile(PartRecordHandle waiter, const FinishTileKey& key) {
    std::shared_ptr<const PartRaster> tile = engine_parts_.finish_tile(key, waiter, paint_leases_completed_);
    // A tile not held is painted in an idle frame.
    if (engine_parts_.finish_tiles_waiting()) arm_engine_idle();
    return tile;
}

void SurfaceRoot::engine_queue_keyframe(const PartRasterRequest& request) {
    engine_parts_.queue_idle_keyframe(request);
    if (engine_parts_.idle_keyframes_waiting()) arm_engine_idle();
}

void SurfaceRoot::arm_engine_idle() {
    for (const std::shared_ptr<gui_forms::detail::ScheduledFrameRequest>& scheduled : frame_requests_) {
        if ((*scheduled).connected() && (*scheduled).kind == detail::FrameRequestKind::engine_idle) return;
    }
    compact_frame_requests();
    if (frame_requests_.size() >= maximum_scheduled_frame_requests) return;
    const FrameTime first = motion_clock_.now() + motion_frame_interval;
    std::shared_ptr<gui_forms::detail::ScheduledFrameRequest> idle = gui_forms::detail::make_library_shared<detail::ScheduledFrameRequest>(
        detail::FrameRequestKind::engine_idle, Control::WeakPtr{}, first, motion_frame_interval);
    frame_requests_.push_back(std::move(idle));
    metrics_.record_frame_request();
    // Usually armed while painting, after the host armed its wake.
    request_schedule_wake();
}

PartRasterResult SurfaceRoot::engine_unkeyed_raster(const PartRasterRequest& request) {
    const PartRasterResult result = engine_parts_.raster_without_record(request, paint_leases_completed_);
    if (engine_parts_.patterns_waiting()) arm_engine_idle();
    return result;
}

void SurfaceRoot::paint_backplane_rectangle(detail::RecordingPainter& candidate, const Rect rectangle,
                                       const SurfaceMaterial& backplane, const bool starts_clear) {
    const Rect window_bounds{0.0, 0.0, client_size_.width, client_size_.height};
    candidate.save();
    candidate.clip_rect(rectangle);
    if (starts_clear) {
        PaintGroup cleared{};
        cleared.bounds = rectangle;
        cleared.composite = PaintGroupComposite::copy;
        cleared.isolated = true;
        candidate.begin_group(cleared);
        paint_backplane_material(candidate, window_bounds, backplane);
        candidate.end_group();
    } else {
        paint_backplane_material(candidate, window_bounds, backplane);
    }
    candidate.restore();
}

void SurfaceRoot::paint_backplane_material(detail::RecordingPainter& candidate, const Rect window_bounds,
                                           const SurfaceMaterial& backplane) {
    const bool bakes = !window_bounds.empty() && valid_surface_material(backplane) && backplane.finish == 0.0 &&
                       detail::material_painting(backplane) == detail::MaterialPainting::kernel;
    if (!bakes) {
        paint_surface_material(candidate, window_bounds, backplane);
        return;
    }
    const std::optional<SurfaceMaterial> stripped = detail::material_as_painted(backplane);
    const SurfaceMaterial& material = stripped ? *stripped : backplane;
    const Size size{window_bounds.width, window_bounds.height};
    const bool kept = backplane_baked_raster_ && *backplane_baked_material_ == material &&
                      backplane_baked_size_ == size && (*backplane_baked_raster_).scale() == DeviceScale{scale_};
    if (!kept) {
        backplane_baked_raster_.reset();
        backplane_baked_material_.reset();
        const double outset = detail::material_raster_outset(material);
        std::shared_ptr<const PartRaster> raster =
            detail::bake_material_raster(material, size, DeviceScale{scale_}, outset);
        if (!raster) {
            paint_surface_material(candidate, window_bounds, backplane);
            return;
        }
        backplane_baked_raster_ = std::move(raster);
        backplane_baked_material_ = gui_forms::detail::make_library_shared<const SurfaceMaterial>(material);
        backplane_baked_size_ = size;
        backplane_baked_outset_ = outset;
    }
    candidate.draw_baked_surface_material(window_bounds, backplane_baked_material_, backplane_baked_raster_,
                                          backplane_baked_outset_);
}

void SurfaceRoot::paint_beneath_rectangle(detail::RecordingPainter& candidate, const std::size_t index,
                                          const Rect rectangle, const bool explicit_request,
                                          const SurfaceMaterial& backplane, const bool starts_clear,
                                          std::vector<Control::Ptr>& path, std::uint64_t& visited_nodes,
                                          std::uint64_t& painted_controls, std::uint64_t& consumed_invalidations,
                                          std::uint64_t& chunks_rebuilt, std::uint64_t& chunks_reused,
                                          std::uint64_t& commands_replayed) {
    paint_backplane_rectangle(candidate, rectangle, backplane, starts_clear);
    for (std::size_t earlier = 0; earlier < index; ++earlier) {
        paint_plane_rectangle(candidate, earlier, rectangle, explicit_request, false, path, visited_nodes,
                              painted_controls, consumed_invalidations, chunks_rebuilt, chunks_reused,
                              commands_replayed);
    }
}

std::size_t SurfaceRoot::covering_plane(const Rect rectangle, const bool explicit_request,
                                   std::vector<Control::Ptr>& path) const {
    for (std::size_t index = paint_plane_count; index > 0U; --index) {
        const std::size_t plane_index = index - 1U;
        // A plane paints the whole rectangle when asked to or when its
        // damage holds it (plane_paint_bounds).
        const bool whole =
            explicit_request || device_aligned(plane_damage_[plane_index].bounds(), scale_).contains(rectangle);
        if (!whole) continue;
        path.clear();
        if (find_paint_cover(root_, parent_frame_of(*root_), rectangle, static_cast<PaintPlane>(plane_index), true,
                             path)) {
            return plane_index;
        }
    }
    return paint_plane_count;
}

void SurfaceRoot::paint_plane_rectangle(Painter& candidate, const std::size_t index, const Rect rectangle,
                                   const bool explicit_request, const bool speculative, std::vector<Control::Ptr>& path,
                                   std::uint64_t& visited_nodes, std::uint64_t& painted_controls,
                                   std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt,
                                   std::uint64_t& chunks_reused, std::uint64_t& commands_replayed) {
    const Rect plane_bounds = plane_paint_bounds(index, rectangle, explicit_request);
    if (plane_bounds.empty()) return;
    const PaintPlane plane = static_cast<PaintPlane>(index);
    // From the control that covers what the plane paints here, when one does.
    path.clear();
    if (find_paint_cover(root_, parent_frame_of(*root_), plane_bounds, plane, speculative, path)) {
        paint_from_cover(path, candidate, plane_bounds, plane, visited_nodes, painted_controls,
                         consumed_invalidations, chunks_rebuilt, chunks_reused, commands_replayed);
        return;
    }
    paint_recursive(root_, parent_frame_of(*root_), candidate, plane_bounds, plane, visited_nodes, painted_controls,
                    consumed_invalidations, chunks_rebuilt, chunks_reused, commands_replayed);
}

void SurfaceRoot::count_blend_frame(const detail::DisplayChunk& transaction, Painter& painter,
                                    const std::span<const Rect> painted, const Rect window_bounds) noexcept {
    BlendFrameCounters counted{};
    try {
        if (!blend_planes_) blend_planes_ = std::make_unique<BlendStudyPlanes>();
        // The window's device extent, as its raster is sized: whole device
        // pixels, outward. Beyond the study's limit begin_frame refuses.
        const double device_width = std::ceil(client_size_.width * scale_);
        const double device_height = std::ceil(client_size_.height * scale_);
        const bool representable = device_width >= 0.0 && device_height >= 0.0 && device_width <= 65536.0 &&
                                   device_height <= 65536.0;
        const std::uint32_t width = representable ? static_cast<std::uint32_t>(device_width) : 0U;
        const std::uint32_t height = representable ? static_cast<std::uint32_t>(device_height) : 0U;
        blend_painted_.clear();
        for (const Rect rectangle : painted) blend_painted_.push_back(detail::device_outward(rectangle, scale_));
        BlendStudyPlanes& planes = *blend_planes_;
        if (planes.begin_frame(width, height, blend_painted_)) {
            detail::count_display_blend(transaction, painter, window_bounds, scale_, planes);
        }
        counted = planes.end_frame(blend_painted_);
    } catch (const std::exception&) {
        // The study is diagnostics: a frame it cannot count (storage, or a
        // painter's measurement failing) is counted as refused, and the
        // paint goes on.
        counted = BlendFrameCounters{};
        counted.refused = 1U;
    }
    blend_last_ = counted;
    blend_frame_pending_ = true;
}

void SurfaceRoot::set_blend_study(const stxlib::Optional<BlendStudyMode> mode) {
    require_root_thread("blend study setting");
    blend_study_setting_ = mode;
    if (blend_study_mode() == BlendStudyMode::off) blend_planes_.reset();
}

BlendStudyMode SurfaceRoot::blend_study_mode() const noexcept {
    const BlendStudyMode mode = blend_study_setting_.value_or(blend_study_default());
    return mode;
}

BlendStudySnapshot SurfaceRoot::blend_study_snapshot() const noexcept {
    BlendStudySnapshot snapshot{};
    snapshot.mode = blend_study_mode();
    snapshot.frames = blend_frames_;
    snapshot.last = blend_last_;
    snapshot.totals = blend_totals_;
    return snapshot;
}

void SurfaceRoot::reset_blend_study() noexcept {
    blend_frames_ = 0U;
    blend_last_ = BlendFrameCounters{};
    blend_totals_ = BlendFrameCounters{};
    blend_frame_pending_ = false;
}

BlendHeatMapView SurfaceRoot::blend_heat_map() const& noexcept {
    const BlendStudyMode mode = blend_study_mode();
    const bool heat = mode == BlendStudyMode::overdraw_heat_map || mode == BlendStudyMode::blend_heat_map;
    if (!heat || !blend_planes_) return BlendHeatMapView{};
    const BlendStudyPlanes& planes = *blend_planes_;
    const BlendHeatMapView view = planes.heat_map(mode);
    return view;
}

void SurfaceRoot::note_opaque_cover(const Control& control, const Painter& painter, const Rect local) noexcept {
    const Painter* const recorder = recording_painter_;
    if (recording_control_ != &control || recorder != &painter) return;
    (*recording_painter_).mark_opaque_cover(local);
}

stxlib::Optional<PaintReceipt> SurfaceRoot::paint(Painter& painter,
                                          Rect requested_damage) {
    settle_dirty();
    // One rectangle: the request, or else the bounds of all damage.
    if (!requested_damage.empty()) {
        const std::array<Rect, 1> request{requested_damage};
        return paint_timed(painter, request, true);
    }
    DamageRegion aggregate;
    for (const DamageRegion& plane : plane_damage_) {
        for (const Rect rect : plane.rectangles()) {
            aggregate.add(rect);
        }
    }
    const std::array<Rect, 1> bounds{aggregate.bounds()};
    return paint_timed(painter, bounds, false);
}

stxlib::Optional<PaintReceipt> SurfaceRoot::paint(Painter& painter,
                                          std::span<const Rect> requested_damage) {
    settle_dirty();
    if (!requested_damage.empty()) {
        return paint_timed(painter, requested_damage, true);
    }
    std::vector<Rect> pending;
    for (const DamageRegion& plane : plane_damage_) {
        const std::span<const Rect> rectangles = plane.rectangles();
        pending.insert(pending.end(), rectangles.begin(), rectangles.end());
    }
    return paint_timed(painter, pending, false);
}

// One paint tick, checked against the paint budget (paint_within_budget):
// a tick that took longer is a missed expectation, never a fault.
stxlib::Optional<PaintReceipt> SurfaceRoot::paint_timed(Painter& painter, std::span<const Rect> rectangles,
                                                     bool explicit_request) {
    const FrameTime started = FrameClock::now();
    stxlib::Optional<PaintReceipt> receipt = paint_rectangles(painter, rectangles, explicit_request);
    const FrameInterval elapsed = FrameClock::now() - started;
    const std::uint64_t nanoseconds = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
    const std::uint64_t budget = metrics_.expectation_thresholds().paint_budget_nanoseconds;
    if (nanoseconds > budget) {
        metrics_.record_expectation_miss(HousekeepingExpectation::paint_within_budget, budget, nanoseconds);
    }
    if (blend_frame_pending_) {
        blend_frame_pending_ = false;
        blend_last_.paint_nanoseconds = nanoseconds;
        add_blend_frame(blend_totals_, blend_last_);
        ++blend_frames_;
        // GUI_FORMS_BLEND_STUDY_LOG, when set (blend_study.hpp).
        if ((*root_).is_alive()) append_blend_study_log((*root_).stable_id().value(), blend_frames_, blend_last_);
    }
    return receipt;
}

stxlib::Optional<PaintReceipt> SurfaceRoot::paint_rectangles(
    Painter& painter, std::span<const Rect> rectangles, bool explicit_request) {
    require_root_thread("paint");
    if (in_paint_) {
        // Refresh/Update/native paint recursion requests a later pass. It must
        // never re-enter application painting while the exclusive lease is held.
        ++reentrant_paint_requests_deferred_;
        dirty_after_render_ = true;
        // Audit C6: the later pass paints what was asked, not the whole
        // window. A request for the pending damage leaves that damage
        // pending as it is; an explicit request adds its rectangles.
        if (explicit_request) {
            const Rect window_bounds{0.0, 0.0, client_size_.width, client_size_.height};
            for (const Rect requested : rectangles) {
                const Rect clipped = Rect::intersection(requested, window_bounds);
                if (!clipped.empty()) add_damage_all_planes(clipped);
            }
        }
        request_paint_wake();
        return stxlib::Optional<PaintReceipt>::none();
    }
    if (occluded_) return stxlib::Optional<PaintReceipt>::none();
    // The lease this paint starts, when it paints anything.
    ShadowFrameCall shadow_frame(ShadowFrameKind::paint_pass, (*root_).stable_id().value(), std::string_view{},
                                 paint_leases_started_ + 1U);
    stxlib::Optional<PaintReceipt> receipt = paint_rectangles_in_frame(painter, rectangles, explicit_request);
    shadow_frame.returned();
    return receipt;
}

// The paint pass itself, inside paint_rectangles' frame.
stxlib::Optional<PaintReceipt> SurfaceRoot::paint_rectangles_in_frame(Painter& painter, std::span<const Rect> rectangles,
                                                                   bool explicit_request) {
    ensure_layout(true);

    if (!(*root_).is_alive()) {
        return stxlib::Optional<PaintReceipt>::none();
    }

    const Rect window_bounds{0.0, 0.0, client_size_.width, client_size_.height};
    std::vector<Rect>& painted = painted_rectangles_;
    merge_paint_rectangles(rectangles, window_bounds, scale_, painted);
    if (painted.empty()) {
        return stxlib::Optional<PaintReceipt>::none();
    }
    Rect paint_bounds = painted.front();
    double painted_area = 0.0;
    for (std::size_t index = 0; index < painted.size(); ++index) {
        paint_bounds = Rect::united(paint_bounds, painted[index]);
        painted_area += painted[index].area();
    }

    paint_checkpoints_.clear();
    paint_checkpointing_ = true;

    const std::uint64_t lease_revision = content_revision_;
    const std::uint64_t lease_epoch = surface_epoch_;
    const std::uint64_t generation_before = display_generation_;
    ++paint_leases_started_;
    lease_settling_revision_ = settling_revision_;
    in_paint_ = true;
    dirty_after_render_ = false;
    std::uint64_t visited_nodes = 0;
    std::uint64_t painted_controls = 0;
    std::uint64_t consumed_invalidations = 0;
    std::uint64_t chunks_rebuilt = 0;
    std::uint64_t chunks_reused = 0;
    std::uint64_t commands_replayed = 0;
    try {
        // Application callbacks and retained chunk rebuilding record into a
        // complete candidate command list. No candidate command reaches the
        // host raster until every callback has returned successfully.
        detail::RecordingPainter candidate(text_metrics_provider_, DeviceScale{scale()});
        // A top-level retained surface owns an explicit backplane even when
        // its application root is a transparent layout container. Replaying
        // only children cannot erase pixels formerly occupied by an overlay
        // in the gaps between those children. Resolve the immutable Window
        // recipe in full-window coordinates, then clip it to each painted
        // rectangle so partial gradient repainting never shifts its authored
        // geometry.
        ControlVisualContext backplane_context;
        backplane_context.surface = active_
            ? ControlSurfaceState::normal
            : ControlSurfaceState::deactivated;
        backplane_context.high_contrast = presentation_settings_.high_contrast;
        backplane_context.dark = presentation_settings_.colour_scheme == ColourScheme::dark;
        // Over a non-opaque grant, the theme's base for it (stage T5).
        const SurfaceMaterial backplane = backplane_base(backplane_context);
        // A window granted a non-opaque backdrop (stage T5) starts each
        // painted rectangle clear: its backplane is drawn in a copy group,
        // which replaces the previous frame's pixels, transparent included,
        // instead of blending over them. An opaque window draws exactly as
        // before, so its presented bytes are unchanged.
        const bool starts_clear = backdrop_grant_.granted != WindowBackdrop::opaque;
        // The opaque cover hint (owner, 2026-10-28). Where a control's
        // current display chunk leaves a whole painted rectangle opaque in a
        // plane that paints all of it, the backplane and the earlier planes
        // lie beneath it there: that rectangle starts at that plane, its
        // `first_plane`, and paint_plane_count means none covers it. Only
        // an opaque window: a clear one starts each rectangle transparent.
        std::vector<std::size_t> first_plane(painted.size(), paint_plane_count);
        std::vector<Control::Ptr> cover_path;
        // The content wash of the MCP in-use sign: the application's planes
        // inside one group over what this frame paints; the overlays and
        // the band after it keep their colour.
        const bool wash = begin_content_wash(candidate, paint_bounds);
        for (std::size_t index = 0; index < painted.size(); ++index) {
            if (!starts_clear) first_plane[index] = covering_plane(painted[index], explicit_request, cover_path);
            if (first_plane[index] == paint_plane_count) {
                paint_backplane_rectangle(candidate, painted[index], backplane, starts_clear);
            }
        }
        std::vector<Control::Ptr> overlay_roots;
        overlay_roots.reserve(overlays_.size());
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) overlay_roots.push_back((*overlay).overlay());
        // Complete the application root across every paint plane before any
        // overlay root. An overlay is one composited retained surface; interleaving
        // its backplane with later application planes lets ordinary content
        // paint over the overlay root, leaving visible only those of its pixels
        // that lie in the overlay paint plane.
        // Painted rectangles are disjoint, so each is a separate clip; a
        // chunk that touches several is replayed once per rectangle and
        // rebuilt at most once.
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const PaintPlane plane = static_cast<PaintPlane>(index);
            for (std::size_t rectangle = 0; rectangle < painted.size(); ++rectangle) {
                const std::size_t first = first_plane[rectangle];
                if (first != paint_plane_count && index < first) continue;
                if (index != first) {
                    paint_plane_rectangle(candidate, index, painted[rectangle], explicit_request, false, cover_path,
                                          visited_nodes, painted_controls, consumed_invalidations, chunks_rebuilt,
                                          chunks_reused, commands_replayed);
                    continue;
                }
                // A callback since may have changed the cover: then what it
                // skipped is painted first. A cover may be speculative (a
                // chunk about to be recorded again, find_paint_cover), so
                // what this rectangle's plane records from here is kept only
                // if the chunk still covers it once recorded.
                const std::size_t mark = candidate.command_count();
                cover_path.clear();
                const bool covered =
                    find_paint_cover(root_, parent_frame_of(*root_), painted[rectangle], plane, true, cover_path);
                if (!covered) {
                    paint_beneath_rectangle(candidate, index, painted[rectangle], explicit_request, backplane,
                                            starts_clear, cover_path, visited_nodes, painted_controls,
                                            consumed_invalidations, chunks_rebuilt, chunks_reused,
                                            commands_replayed);
                }
                paint_plane_rectangle(candidate, index, painted[rectangle], explicit_request, covered, cover_path,
                                      visited_nodes, painted_controls, consumed_invalidations, chunks_rebuilt,
                                      chunks_reused, commands_replayed);
                if (!covered) continue;
                // Kept when the control the plane was painted from (the
                // path's end, as paint_plane_rectangle left it) still covers
                // the rectangle now that its chunk is current; another cover
                // further up would not do, since what lies between them was
                // skipped.
                const Control* const painted_from = cover_path.empty() ? nullptr : cover_path.back().get();
                cover_path.clear();
                const bool still =
                    find_paint_cover(root_, parent_frame_of(*root_), painted[rectangle], plane, false, cover_path);
                if (still && painted_from != nullptr && !cover_path.empty() && cover_path.back().get() == painted_from) {
                    continue;
                }
                // The new recording covers it no longer: the rectangle is
                // painted again in full, its chunks now current.
                candidate.drop_commands_after(mark);
                paint_beneath_rectangle(candidate, index, painted[rectangle], explicit_request, backplane,
                                        starts_clear, cover_path, visited_nodes, painted_controls,
                                        consumed_invalidations, chunks_rebuilt, chunks_reused, commands_replayed);
                paint_plane_rectangle(candidate, index, painted[rectangle], explicit_request, false, cover_path,
                                      visited_nodes, painted_controls, consumed_invalidations, chunks_rebuilt,
                                      chunks_reused, commands_replayed);
            }
        }
        if (wash) candidate.end_group();
        // The AI-mode veil over the application's control surfaces, under
        // the overlays (a menu opened over a striped toolbar is clear).
        paint_model_veil(candidate, painted);
        // Window-owned overlay roots are composited after all application
        // content, in opening order and independently of consumer layout.
        for (const Control::Ptr& overlay : overlay_roots) {
            if (!overlay || !(*overlay).is_alive() || (*overlay).surface_root_ != this) {
                continue;
            }
            for (std::size_t index = 0; index < paint_plane_count; ++index) {
                const PaintPlane plane = static_cast<PaintPlane>(index);
                for (std::size_t rectangle = 0; rectangle < painted.size(); ++rectangle) {
                    const Rect plane_bounds =
                        plane_paint_bounds(index, painted[rectangle], explicit_request);
                    if (plane_bounds.empty()) continue;
                    paint_recursive(overlay, parent_frame_of(*overlay), candidate, plane_bounds, plane,
                                    visited_nodes, painted_controls,
                                    consumed_invalidations, chunks_rebuilt,
                                    chunks_reused, commands_replayed);
                }
            }
        }
        // The outer band over every plane, overlays included (owner,
        // 2026-11-08): what lies beneath it in the band shows only where
        // its colour lets it.
        paint_band(candidate, painted);
        const std::shared_ptr<const detail::DisplayChunk> transaction =
            candidate.finish(
            display_generation_, PaintPlane::control, window_bounds);
        if (lease_epoch != surface_epoch_ || !(*root_).is_alive()) {
            abandon_paint(generation_before);
            return stxlib::Optional<PaintReceipt>::none();
        }
        // The frame's recording is replayed into the terminal painter, which
        // alone can say whether an opaque live surface hides what lies
        // beneath it (a panned canvas's sheet over its surround).
        static_cast<void>(detail::replay_display_chunk_occluded(*transaction, painter, window_bounds));
        // The blend study (blend_study.hpp) walks the same commands; off, it
        // costs the switch's one atomic load.
        if (blend_study_mode() != BlendStudyMode::off) count_blend_frame(*transaction, painter, painted, window_bounds);
        // A backend painter may enter a native callback while replaying. A
        // resize, scale transition, or owner retirement at that boundary
        // invalidates the candidate even though every draw command returned.
        // The host receives no receipt and therefore cannot publish it.
        if (lease_epoch != surface_epoch_ || !(*root_).is_alive()) {
            abandon_paint(generation_before);
            return stxlib::Optional<PaintReceipt>::none();
        }
    } catch (...) {
        abandon_paint(generation_before);
        throw;
    }

    // The pass is complete: the checkpoints release their controls.
    paint_checkpoints_.clear();
    paint_checkpointing_ = false;
    in_paint_ = false;
    if (invalidation_overlay_ != nullptr) attribute_painted_damage(painted);
    ++paint_leases_completed_;
    // The settling work asked for before the pass is drawn; work asked for
    // during it keeps the window wanting a frame.
    if (lease_settling_revision_ > painted_settling_revision_) painted_settling_revision_ = lease_settling_revision_;
    rendered_revision_ = lease_revision;

    // Damage that arrived while callbacks were running belongs to the next
    // revision. Never consume it as though it were part of this lease. A
    // plane's damage is consumed only when a painted rectangle covers each
    // of its pending rectangles.
    const bool changed_while_rendering =
        dirty_after_render_ || content_revision_ != lease_revision;
    if (!changed_while_rendering) {
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const std::span<const Rect> pending = plane_damage_[index].rectangles();
            bool covered = true;
            for (std::size_t rectangle = 0; rectangle < pending.size(); ++rectangle) {
                const Rect visible = Rect::intersection(pending[rectangle], window_bounds);
                if (!visible.empty() && !covered_by(visible, painted)) covered = false;
            }
            if (covered) plane_damage_[index].clear();
        }
    }

    const bool full_window = painted_area >= window_bounds.area();
    metrics_.record_paint(visited_nodes, painted_controls, consumed_invalidations,
                          chunks_rebuilt, chunks_reused, commands_replayed,
                          painted_area, paint_bounds.area(),
                          static_cast<std::uint64_t>(painted.size()), full_window);
    update_display_cache_metrics();

    // Fills an image atlas deferred during the pass: written now that the
    // pass is over, their damage requests the next frame (never throws).
    if (resources_) (*resources_).apply_deferred_image_fills();
    schedule_deferred_input_drain();
    const PaintReceipt receipt{lease_revision, lease_epoch};
    const stxlib::Optional<PaintReceipt> result = stxlib::Optional<PaintReceipt>::of(receipt);
    return result;
}

bool SurfaceRoot::notify_presented(PaintReceipt receipt,
                              std::uint64_t duration_nanoseconds) {
    const PresentedArea unreported;
    return notify_presented(receipt, duration_nanoseconds, unreported);
}

void Window::notify_live_presented(std::uint64_t duration_nanoseconds,
                                   PresentedArea presented) {
    require_root_thread("live surface presentation report");
    metrics_.record_screen_copy(presented.copy_nanoseconds);
    metrics_.record_live_present(duration_nanoseconds, presented.device_pixels,
                                 presented.rectangles);
}

bool SurfaceRoot::notify_presented(PaintReceipt receipt,
                              std::uint64_t duration_nanoseconds,
                              PresentedArea presented) {
    require_root_thread("paint presentation release");
    // The copy happened whether or not the receipt is newer (a tick that only
    // presents live frames repeats the presented revision).
    metrics_.record_screen_copy(presented.copy_nanoseconds);
    const bool current_epoch = receipt.surface_epoch == surface_epoch_;
    const bool complete_revision = receipt.rendered_revision != 0U &&
        receipt.rendered_revision <= rendered_revision_;
    const bool monotonic = receipt.rendered_revision > presented_revision_;
    if (!current_epoch || !complete_revision || !monotonic) {
        ++presentation_receipts_rejected_;
        return false;
    }
    presented_revision_ = receipt.rendered_revision;
    ++presentation_receipts_accepted_;
    metrics_.record_present(duration_nanoseconds, presented.device_pixels,
                            presented.rectangles);
    return true;
}

void SurfaceRoot::notify_presented(std::uint64_t duration_nanoseconds) {
    static_cast<void>(notify_presented(
        PaintReceipt{rendered_revision_, surface_epoch_}, duration_nanoseconds));
}

void Window::declare_presentation(PresentationDeclaration declaration) {
    if (declaration.contract_version < paint_contract_version) {
        throw std::invalid_argument(
            "GUI.Forms host does not meet the paint contract and cannot attach");
    }
    // Contract version 2 includes damage-preserving partial present.
    if (declaration.contract_version >= 2U && !declaration.extensions.partial_present) {
        throw std::invalid_argument(
            "GUI.Forms paint contract 2 requires presenting rectangle sets");
    }
    presentation_declaration_ = declaration;
}

PresentationAvailability Window::presentation_availability() const noexcept {
    PresentationAvailability availability;
    availability.contract_version = presentation_declaration_.contract_version;
    availability.extensions = presentation_declaration_.extensions;
    availability.lease = paint_lease_snapshot();
    return availability;
}

std::string PresentationAvailability::to_json() const {
    const char* const flag_true = "true";
    const char* const flag_false = "false";
    std::string json = "{\"contract_version\":" + std::to_string(contract_version) +
        ",\"extensions\":{\"partial_present\":" +
        (extensions.partial_present ? flag_true : flag_false) +
        ",\"zero_copy_import\":" + (extensions.zero_copy_import ? flag_true : flag_false) +
        ",\"presentation_fence\":" + (extensions.presentation_fence ? flag_true : flag_false) +
        ",\"native_surface_lease\":" + (extensions.native_surface_lease ? flag_true : flag_false) +
        "},\"lease\":{\"content_revision\":" + std::to_string(lease.content_revision) +
        ",\"rendered_revision\":" + std::to_string(lease.rendered_revision) +
        ",\"presented_revision\":" + std::to_string(lease.presented_revision) +
        ",\"surface_epoch\":" + std::to_string(lease.surface_epoch) +
        ",\"presentation_receipts_accepted\":" +
        std::to_string(lease.presentation_receipts_accepted) +
        ",\"presentation_receipts_rejected\":" +
        std::to_string(lease.presentation_receipts_rejected) + "}}";
    return json;
}

PaintLeaseSnapshot SurfaceRoot::paint_lease_snapshot() const noexcept {
    return {paint_lease_state(), content_revision_, rendered_revision_,
            presented_revision_, surface_epoch_, paint_leases_started_,
            paint_leases_completed_, paint_leases_abandoned_,
            reentrant_paint_requests_deferred_, paint_wakes_queued_,
            paint_wakes_coalesced_, presentation_receipts_accepted_,
            presentation_receipts_rejected_, paint_wake_pending_,
            dirty_after_render_};
}

void Window::report_live_surface_shown(LiveSurface& surface, const std::uint64_t generation) const noexcept {
    surface.notify_presented(generation, live_display_timing(display_timing(), FrameClock::now()));
}

void Window::note_live_surface_presented(const LiveSurfacePresentation& presentation, const Rect presented) {
    InvalidationOverlay* const overlay = invalidation_overlay();
    if (overlay == nullptr) return;
    InvalidationCause cause = InvalidationCause::live_surface;
    if (presentation.surface &&
        (*presentation.surface).snapshot().description.origin == LiveSurfaceOrigin::compatibility_paint) {
        cause = InvalidationCause::external_content;
    }
    std::string_view source{};
    Control::Ptr control{};
    const LiveSurfaceRegistrationMap::const_iterator entry = live_surface_registrations_.find(presentation.control.value);
    if (entry != live_surface_registrations_.end()) control = (*entry).second.control.lock();
    if (control) source = (*control).stable_id().value();
    (*overlay).record(presented, cause, source, InvalidationClock::now());
}

bool Window::queue_live_surface_presentation(
    const Control::Ptr& control, std::shared_ptr<LiveSurface> surface) {
    require_root_thread("live-surface presentation");
    if (!control || !surface || !(*control).is_alive() ||
        (*control).surface_root_ != this) {
        return false;
    }
    std::pair<
        std::unordered_map<std::uint64_t, LiveSurfaceRegistration>::iterator,
        bool> insertion = live_surface_registrations_.try_emplace(
            (*control).runtime_id().value,
            LiveSurfaceRegistration{control, surface});
    std::unordered_map<std::uint64_t, LiveSurfaceRegistration>::iterator entry =
        insertion.first;
    const bool inserted = insertion.second;
    if (!inserted && (*entry).second.surface != surface) {
        (*entry).second =
            LiveSurfaceRegistration{control, std::move(surface)};
    } else {
        (*entry).second.control = control;
        (*entry).second.surface = std::move(surface);
    }
    LiveSurfaceRegistration& registration = (*entry).second;
    if (live_surface_idle_wake_ && !registration.idle_wake.connected()) {
        registration.idle_wake = (*registration.surface).connect_presentation_wake(
            detail::WakeIdleLiveSurface(live_surface_idle_wake_));
        const detail::WakeIdleLiveSurface wake(live_surface_idle_wake_);
        wake();
    }
    return true;
}

bool Window::withdraw_live_surface_presentation(const Control::Ptr& control,
                                                const std::shared_ptr<LiveSurface>& surface) noexcept {
    if (!check_access() || !control || !surface) return false;
    const LiveSurfaceRegistrationMap::iterator entry =
        live_surface_registrations_.find((*control).runtime_id().value);
    if (entry == live_surface_registrations_.end() || (*entry).second.surface != surface) return false;
    // Erasing disconnects the registration's idle wake with it.
    live_surface_registrations_.erase(entry);
    return true;
}

bool Window::require_live_surface_content(const Control::Ptr& control,
                                          const std::uint64_t content_tag) {
    require_root_thread("live-surface content pairing");
    if (!control) return false;
    const LiveSurfaceRegistrationMap::iterator entry =
        live_surface_registrations_.find((*control).runtime_id().value);
    if (entry == live_surface_registrations_.end()) return false;
    LiveSurfaceRegistration& registration = (*entry).second;
    if (content_tag > registration.required_content_tag) {
        registration.required_content_tag = content_tag;
    }
    return true;
}

bool Window::set_live_surface_pairing_listener(const Control::Ptr& control,
                                               std::weak_ptr<LiveSurfacePairingListener> listener) {
    require_root_thread("live-surface pairing listener");
    if (!control) return false;
    const LiveSurfaceRegistrationMap::iterator entry =
        live_surface_registrations_.find((*control).runtime_id().value);
    if (entry == live_surface_registrations_.end()) return false;
    // The previous listener is released after the swap.
    std::weak_ptr<LiveSurfacePairingListener> previous = std::move(listener);
    std::swap((*entry).second.pairing_listener, previous);
    return true;
}

void Window::set_live_surface_idle_wake_handler(std::function<void()> wake) {
    require_root_thread("live-surface idle handler");
    std::shared_ptr<detail::LiveSurfaceIdleWake> replacement{};
    if (wake) replacement = gui_forms::detail::make_library_shared<detail::LiveSurfaceIdleWake>(std::move(wake));
    if (live_surface_idle_wake_)
        (*live_surface_idle_wake_).waiting.store(false, std::memory_order_release);
    live_surface_idle_wake_ = std::move(replacement);
    for (LiveSurfaceRegistrationMap::value_type& entry : live_surface_registrations_) {
        LiveSurfaceRegistration& registration = entry.second;
        registration.idle_wake.disconnect();
        if (live_surface_idle_wake_) {
            registration.idle_wake = (*registration.surface).connect_presentation_wake(
                detail::WakeIdleLiveSurface(live_surface_idle_wake_));
        }
    }
}

void Window::set_live_surface_idle_waiting(const bool waiting) {
    require_root_thread("live-surface idle handshake");
    if (!live_surface_idle_wake_) return;
    (*live_surface_idle_wake_).waiting.store(waiting, std::memory_order_release);
    if (!waiting) return;
    for (const LiveSurfaceRegistrationMap::value_type& entry : live_surface_registrations_) {
        const LiveSurfaceRegistration& registration = entry.second;
        const LiveSurfaceSnapshot snapshot = (*registration.surface).snapshot();
        if (snapshot.has_frame && (snapshot.epoch != registration.observed_epoch ||
            snapshot.published_generation != registration.observed_generation)) {
            const detail::WakeIdleLiveSurface wake(live_surface_idle_wake_);
            wake();
            return;
        }
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 96 bytes per level
void Window::collect_visible_overlay_rectangles(
    const Control::Ptr& control, std::vector<Rect>& rectangles) const {
    if (!control || !(*control).is_alive() || (*control).surface_root_ != this ||
        !(*control).effectively_visible()) {
        return;
    }
    if ((*control).paint_plane_ == PaintPlane::overlay) {
        const Rect bounds = Rect::intersection(
            absolute_bounds_of(*control),
            {0.0, 0.0, client_size_.width, client_size_.height});
        if (!bounds.empty()) rectangles.push_back(bounds);
    }
    for (const Control::Ptr& child : (*control).children_) {
        collect_visible_overlay_rectangles(child, rectangles);
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 224 bytes per level
void Window::collect_overlay_attachment_cover(const Control& control, const Rect root_cover,
                                              std::vector<Rect>& rectangles) const {
    for (const Control::Ptr& child : control.children_) {
        if (!child || !(*child).is_alive() || (*child).surface_root_ != this || !(*child).visible.read()) continue;
        const Rect cover = Rect::intersection(paint_damage_bounds_of(*child),
                                              {0.0, 0.0, client_size_.width, client_size_.height});
        if (!cover.empty() && !root_cover.contains(cover)) rectangles.push_back(cover);
        collect_overlay_attachment_cover(*child, root_cover, rectangles);
    }
}

std::vector<Rect> Window::subtract_rectangle(Rect source, Rect cover) {
    std::vector<Rect> fragments;
    const Rect overlap = Rect::intersection(source, cover);
    if (overlap.empty()) {
        fragments.push_back(source);
        return fragments;
    }
    const double source_right = source.x + source.width;
    const double source_bottom = source.y + source.height;
    const double overlap_right = overlap.x + overlap.width;
    const double overlap_bottom = overlap.y + overlap.height;
    const Rect candidates[] = {
        {source.x, source.y, source.width, overlap.y - source.y},
        {source.x, overlap_bottom, source.width,
         source_bottom - overlap_bottom},
        {source.x, overlap.y, overlap.x - source.x, overlap.height},
        {overlap_right, overlap.y, source_right - overlap_right,
         overlap.height},
    };
    for (const Rect& candidate : candidates) {
        if (!candidate.empty()) fragments.push_back(candidate);
    }
    return fragments;
}

std::vector<LiveSurfacePresentation>
Window::take_live_surface_presentations(const bool include_unchanged,
                                        bool* const publication_changed) {
    require_root_thread("live-surface presentation drain");
    if (publication_changed != nullptr) *publication_changed = false;
    std::vector<LiveSurfacePresentation> result;
    result.reserve(live_surface_registrations_.size());

    // Direct live presentation is a fast path through retained composition,
    // not an always-on-top plane. Gather overlay ownership once, then subtract
    // those pixels from each live presentation. Uncovered spectrum/video pixels
    // therefore keep advancing while a menu or a tooltip is open without
    // allowing the live lane to paint over it (owner ruling D6: only the
    // covered pixels are suspended). The rectangles are kept while nothing
    // they depend on changed (audit C8).
    OverlayCoverKey cover_key{};
    cover_key.layout_pass = layout_pass_sequence_;
    cover_key.semantic_generation = semantic_generation_;
    cover_key.mutation_sequence = mutation_sequence_;
    cover_key.overlay_count = overlays_.size();
    cover_key.client_size = client_size_;
    cover_key.valid = true;
    if (!(cover_key == overlay_cover_key_)) {
        overlay_cover_rectangles_.clear();
        collect_visible_overlay_rectangles(root_, overlay_cover_rectangles_);
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            if (!overlay) continue;
            const Control::Ptr overlay_root = (*overlay).overlay();
            if (!overlay_root || !(*overlay_root).is_alive() || (*overlay_root).surface_root_ != this ||
                !(*overlay_root).visible.read()) {
                continue;
            }
            const Rect root_cover = Rect::intersection(paint_damage_bounds_of(*overlay_root),
                                                       {0.0, 0.0, client_size_.width, client_size_.height});
            if (!root_cover.empty()) overlay_cover_rectangles_.push_back(root_cover);
            collect_overlay_attachment_cover(*overlay_root, root_cover, overlay_cover_rectangles_);
            collect_visible_overlay_rectangles(overlay_root, overlay_cover_rectangles_);
        }
        overlay_cover_key_ = cover_key;
    }
    const std::vector<Rect>& overlay_rectangles = overlay_cover_rectangles_;
    for (LiveSurfaceRegistrationMap::iterator iterator =
             live_surface_registrations_.begin();
         iterator != live_surface_registrations_.end();) {
        const Control::Ptr control = (*iterator).second.control.lock();
        if (!control || !(*control).is_alive() || (*control).surface_root_ != this ||
            !(*iterator).second.surface) {
            iterator = live_surface_registrations_.erase(iterator);
            continue;
        }
        const LiveSurfaceSnapshot snapshot = (*(*iterator).second.surface).snapshot();
        LiveSurfaceRegistration& registration = (*iterator).second;
        if (publication_changed != nullptr && snapshot.has_frame &&
            (registration.observed_epoch != snapshot.epoch ||
             registration.observed_generation != snapshot.published_generation)) {
            *publication_changed = true;
        }
        // Observation is independent of visibility and successful sampling.
        // Hidden/covered generations must not cause an endless idle rearm.
        registration.observed_epoch = snapshot.epoch;
        registration.observed_generation = snapshot.published_generation;
        if (occluded_ || !(*control).visible.read() || !(*control).effectively_visible()) {
            // Retained painting owns these pixels until the next presentation.
            registration.placed = false;
            ++iterator;
            continue;
        }

        if (!snapshot.has_frame) {
            registration.placed = false;
            ++iterator;
            continue;
        }
        // Pairing (design note section 6, decision 6): a frame older than the
        // required content waits one present tick, keeping the previous
        // frame on screen, and is presented unpaired at the next.
        const bool content_behind = snapshot.content_tag < registration.required_content_tag;
        if (!content_behind) {
            registration.pairing_waited = false;
        } else if (!registration.pairing_waited && registration.placed) {
            registration.pairing_waited = true;
            metrics_.record_live_pairing_wait();
            ++iterator;
            continue;
        }

        const Rect destination = absolute_bounds_of(*control);
        // A host-composed live frame never covers the outer band: it is
        // clipped to the content rectangle.
        Rect clip = Rect::intersection(destination, content_rect());
        bool valid = !destination.empty() && !clip.empty();
        for (Control::Ptr ancestor = (*control).parent();
             ancestor && valid && !clip.empty();
             ancestor = (*ancestor).parent()) {
            if (!(*ancestor).is_alive() || (*ancestor).surface_root_ != this ||
                !(*ancestor).visible.read()) {
                valid = false;
                break;
            }
            clip = Rect::intersection(clip, absolute_child_viewport_of(*ancestor));
        }
        if (!valid || clip.empty()) registration.placed = false;
        if (valid && !clip.empty()) {
            // Overlays crossing this clip, in tree order. Their pixels belong
            // to retained painting, which also draws the live frame beneath;
            // a new generation damages the share of them it changed (below).
            std::vector<Rect> overlays;
            for (const Rect& overlay : overlay_rectangles) {
                if (!Rect::intersection(clip, overlay).empty()) {
                    overlays.push_back(overlay);
                }
            }
            std::vector<Rect> clips{clip};
            for (const Rect& overlay : overlays) {
                std::vector<Rect> remaining;
                for (const Rect& candidate : clips) {
                    std::vector<Rect> fragments = Window::subtract_rectangle(
                        candidate, overlay);
                    remaining.insert(remaining.end(), fragments.begin(),
                                     fragments.end());
                }
                clips = std::move(remaining);
                if (clips.empty()) break;
            }
            // live_drain_kept_up: the frames the producer published since
            // this drain last sampled the surface, beyond the one it takes
            // now, stay within the allowance.
            const bool sampled_this_epoch = registration.placed && registration.sampled_epoch == snapshot.epoch;
            if (sampled_this_epoch && snapshot.published_generation > registration.sampled_generation + 1U) {
                const std::uint64_t skipped = snapshot.published_generation - registration.sampled_generation - 1U;
                const std::uint64_t allowed = metrics_.expectation_thresholds().live_drain_skipped_frames;
                if (skipped > allowed) {
                    metrics_.record_expectation_miss(HousekeepingExpectation::live_drain_kept_up, allowed, skipped);
                }
            }
            const bool same_generation =
                registration.sampled_epoch == snapshot.epoch &&
                registration.sampled_generation == snapshot.published_generation;
            const bool same_placement = registration.placed &&
                registration.placed_destination == destination &&
                registration.placed_clip == clip &&
                registration.placed_overlays == overlays;
            // The live lane never draws beneath an overlay, so a new frame
            // reaches those pixels only through retained painting. Damage the
            // share of each overlay the frame changed; an overlay the change
            // does not reach keeps its retained pixels and is not repainted.
            if (!same_generation && !overlays.empty()) {
                const bool next_of_sampled = registration.placed &&
                    registration.sampled_epoch == snapshot.epoch &&
                    snapshot.published_generation ==
                        registration.sampled_generation + 1U;
                const Rect changed = Rect::intersection(
                    clip, detail::live_change_in_window(
                              *registration.surface, snapshot.epoch,
                              snapshot.published_generation, next_of_sampled,
                              destination));
                bool damaged = false;
                for (const Rect& overlay : overlays) {
                    const Rect beneath = Rect::intersection(overlay, changed);
                    if (beneath.empty()) continue;
                    add_damage_all_planes(beneath);
                    damaged = true;
                }
                if (damaged) {
                    touch_paint();
                }
            }
            // An unchanged generation is presented again only when its
            // placement changed; a static overlay does not keep it ticking.
            if (include_unchanged || !same_generation || !same_placement) {
                const bool damage_limited = same_placement && !include_unchanged;
                for (const Rect& visible_clip : clips) {
                    result.push_back(LiveSurfacePresentation{
                        (*control).runtime_id(), registration.surface,
                        destination, visible_clip, damage_limited, !content_behind});
                }
                if (content_behind && !clips.empty()) {
                    metrics_.record_live_unpaired_presentation();
                    // Told once per required tag, by a task posted to this
                    // thread: the listener runs after this present, never
                    // inside it (a closed dispatcher refuses the post).
                    const bool untold = registration.required_content_tag > registration.pairing_missed_tag;
                    if (untold && !registration.pairing_listener.expired()) {
                        registration.pairing_missed_tag = registration.required_content_tag;
                        static_cast<void>(dispatcher().begin_invoke(detail::NoticePairingMissed(
                            registration.pairing_listener, registration.required_content_tag)));
                    }
                }
            }
            registration.sampled_epoch = snapshot.epoch;
            registration.sampled_generation = snapshot.published_generation;
            registration.placed = true;
            registration.placed_destination = destination;
            registration.placed_clip = clip;
            registration.placed_overlays = std::move(overlays);
        }
        ++iterator;
    }
    return result;
}

void SurfaceRoot::set_schedule_wake_handler(std::function<void()> wake) {
    require_root_thread("schedule wake-handler mutation");
    schedule_wake_handler_ = std::move(wake);
    schedule_wake_pending_ = false;
    if (schedule_wake_handler_ && next_wake().present()) request_schedule_wake();
}

void SurfaceRoot::set_paint_wake_handler(std::function<void()> wake) {
    require_root_thread("paint wake-handler mutation");
    paint_wake_handler_ = std::move(wake);
    paint_wake_pending_ = false;
    if (paint_wake_handler_ && paint_pending() && !occluded_) {
        request_paint_wake();
    }
}

DamageRegion SurfaceRoot::take_damage() {
    require_root_thread("damage mutation");
    // Hosts request damage before entering their native paint transaction.
    // Commit layout first so geometry changes discovered during arrange are
    // included in that same transaction instead of becoming stranded after
    // the host has already consumed the old region.
    ensure_layout(true);
    DamageRegion result;
    for (DamageRegion& plane : plane_damage_) {
        for (const Rect rect : plane.rectangles()) {
            result.add(rect);
        }
        plane = {};
    }
    acknowledge_paint_wake_if_damage_drained();
    return result;
}

DamageRegion SurfaceRoot::take_damage(PaintPlane plane) {
    require_root_thread("plane damage mutation");
    if (!is_valid_paint_plane(plane)) {
        throw std::invalid_argument("invalid paint plane");
    }
    ensure_layout(true);
    const std::size_t index = paint_plane_index(plane);
    DamageRegion result = std::move(plane_damage_[index]);
    plane_damage_[index] = {};
    acknowledge_paint_wake_if_damage_drained();
    return result;
}

} // namespace gui_forms
