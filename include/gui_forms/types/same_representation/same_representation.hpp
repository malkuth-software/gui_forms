#pragma once

// Whether a stored value and an incoming one have the same representation:
// the test of a compare-and-skip setter (PropertyCell::replace, and the
// hand-written setters that skip an equal write). A floating value compares
// by its bits, so -0 and 0 differ and a write of one over the other is
// stored; any NaN equals any NaN, whatever its payload. == would keep a
// changed representation: after -0 is written, a write of 0 is skipped
// because -0 == 0, and -0 stays (the robustness battery's bit-flip tests).
// An optional compares its contents this way; a struct of floating fields
// gives the comparison as a friend same_representation (geometry.hpp,
// active_border.hpp), found by argument-dependent lookup; any other value
// compares with ==.

#include <stxlib/optional.hpp>

#include <bit>
#include <concepts>
#include <cstdint>
#include <type_traits>

namespace gui_forms {

template <std::floating_point Value>
[[nodiscard]] constexpr bool same_representation(const Value left, const Value right) noexcept {
    static_assert(sizeof(Value) == sizeof(std::uint32_t) || sizeof(Value) == sizeof(std::uint64_t),
                  "same_representation takes float or double");
    using Bits = std::conditional_t<sizeof(Value) == sizeof(std::uint32_t), std::uint32_t, std::uint64_t>;
    const bool left_nan = left != left;
    const bool right_nan = right != right;
    if (left_nan || right_nan) {
        return left_nan && right_nan;
    }
    const bool same = std::bit_cast<Bits>(left) == std::bit_cast<Bits>(right);
    return same;
}

template <typename Value>
[[nodiscard]] constexpr bool same_value(const Value& left, const Value& right);

template <typename Value>
[[nodiscard]] constexpr bool same_representation(const stxlib::Optional<Value>& left,
                                                 const stxlib::Optional<Value>& right) {
    if (left.present() != right.present()) {
        return false;
    }
    if (left.absent()) {
        return true;
    }
    const bool same = same_value(*left.value(), *right.value());
    return same;
}

namespace detail {
template <typename Value>
concept representation_compared = requires(const Value& left, const Value& right) {
    requires std::convertible_to<decltype(same_representation(left, right)), bool>;
};
} // namespace detail

// The compare-and-skip test: same_representation where the value has one,
// == otherwise.
template <typename Value>
constexpr bool same_value(const Value& left, const Value& right) {
    if constexpr (detail::representation_compared<Value>) {
        const bool same = same_representation(left, right);
        return same;
    } else {
        const bool same = left == right;
        return same;
    }
}

} // namespace gui_forms
