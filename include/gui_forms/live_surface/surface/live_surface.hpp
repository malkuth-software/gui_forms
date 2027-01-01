#pragma once

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/live_surface/frame/live_surface_frame.hpp"
#include "gui_forms/live_surface/types/live_surface_types.hpp"
#include "gui_forms/live_surface/wake_connection/live_surface_wake_connection.hpp"
#include "gui_forms/live_surface/write_lease/live_surface_write_lease.hpp"

#include <cstdint>
#include <functional>
#include <memory>

namespace gui_forms {

namespace detail {
struct LiveSurfaceState;
}

// Renderer-neutral latest-frame surface. It retains no window, input target,
// application callback, or presentation queue. A producer publishes complete
// candidates; terminal painters acquire only the newest immutable candidate.
//
// Each buffer is always free, being written, granted (published, waiting for
// the presenter's tick) or presenting. The producer reserves a free buffer
// (try_acquire_write) and grants it (publish); the presenter's tick
// (acquire_for_presentation) takes the newest grant and retires the older
// ones, and its report (notify_presented) retires what it showed before.
// Under inventory pacing (LiveSurfaceDescription::pacing, the default) a
// grant waits for that tick, so the producer is refused, not blocked, once
// buffer_count - 1 frames are ahead of the screen; under display pacing, or
// before any presenter took a frame, a newer grant retires an untaken one.
class GUI_FORMS_API LiveSurface final : public std::enable_shared_from_this<LiveSurface>, public LibraryAllocated {
public:
    static std::shared_ptr<LiveSurface> create(
        LiveSurfaceDescription description);

    ~LiveSurface();
    LiveSurface(const LiveSurface&) = delete;
    LiveSurface& operator=(const LiveSurface&) = delete;

    // Replaces the buffers at the new description and starts a new epoch. The
    // previous epoch's last published frame stays acquirable, at its own size,
    // until the first publication of the new epoch, so a presenter scales it
    // to the destination instead of showing nothing (snapshot() reports
    // carries_previous_frame). Fails while a write lease is held. The
    // description the surface already has changes nothing and succeeds: the
    // buffers, the published frame, the generation and the epoch stay.
    [[nodiscard]] bool reconfigure(LiveSurfaceDescription description);
    [[nodiscard]] LiveSurfaceWriteLease try_acquire_write(
        bool preserve_published_contents = false) noexcept;
    [[nodiscard]] LiveSurfaceFrame acquire_latest() const noexcept;
    // For the window presenter only, once per present tick. Acquires the
    // newest frame and, in the same step, takes and clears the invalid
    // region published since this presenter's previous call, as BeginPaint
    // takes the update region; the frame's damage() is that region. The
    // first call, a call after reconfigure, and a call from a different
    // presenter receive the whole surface. The tick retires every older
    // frame (skipped or shown before) and, when that gives a buffer back,
    // calls the presented wakes, as a report does. acquire_latest() never
    // consumes the region or changes an owner.
    [[nodiscard]] LiveSurfaceFrame acquire_for_presentation(const void* presenter) noexcept;
    // For the window presenter only: the region acquire_for_presentation
    // would take for `presenter` now, without taking it (the whole surface
    // for a different presenter or a carried frame; empty with no frame).
    // A presenter asks its flush for this region, not for the newest
    // frame's own damage, so a frame skipped since its last present is
    // shown in the same flush as the frame that follows it.
    [[nodiscard]] Rect pending_presentation_damage(const void* presenter) const noexcept;
    // For the window presenter only: gives back the region of a frame it
    // took (acquire_for_presentation) and cannot show whole in this flush,
    // so its next take receives it again with whatever lands meanwhile.
    // Nothing changes when another presenter has taken since, or the
    // surface was reconfigured (either takes the whole surface next).
    void decline_presentation(const void* presenter, const LiveSurfaceFrame& frame) noexcept;
    // For the window only, when it stops presenting the surface (its
    // registration withdrawn or dropped): no presenter consumes the region
    // any more, so a grant retires the previous latest frame as with no
    // presenter yet, and a producer under inventory pacing is not starved
    // waiting for a tick that will not come (state-machine audit E2). A
    // later presenter takes the whole surface first.
    void release_presenter() noexcept;
    // For the window only, once per live drain: takes and clears the region
    // published since its previous call (the whole surface on the first call
    // and after reconfigure; empty when nothing was published). Kept apart
    // from the presenter's region, so a drain that skipped generations
    // damages what they changed together, not the whole surface.
    [[nodiscard]] Rect take_window_damage() noexcept;
    [[nodiscard]] LiveSurfaceSnapshot snapshot() const noexcept;
    [[nodiscard]] LiveSurfaceWakeConnection connect_presentation_wake(
        std::function<void()> wake);

    // Presentation feedback. For
    // the window presenter only: after a present tick that showed this
    // surface, reports the generation of the frame shown and the display
    // timing the tick was phased to. Wakes every pacer waiting on the
    // surface and calls each presented wake, on the presenter's thread.
    void notify_presented(std::uint64_t generation, LiveDisplayTiming timing) noexcept;
    [[nodiscard]] LivePresentationRecord presentation_record() const noexcept;
    // A wake called after each notify_presented and after a presenter's
    // tick that gave a buffer back, on the presenter's thread; like a
    // presentation wake, it may only signal.
    [[nodiscard]] LiveSurfaceWakeConnection connect_presented_wake(
        std::function<void()> wake);

private:
    friend class LiveSurfacePacer;
    explicit LiveSurface(std::shared_ptr<detail::LiveSurfaceState> state) noexcept;
    std::shared_ptr<detail::LiveSurfaceState> state_;
};

} // namespace gui_forms
