#pragma once

// GUI.Forms' rounding of a real to a whole number. The C library's rounding
// to an integer (lround, lrint) returns long, which is 32 bits on Windows and
// 64 elsewhere, and llround returns long long; GUI.Forms depends on neither
// (tools/check_no_long.py). This returns std::int64_t on every platform.

#include "gui_forms/types/saturating_cast/saturating_cast.hpp"

#include <cmath>
#include <cstdint>

namespace gui_forms::detail {

// `value` rounded to the nearest whole number, halves away from zero (as
// std::llround rounds), saturated: NaN is 0, anything at or below -2^63 is
// INT64_MIN and anything at or past 2^63 is INT64_MAX. Every value llround
// rounds without a domain error rounds to the same result.
[[nodiscard]] inline std::int64_t round_to_int64(const double value) noexcept {
    const double rounded = std::round(value);
    const std::int64_t result = gui_forms::detail::saturating_cast<std::int64_t>(rounded);
    return result;
}

} // namespace gui_forms::detail
