#include "gui_forms/window.hpp"

#include "../../control/control/control_tree_access.hpp"
#include "../../display/chunk/display_chunk.hpp"
#include "../../display/replay/replay_display_chunk.hpp"
#include "backplane_composite.hpp"

#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/paint_framebuffer.hpp"

#include <stxlib/casts.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <vector>

// The window's backplane image (E9-B; owner, 2026-10-22, option 1, and
// stage T5's replay, C6). See backplane_composite.hpp.

namespace gui_forms {
namespace {

// The direction of a copy between a part raster's rows and a framebuffer's,
// both premultiplied BGRA8.
enum class FramebufferCopy : std::uint8_t {
    into_framebuffer,
    from_framebuffer,
};

// Copies `rows` rows of `width` pixels between `image` and `framebuffer`, as
// they are. The caller has checked that both hold at least that many rows of
// that many pixels; the two buffers never overlap.
void copy_framebuffer_rows(const PartRasterView& image, PaintFramebuffer& framebuffer, std::uint32_t width,
                           std::uint32_t rows, FramebufferCopy direction) noexcept {
    const std::span<std::byte> pixels = framebuffer.pixels();
    const std::size_t framebuffer_row = framebuffer.row_bytes();
    const std::size_t row_length = static_cast<std::size_t>(width) * 4U;
    // The direction picks which buffer is written, and each buffer's row pitch.
    std::uint8_t* const raster_start = image.pixels.data();
    std::uint8_t* const native_start = stxlib::byte_view<std::uint8_t>(pixels.data());
    const bool into_framebuffer = direction == FramebufferCopy::into_framebuffer;
    std::uint8_t* const to_start = into_framebuffer ? native_start : raster_start;
    const std::uint8_t* const from_start = into_framebuffer ? raster_start : native_start;
    const std::size_t to_row_bytes = into_framebuffer ? framebuffer_row : image.row_bytes;
    const std::size_t from_row_bytes = into_framebuffer ? image.row_bytes : framebuffer_row;
    for (std::size_t row = 0U; row < rows; ++row) {
        std::memcpy(to_start + row * to_row_bytes, from_start + row * from_row_bytes, row_length);
    }
}

// The widest margin a backplane reader asks at `scale`, in device pixels,
// with two pixels for rounding. Glass at its widest blur (8 units) reads
// three box half-widths of round(4 × scale) at most, so 12 × scale + 1.5;
// an effect's backdrop reaches maximum_effect_backdrop_margin (8 units).
std::uint32_t backplane_image_pad(const DeviceScale scale) noexcept {
    const double widest = std::ceil(12.0 * scale.value);
    if (!(widest >= 0.0) || widest > 4096.0) return 4096U;
    return static_cast<std::uint32_t>(widest) + 2U;
}

} // namespace

SurfaceRoot::EngineBackplane SurfaceRoot::engine_backplane(Point raster_origin, DeviceExtent extent, DeviceScale scale,
                                                           std::uint32_t margin) {
    static_cast<void>(extent);
    EngineBackplane lent{};
    lent.generation = backplane_generation_;
    const double grown = static_cast<double>(margin);
    lent.origin = Point{raster_origin.x * scale.value - grown, raster_origin.y * scale.value - grown};
    // Only borrowed (owner, 2026-12-05): the settle made the image before
    // anything that reads it was described (make_window_backplane). One of
    // another generation or scale is not lent.
    const EnginePartTable::WindowBackplane& held = engine_parts_.window_backplane();
    if (!held.image || held.generation != backplane_generation_ || !(held.region.scale == scale)) return lent;
    lent.image = held.image;
    lent.column = static_cast<std::int64_t>(std::llround(lent.origin.x - held.region.origin.x));
    lent.row = static_cast<std::int64_t>(std::llround(lent.origin.y - held.region.origin.y));
    engine_parts_.note_backplane_hit();
    return lent;
}

void SurfaceRoot::make_window_backplane(const DeviceScale scale) {
    // The client area grown on every side by the widest margin a reader
    // asks (backplane_image_pad), so that no shown pixel's sample falls
    // past the image.
    const std::uint32_t pad = backplane_image_pad(scale);
    const double width = std::ceil(client_extent_.width() * scale.value);
    const double height = std::ceil(client_extent_.height() * scale.value);
    const double side = static_cast<double>(maximum_part_raster_side) - 2.0 * static_cast<double>(pad);
    if (!(width >= 0.0) || !(height >= 0.0) || width > side || height > side) {
        engine_parts_.drop_window_backplane();
        return;
    }
    BackplaneRegion region{};
    region.origin = Point{-static_cast<double>(pad), -static_cast<double>(pad)};
    region.extent = DeviceExtent{static_cast<std::uint32_t>(width) + pad * 2U,
                                 static_cast<std::uint32_t>(height) + pad * 2U};
    region.scale = scale;
    const EnginePartTable::WindowBackplane& held = engine_parts_.window_backplane();
    if (held.image && held.generation == backplane_generation_ && held.region == region) return;
    // The old image goes first, so that two are never held at once.
    engine_parts_.drop_window_backplane();
    std::uint64_t skipped = 0U;
    bool replayed = false;
    const std::shared_ptr<PartRaster> made = make_backplane_image(region, skipped, replayed);
    if (!made) return;
    engine_parts_.hold_window_backplane(region, backplane_generation_, made, skipped, replayed);
}

std::shared_ptr<PartRaster> SurfaceRoot::make_backplane_image(const BackplaneRegion& region, std::uint64_t& skipped,
                                                              bool& replayed) {
    const DeviceScale scale = region.scale;
    std::shared_ptr<PartRaster> made = PartRaster::create(region.extent, scale);
    if (!made || theme_ == nullptr) return nullptr;
    const PartRasterView image = (*made).view();
    // The window's backplane base for its grant, as the presentation
    // paints it.
    ControlVisualContext context;
    context.surface = active_ ? ControlSurfaceState::normal : ControlSurfaceState::deactivated;
    context.high_contrast = presentation_settings_.high_contrast;
    context.dark = presentation_settings_.colour_scheme == ColourScheme::dark;
    const SurfaceMaterial material = backplane_base(context);
    const std::uint64_t awaits = engine_parts_.unrecorded_awaits();
    engine_parts_.bake_backplane_material(material, client_extent_.size(), region, &image_resources(), image,
                                          frame_.paint_leases_completed);
    // The backplane drew a ground awaiting a pattern (invalidation study C7).
    if (engine_parts_.unrecorded_awaits() != awaits) backplane_awaits_pattern_ = true;
    if (engine_parts_.patterns_waiting()) arm_engine_idle();
    // Then the backplane plane over it: replayed whole by the window's
    // renderer when it can (C6), else its engine part rasters alone.
    skipped = 0U;
    const double width = static_cast<double>(region.extent.width) / scale.value;
    const double height = static_cast<double>(region.extent.height) / scale.value;
    const Rect covered{region.origin.x / scale.value, region.origin.y / scale.value, width, height};
    replayed = replay_backplane(covered, region, image);
    if (!replayed && root_) composite_backplane_subtree(root_, covered, region, image, skipped);
    metrics_.set_backplane_replay(replayed);
    return made;
}

bool SurfaceRoot::replay_backplane(Rect covered, const BackplaneRegion& region, const PartRasterView& image) {
    if (framebuffer_painter_ == nullptr || !root_) return false;
    const DeviceExtent extent = region.extent;
    if (extent.width == 0U || extent.height == 0U) return false;
    const double scale = region.scale.value;
    // A quarter pixel short of the extent, so that the framebuffer's
    // rounding up to whole pixels gives the extent exactly whatever the
    // scale's binary error.
    const Size logical{(static_cast<double>(extent.width) - 0.25) / scale,
                       (static_cast<double>(extent.height) - 0.25) / scale};
    PaintFramebuffer* framebuffer = backplane_framebuffer_.get();
    const bool reusable = framebuffer != nullptr && backplane_framebuffer_scale_ == scale &&
                          (*framebuffer).width() == extent.width && (*framebuffer).height() == extent.height;
    if (!reusable) {
        backplane_framebuffer_.reset();
        backplane_framebuffer_scale_ = 0.0;
        backplane_framebuffer_ = (*framebuffer_painter_).create_framebuffer(logical, scale);
        backplane_framebuffer_scale_ = scale;
        framebuffer = backplane_framebuffer_.get();
    }
    // Validated before anything is drawn: the exact extent, whole rows.
    if (framebuffer == nullptr || (*framebuffer).width() != extent.width ||
        (*framebuffer).height() != extent.height) {
        return false;
    }
    const std::size_t row_length = static_cast<std::size_t>(extent.width) * 4U;
    const std::size_t rows = static_cast<std::size_t>(extent.height);
    const std::size_t framebuffer_row = (*framebuffer).row_bytes();
    if (framebuffer_row < row_length || (*framebuffer).pixels().size() < framebuffer_row * rows ||
        image.row_bytes < row_length || image.pixels.size() < image.row_bytes * rows) {
        return false;
    }
    // The base, then every backplane chunk over it at its place.
    copy_framebuffer_rows(image, *framebuffer, extent.width, extent.height, FramebufferCopy::into_framebuffer);
    if (!(*framebuffer).begin(image_resources(), Rect{0.0, 0.0, logical.width, logical.height})) return false;
    Painter& painter = (*framebuffer).painter();
    painter.save();
    painter.translate(Point{-covered.x, -covered.y});
    replay_backplane_subtree(root_, covered, painter);
    painter.restore();
    (*framebuffer).end();
    keep_offscreen_live_frames(*framebuffer);
    copy_framebuffer_rows(image, *framebuffer, extent.width, extent.height, FramebufferCopy::from_framebuffer);
    return true;
}

void SurfaceRoot::keep_offscreen_live_frames(PaintFramebuffer& framebuffer) {
    framebuffer.painter().take_painted_live_frames(offscreen_live_frames_);
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 128 bytes per level
void SurfaceRoot::replay_backplane_subtree(const Control::Ptr& control, Rect clip, Painter& painter) const {
    const Control& node = *control;
    if (!node.is_alive() || !detail::ControlTreeAccess::indexed_by(node, segment()) || !node.visible.read() || detail::ControlTreeAccess::granted_layout_collapsed(node)) return;
    const Rect bounds = absolute_bounds_of(node);
    const Rect visual = visual_bounds_of(node, detail::ControlTreeAccess::effective_visual_outsets(node));
    const Rect drawn = Rect::intersection(visual, clip);
    const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(node);
    if (!drawn.empty() && detail::ControlTreeAccess::placed_plane(node) == PaintPlane::backplane && chunk &&
        (*chunk).plane() == PaintPlane::backplane) {
        // As the window paint replays a chunk: at the control's corner,
        // clipped to what it draws there.
        painter.save();
        painter.translate(Point{bounds.x, bounds.y});
        painter.clip_rect(Rect{drawn.x - bounds.x, drawn.y - bounds.y, drawn.width, drawn.height});
        static_cast<void>(detail::replay_display_chunk(*chunk, painter));
        painter.restore();
    }
    const Rect viewport = detail::ControlTreeAccess::child_viewport_rectangle(node);
    const Rect children_clip =
        Rect::intersection(Rect{bounds.x + viewport.x, bounds.y + viewport.y, viewport.width, viewport.height}, clip);
    if (children_clip.empty()) return;
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(node)) {
        if (!child) continue;
        replay_backplane_subtree(child, children_clip, painter);
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 144 bytes per level
void SurfaceRoot::composite_backplane_subtree(const Control::Ptr& control, Rect clip, const BackplaneRegion& region,
                                         const PartRasterView& image, std::uint64_t& skipped) const {
    const Control& node = *control;
    if (!node.is_alive() || !detail::ControlTreeAccess::indexed_by(node, segment()) || !node.visible.read() || detail::ControlTreeAccess::granted_layout_collapsed(node)) return;
    const Rect bounds = absolute_bounds_of(node);
    const Rect visual = visual_bounds_of(node, detail::ControlTreeAccess::effective_visual_outsets(node));
    const Rect drawn = Rect::intersection(visual, clip);
    const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(node);
    if (!drawn.empty() && detail::ControlTreeAccess::placed_plane(node) == PaintPlane::backplane && chunk &&
        (*chunk).plane() == PaintPlane::backplane) {
        skipped = skipped + detail::composite_backplane_chunk(*chunk, Point{bounds.x, bounds.y}, drawn, region, image);
    }
    const Rect viewport = detail::ControlTreeAccess::child_viewport_rectangle(node);
    const Rect children_clip =
        Rect::intersection(Rect{bounds.x + viewport.x, bounds.y + viewport.y, viewport.width, viewport.height}, clip);
    if (children_clip.empty()) return;
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(node)) {
        if (!child) continue;
        composite_backplane_subtree(child, children_clip, region, image, skipped);
    }
}

} // namespace gui_forms
