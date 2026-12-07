The display-grid clock of a producer that draws into a live surface on the window's UI thread.

A control that places a `LiveSurface` and draws its frames on the UI thread
(a game's view, a live plot) owns a `LiveSurfaceTicker` and draws in the
handlers of its `tick` event. The ticker is GUI.Forms' one immediate-mode
clock, bounded: it ticks on whole refreshes of the window's display, never
more than once a refresh; it holds back a refresh at which the surface's
last frame is still waiting for the window, so no frame is drawn to be
replaced unseen; and it rests, holding no wake, while the window is occluded
or minimised, while the control is hidden, and after `stop`. Nothing in the
window's settle, layout or describe runs per tick.

Properties
----------
interval
    The interval asked for, before rounding to refreshes.
enabled
    Whether the ticker is started and not stopped: ticking, resting in an
    occluded window, or waiting for its hidden owner's next paint.
ticking
    Whether a tick is scheduled on the owner's window.
counts
    A `LiveTickerCounts`: ticks given, refreshes held back, ticks forced
    after the hold limit, and rests for a hidden owner.

Methods
-------
tick
    The event raised once a tick with a `LiveTick`: the display time the
    frame drawn now is shown at, and the display time since the previous
    tick (zero after a start or a rest).
set_surface
    The surface whose untaken frame holds a refresh back.
set_interval
    A new interval; a running ticker restarts its cadence at the first
    refresh one interval from now, as `Timer` does. An interval shorter than
    1 ms throws `std::invalid_argument`.
start
    Starts ticking at the next grid point; nothing when already ticking. A
    ticker resting for a hidden owner resumes at once if the owner is
    visible again.
start_at
    Starts ticking at the first grid point after a deadline, holding no
    earlier wake.
stop
    Stops ticking. A stopped ticker is not started by a paint.
note_painted
    Call it at the start of the owner's `on_paint`; it starts a ticker that
    rested while its owner was hidden. The owner, or the ancestor that hid
    it, becoming visible resumes it too, so a directly presented surface
    whose control is not painted again keeps running.

See Also
--------
AnimationTimer : A paint-gated timer for a control that animates through its own paint.
LiveSurfacePacer : The display clock of a producer on its own thread.
Timer : A component that ticks at a fixed interval whether or not anything is shown.

Notes
-----
An interval of at least one refresh ticks at the nearest whole number of
refreshes, so producers of different speeds share frames; a shorter one
ticks every refresh, and never faster than `shortest_live_tick_interval`.
While the window's display timing is assumed, a shorter interval ticks every
assumed refresh.

Step motion by `LiveTick::elapsed` or evaluate it at `LiveTick::display_time`,
never by counting ticks: refreshes held back are inside `elapsed`, so the
content keeps its speed. After an occluded window is shown again, `elapsed`
spans the time it rested; clamp it as any long step.

A producer whose content stops moving calls `stop` and calls `start` on the
next change (input, a scheduled move with `start_at`); a slower interval for
an inactive window is `set_interval`.

The ticker observes its owner and never keeps it alive; it needs the owner
to be owned by a shared pointer when it is made. Its handlers run on the
window's UI thread and may call any member. A producer on its own thread
paces with `LiveSurfacePacer` instead.
