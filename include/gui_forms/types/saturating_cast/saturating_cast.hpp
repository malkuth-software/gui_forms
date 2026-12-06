#pragma once

// GUI.Forms' one conversion from a floating value to an integer (the
// robustness battery's class C1). A cast of a double past its target's
// range is undefined behaviour, and every such cast in the library fed it
// a value the program did not bound: an extent over a row height, a
// logical size times a scale, a coordinate turned into a device pixel. A
// layout extent can hold up to practical_unbounded_extent, a scale
// multiplies it, a division by a small row height grows it again, so no
// bound at the door makes the cast itself safe. Every floating-to-integral
// conversion goes through saturating_cast instead of static_cast.

#include <limits>
#include <type_traits>

namespace gui_forms::detail {

// `value` truncated toward zero to `Integer`, saturated: NaN is 0, anything
// at or below the type's smallest is the smallest, anything at or past its
// largest is the largest. Every value static_cast converts without
// undefined behaviour converts to the same result.
template <typename Integer, typename Real>
[[nodiscard]] constexpr Integer saturating_cast(const Real value) noexcept {
    static_assert(std::is_integral_v<Integer> && !std::is_same_v<Integer, bool>,
                  "saturating_cast converts to an integer type");
    static_assert(std::is_floating_point_v<Real>, "saturating_cast converts from a floating type");
    constexpr Integer smallest = std::numeric_limits<Integer>::lowest();
    constexpr Integer largest = std::numeric_limits<Integer>::max();
    // The smallest is 0 or a power of two, so it is exact in every floating
    // type. The largest may round up to the next power of two, which is
    // past it, so a value below that bound always fits.
    constexpr Real floor_bound = static_cast<Real>(smallest);
    constexpr Real ceiling_bound = static_cast<Real>(largest);
    if (__builtin_isnan(value)) return Integer{};
    if (value <= floor_bound) return smallest;
    if (value >= ceiling_bound) return largest;
    const Integer converted = static_cast<Integer>(value);
    return converted;
}

} // namespace gui_forms::detail
