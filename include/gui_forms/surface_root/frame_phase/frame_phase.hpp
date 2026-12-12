#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/diagnostics/fail_fast/fail_fast.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace gui_forms::detail {

// The phases a SurfaceRoot's frame work runs in, other than the paint pass
// (PaintPhase). They nest (a settle inside a layout flush, a lifecycle
// notification inside an attachment made by a routine), so a root holds them
// as a stack: entered by FramePhaseScope, left in the reverse order on every
// path, including an exception. A phase that may not run inside itself or
// inside another is refused at entry; the callers test within() first and
// return, so a refusal is GUI.Forms' own defect and fails fast.
enum class FramePhase : std::uint8_t {
    settling,                // settle_dirty
    frame_poll,              // poll_frame_schedule
    laying_out,              // the layout flush (flush_layout_in_frame)
    preparing,               // prepare_frame
    describing,              // the describe and present engines (E-3)
    semantic_snapshot,       // semantic_snapshot
    lifecycle_notification,  // attach, detach and dispose notifications
};

// The phase's name, for diagnostics.
[[nodiscard]] constexpr const char* frame_phase_name(const FramePhase phase) noexcept {
    switch (phase) {
    case FramePhase::settling: return "settling";
    case FramePhase::frame_poll: return "frame_poll";
    case FramePhase::laying_out: return "laying_out";
    case FramePhase::preparing: return "preparing";
    case FramePhase::describing: return "describing";
    case FramePhase::semantic_snapshot: return "semantic_snapshot";
    case FramePhase::lifecycle_notification: return "lifecycle_notification";
    }
    return "unknown";
}

class GUI_FORMS_API FramePhaseStack final {
public:
    [[nodiscard]] bool within(const FramePhase phase) const noexcept {
        for (std::size_t index = 0; index < depth_; ++index) {
            if (phases_[index] == phase) {
                return true;
            }
        }
        return false;
    }
    [[nodiscard]] std::size_t depth() const noexcept { return depth_; }
    [[nodiscard]] bool idle() const noexcept { return depth_ == 0U; }
    // The innermost phase, when one is held (a fail-fast message names it).
    [[nodiscard]] bool innermost(FramePhase& phase) const noexcept {
        if (depth_ == 0U) {
            return false;
        }
        phase = phases_[depth_ - 1U];
        return true;
    }

    void enter(const FramePhase phase) noexcept {
        if (!admits(phase)) {
            gui_forms::fail_fast("surface_root.frame_phase", "a frame phase was entered where it cannot run");
        }
        if (depth_ == capacity) {
            gui_forms::fail_fast("surface_root.frame_phase", "frame phases nest deeper than a root holds");
        }
        phases_[depth_] = phase;
        ++depth_;
    }

    void leave(const FramePhase phase) noexcept {
        if (depth_ == 0U || phases_[depth_ - 1U] != phase) {
            gui_forms::fail_fast("surface_root.frame_phase", "a frame phase was left out of order");
        }
        --depth_;
    }

private:
    // One phase per nesting level; a lifecycle notification may run inside
    // another (a routine attaching a subtree), the rest at most once.
    static constexpr std::size_t capacity = 64U;

    [[nodiscard]] bool admits(const FramePhase phase) const noexcept {
        switch (phase) {
        case FramePhase::lifecycle_notification:
        case FramePhase::describing:
            return true;
        case FramePhase::laying_out:
            // No layout while the engines describe (ensure_layout returns).
            return !within(FramePhase::laying_out) && !within(FramePhase::describing);
        case FramePhase::settling:
        case FramePhase::frame_poll:
        case FramePhase::preparing:
        case FramePhase::semantic_snapshot:
            return !within(phase);
        }
        return false;
    }

    std::array<FramePhase, capacity> phases_{};
    std::size_t depth_{};
};

// Holds one phase from its construction to its end() or destruction.
class GUI_FORMS_API FramePhaseScope final {
public:
    FramePhaseScope(FramePhaseStack& stack, const FramePhase phase) noexcept : stack_(&stack), phase_(phase) {
        stack.enter(phase);
    }
    FramePhaseScope(const FramePhaseScope&) = delete;
    FramePhaseScope& operator=(const FramePhaseScope&) = delete;
    FramePhaseScope(FramePhaseScope&&) = delete;
    FramePhaseScope& operator=(FramePhaseScope&&) = delete;
    ~FramePhaseScope() { end(); }

    // Leaves the phase now (a flush ends its layout before the work that
    // follows it); the destructor then does nothing.
    void end() noexcept {
        if (stack_ == nullptr) {
            return;
        }
        (*stack_).leave(phase_);
        stack_ = nullptr;
    }
    // The stack's owner was destroyed by application code the phase ran
    // (call_out.hpp): the destructor leaves nothing, since the stack is gone.
    void abandon() noexcept { stack_ = nullptr; }

private:
    FramePhaseStack* stack_;
    FramePhase phase_;
};

// The paint pass's phase. Presenting exists only inside a
// pass or a capture: settle_for_presenting begins it in paint's pass and
// settle_capture_for_presenting in a capture's lease, and both end with the
// pass, so presenting outside one cannot be held. Checkpointing (audit C1)
// is the window's pass, never a capture.
enum class PaintPhase : std::uint8_t {
    idle,
    painting,              // paint's pass, recording its checkpoints
    painting_presenting,   // the same, after the handover
    capturing,             // a capture's lease (capture_window, capture_control, snapshot_control)
    capturing_presenting,  // the same, after the handover
};

[[nodiscard]] constexpr bool paint_phase_in_paint(const PaintPhase phase) noexcept { return phase != PaintPhase::idle; }

[[nodiscard]] constexpr bool paint_phase_presenting(const PaintPhase phase) noexcept {
    return phase == PaintPhase::painting_presenting || phase == PaintPhase::capturing_presenting;
}

[[nodiscard]] constexpr bool paint_phase_checkpointing(const PaintPhase phase) noexcept {
    return phase == PaintPhase::painting || phase == PaintPhase::painting_presenting;
}

// The phase after the handover. Presenting begins only inside a pass or a
// capture (the callers above); anywhere else it is GUI.Forms' own defect.
[[nodiscard]] inline PaintPhase paint_phase_presented(const PaintPhase phase) noexcept {
    switch (phase) {
    case PaintPhase::painting:
    case PaintPhase::painting_presenting:
        return PaintPhase::painting_presenting;
    case PaintPhase::capturing:
    case PaintPhase::capturing_presenting:
        return PaintPhase::capturing_presenting;
    case PaintPhase::idle:
        break;
    default:
        // A phase outside the enumeration is the same defect as idle: the fail-fast below.
        break;
    }
    gui_forms::fail_fast("surface_root.paint_phase", "presenting began outside a paint pass or a capture");
}

// The phase once presenting ends: the pass or capture goes on.
[[nodiscard]] constexpr PaintPhase paint_phase_unpresented(const PaintPhase phase) noexcept {
    if (phase == PaintPhase::painting_presenting) {
        return PaintPhase::painting;
    }
    if (phase == PaintPhase::capturing_presenting) {
        return PaintPhase::capturing;
    }
    return phase;
}

// The phase a pass or capture begins from: the paint pass is not reentrant
// (paint returns while routines run, a capture only begins outside one).
[[nodiscard]] inline PaintPhase paint_phase_begun(const PaintPhase phase, const PaintPhase begun) noexcept {
    if (phase != PaintPhase::idle) {
        gui_forms::fail_fast("surface_root.paint_phase", "a paint pass began inside another");
    }
    return begun;
}

} // namespace gui_forms::detail
