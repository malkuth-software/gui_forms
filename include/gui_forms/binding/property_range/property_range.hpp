#pragma once

#include "gui_forms/export/application_export.hpp"

#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
#include <variant>

namespace gui_forms {

// A numeric or index property's declared range (STXC H2; ledger B9 P1):
// constexpr data in the property's table spec (PropertySpec::range), copied
// into its PropertyDescriptor. It states which values are sane; it is not a
// check at the door, and no write reads it (B9: "our goal is not to have a
// program that refuses incorrect values. it is to have one that is
// immediately sane"). The schema, the property-range engine
// (gui_forms_tests' property_range_tests and property_range fuzz target)
// and the declared-range gate (tools/check_property_ranges.py) read it.
//
// One of three shapes:
// - undeclared: nothing stated yet. The gate fails on a numeric or index
//   property left so.
// - whole type: every value the stored type can hold is sane, so the type
//   is the range (house style section 3: a shape that cannot hold an insane
//   value beats a check). A boolean, a count any value of which is shown as
//   it is, an optional seed.
// - bounds: PropertyRangeBounds below.
//
// Built only through the named factories and read through the named
// queries (house style section 2).

// A finite value within numeric bounds and, where named, within the current
// values of other properties of the same owner (an index below a count, a
// value between a minimum and a maximum). Each bound applies on its own; a
// value is in range when it satisfies every bound stated. `none` is the
// value that means "nothing" for an index (-1 for no selection, 0 for an
// empty wizard's page), in range even when a property bound excludes it;
// empty when the property has none.
struct GUI_FORMS_API PropertyRangeBounds final {
    double minimum{std::numeric_limits<double>::lowest()};
    double maximum{std::numeric_limits<double>::max()};
    bool minimum_exclusive{};
    bool maximum_exclusive{};
    // Registered names of properties of the same owner, empty when none.
    std::string_view minimum_property{};
    std::string_view maximum_property{};
    // Whether the value stays strictly below maximum_property (an index
    // below a count) rather than at most it.
    bool maximum_property_exclusive{};
    std::optional<double> none{};
    // Whether the property is a RequestedIndex (property_index.hpp): a
    // position kept whatever the count, which every read resolves against
    // the current value of maximum_property (past it: none or the first).
    // A value at or past that count is then sane, so value_within_bounds
    // admits it; the numeric bounds still apply.
    bool read_against_count{};
};

struct GUI_FORMS_API PropertyRangeUndeclared final {};
struct GUI_FORMS_API PropertyRangeWholeType final {};

class GUI_FORMS_API PropertyRange final {
public:
    constexpr PropertyRange() noexcept : form_(PropertyRangeUndeclared{}) {}

    [[nodiscard]] static constexpr PropertyRange undeclared() noexcept {
        const PropertyRange range{Form{PropertyRangeUndeclared{}}};
        return range;
    }

    // Every value of the stored type is sane.
    [[nodiscard]] static constexpr PropertyRange whole_type() noexcept {
        const PropertyRange range{Form{PropertyRangeWholeType{}}};
        return range;
    }

    // A finite value in [minimum, maximum].
    [[nodiscard]] static constexpr PropertyRange between(double minimum, double maximum) noexcept {
        PropertyRangeBounds bounds{};
        bounds.minimum = minimum;
        bounds.maximum = maximum;
        const PropertyRange range{Form{bounds}};
        return range;
    }

    // A finite value in [minimum, maximum).
    [[nodiscard]] static constexpr PropertyRange from_below(double minimum, double maximum) noexcept {
        PropertyRangeBounds bounds{};
        bounds.minimum = minimum;
        bounds.maximum = maximum;
        bounds.maximum_exclusive = true;
        const PropertyRange range{Form{bounds}};
        return range;
    }

