#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/binding/property_type/property_type.hpp"
#include "gui_forms/binding/type_tag/type_tag.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include <stxlib/optional.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <variant>

namespace gui_forms {

// Index properties as value types that cannot hold an insane index (STXC
// wave 2, after H2; house style section 3: "Prefer a shape that cannot hold
// contradictory values to a check that rejects them"). Two shapes:
//
// - RequestedIndex: a position stated independently of the collection it
//   indexes, which may grow or shrink after the write (a plot series' axis,
//   a lookup field's display column). Every value is a valid request. The
//   only way to use it as an index is against the collection's current
//   count (within, within_or_first), so no read can index past the end, and
//   the fallback for a position the collection lacks is said once, here,
//   instead of at every use. Its declared range is
//   PropertyRange::requested_index.
//
// - SelectionIndex: an index or none, in the binding form that spells none
//   as -1 (ComboBox.SelectedIndex). It holds a stxlib::Optional<std::size_t>,
//   so it cannot hold a value below -1; a binding value below -1 has no
//   SelectionIndex form (as_type gives nullopt, from_binding refuses it).
//   The count check stays with the owner, which refuses an index past its
//   items on the write (house style section 2: the write validates).
//
// Neither has a bespoke reader of its raw number: a raw read goes through
// as_type, the one property-value conversion path (STXC H1), as any other
// property's does: `(*series).x_axis.as_type(types::uint32)`,
// `as_type(value, types::int64)` for a SelectionIndex. Those are total
// conversions, so they compile in the tag form; the PropertyType form works
// too. within and within_or_first are index operations, not conversions.
//
// Neither costs anything at runtime beyond the comparison the reads did by
// hand before.

class GUI_FORMS_API RequestedIndex final {
public:
    constexpr RequestedIndex() noexcept = default;

    // A plain position is a request. Implicit because the conversion is total
    // and lossless: every std::uint32_t is a valid request, kept as given, and
    // whether the collection has that position is checked where it is read
    // (within, within_or_first).
    constexpr RequestedIndex(std::uint32_t position) noexcept : position_(position) {}

    // The position as an index into a collection of `count` elements, or
    // none when the collection has no such element.
    [[nodiscard]] constexpr stxlib::Optional<std::size_t> within(std::size_t count) const noexcept {
        const std::size_t position = position_;
        if (position >= count) {
            return stxlib::Optional<std::size_t>::none();
        }
        const stxlib::Optional<std::size_t> index = stxlib::Optional<std::size_t>::of(position);
        return index;
    }

    // The position as an index into a collection of `count` elements, the
    // first when it has no such element. Precondition: the collection the
    // caller indexes holds at least one element (a fixed array of axes, a
    // model that always keeps one); with `count` zero the result is zero.
    [[nodiscard]] constexpr std::size_t within_or_first(std::size_t count) const noexcept {
        const std::size_t position = position_;
        const std::size_t index = position < count ? position : 0U;
        return index;
    }

    friend constexpr bool operator==(RequestedIndex left, RequestedIndex right) noexcept {
        const bool same = left.position_ == right.position_;
        return same;
    }
    friend constexpr bool operator!=(RequestedIndex left, RequestedIndex right) noexcept {
        const bool different = left.position_ != right.position_;
        return different;
    }

private:
    friend struct detail::PropertyNumberForm<RequestedIndex>;

    std::uint32_t position_{};
};

class GUI_FORMS_API SelectionIndex final {
public:
    // No selection.
    constexpr SelectionIndex() noexcept = default;

    [[nodiscard]] static constexpr SelectionIndex none() noexcept {
        const SelectionIndex nothing{};
        return nothing;
    }

    [[nodiscard]] static constexpr SelectionIndex of(std::size_t index) noexcept {
        const SelectionIndex selected{stxlib::Optional<std::size_t>::of(index)};
        return selected;
    }

    // The C++ form the controls' selected_index properties hold.
    [[nodiscard]] static constexpr SelectionIndex from_optional(stxlib::Optional<std::size_t> index) noexcept {
        const SelectionIndex selected{index};
        return selected;
    }

    // The binding form's number: -1 is none, a non-negative number an
    // index. Nothing below -1 has a form, so the result is empty for it.
    [[nodiscard]] static constexpr stxlib::Optional<SelectionIndex> from_number(std::int64_t number) noexcept {
        if (number == -1) {
            return stxlib::Optional<SelectionIndex>::of(SelectionIndex{});
        }
        if (number < -1) {
            return stxlib::Optional<SelectionIndex>::none();
        }
        const SelectionIndex selected = SelectionIndex::of(static_cast<std::size_t>(number));
        return stxlib::Optional<SelectionIndex>::of(selected);
    }

