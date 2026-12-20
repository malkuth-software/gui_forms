#include "gui_forms/diagnostics/shadow_frames/shadow_frames.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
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
        if (!state || !(*state).waiting.exchange(false, std::memory_order_acq_rel)) {
            return;
        }
        // The handler re-arms the host's drain. It is the host's callback (set
        // only when non-empty), so its exception is a defect, reported and
        // stopped at the fail-fast gate (STXC A5, class (b)).
        call_out_last_gated("live_surface.idle_wake", (*state).handler);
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
        if (!listener) {
            return;
        }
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
        if (!listener) {
            return;
        }
        (*listener).live_surface_framebuffer_available();
    }

private:
    std::weak_ptr<LiveSurfacePairingListener> listener_;
};

// The window rectangle in which a live surface's newest frame may differ
// from the frame the window last sampled: `damage`, the region published
// since then over every generation in between (LiveSurface::
// take_window_damage), mapped onto `destination`. A window that sampled no
// frame of this epoch gets the whole destination; no damage, nothing. The
// damage widens by one surface pixel, as a filtered, scaled draw also
// changes neighbours that sample a changed pixel.
Rect live_change_in_window(const Rect damage,
                           const std::uint32_t surface_width,
                           const std::uint32_t surface_height,
                           const bool sampled_this_epoch,
                           const Rect destination) {
    if (!sampled_this_epoch || surface_width == 0U || surface_height == 0U) {
        return destination;
    }
    if (damage.empty()) {
        return {};
    }
    const double width = static_cast<double>(surface_width);
    const double height = static_cast<double>(surface_height);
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
        if (registration.pairing_listener.expired()) {
            continue;
        }
        // Posted: the listener runs after the host's call, never inside it
        // (a closed dispatcher refuses the post).
        static_cast<void>(dispatcher().begin_invoke(detail::NoticeFramebufferAvailable(registration.pairing_listener)));
    }
}

