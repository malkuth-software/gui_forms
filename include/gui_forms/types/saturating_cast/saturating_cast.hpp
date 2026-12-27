#pragma once

// GUI.Forms' conversion of an extent or count derived from unbounded
// geometry to an integer (the robustness battery's class C1). A cast of a
// double past its target's range is undefined behaviour, and a value that
// can come from a control's size, its bounds, a viewport or row math
// reaches such casts unbounded: an extent over a row height, a logical size
// times a scale, a coordinate turned into a device pixel. Those conversions
// go through saturating_cast.
//
// Values bounded by construction keep static_cast: kernels and rasterizers
// working inside a raster whose extent was already converted here (render,
// the engine's primitives and LCD film, glyph and mask rasterization), codecs,
// colour and alpha arithmetic, time, and fixed-format parsing, whose ranges
// are checked where they are read. The lab's vectorized loops stay free of
// it, so they stay bit-exact.
//
// A bounded range is not a defined value: std::clamp passes NaN through, so a
// clamped value that may be NaN (a coverage edge with no finite slope, a
// colour through an unchecked matrix, a quantized channel, a device column
// from a non-finite coordinate) converts here too, kernels included. Its
// finite results are static_cast's, so such kernels stay bit-exact.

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
    if (__builtin_isnan(value)) {
        return Integer{};
    }
    if (value <= floor_bound) {
        return smallest;
    }
    if (value >= ceiling_bound) {
        return largest;
    }
    const Integer converted = static_cast<Integer>(value);
    return converted;
}

} // namespace gui_forms::detail
