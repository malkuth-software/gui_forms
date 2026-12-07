#pragma once

#include "gui_forms/event/event/event.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/scheduler/types/scheduler_types.hpp"

#include <chrono>
#include <cstdint>
#include <memory>

namespace gui_forms {

class Control;
class LiveSurface;

// What a LiveSurfaceTicker gives its producer at each tick.
struct GUI_FORMS_API LiveTick final {
    // The display time the frame drawn in this tick is shown at (the
    // window's presentation time for the frame poll, on the display's
    // grid; the poll's time while the window's display timing is assumed).
    // Motion is evaluated at it, never at the wall clock or by counting
    // ticks.
    FrameTime display_time{};
    // Display time since the previous tick: zero for the first tick after
    // start, start_at or a rest for a hidden owner. Refreshes held back
    // (the last frame not yet taken) are inside it, so motion stepped by it
    // keeps its speed; so is the time an occluded window rested, which a
    // producer clamps as it would any long step.
    FrameInterval elapsed{};
};

// What a ticker has done since it was made: the producer-side counts the
// dogfood measurement reads beside the surface's own (LiveSurfaceSnapshot).
struct GUI_FORMS_API LiveTickerCounts final {
    // Ticks given to the producer.
    std::uint64_t ticks{};
    // Refreshes held back: the surface's last frame was still waiting for
    // the window (a frame drawn then would have replaced it unseen).
    std::uint64_t held{};
    // Ticks given after live_ticker_hold_limit refreshes held back in a
    // row, although the last frame was still waiting: the window did not
    // take it (a stalled or busy window thread).
    std::uint64_t forced{};
    // Times the ticker rested because its owner was hidden.
    std::uint64_t rests{};
};

// Refreshes in a row a ticker holds back for an untaken frame before it
// ticks anyway.
inline constexpr std::uint32_t live_ticker_hold_limit = 2U;
// The shortest interval a ticker asks for: one refresh of a 240 Hz display.
// A shorter interval is taken as this.
inline constexpr FrameInterval shortest_live_tick_interval = std::chrono::milliseconds(4);

// The clock of a producer that draws into a LiveSurface on the window's UI
// thread from a control (a game's view, a live plot): GUI.Forms' one
// immediate-mode clock, bounded so that it runs only while the content
// moves.
//
// - On the display's grid: ticks fall on whole refreshes of the owner
//   window's display (SurfaceRoot::display_timing), an interval of at least
//   one refresh rounded to the nearest whole number of refreshes, a shorter
//   one every refresh; never more than one tick a refresh.
// - Drawn only when it will be shown: with a surface set (set_surface), a
//   refresh at which the surface's last published frame is still waiting
//   for the window is held back, up to live_ticker_hold_limit in a row, so
//   no frame is drawn to be replaced unseen.
// - By display time: each tick names the display time its frame is shown
//   at and the display time since the last tick (LiveTick).
// - Resting: it neither ticks nor holds a wake while the owner window is
//   occluded or minimised (it resumes on the grid when shown), or while the
//   owner control is hidden (the owner or ancestor that hid it shown again,
//   or its next paint, note_painted, starts it again), and after stop().
//   A producer whose content stops moving stops it and starts it on the
//   next change.
//
// Nothing in the window's settle, layout or describe runs per tick: the
// producer publishes to its surface and the window copies the frame's
// changed rows at its next present.
//
// Owned by the control (a member, or held by one), made once the control is
// owned by a shared pointer; the tick event is raised on the window's UI
// thread and its handlers may call any member, including stop and start.
// It observes the control and never keeps it alive. Unlike AnimationTimer,
// it is not gated on the owner's paint: the surface's frame is presented
// without one. A producer on its own thread paces with LiveSurfacePacer
// instead.
class GUI_FORMS_API LiveSurfaceTicker final {
public:
    // A stopped ticker for `owner` at `interval` (std::invalid_argument
    // below minimum_ui_timer_interval). `owner` must already be owned by a
    // shared pointer.
    LiveSurfaceTicker(Control& owner, FrameInterval interval);
    ~LiveSurfaceTicker();
    LiveSurfaceTicker(const LiveSurfaceTicker&) = delete;
    LiveSurfaceTicker& operator=(const LiveSurfaceTicker&) = delete;
    LiveSurfaceTicker(LiveSurfaceTicker&&) = delete;
    LiveSurfaceTicker& operator=(LiveSurfaceTicker&&) = delete;