void Window::notify_live_presented(std::uint64_t duration_nanoseconds,
                                   PresentedArea presented) {
    require_root_thread("live surface presentation report");
    owned_metrics().record_screen_copy(presented.copy_nanoseconds);
    owned_metrics().record_live_present(duration_nanoseconds, presented.device_pixels,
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
    if (overlay == nullptr && !SurfaceRoot::invalidation_traced()) {
        return;
    }
    InvalidationCause cause = InvalidationCause::live_surface;
    if (presentation.surface &&
        (*presentation.surface).snapshot().description.origin == LiveSurfaceOrigin::compatibility_paint) {
        cause = InvalidationCause::external_content;
    }
    std::string_view source{};
    Control::Ptr control{};
    const LiveSurfaceRegistrationMap::const_iterator entry = live_surface_registrations_.find(presentation.control.value);
    if (entry != live_surface_registrations_.end()) {
        control = (*entry).second.control.lock();
    }
    if (control) {
        source = (*control).stable_id().value();
    }
    trace_invalidation(cause, source, presented, "note_live_surface_presented");
    if (overlay != nullptr) {
        (*overlay).record(presented, cause, source, InvalidationClock::now());
    }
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
    if (!check_access() || !control || !surface) {
        return false;
    }
    const LiveSurfaceRegistrationMap::iterator entry =
        live_surface_registrations_.find((*control).runtime_id().value);
    if (entry == live_surface_registrations_.end() || (*entry).second.surface != surface) {
        return false;
    }
    // Erasing disconnects the registration's idle wake with it; the
    // surface's presenter is released, so its producer is not paced to a
    // presenter that is gone.
    (*surface).release_presenter();
    live_surface_registrations_.erase(entry);
    return true;
}

bool Window::require_live_surface_content(const Control::Ptr& control,
                                          const std::uint64_t content_tag) {
    require_root_thread("live-surface content pairing");
    if (!control) {
        return false;
    }
    const LiveSurfaceRegistrationMap::iterator entry =
        live_surface_registrations_.find((*control).runtime_id().value);
    if (entry == live_surface_registrations_.end()) {
        return false;
    }
    LiveSurfaceRegistration& registration = (*entry).second;
    if (content_tag > registration.required_content_tag) {
        registration.required_content_tag = content_tag;
    }
    return true;
}

bool Window::set_live_surface_pairing_listener(const Control::Ptr& control,
                                               std::weak_ptr<LiveSurfacePairingListener> listener) {
    require_root_thread("live-surface pairing listener");
    if (!control) {
        return false;
    }
    const LiveSurfaceRegistrationMap::iterator entry =
        live_surface_registrations_.find((*control).runtime_id().value);
    if (entry == live_surface_registrations_.end()) {
        return false;
    }
    // The previous listener is released after the swap.
    std::weak_ptr<LiveSurfacePairingListener> previous = std::move(listener);
    std::swap((*entry).second.pairing_listener, previous);
    return true;
}

void Window::set_live_surface_idle_wake_handler(std::function<void()> wake) {
    require_root_thread("live-surface idle handler");
    std::shared_ptr<detail::LiveSurfaceIdleWake> replacement{};
    if (wake) {
        replacement = gui_forms::detail::make_library_shared<detail::LiveSurfaceIdleWake>(std::move(wake));
    }
    if (live_surface_idle_wake_) {
        (*live_surface_idle_wake_).waiting.store(false, std::memory_order_release);
    }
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
    if (!live_surface_idle_wake_) {
        return;
    }
    (*live_surface_idle_wake_).waiting.store(waiting, std::memory_order_release);
    if (!waiting) {
        return;
    }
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
            {0.0, 0.0, owned_client_extent().width(), owned_client_extent().height()});
        if (!bounds.empty()) {
            rectangles.push_back(bounds);
        }
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(*control)) {
        collect_visible_overlay_rectangles(child, rectangles);
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 224 bytes per level
void Window::collect_painted_subtree(const Control::Ptr& control, Rect container, std::vector<Rect>& rectangles,
                                     std::vector<Control::WeakPtr>& controls) const {
    if (!control || !(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) ||
        !(*control).visible.read()) {
        return;
    }
    if (detail::ControlTreeAccess::placed_plane(*control) != PaintPlane::overlay) {
        const Rect cover = Rect::intersection(paint_damage_bounds_of(*control),
                                              {0.0, 0.0, owned_client_extent().width(), owned_client_extent().height()});
        // Inside an ancestor's rectangle (a bar's buttons): its pixels are
        // already left out of the copy and repainted with the ancestor's.
        if (!cover.empty() && !(!container.empty() && container.contains(cover))) {
            rectangles.push_back(cover);
            controls.push_back(control);
            container = cover;
        }
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(*control)) {
        collect_painted_subtree(child, container, rectangles, controls);
    }
}

void Window::collect_painted_above(const Control& live, std::vector<Rect>& rectangles,
                                   std::vector<Control::WeakPtr>& controls) const {
    // Children paint after their parent, so they are drawn over its surface.
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(live)) {
        collect_painted_subtree(child, Rect{}, rectangles, controls);
    }
    // Siblings paint in order: each one after the live control's branch is
    // drawn over it, at every level up to the root.
    const Control* branch = &live;
    for (Control::Ptr parent = live.parent(); parent; parent = (*parent).parent()) {
        bool after = false;
        for (const Control::Ptr& sibling : detail::ControlTreeAccess::children_(*parent)) {
            if (!sibling) {
                continue;
            }
            if (sibling.get() == branch) {
                after = true;
                continue;
            }
            if (after) {
                collect_painted_subtree(sibling, Rect{}, rectangles, controls);
            }
        }
        branch = parent.get();
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 224 bytes per level
void Window::collect_overlay_attachment_cover(const Control& control, const Rect root_cover,
                                              std::vector<Rect>& rectangles) const {
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(control)) {
        if (!child || !(*child).is_alive() || !detail::ControlTreeAccess::indexed_by(*child, segment()) || !(*child).visible.read()) {
            continue;
        }
        const Rect cover = Rect::intersection(paint_damage_bounds_of(*child),
                                              {0.0, 0.0, owned_client_extent().width(), owned_client_extent().height()});
        if (!cover.empty() && !root_cover.contains(cover)) {
            rectangles.push_back(cover);
        }
        collect_overlay_attachment_cover(*child, root_cover, rectangles);
    }
}

Rect LiveSurfacePresentation::copy_region(const Rect changed) const noexcept {
    Rect region = changed;
    if (region.empty()) {
        region = uncovered;
    } else if (!uncovered.empty()) {
        region = Rect::united(region, uncovered);
    }
    const Rect result = Rect::intersection(clip, region);
    return result;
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
        if (!candidate.empty()) {
            fragments.push_back(candidate);
        }
    }
    return fragments;
}

