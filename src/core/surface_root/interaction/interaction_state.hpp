#pragma once
// One window's input state (APP_WINDOW_RULES_DESIGN C.2, as the owner's
// mouse-event rule of 2026-11-08 leaves it): held keys, modifiers, the
// pointer and its buttons, and the window's hover timing where the host
// does not report hover itself. Private to the core. It recognizes no
// gestures and counts no clicks: the host reports the click count.
//
// Ownership: the window (SurfaceRoot) owns it, made on the first pointer
// or key event it dispatches, so a window that never sees input allocates
// none. It observes controls through weak references only.
//
// Execution: every member runs on the window's UI thread and calls out to
// nothing; the window raises the events.

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/surface_root/interaction/interaction_snapshot.hpp"
#include "gui_forms/presentation/presentation_types.hpp"

#include <stxlib/inline_vector.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::detail {

class InteractionState final : public LibraryAllocated {
public:
    InteractionState() noexcept = default;
    InteractionState(const InteractionState&) = delete;
    InteractionState& operator=(const InteractionState&) = delete;
    InteractionState(InteractionState&&) = delete;
    InteractionState& operator=(InteractionState&&) = delete;
    ~InteractionState() = default;

    // Raw tracking, before any control sees the event.
    void note_pointer(const PointerEvent& event) noexcept;
    // note_key returns whether the key's held state changed: a first down
    // (not an auto-repeat, not past maximum_held_keys) or the release of a
    // held key.
    bool note_key(const KeyEvent& event, FrameTime now) noexcept;
    // Whether physical key `physical_key` is held.
    [[nodiscard]] bool holds(std::uint32_t physical_key) const noexcept;

    // Hover (MouseHover, raised once per entry): the hovered control became
    // `control` (null when none) with the pointer at `position`.
    void hover_entered(const Control::Ptr& control, Point position, FrameTime now,
                       const PointerSettings& settings) noexcept;
    // The pointer moved to `position`: leaving the hover rectangle around
    // where it last rested starts the rest again.
    void hover_moved(Point position, FrameTime now, const PointerSettings& settings) noexcept;
    // Whether the hover timer is wanted, and when it is due.
    [[nodiscard]] bool hover_pending() const noexcept;
    [[nodiscard]] FrameTime hover_deadline() const noexcept { return hover_deadline_; }
    // The control the pending hover is for, or null.
    [[nodiscard]] Control::Ptr hover_control() const noexcept { return hover_control_.lock(); }
    // The control MouseHover is due on at `now` (null when none), marked
    // raised. `native` takes the host's report instead of the deadline.
    [[nodiscard]] Control::Ptr take_hover(FrameTime now, bool native) noexcept;

    // The window lost its activation: keys and buttons are no longer known
    // to be down.
    void deactivated() noexcept;
    // The keys held, in press order; a push past maximum_held_keys refuses.
    using HeldKeys = stxlib::InlineVector<HeldKey, maximum_held_keys>;
    // A copy of the held keys, in press order; deactivated then forgets them.
    [[nodiscard]] HeldKeys copy_held_keys() const noexcept { return held_keys_; }

    // The click count the host reported for the last press: a release's
    // MouseEventArgs carries the count of the press it ends.
    [[nodiscard]] std::uint32_t last_click_count() const noexcept { return last_click_count_; }

    // The position of the last pointer event noted, in window coordinates,
    // and whether the pointer was in the window then (false after its
    // leave, and before any pointer event).
    [[nodiscard]] Point pointer_position() const noexcept { return pointer_position_; }
    [[nodiscard]] bool pointer_inside() const noexcept { return pointer_inside_; }
    // Whether a pointer event has been noted at all.
    [[nodiscard]] bool pointer_seen() const noexcept { return pointer_seen_; }

    // Fills the input fields of `snapshot`.
    void fill_snapshot(InteractionSnapshot& snapshot) const;

private:
    HeldKeys held_keys_{};
    std::uint32_t untracked_key_presses_{};
    Modifier modifiers_{Modifier::none};
    Point pointer_position_{};
    bool pointer_inside_{};
    bool pointer_seen_{};
    bool primary_down_{};
    bool secondary_down_{};
    bool middle_down_{};
    std::uint32_t last_click_count_{};

    Control::WeakPtr hover_control_{};
    Point hover_anchor_{};
    FrameTime hover_deadline_{};
    bool hover_raised_{};
};

} // namespace gui_forms::detail