    // Raised once a tick, on the window's UI thread.
    [[nodiscard]] Event<const LiveTick&>& tick() noexcept;

    // The surface whose untaken frame holds a refresh back; none (the
    // default) holds nothing back. A surface no window has taken a frame
    // from yet holds nothing back either.
    void set_surface(std::shared_ptr<LiveSurface> surface) noexcept;

    // The interval asked for, before rounding to refreshes.
    [[nodiscard]] FrameInterval interval() const noexcept;
    // A new interval (std::invalid_argument below minimum_ui_timer_interval,
    // changing nothing). A running ticker restarts its cadence: its next
    // tick is the first refresh one interval from now, as Timer's, so an
    // interval set as a timeout ("wake when the clock's second ends") wakes
    // once. An unchanged interval changes nothing.
    void set_interval(FrameInterval interval);

    // Starts ticking at the next grid point; nothing when already ticking.
    // A ticker resting for a hidden owner resumes at once if the owner is
    // visible again.
    void start();
    // Starts (or restarts) ticking at the first grid point after
    // `first_deadline`, for a producer whose next motion is due then (a
    // computer player's move): it holds no earlier wake.
    void start_at(FrameTime first_deadline);
    // Stops ticking; note_painted no longer starts it.
    void stop() noexcept;
    // The owner was painted: starts a ticker that rested while its owner
    // was hidden. The owner calls it at the start of its on_paint. The
    // owner or the ancestor that hid it becoming visible resumes it too
    // (the resting ticker observes their visible_changed), so a directly
    // presented surface, whose control the window need not paint again,
    // never depends on this call.
    void note_painted();

    // Started and not stopped: ticking, resting in an occluded window, or
    // waiting for its hidden owner's next paint.
    [[nodiscard]] bool enabled() const noexcept;
    // A tick is scheduled on the owner's window (it may be resting there
    // while the window is occluded).
    [[nodiscard]] bool ticking() const noexcept;
    [[nodiscard]] LiveTickerCounts counts() const noexcept;

private:
    struct State;
    // The window's callback target: observes the state, so a destroyed
    // ticker's tick is skipped.
    struct Callback final {
        std::weak_ptr<State> state;
        void operator()(FrameTime now) const;
    };

    // The owner's visible_changed target: shown, a resting ticker resumes.
    struct Shown final {
        std::weak_ptr<State> state;
        void operator()(bool visible) const;
    };

    static void schedule(const std::shared_ptr<State>& state, FrameTime not_before);
    // Resumes a ticker resting for a hidden owner (it waits again while the
    // owner is still hidden); stops one whose window cancelled it.
    static void resume(const std::shared_ptr<State>& state);
    // While resting for a hidden owner, observes the visible_changed of the
    // owner and its ancestors; unwatch_visibility lets them go.
    static void watch_visibility(const std::shared_ptr<State>& state, Control& owner);
    static void unwatch_visibility(State& state) noexcept;
    static void on_tick(const std::shared_ptr<State>& state, FrameTime now);
    // The window ended the ticker's request (Window::cancel_frame_requests,
    // as it closes): a waiting ticker finds the window's count of
    // cancellations moved since it began waiting there.
    [[nodiscard]] static bool cancelled_by_window(const State& state) noexcept;

    std::shared_ptr<State> state_;
};

} // namespace gui_forms
