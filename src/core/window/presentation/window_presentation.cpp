#include "gui_forms/diagnostics/shadow_frames/shadow_frames.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"

#include "../../control/control/control_tree_access.hpp"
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
#include "../../surface_root/overlay/overlay_attachment.hpp"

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
} // namespace detail

void Window::notice_framebuffer_available() {
    for (const LiveSurfaceRegistrationMap::value_type& entry : live_surface_registrations_) {
        const LiveSurfaceRegistration& registration = entry.second;
        if (registration.pairing_listener.expired()) continue;
        // Posted: the listener runs after the host's call, never inside it
        // (a closed dispatcher refuses the post).
        static_cast<void>(dispatcher().begin_invoke(detail::NoticeFramebufferAvailable(registration.pairing_listener)));
    }
}

void Window::notify_live_presented(std::uint64_t duration_nanoseconds,
                                   PresentedArea presented) {
    require_root_thread("live surface presentation report");
    metrics_.record_screen_copy(presented.copy_nanoseconds);
    metrics_.record_live_present(duration_nanoseconds, presented.device_pixels,
                                 presented.rectangles);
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
        !detail::ControlTreeAccess::indexed_by(*control, segment())) {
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
    if (!control || !(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) ||
        !(*control).effectively_visible()) {
        return;
    }
    if (detail::ControlTreeAccess::placed_plane(*control) == PaintPlane::overlay) {
        const Rect bounds = Rect::intersection(
            absolute_bounds_of(*control),
            {0.0, 0.0, client_extent_.width(), client_extent_.height()});
        if (!bounds.empty()) rectangles.push_back(bounds);
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(*control)) {
        collect_visible_overlay_rectangles(child, rectangles);
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 224 bytes per level
void Window::collect_overlay_attachment_cover(const Control& control, const Rect root_cover,
                                              std::vector<Rect>& rectangles) const {
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(control)) {
        if (!child || !(*child).is_alive() || !detail::ControlTreeAccess::indexed_by(*child, segment()) || !(*child).visible.read()) continue;
        const Rect cover = Rect::intersection(paint_damage_bounds_of(*child),
                                              {0.0, 0.0, client_extent_.width(), client_extent_.height()});
        if (!cover.empty() && !root_cover.contains(cover)) rectangles.push_back(cover);
        collect_overlay_attachment_cover(*child, root_cover, rectangles);
    }
}

namespace {

// Paint planes in drawing order: a higher rank is drawn over a lower.
std::uint8_t plane_rank(const PaintPlane plane) noexcept {
    switch (plane) {
    case PaintPlane::backplane: return 0U;
    case PaintPlane::control: return 1U;
    case PaintPlane::overlay: return 2U;
    }
    // A plane outside the enumeration is drawn last, over everything.
    return 3U;
}

} // namespace

void Window::collect_live_surface_cover(const Control& view, std::vector<Rect>& rectangles) const {
    const Rect window_area{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    // A content effect (an inverting filter, a blur) of the view or an
    // ancestor is applied by retained painting only: the copy would show
    // the raw frame, so it writes nothing of the view.
    for (const Control* level = &view; level != nullptr; level = detail::ControlTreeAccess::parent_link_(*level)) {
        if (!(*level).shown_content_effect()) continue;
        const Rect whole = Rect::intersection(absolute_bounds_of(view), window_area);
        if (!whole.empty()) rectangles.push_back(whole);
        return;
    }
    if (!root_) return;
    bool after = false;
    collect_drawn_above(*root_, view, detail::ControlTreeAccess::placed_plane(view), after, rectangles);
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 160 bytes per level
void Window::collect_drawn_above(const Control& control, const Control& view, const PaintPlane view_plane,
                                 bool& after, std::vector<Rect>& rectangles) const {
    if (!control.is_alive() || !detail::ControlTreeAccess::indexed_by(control, segment()) ||
        !control.visible.read()) {
        return;
    }
    if (&control == &view) {
        // Its descendants and everything later in paint order are drawn
        // over the view.
        after = true;
    } else {
        const PaintPlane plane = detail::ControlTreeAccess::placed_plane(control);
        const std::uint8_t rank = plane_rank(plane);
        const std::uint8_t view_rank = plane_rank(view_plane);
        // The overlay plane's rectangles are the drain's own, for every surface.
        const bool overlay = plane == PaintPlane::overlay;
        const bool above = rank > view_rank || (rank == view_rank && after);
        if (above && !overlay) {
            // Empty for a control that paints nothing of its own.
            const Rect painted = Rect::intersection(
                paint_damage_bounds_of(control), {0.0, 0.0, client_extent_.width(), client_extent_.height()});
            if (!painted.empty()) rectangles.push_back(painted);
        }
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(control)) {
        if (child) collect_drawn_above(*child, view, view_plane, after, rectangles);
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
    cover_key.client_size = client_extent_.size();
    cover_key.valid = true;
    if (!(cover_key == overlay_cover_key_)) {
        overlay_cover_rectangles_.clear();
        collect_visible_overlay_rectangles(root_, overlay_cover_rectangles_);
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            if (!overlay) continue;
            const Control::Ptr overlay_root = (*overlay).overlay();
            if (!overlay_root || !(*overlay_root).is_alive() || !detail::ControlTreeAccess::indexed_by(*overlay_root, segment()) ||
                !(*overlay_root).visible.read()) {
                continue;
            }
            const Rect root_cover = Rect::intersection(paint_damage_bounds_of(*overlay_root),
                                                       {0.0, 0.0, client_extent_.width(), client_extent_.height()});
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
        if (!control || !(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) ||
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
            if (!(*ancestor).is_alive() || !detail::ControlTreeAccess::indexed_by(*ancestor, segment()) ||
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
            // What is drawn above the surface's control (owner ruling
            // 2026-12-04: the surface is an ordinary item, and the items over
            // it cover it): the copy writes none of it, and a new frame
            // reaches it only through retained painting, as under an overlay.
            if (!(registration.above_key == cover_key)) {
                registration.above_rectangles.clear();
                collect_live_surface_cover(*control, registration.above_rectangles);
                registration.above_key = cover_key;
            }
            std::vector<Rect> overlays;
            for (const Rect& overlay : overlay_rectangles) {
                if (!Rect::intersection(clip, overlay).empty()) {
                    overlays.push_back(overlay);
                }
            }
            for (const Rect& above : registration.above_rectangles) {
                if (!Rect::intersection(clip, above).empty()) {
                    overlays.push_back(above);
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

} // namespace gui_forms
