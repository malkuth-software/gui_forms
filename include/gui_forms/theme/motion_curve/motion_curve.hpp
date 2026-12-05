#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/scheduler/types/scheduler_types.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace gui_forms {

// The timed curves a theme declares for its transitions and a MotionValue
// runs (gui_forms/engine/motion_value): their kinds, easings, stops and
// bounds. Theme data, below the engine that runs it (intended layer order,
// 2026-12-05).

// The ceiling on every duration (design language §9.2; the 400 ms starting
// token). A longer duration or time constant is clamped to it.
inline constexpr FrameInterval motion_duration_ceiling = std::chrono::milliseconds(400);

// The exponential approach's time constant (GIVEN D3-1, "a fixed fraction of
// the remaining gap per about 75 ms"): each 75 ms the gap shrinks by a factor
// of e, so 63 % of what remains is covered.
inline constexpr FrameInterval follow_time_constant = std::chrono::milliseconds(75);

// The largest overshoot a spring or the overshoot easing shows, as a
// fraction of the distance travelled (the 8 % starting token). A larger
// request is clamped to it.
inline constexpr double maximum_motion_overshoot = 0.08;

// The settled conditions' tolerance: half a device pixel at the window's
// scale. A settling value whose remaining gap (and, for a spring, whose
// movement over one 60 Hz frame) is within it snaps to its target.
inline constexpr double motion_settle_tolerance = 0.5;
inline constexpr double motion_settle_frame_seconds = 1.0 / 60.0;

// The bounds of a value's extent (MotionValue::set_extent).
inline constexpr double minimum_motion_extent = 1e-6;
inline constexpr double maximum_motion_extent = 1e6;

enum class MotionKind : std::uint8_t {
    // Exponential approach: the gap shrinks by e each time constant. It
    // keeps no velocity of its own.
    follow,
    // A damped spring toward the target, from the value's position and
    // velocity. Critically damped unless an overshoot is asked for.
    spring,
    // Momentum with friction: the velocity shrinks by e each time constant,
    // and the value comes to rest where that carries it.
    decay,
    // An eased transition from where the value stands to the target over a
    // duration.
    timed,
};

// The easings of a timed transition (design language §9.2), as functions of
// the progress p from 0 to 1. Each starts at 0 and ends at exactly 1.
enum class MotionEasing : std::uint8_t {
    // 3p² − 2p³: opening and closing surfaces.
    smoothstep,
    // (1 − e^(−5p)) / (1 − e^(−5)): the exponential approach normalized to
    // end at 1, the gap shrinking by e each fifth of the duration.
    exponential_approach,
    // p.
    linear,
    // Cubic ease-in-out: 4p³ below one half, 1 − (2 − 2p)³ / 2 above.
    ease,
    // Back-out, 1 + 2.5 (p − 1)³ + 1.5 (p − 1)²: one overshoot of exactly
    // 8 %, at p = 0.6, then settling at 1. An engine capability for loud
    // themes; the default theme does not use it.
    overshoot,
    // CSS cubic-bezier(x1, y1, x2, y2) (E9.6), the curve's control points
    // in MotionCurve::bezier: the curve's y where its x is p. Its x is
    // solved by 40 bisections, so every host gives the same value.
    cubic_bezier,
    // CSS steps(n) (E9.6): n levels of 1/n, held between jumps
    // (MotionCurve::steps and step_position).
    steps,
};

// Where steps(n) jumps (CSS jump-end and jump-start): at the end of each
// of its n intervals, so that it starts at 0; or at the start, so that it
// starts at 1/n. Either ends at 1.
enum class MotionStepPosition : std::uint8_t { end, start };

// The most levels steps() takes.
inline constexpr std::uint32_t maximum_motion_steps = 32U;

