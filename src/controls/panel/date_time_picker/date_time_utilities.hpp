#pragma once

#include "gui_forms/controls/date_time_format_provider.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/events.hpp"

#include <stxlib/optional.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace gui_forms::date_time_detail {

[[nodiscard]] std::int64_t days_from_civil(
    std::int64_t year, std::uint32_t month, std::uint32_t day) noexcept;
[[nodiscard]] DateTimeValue civil_from_days(
    std::int64_t serial, DateTimeValue time) noexcept;
[[nodiscard]] bool includes(Modifier value, Modifier requested) noexcept;
[[nodiscard]] bool civil_in_range(DateTimeValue value,
                                  DateTimeValue minimum,
                                  DateTimeValue maximum) noexcept;
[[nodiscard]] std::string padded(std::uint32_t value, std::uint32_t digits);
[[nodiscard]] std::string format_date_time(
    DateTimeValue value, std::string_view pattern,
    const DateTimeFormatProvider& provider);
void validate_provider(const DateTimeFormatProvider& provider);
// The provider of `control`'s locale (Control::effective_locale), kept in
// `cache` and remade only when the locale's generation differs from
// `generation`, which it then records. The result is `cache`.
[[nodiscard]] const DateTimeFormatProvider& locale_format_provider(const Control& control,
                                                                   stxlib::Optional<std::uint64_t>& generation,
                                                                   DateTimeFormatProvider& cache);
[[nodiscard]] bool parse_iso_date(
    std::string_view text, DateTimeValue& value);

} // namespace gui_forms::date_time_detail
