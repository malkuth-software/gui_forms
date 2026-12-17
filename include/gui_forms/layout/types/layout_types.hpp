#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/binding/type_tag/type_tag.hpp"

#include "gui_forms/types/geometry/geometry.hpp"

#include <compare>
#include <cstdint>

namespace gui_forms {

// A layout length in logical units (device-independent pixels), the unit of
// every retained bound. Device pixels appear only where paint snaps edges, so
// a layout length is never added to a device-pixel quantity by accident.
class GUI_FORMS_API LogicalLength final {
public:
    explicit constexpr LogicalLength(double value = 0.0) noexcept : value_(value) {}
    [[nodiscard]] constexpr double value() const noexcept { return value_; }
    friend constexpr bool operator==(const LogicalLength& left,
                                     const LogicalLength& right) noexcept {
        return left.value_ == right.value_;
    }
    friend constexpr std::partial_ordering operator<=>(
        const LogicalLength& left, const LogicalLength& right) noexcept {
        return left.value_ <=> right.value_;
    }
    // Bit-equal (same_representation.hpp): a compare-and-skip test.
    friend constexpr bool same_representation(const LogicalLength& left, const LogicalLength& right) noexcept {
        return same_representation(left.value_, right.value_);
    }

private:
    double value_{};
};

// What a measure query asks of one axis.
enum class AvailableExtentKind : std::uint8_t {
    // Lay out to exactly this extent: a final or stretched size.
    definite,
    // Fit within this extent: the `available` of Control::measure(Size).
    at_most,
    // The narrowest the content can be without overflowing.
    min_content,
    // The content's size with no line breaking.
    max_content,
};

// One axis of a layout constraint. `extent` is read only for `definite` and
// `at_most`, and must then be finite and nonnegative; the content kinds
// carry a zero extent.
struct GUI_FORMS_API AvailableExtent final {
    AvailableExtentKind kind{AvailableExtentKind::at_most};
    LogicalLength extent{};

    friend constexpr bool operator==(const AvailableExtent& left,
                                     const AvailableExtent& right) noexcept {
        return left.kind == right.kind && left.extent == right.extent;
    }
};

// A measure query on both axes. Control::measure_for_layout answers it and
// caches the answer under exactly this value.
struct GUI_FORMS_API LayoutConstraint final {
    AvailableExtent width{};
    AvailableExtent height{};