    [[nodiscard]] constexpr stxlib::Optional<std::size_t> index() const noexcept { return index_; }

    [[nodiscard]] constexpr bool selected() const noexcept {
        const bool present = index_.present();
        return present;
    }

    friend constexpr bool operator==(SelectionIndex left, SelectionIndex right) noexcept {
        const bool same = left.number() == right.number();
        return same;
    }
    friend constexpr bool operator!=(SelectionIndex left, SelectionIndex right) noexcept {
        const bool different = left.number() != right.number();
        return different;
    }

private:
    friend struct detail::PropertyNumberForm<SelectionIndex>;

    explicit constexpr SelectionIndex(stxlib::Optional<std::size_t> index) noexcept : index_(index) {}

    // The binding form's number: -1 for none. An index past int64 cannot be
    // an index into storage, so it never arises. Read it with as_type.
    [[nodiscard]] constexpr std::int64_t number() const noexcept {
        const std::size_t* const present = index_.value();
        if (present == nullptr) {
            return std::int64_t{-1};
        }
        const std::int64_t number = static_cast<std::int64_t>(*present);
        return number;
    }

    stxlib::Optional<std::size_t> index_{};
};

namespace detail {

// The number forms as_type converts through (property_type.hpp).
template <>
struct PropertyNumberForm<RequestedIndex> {
    static constexpr bool present = true;
    using Number = std::uint32_t;
    [[nodiscard]] static constexpr Number number(RequestedIndex value) noexcept { return value.position_; }
};

template <>
struct PropertyNumberForm<SelectionIndex> {
    static constexpr bool present = true;
    using Number = std::int64_t;
    [[nodiscard]] static constexpr Number number(SelectionIndex value) noexcept { return value.number(); }
};

} // namespace detail

// A requested index's binding form is an unsigned integer, as the uint32
// it replaces: the schema, the C ABI and saved forms are unchanged.
template <>
struct PropertyValueTraits<RequestedIndex> {
    static PropertyType type() { return PropertyType{BindingValueKind::unsigned_integer, false, nullptr}; }
    static BindingValue to_binding(RequestedIndex value) { return BindingValue{std::uint64_t{detail::PropertyNumberForm<RequestedIndex>::number(value)}}; }
    static RequestedIndex from_binding(const BindingValue& value) {
        const std::uint32_t position = PropertyValueTraits<std::uint32_t>::from_binding(value);
        const RequestedIndex requested{position};
        return requested;
    }
};

// A selection index's binding form is a signed integer, -1 for none (the
// form ComboBox.SelectedIndex has always had). A number below -1 throws
// std::out_of_range: it has no SelectionIndex form.
template <>
struct PropertyValueTraits<SelectionIndex> {
    static PropertyType type() { return PropertyType{BindingValueKind::signed_integer, false, nullptr}; }
    static BindingValue to_binding(SelectionIndex value) { return BindingValue{detail::PropertyNumberForm<SelectionIndex>::number(value)}; }
    static SelectionIndex from_binding(const BindingValue& value) {
        const std::int64_t number = std::get<std::int64_t>(value);
        const stxlib::Optional<SelectionIndex> read = SelectionIndex::from_number(number);
        const SelectionIndex* const present = read.value();
        if (present == nullptr) {
            throw std::out_of_range("GUI.Forms selection index must be -1 or non-negative");
        }
        return *present;
    }
};

namespace detail {

template <>
struct PropertyValueFit<RequestedIndex> {
    [[nodiscard]] static bool fits(const BindingValue& value) {
        const bool fitting = PropertyValueFit<std::uint32_t>::fits(value);
        return fitting;
    }
};

template <>
struct PropertyValueFit<SelectionIndex> {
    [[nodiscard]] static bool fits(const BindingValue& value) {
        const std::int64_t number = std::get<std::int64_t>(value);
        const bool fitting = number >= -1;
        return fitting;
    }
};

} // namespace detail

namespace types {

inline constexpr TypeTag<RequestedIndex> requested_index{};
inline constexpr TypeTag<SelectionIndex> selection_index{};

} // namespace types

} // namespace gui_forms
