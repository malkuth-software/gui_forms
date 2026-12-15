#pragma once

// The values a DF writes, read strictly: integers in decimal without sign
// or space, decimals in the C locale's form, and the named literals ARINC
// 661 gives flags and selection states. Internal to gui_forms.a661.

#include <cstdint>
#include <optional>
#include <string_view>

namespace gui_forms::a661::detail {

// A decimal integer of digits only, at most `maximum`; none otherwise.
[[nodiscard]] std::optional<std::uint64_t> parse_unsigned(std::string_view text, std::uint64_t maximum) noexcept;

// A decimal integer with an optional leading '-', within the 32-bit range a
// DF's positions and sizes take; none otherwise.
[[nodiscard]] std::optional<std::int64_t> parse_signed(std::string_view text) noexcept;

// A finite decimal number (`500.0`, `-3`, `1e2`); none otherwise.
[[nodiscard]] std::optional<double> parse_decimal(std::string_view text) noexcept;

// A661_TRUE or A661_FALSE; none otherwise.
[[nodiscard]] std::optional<bool> parse_flag(std::string_view text) noexcept;

// A661_SELECTED or A661_UNSELECTED; none otherwise.
[[nodiscard]] std::optional<bool> parse_selection_state(std::string_view text) noexcept;

} // namespace gui_forms::a661::detail