    // A finite value in (minimum, maximum].
    [[nodiscard]] static constexpr PropertyRange above(double minimum, double maximum) noexcept {
        PropertyRangeBounds bounds{};
        bounds.minimum = minimum;
        bounds.maximum = maximum;
        bounds.minimum_exclusive = true;
        const PropertyRange range{Form{bounds}};
        return range;
    }

    // A finite value of at least `minimum`, up to the stored type's largest.
    [[nodiscard]] static constexpr PropertyRange at_least(double minimum) noexcept {
        PropertyRangeBounds bounds{};
        bounds.minimum = minimum;
        const PropertyRange range{Form{bounds}};
        return range;
    }

    // A finite value greater than zero.
    [[nodiscard]] static constexpr PropertyRange positive() noexcept {
        PropertyRangeBounds bounds{};
        bounds.minimum = 0.0;
        bounds.minimum_exclusive = true;
        const PropertyRange range{Form{bounds}};
        return range;
    }

    // Any finite value.
    [[nodiscard]] static constexpr PropertyRange finite() noexcept {
        const PropertyRange range{Form{PropertyRangeBounds{}}};
        return range;
    }

    // An index below the current value of the property `count` (whose
    // registered name it is), or `none`.
    [[nodiscard]] static constexpr PropertyRange index_below(std::string_view count, double none) noexcept {
        PropertyRangeBounds bounds{};
        bounds.minimum = 0.0;
        bounds.maximum_property = count;
        bounds.maximum_property_exclusive = true;
        bounds.none = none;
        const PropertyRange range{Form{bounds}};
        return range;
    }

    // A RequestedIndex into the collection counted by the property `count`
    // (its registered name): any position the stored type holds, read
    // against that count, so one past the end is sane, not out of range.
    [[nodiscard]] static constexpr PropertyRange requested_index(std::string_view count) noexcept {
        PropertyRangeBounds bounds{};
        bounds.minimum = 0.0;
        bounds.maximum = static_cast<double>(std::numeric_limits<std::uint32_t>::max());
        bounds.maximum_property = count;
        bounds.maximum_property_exclusive = true;
        bounds.read_against_count = true;
        const PropertyRange range{Form{bounds}};
        return range;
    }

    // A finite value between the current values of the properties
    // `minimum` and `maximum`, both included.
    [[nodiscard]] static constexpr PropertyRange within(std::string_view minimum, std::string_view maximum) noexcept {
        PropertyRangeBounds bounds{};
        bounds.minimum_property = minimum;
        bounds.maximum_property = maximum;
        const PropertyRange range{Form{bounds}};
        return range;
    }

    // Whether the range says anything: the gate's question.
    [[nodiscard]] constexpr bool declared() const noexcept {
        const bool undeclared_form = std::holds_alternative<PropertyRangeUndeclared>(form_);
        return !undeclared_form;
    }

    // Whether every value of the stored type is sane.
    [[nodiscard]] constexpr bool whole() const noexcept {
        const bool whole_form = std::holds_alternative<PropertyRangeWholeType>(form_);
        return whole_form;
    }

    // The bounds, or null for an undeclared or whole-type range.
    [[nodiscard]] constexpr const PropertyRangeBounds* bounds() const noexcept {
        const PropertyRangeBounds* stated = std::get_if<PropertyRangeBounds>(&form_);
        return stated;
    }

private:
    using Form = std::variant<PropertyRangeUndeclared, PropertyRangeWholeType, PropertyRangeBounds>;

    explicit constexpr PropertyRange(Form form) noexcept : form_(form) {}

    Form form_;
};

// Whether `value` lies in `bounds`, given the current values of the named
// properties (empty where the bound names none or its value is unknown,
// which leaves that bound unchecked). For the engine and the schema;
// nothing on a write calls it.
[[nodiscard]] GUI_FORMS_API bool value_within_bounds(const PropertyRangeBounds& bounds, double value,
                                                     std::optional<double> minimum_property_value,
                                                     std::optional<double> maximum_property_value) noexcept;

} // namespace gui_forms
