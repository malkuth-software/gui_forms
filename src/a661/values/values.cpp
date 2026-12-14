#include "values.hpp"

#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <system_error>

namespace gui_forms::a661::detail {

namespace {

constexpr std::int64_t smallest_position = std::numeric_limits<std::int32_t>::min();
constexpr std::int64_t largest_position = std::numeric_limits<std::int32_t>::max();

[[nodiscard]] bool is_digit(const char character) noexcept {
    const bool digit = character >= '0' && character <= '9';
    return digit;
}

} // namespace

std::optional<std::uint64_t> parse_unsigned(const std::string_view text, const std::uint64_t maximum) noexcept {
    if (text.empty() || !is_digit(text.front())) {
        return std::nullopt;
    }
    std::uint64_t value = 0U;
    const char* const end = text.data() + text.size();
    const std::from_chars_result parsed = std::from_chars(text.data(), end, value, 10);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value > maximum) {
        return std::nullopt;
    }
    return value;
}

std::optional<std::int64_t> parse_signed(const std::string_view text) noexcept {
    if (text.empty()) {
        return std::nullopt;
    }
    const bool negative = text.front() == '-';
    // remove_prefix, not substr: substr's range check could throw from this
    // noexcept reader.
    std::string_view digits = text;
    if (negative) {
        digits.remove_prefix(1U);
    }
    if (digits.empty() || !is_digit(digits.front())) {
        return std::nullopt;
    }
    std::int64_t value = 0;
    const char* const end = text.data() + text.size();
    const std::from_chars_result parsed = std::from_chars(text.data(), end, value, 10);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value < smallest_position || value > largest_position) {
        return std::nullopt;
    }
    return value;
}

std::optional<double> parse_decimal(const std::string_view text) noexcept {
    if (text.empty()) {
        return std::nullopt;
    }
    const char first = text.front();
    if (!is_digit(first) && first != '-' && first != '.') {
        return std::nullopt;
    }
    double value = 0.0;
    const char* const end = text.data() + text.size();
    const std::from_chars_result parsed = std::from_chars(text.data(), end, value, std::chars_format::general);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

std::optional<bool> parse_flag(const std::string_view text) noexcept {
    if (text == "A661_TRUE") {
        return true;
    }
    if (text == "A661_FALSE") {
        return false;
    }
    return std::nullopt;
}

std::optional<bool> parse_selection_state(const std::string_view text) noexcept {
    if (text == "A661_SELECTED") {
        return true;
    }
    if (text == "A661_UNSELECTED") {
        return false;
    }
    return std::nullopt;
}

} // namespace gui_forms::a661::detail