std::vector<LiveSurfacePresentation>
Window::take_live_surface_presentations(const bool include_unchanged,
                                        bool* const publication_changed) {
    require_root_thread("live-surface presentation drain");
    if (publication_changed != nullptr) {
        *publication_changed = false;
    }
    std::vector<LiveSurfacePresentation> result;
    result.reserve(live_surface_registrations_.size());

    // Direct live presentation is a fast path through retained composition,
    // not an always-on-top plane. Gather overlay ownership once, and for each
    // surface what its window paints above it (collect_painted_above), then
    // subtract those pixels from its presentation. Uncovered spectrum/video pixels
    // therefore keep advancing while a menu or a tooltip is open without
    // allowing the live lane to paint over it (owner ruling D6: only the
    // covered pixels are suspended). The rectangles are kept while nothing
    // they depend on changed (audit C8).
    OverlayCoverKey cover_key{};
    cover_key.layout_pass = owned_layout_pass_sequence();
    cover_key.semantic_generation = owned_semantic_generation();
    cover_key.mutation_sequence = owned_mutation_sequence();
    cover_key.overlay_count = owned_overlays().size();
    cover_key.client_size = owned_client_extent().size();
    cover_key.valid = true;
    if (!(cover_key == overlay_cover_key_)) {
        overlay_cover_rectangles_.clear();
        collect_visible_overlay_rectangles(owned_root(), overlay_cover_rectangles_);
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : owned_overlays()) {
            if (!overlay) {
                continue;
            }
            const Control::Ptr overlay_root = (*overlay).overlay();
            if (!overlay_root || !(*overlay_root).is_alive() || !detail::ControlTreeAccess::indexed_by(*overlay_root, segment()) ||
                !(*overlay_root).visible.read()) {
                continue;
            }
            const Rect root_cover = Rect::intersection(paint_damage_bounds_of(*overlay_root),
                                                       {0.0, 0.0, owned_client_extent().width(), owned_client_extent().height()});
            if (!root_cover.empty()) {
                overlay_cover_rectangles_.push_back(root_cover);
            }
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
            if ((*iterator).second.surface) {
                (*(*iterator).second.surface).release_presenter();
            }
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
        // What every frame since the window last sampled one changed,
        // skipped generations included, so a new frame damages only the
        // covers above it that the change reaches.
        registration.unsampled_damage =
            Rect::united(registration.unsampled_damage, (*registration.surface).take_window_damage());
        if (owned_occluded() || !(*control).visible.read() || !(*control).effectively_visible()) {
            // Retained painting owns these pixels until the next presentation.
            registration.placed = false;
            registration.unsampled_damage = {};
            ++iterator;
            continue;
        }

        if (!snapshot.has_frame) {
            registration.placed = false;
            registration.unsampled_damage = {};
            ++iterator;
            continue;
        }
        // Pairing (design note section 6, decision 6): a frame older than the
        // required content waits one present tick, keeping the previous
        // frame on screen, and is presented unpaired at the next.
        const bool content_behind = snapshot.content_tag < registration.required_content_tag;
        if (!content_behind) {
            registration.pairing_waited_tag = 0U;
        } else if (registration.pairing_waited_tag != registration.required_content_tag && registration.placed) {
            registration.pairing_waited_tag = registration.required_content_tag;
            owned_metrics().record_live_pairing_wait();
            ++iterator;
            continue;
        }

        const Rect destination = absolute_bounds_of(*control);
        // A host-composed live frame never covers the outer band: it is
        // clipped to the content rectangle.
        Rect clip = Rect::intersection(destination, content_rect());
        bool valid = !destination.empty() && !clip.empty();
        // A content effect on the control or an ancestor (Control::set_content_effect)
        // is a paint group the frame is drawn into: the host's raw copy would
        // show the frame without it, so retained painting owns the whole clip.
        bool grouped = static_cast<bool>((*control).shown_content_effect());
        for (Control::Ptr ancestor = (*control).parent();
             ancestor && valid && !clip.empty();
             ancestor = (*ancestor).parent()) {
            if (!(*ancestor).is_alive() || !detail::ControlTreeAccess::indexed_by(*ancestor, segment()) ||
                !(*ancestor).visible.read()) {
                valid = false;
                break;
            }
            clip = Rect::intersection(clip, absolute_child_viewport_of(*ancestor));
            if ((*ancestor).shown_content_effect()) {
                grouped = true;
            }
        }
        if (!valid || clip.empty()) {
            registration.placed = false;
            registration.unsampled_damage = {};
        }
        if (valid && !clip.empty()) {
            // What is drawn above the surface in its own planes, kept while
            // the cover key holds: a control painted after the live control
            // covers its frame as an overlay does (the copy is no top plane).
            const bool above_current = registration.above_known &&
                registration.above_layout_pass == cover_key.layout_pass &&
                registration.above_semantic_generation == cover_key.semantic_generation &&
                registration.above_mutation_sequence == cover_key.mutation_sequence &&
                registration.above_client_size == cover_key.client_size;
            if (!above_current) {
                registration.above_covers.clear();
                registration.above_controls.clear();
                collect_painted_above(*control, registration.above_covers, registration.above_controls);
                registration.above_layout_pass = cover_key.layout_pass;
                registration.above_semantic_generation = cover_key.semantic_generation;
                registration.above_mutation_sequence = cover_key.mutation_sequence;
                registration.above_client_size = cover_key.client_size;
                registration.above_known = true;
            }
            // Covers crossing this clip: the overlays in tree order, then
            // what paints above the surface. Their pixels belong to retained
            // painting, which also draws the live frame beneath; a new
            // generation damages the share of them it changed (below).
            std::vector<Rect> overlays;
            for (const Rect& overlay : overlay_rectangles) {
                if (!Rect::intersection(clip, overlay).empty()) {
                    overlays.push_back(overlay);
                }
            }
            // The covers drawn above in the surface's own planes, from
            // overlays.size() on: their controls give their opaque covers.
            const std::size_t first_above = overlays.size();
            std::vector<std::size_t> above_index;
            for (std::size_t index = 0U; index < registration.above_covers.size(); ++index) {
                const Rect& above = registration.above_covers[index];
                if (!Rect::intersection(clip, above).empty()) {
                    overlays.push_back(above);
                    above_index.push_back(index);
                }
            }
            // Under a content effect the clip is covered whole, as by an
            // overlay: a new generation damages what it changed, and the
            // group draws it with the effect applied.
            if (grouped) {
                overlays.push_back(clip);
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
                if (clips.empty()) {
                    break;
                }
            }
            // live_drain_kept_up: the frames the producer published since
            // this drain last sampled the surface, beyond the one it takes
            // now, stay within the allowance.
            const bool sampled_this_epoch = registration.placed && registration.sampled_epoch == snapshot.epoch;
            if (sampled_this_epoch && snapshot.published_generation > registration.sampled_generation + 1U) {
                const std::uint64_t skipped = snapshot.published_generation - registration.sampled_generation - 1U;
                const std::uint64_t allowed = owned_metrics().expectation_thresholds().live_drain_skipped_frames;
                if (skipped > allowed) {
                    owned_metrics().record_expectation_miss(HousekeepingExpectation::live_drain_kept_up, allowed, skipped);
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
            // A cover that is opaque where the frame changed (a solid bar)
            // keeps its pixels whatever lies beneath: only the rest of its
            // share is damaged.
            if (!same_generation && !overlays.empty()) {
                const Rect changed = Rect::intersection(
                    clip, detail::live_change_in_window(
                              registration.unsampled_damage, snapshot.description.width,
                              snapshot.description.height, sampled_this_epoch, destination));
                bool damaged = false;
                for (std::size_t index = 0U; index < overlays.size() && !changed.empty(); ++index) {
                    const Rect beneath = Rect::intersection(overlays[index], changed);
                    if (beneath.empty()) {
                        continue;
                    }
                    std::optional<Rect> opaque{};
                    // Only the covers drawn above have a control: the clip a
                    // content effect appends after them (grouped) has none.
                    if (index >= first_above && index - first_above < above_index.size()) {
                        const std::size_t cover = above_index[index - first_above];
                        if (cover < registration.above_controls.size()) {
                            if (const Control::Ptr above = registration.above_controls[cover].lock()) {
                                opaque = opaque_cover_of(*above);
                            }
                        }
                    }
                    const std::vector<Rect> exposed =
                        opaque ? Window::subtract_rectangle(beneath, *opaque) : std::vector<Rect>{beneath};
                    for (const Rect& piece : exposed) {
                        add_live_surface_damage(piece, control.get());
                        damaged = true;
                    }
                }
                if (damaged) {
                    touch_paint();
                }
            }
            // An unchanged generation is presented again only when its
            // placement changed; a static overlay does not keep it ticking.
            // Only the covers above it moved (a capsule opening over a game):
            // the frame is copied where it changed, as at the same placement,
            // and whole only where a cover it had left (the new covers are
            // painted by their controls), never the whole surface again.
            const bool covers_moved = !same_placement && registration.placed &&
                                      registration.placed_destination == destination &&
                                      registration.placed_clip == clip;
            if (include_unchanged || !same_generation || !same_placement) {
                const bool damage_limited = (same_placement || covers_moved) && !include_unchanged;
                // One offer per clip: the frame's region and, where covers
                // moved, the share of the clip they left (uncovered).
                for (const Rect& visible_clip : clips) {
                    Rect uncovered{};
                    if (covers_moved && !include_unchanged) {
                        for (const Rect& left : registration.placed_overlays) {
                            const Rect piece = Rect::intersection(left, visible_clip);
                            if (piece.empty()) {
                                continue;
                            }
                            uncovered = uncovered.empty() ? piece : Rect::united(uncovered, piece);
                        }
                    }
                    // An unchanged frame whose covers moved is offered only
                    // where a cover left.
                    if (same_generation && covers_moved && !include_unchanged && uncovered.empty()) {
                        continue;
                    }
                    result.push_back(LiveSurfacePresentation{
                        (*control).runtime_id(), registration.surface,
                        destination, visible_clip, damage_limited, !content_behind, uncovered});
                }
                if (content_behind && !clips.empty()) {
                    owned_metrics().record_live_unpaired_presentation();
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
            registration.unsampled_damage = {};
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