// One intermediate stop of a timed move (E9.6, multi-stop @keyframes): the
// value passes `value` at `offset` of the move's duration, 0 < offset < 1.
// Between stops the move is eased by its curve's easing.
struct GUI_FORMS_API MotionStop final {
    double offset{};
    double value{};
    // The value's em coefficient (T3 P8c): a theme's stop is `value` plus
    // the part's em times it; the theme engine resolves it before the stop
    // reaches a motion value, which reads `value` alone.
    double value_em{};

    friend bool operator==(const MotionStop& left, const MotionStop& right) noexcept {
        return left.offset == right.offset && left.value == right.value && left.value_em == right.value_em;
    }
};

// The most stops one move passes.
inline constexpr std::size_t maximum_motion_stops = 4U;

// How a value moves. Make it with the named factories, which keep the
// fields that belong together consistent.
struct GUI_FORMS_API MotionCurve final {
    MotionKind kind{MotionKind::timed};
    // timed: the duration. follow and decay: the time constant. spring: the
    // response time, 1/ω for the natural angular frequency ω. Clamped to
    // [0, motion_duration_ceiling]; zero means the value jumps to its end.
    FrameInterval duration{std::chrono::milliseconds(180)};
    // timed only.
    MotionEasing easing{MotionEasing::smoothstep};
    // spring only: the overshoot of a move from rest, as a fraction of the
    // distance, from 0 (critically damped) to maximum_motion_overshoot.
    double overshoot{};
    // timed with cubic_bezier: x1, y1, x2, y2. Each x is clamped to [0, 1]
    // and each y to [−maximum_motion_overshoot, 1 + maximum_motion_overshoot],
    // so the curve overshoots by at most 8 %; a non-finite point is the
    // linear curve's.
    std::array<double, 4> bezier{0.0, 0.0, 1.0, 1.0};
    // timed with steps: the levels, clamped to [1, maximum_motion_steps],
    // and where they jump.
    std::uint32_t steps{1U};
    MotionStepPosition step_position{MotionStepPosition::end};
    // Every curve (E9.6, CSS transition-delay): how long a move holds the
    // value still before it starts, at no velocity. Clamped to [0, the
    // ceiling less the duration], so that a delayed move still ends within
    // motion_duration_ceiling.
    FrameInterval delay{};

    [[nodiscard]] static MotionCurve timed(FrameInterval duration, MotionEasing easing) noexcept;
    [[nodiscard]] static MotionCurve cubic_bezier(FrameInterval duration, double x1, double y1, double x2,
                                                  double y2) noexcept;
    [[nodiscard]] static MotionCurve stepped(FrameInterval duration, std::uint32_t steps,
                                             MotionStepPosition position = MotionStepPosition::end) noexcept;
    [[nodiscard]] static MotionCurve follow(FrameInterval time_constant = follow_time_constant) noexcept;
    [[nodiscard]] static MotionCurve spring(FrameInterval response, double overshoot = 0.0) noexcept;
    [[nodiscard]] static MotionCurve decay(FrameInterval time_constant) noexcept;
    // This curve with `delay` before each move, clamped as `delay` is.
    [[nodiscard]] MotionCurve delayed(FrameInterval delay) const noexcept;

    friend bool operator==(const MotionCurve& left, const MotionCurve& right) noexcept {
        return left.kind == right.kind && left.duration == right.duration && left.easing == right.easing &&
               left.overshoot == right.overshoot && left.bezier == right.bezier && left.steps == right.steps &&
               left.step_position == right.step_position && left.delay == right.delay;
    }
};

// The eased progress for `progress` in [0, 1] (clamped), for tests and for
// later engine transitions. cubic_bezier and steps take their defaults
// here: the linear curve and one step; motion_curve_easing reads a curve's
// own.
[[nodiscard]] GUI_FORMS_API double motion_easing(MotionEasing easing, double progress) noexcept;
// The eased progress of a timed `curve` (its easing with its control points
// or steps) for `progress` in [0, 1] (clamped).
[[nodiscard]] GUI_FORMS_API double motion_curve_easing(const MotionCurve& curve, double progress) noexcept;

} // namespace gui_forms