    friend constexpr bool operator==(const LayoutConstraint& left,
                                     const LayoutConstraint& right) noexcept {
        return left.width == right.width && left.height == right.height;
    }
};

// The extent Control::measure(Size) and get_preferred_size(Size{}) already use
// for "unbounded", kept finite so retained state never holds an infinity.
inline constexpr double practical_unbounded_extent = 1.0e9;

// Whether `offered` is no constraint: practical_unbounded_extent or more
// (get_preferred_size turns a zero proposal into it), or not finite.
[[nodiscard]] constexpr bool unconstrained_extent(double offered) noexcept {
    const bool unconstrained = !(offered < practical_unbounded_extent);
    return unconstrained;
}

// The extent a control that takes what it is offered measures on one axis:
// the offer, or, offered none (unconstrained_extent), its natural extent.
// Echoing an unconstrained offer reports a 1e9 control, which a scroll
// container then takes into its extent; every measure that returns its
// offer goes through this (gui_forms_natural_size_tests hunts the class).
[[nodiscard]] constexpr double offered_or_natural(double offered, double natural) noexcept {
    const double extent = unconstrained_extent(offered) ? natural : offered;
    return extent;
}

// A control's answer to a min-content query: `measured` (its
// measure_intrinsic answer), with each axis the query asks min-content of
// and that `measured` leaves unbounded (unconstrained_extent, the echo of a
// control that takes the area it is given) replaced by `least` there. Such
// a control has no content minimum; echoing the offer told a content-sized
// track or line (a grid's 1fr column, a flex item's automatic minimum) it
// needed 1e9. Each control whose measure echoes calls this from its own
// measure_intrinsic, not the shared path, so gui_forms_natural_size_tests
// still finds a new one (it hunts the class over every stock specimen).
[[nodiscard]] constexpr Size min_content_within(const LayoutConstraint& constraint, Size measured,
                                                Size least) noexcept {
    Size answer = measured;
    if (constraint.width.kind == AvailableExtentKind::min_content && unconstrained_extent(measured.width)) {
        answer.width = least.width;
    }
    if (constraint.height.kind == AvailableExtentKind::min_content && unconstrained_extent(measured.height)) {
        answer.height = least.height;
    }
    return answer;
}

[[nodiscard]] constexpr AvailableExtent definite_extent(LogicalLength extent) noexcept {
    return AvailableExtent{AvailableExtentKind::definite, extent};
}

[[nodiscard]] constexpr AvailableExtent at_most_extent(LogicalLength extent) noexcept {
    return AvailableExtent{AvailableExtentKind::at_most, extent};
}

[[nodiscard]] constexpr AvailableExtent min_content_extent() noexcept {
    return AvailableExtent{AvailableExtentKind::min_content, LogicalLength{}};
}

[[nodiscard]] constexpr AvailableExtent max_content_extent() noexcept {
    return AvailableExtent{AvailableExtentKind::max_content, LogicalLength{}};
}

// The query today's measure(Size available) answers: at most `available`
// on each axis.
[[nodiscard]] constexpr LayoutConstraint layout_constraint_at_most(Size available) noexcept {
    return LayoutConstraint{at_most_extent(LogicalLength{available.width}),
                            at_most_extent(LogicalLength{available.height})};
}

// True when every extent the constraint reads is finite and nonnegative and
// every content kind carries a zero extent.
[[nodiscard]] GUI_FORMS_API bool valid_layout_constraint(const LayoutConstraint& constraint) noexcept;

// The `available` argument of Control::measure(Size) for a constraint: a
// definite or at-most axis passes its extent, a content axis the practical
// unbounded extent.
[[nodiscard]] GUI_FORMS_API Size measure_available_size(const LayoutConstraint& constraint) noexcept;

// The inline direction a control lays its children and text out in (stage
// L, PLAN section 4): Windows Forms' RightToLeft with Inherit, CSS
// `direction`. A control left at `inherit` takes its parent's effective
// direction; a control with no parent is left to right.
enum class LayoutDirection : std::uint8_t {
    inherit,
    left_to_right,
    right_to_left,
};

// Windows Forms' RightToLeft values, in its order (No, Yes, Inherit): the
// vocabulary of Control's `right_to_left` property, which names the same
// authored value as `layout_direction` (owner ruling of 2026-11-11). There
// is one stored direction; these convert between the two spellings.
enum class RightToLeft : std::uint8_t {
    no,
    yes,
    inherit,
};

// The RightToLeft spelling of an authored direction. A value outside the
// enumeration reads as inherit.
[[nodiscard]] constexpr RightToLeft right_to_left_of(LayoutDirection direction) noexcept {
    switch (direction) {
    case LayoutDirection::left_to_right: return RightToLeft::no;
    case LayoutDirection::right_to_left: return RightToLeft::yes;
    case LayoutDirection::inherit:
    default: return RightToLeft::inherit;
    }
}

// The authored direction a RightToLeft value stands for. A value outside
// the enumeration reads as inherit.
[[nodiscard]] constexpr LayoutDirection layout_direction_of(RightToLeft value) noexcept {
    switch (value) {
    case RightToLeft::no: return LayoutDirection::left_to_right;
    case RightToLeft::yes: return LayoutDirection::right_to_left;
    case RightToLeft::inherit:
    default: return LayoutDirection::inherit;
    }
}

// `bounds` mirrored about the vertical center line of `frame`, both in the
// same coordinates: how a directional control places a part laid out left
// to right when it resolves right to left (Control::
// effective_layout_direction). Mirroring twice gives `bounds` back.
[[nodiscard]] constexpr Rect horizontally_mirrored(Rect bounds, Rect frame) noexcept {
    Rect mirrored = bounds;
    mirrored.x = frame.x + frame.width - (bounds.x - frame.x) - bounds.width;
    return mirrored;
}

// `laid` as a control resolving `direction` places it: unchanged left to
// right, horizontally_mirrored in `frame` right to left. For geometry laid
// out left to right once and placed at output.
[[nodiscard]] constexpr Rect directed_rect(Rect laid, Rect frame, LayoutDirection direction) noexcept {
    if (direction != LayoutDirection::right_to_left) {
        return laid;
    }
    const Rect placed = horizontally_mirrored(laid, frame);
    return placed;
}

// The left-to-right x of a point at `x` in `frame` placed by `direction`:
// directed_rect's inverse for hit testing (a mirror is its own inverse).
[[nodiscard]] constexpr double directed_x(double x, Rect frame, LayoutDirection direction) noexcept {
    if (direction != LayoutDirection::right_to_left) {
        return x;
    }
    const double laid = frame.x + frame.width - (x - frame.x);
    return laid;
}

namespace types {

inline constexpr TypeTag<LayoutDirection> layout_direction{};

} // namespace types

// The physical side of a control's border box a boundary line lies on
// (gui-study item 24): in this order, which is also Panel's keyline order.
enum class BoundarySide : std::uint8_t { top, bottom, left, right };

} // namespace gui_forms
