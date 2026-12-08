A clock-free animation timeline: a delay, a duration, a repeat count, a direction and an easing, sampled at frame times.

An `AnimationTimeline` holds no clock and schedules nothing. The caller
starts it at a `FrameTime`, then asks `sample` for the progress at each
frame's time, usually from a frame callback or a `Window` UI timer, and
draws from the sample. The same times always give the same samples, so a
timeline is deterministic in tests. Windows Forms has no animation type; the
nearest is WPF's `Timeline` with `BeginTime`, `Duration`,
`RepeatBehavior`, `AutoReverse` and an `EasingFunction`, which WPF's own
clock drives.

Parameters
----------
specification
    The `AnimationSpec`: delay (default 0), duration (default 300 ms),
    iteration count (default 1) or infinite, easing (default linear) and
    direction (default normal). Throws `std::invalid_argument` for a
    negative delay, a duration that is not positive, or a finite iteration
    count that is not finite and positive.

Properties
----------
specification
    The timeline's `AnimationSpec`. `set_specification` validates as the
    constructor does and keeps the running state.
running
    Whether the timeline has been started and not stopped. A timeline that
    has finished stays running until `stop`; its samples report `finished`.
paused
    Whether the timeline is paused.

Methods
-------
start
    Starts, or restarts, the timeline at `start_time`, unpaused.
pause
    Freezes the timeline at `pause_time` (never earlier than the start).
    Samples taken while paused report that position. Does nothing when the
    timeline is not running or already paused.
resume
    Continues from the paused position: the origin moves forward by the
    time spent paused, so the next sample neither jumps nor catches up.
    Does nothing unless the timeline is running and paused.
stop
    Stops the timeline. Its samples are then all zero and inactive.
sample
    The `AnimationSample` at `now`: the iteration, the progress within it
    (0 to 1, after the direction is applied) and the eased progress. During
    the delay it reports the starting progress with `delayed` and `active`.
    Past the last iteration of a finite timeline it reports the end of the
    last iteration with `finished`. A stopped timeline reports a zero,
    inactive sample.

See Also
--------
MotionValue : A value that moves to a target on the window's motion clock.
AnimationTimer : A timer that fires at frame times for a control's animation.

Notes
-----
Directions: `reverse` plays each iteration from 1 to 0; `alternate` plays
even iterations forward and odd ones backward; `alternate_reverse` the
opposite. Easings are `linear`, cubic `ease_in`, `ease_out` and
`ease_in_out`, `smooth_step`, `back_out` (overshoots 1 and returns),
`bounce_out` and `elastic_out`; `apply_easing` gives the same curves for a
progress of the caller's own. The elastic curve uses STXlib's deterministic
math, so it gives the same bits on every host.

A high-integrity build has no motion: a running timeline samples as
finished at once, at its end, or at its start when infinite.

Examples
--------
A 200 ms ease-out that plays twice, forward then backward:

.. code-block:: cpp

   gf::AnimationSpec spec;
   spec.duration = std::chrono::milliseconds(200);
   spec.iterations = 2.0;
   spec.easing = gf::EasingCurve::ease_out;
   spec.direction = gf::AnimationDirection::alternate;
   gf::AnimationTimeline timeline(spec);

   const gf::FrameTime start{};
   timeline.start(start);
   const gf::AnimationSample first = timeline.sample(start + std::chrono::milliseconds(100));
   // first.iteration == 0, first.progress == 0.5
   const gf::AnimationSample second = timeline.sample(start + std::chrono::milliseconds(300));
   // second.iteration == 1, second.progress is about 0.5, playing back
