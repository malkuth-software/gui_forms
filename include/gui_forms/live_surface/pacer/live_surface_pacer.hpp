#pragma once

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/dispatcher/window_dispatcher/window_dispatcher.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/live_surface/wake_connection/live_surface_wake_connection.hpp"
#include "gui_forms/live_surface/types/live_surface_types.hpp"
#include "gui_forms/scheduler/display_timing/display_timing.hpp"
#include "gui_forms/scheduler/publication_gate/publication_gate.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <stxlib/stop_token.hpp>

namespace gui_forms {

class LiveSurface;

namespace detail {
struct LivePacerReady;
}

// What a pacer decided (LiveSurfacePacer).
enum class LivePacingOutcome : std::uint8_t {
    // Render now: the presenter showed the producer's last frame, or the
    // producer published nothing since its last frame and a tick passed.
    frame,
    // Render now anyway: the presenter did not show the last frame within
    // one and a half refreshes (a blocked or busy presenter thread). The
    // next publication replaces the unshown one.
    deadline,
    // Not yet (plan only): look again at `wake_at`, or sooner when the
    // presenter reports.
    pending,
    // The stop token fired (wait_for_frame only).
    stopped,
};

struct GUI_FORMS_API LivePacingResult final {
    LivePacingOutcome outcome{LivePacingOutcome::pending};
    // The display time the next frame will be shown for: the vertical blank
    // after now in the presenter's phase, or now without display timing;
    // one refresh later for a surface under inventory pacing
    // (LivePacing::inventory), whose frame is published after that blank
    // while the one before it waits. A producer's motion uses it as its now.
    FrameTime frame_time{};
    // When to look again, for `pending`; FrameTime::max() while idle.
    FrameTime wake_at{};
    std::uint64_t presented_generation{};
    // Whole refreshes the producer waited past the first, for `deadline`:
    // the frames the presenter did not show.
    std::uint64_t missed_frames{};
};

// The live display timing a presenter reports for a window that holds
// `timing` (SurfaceRoot::display_timing), at `now`: the display's own timing
// as display_phased, a measured, nominal or fixed rate as phased_timer, each
// with its period and the latest presentation at or before `now` as the
// vertical blank; nothing (source none: the pacer's 60 Hz fallback, frames
// for the time they are made) for assumed timing. Hosts report it with each
// presentation (LiveSurface::notify_presented), so a producer paces to the
// same frame source as the window's own motion.
[[nodiscard]] GUI_FORMS_API LiveDisplayTiming live_display_timing(const DisplayTiming& timing,
                                                                  FrameTime now) noexcept;

// One producer's presentation clock:
// paces a producer to the display through its presenter's reports
// (LiveSurface::notify_presented) and never to a free-running sleep, and
// keeps it going when the presenter stalls. Owned by the producer's thread;
// only arm() may be called from another. Holds the surface alive.
//
// The pacer is the live-surface host of GUI.Forms preview availability
// (PublicationGate, continual mode): armed is the producer's open need, a
// frame decision is the grant, and the presenter's report that the frame
// was shown (or, with nothing published, that a tick passed) releases it.
// One grant per display frame: a report that arrives inside the refresh
// already granted leaves the next frame for the next refresh. Idle is a
// closed need: no grant and no wake.
class GUI_FORMS_API LiveSurfacePacer final : public LibraryAllocated {
public:
    LiveSurfacePacer() noexcept { gate_.need(); }
    explicit LiveSurfacePacer(std::shared_ptr<LiveSurface> surface) noexcept;
    LiveSurfacePacer(const LiveSurfacePacer&) = delete;
    LiveSurfacePacer& operator=(const LiveSurfacePacer&) = delete;

    // Decides without blocking, for a producer that waits on something of
    // its own as well (a sub-surface's loop, woken by
    // LiveSurface::connect_presented_wake): frame or deadline commit the
    // frame (the next decision waits for it to be shown); pending names
    // when to look again. Empty pacers answer frame at `now`.
    [[nodiscard]] LivePacingResult plan(FrameTime now);
    // The display time a frame produced now would be shown for (the
    // frame_time plan would answer, inventory lead included), without
    // deciding anything: a producer's motion ticks on it before it knows
    // whether it will paint. `now` without display timing or for an
    // empty pacer.
    [[nodiscard]] FrameTime display_time(FrameTime now) const;
    // Blocks until plan would answer frame or deadline, or `stop` fires;
    // one wait per frame on the surface's condition, never a fixed sleep.
    // While idle it waits only for `stop` and arm().
    [[nodiscard]] LivePacingResult wait_for_frame(const stxlib::StopToken& stop);
    // A producer with nothing armed and nothing dirty: plan answers pending
    // with no wake time and wait_for_frame waits for arm() or stop. Any
    // thread may arm(); it wakes a waiting producer.
    void idle() noexcept;
    void arm() noexcept;
    [[nodiscard]] bool is_idle() const noexcept { return !gate_.needed(); }
    // The producer's own cadence: frames at least `interval` apart in
    // display time, however fast the display refreshes (a scene drawn at
    // 15 frames a second on a 60 or 120 Hz display), as a timer's
    // deadlines were: the first refresh shown at or after each due time.
    // Until then plan answers pending with the time to look again and
    // wait_for_frame waits; nothing is committed meanwhile. Zero (the
    // default) follows the display. A producer's motion still steps by the
    // display time it is given.
    void set_frame_interval(FrameInterval interval) noexcept;
    [[nodiscard]] FrameInterval frame_interval() const noexcept { return frame_interval_; }
    // For a producer on its window's UI thread, which must not block in
    // wait_for_frame: posts `ready` to `dispatcher` after each report of a
    // frame shown (LiveSurface::notify_presented, on every route a frame
    // takes to the screen) and after each arm(), one post at a time, so the
    // producer asks plan() again with no timer and no paint or show event.
    // A producer that publishes at every frame plan allows, and idles when
    // nothing moves, is woken once per frame shown. Replaces an earlier
    // connection; ends with the pacer, after which no posted call runs.
    // Empty pacers and empty callbacks connect nothing.
    void connect_ready(WindowDispatcher dispatcher, std::function<void()> ready);

private:
    // plan's decision with the surface's lock held.
    [[nodiscard]] LivePacingResult plan_locked(FrameTime now, std::uint64_t published,
                                               const LivePresentationRecord& record);

    std::shared_ptr<LiveSurface> surface_{};
    // connect_ready's target and the presented wake that posts it.
    std::shared_ptr<detail::LivePacerReady> ready_{};
    LiveSurfaceWakeConnection ready_wake_{};
    // The producer's need (armed: open; idle: closed) and the frame it was
    // last granted, whose ticket stays outstanding until the presenter
    // reports it shown or its deadline passes.
    PublicationGate gate_{PublicationMode::continual};
    // At the last frame decision: the surface's published generation and
    // the presenter's report count.
    std::uint64_t published_at_frame_{};
    std::uint64_t presents_at_frame_{};
    // When the current wait began (the first pending since the last frame).
    FrameTime waiting_since_{};
    bool waiting_{};
    // set_frame_interval's cadence.
    FrameInterval frame_interval_{};
};

} // namespace gui_forms
