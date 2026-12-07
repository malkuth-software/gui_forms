#pragma once

#include "gui_forms/export/application_export.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// A day of the week, Sunday first (the order of DateTimeFormatProvider's day
// names and of std::tm::tm_wday).
enum class HostWeekday : std::uint8_t { sunday, monday, tuesday, wednesday, thursday, friday, saturday };

// The direction a language's text runs in (HostLocale::direction,
// language_text_direction).
enum class HostTextDirection : std::uint8_t { left_to_right, right_to_left };

// The most preferred languages a HostLocale carries; a host reads no more.
inline constexpr std::size_t maximum_host_languages = 32U;
// The longest language tag normalize_language_tag gives, in bytes.
inline constexpr std::size_t maximum_language_tag_bytes = 63U;

// The host's locale details GUI.Forms formats with (exhibit gap E11; owner,
// 2026-11-13: GUI.Forms defers to the host for the date and time and, where
// possible, the locale details). Host data, not core policy: a host fills
// what its platform says (HostCapabilities::locale, reported with
// HostCapability::locale) and leaves the rest at the portable default.
//
// The patterns use the DateTimePicker's custom-format letters (d, dd, ddd,
// dddd, M to MMMM, yy, yyyy, h, hh, H, HH, m, mm, s, ss, t, tt, text in
// single quotes); a host converts its platform's pattern language to them.
// The names run January first and Sunday first. Every text is UTF-8; the
// names and patterns are never empty (valid_host_locale).
struct GUI_FORMS_API HostLocale final {
    // The platform's name for the locale, a BCP 47 tag where the platform
    // gives one ("en-GB", "de-DE"), else as the platform writes it; "und"
    // (undetermined) for the portable default.
    std::string name{"und"};
    // The user's preferred languages for the interface, most preferred
    // first, each as normalize_language_tag gives it ("fr-ca", "zh-hant-tw"):
    // macOS's preferred languages (CFLocaleCopyPreferredLanguages), Windows'
    // preferred UI languages (GetUserPreferredUILanguages), the POSIX
    // LANGUAGE list and message locale, the browser's navigator.languages.
    // At most maximum_host_languages, each once. Empty where the host says
    // nothing; host_preferred_languages then falls back to `name`.
    std::vector<std::string> languages{};
    // The user's region (ISO 3166-1 alpha-2 in upper case, "GB", or a UN M.49
    // area of three digits), from the platform's region setting where it has
    // one, else from `name`; empty when unknown.
    std::string region{};
    // The direction of the user's first preferred language
    // (language_text_direction of host_preferred_languages' first, or the
    // platform's own answer where it gives one).
    HostTextDirection direction{HostTextDirection::left_to_right};
    std::array<std::string, 12> month_names{"January", "February", "March",     "April",   "May",      "June",
                                            "July",    "August",   "September", "October", "November", "December"};
    std::array<std::string, 12> abbreviated_month_names{"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    std::array<std::string, 7> day_names{"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday",
                                         "Saturday"};
    std::array<std::string, 7> abbreviated_day_names{"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    std::string long_date_pattern{"dddd, MMMM d, yyyy"};
    std::string short_date_pattern{"M/d/yyyy"};
    std::string time_pattern{"h:mm tt"};
    std::string am_designator{"AM"};
    std::string pm_designator{"PM"};
    // The separators of formatted numbers: between the integer and the
    // fraction, and between digit groups of the integer.
    std::string decimal_separator{"."};
    std::string group_separator{","};
    HostWeekday first_day_of_week{HostWeekday::sunday};

    friend bool operator==(const HostLocale& left, const HostLocale& right) {
        const bool preferences =
            left.languages == right.languages && left.region == right.region && left.direction == right.direction;
        const bool names = left.name == right.name && left.month_names == right.month_names &&
                           left.abbreviated_month_names == right.abbreviated_month_names &&
                           left.day_names == right.day_names && left.abbreviated_day_names == right.abbreviated_day_names;
        const bool dates = left.long_date_pattern == right.long_date_pattern &&
                           left.short_date_pattern == right.short_date_pattern &&
                           left.time_pattern == right.time_pattern && left.am_designator == right.am_designator &&
                           left.pm_designator == right.pm_designator;
        const bool numbers = left.decimal_separator == right.decimal_separator &&
                             left.group_separator == right.group_separator &&
                             left.first_day_of_week == right.first_day_of_week;
        return preferences && names && dates && numbers;
    }
};

// The fixed portable default, used where a host cannot say: HostLocale's
// member defaults. They are the patterns, names and separators the
// DateTimePicker and NumericUpDown drew before GUI.Forms read a host locale
// (English names, month-day-year dates, a twelve-hour clock, "." and ","),
// kept so a host that reports nothing draws as before; a choice, not a
// claim about any user's locale.
[[nodiscard]] GUI_FORMS_API HostLocale portable_host_locale();

// Whether `locale` can be formatted with: every name and pattern non-empty
// valid UTF-8, the designators and separators valid UTF-8 (they may be
// empty), the decimal separator non-empty and different from the group
// separator, and a known first day; and whether its preferences are well
// formed: at most maximum_host_languages languages, each its own
// normalize_language_tag and listed once, a region of two upper-case
// letters, three digits or nothing, and a known direction.
[[nodiscard]] GUI_FORMS_API bool valid_host_locale(const HostLocale& locale);

// `locale` as one JSON object (HostCapabilities::to_json writes it under
// "locale").
[[nodiscard]] GUI_FORMS_API std::string host_locale_json(const HostLocale& locale);

// The language tag `tag` names, in GUI.Forms' one spelling: lower case,
// subtags joined by '-', so "FR_ca.UTF-8" (a POSIX locale), "fr-CA" (BCP 47)
// and "fr_CA" (CoreFoundation) are all "fr-ca". A POSIX codeset or modifier
// (".UTF-8", "@euro") is dropped; the retired codes iw and in become he and
// id. Empty for the C and POSIX locales (they state no language), for text
// with any character other than letters, digits, '-' and '_' (so no path can
// pass), for a first subtag that is not 2 to 8 letters, for an empty subtag
// and for a tag longer than maximum_language_tag_bytes.
[[nodiscard]] GUI_FORMS_API std::string normalize_language_tag(std::string_view tag);

// The script `tag` is written in, as a lower-case ISO 15924 code: its own
// script subtag ("zh-hant-hk" is "hant"), else the script its language and
// region imply where one language is written in more than one (Chinese:
// "hant" in Taiwan, Hong Kong and Macao, else "hans"; Punjabi: "arab" in
// Pakistan, else "guru"; Serbian: "cyrl"); empty when neither says.
[[nodiscard]] GUI_FORMS_API std::string language_tag_script(std::string_view tag);

// The region subtag of `tag` in upper case ("pt-br" gives "BR", "es-419"
// gives "419"); empty when it has none.
[[nodiscard]] GUI_FORMS_API std::string language_tag_region(std::string_view tag);

// The direction `tag`'s text runs in: right to left for a right-to-left
// script (Arabic, Hebrew, Thaana, Syriac, N'Ko, Adlam and Hanifi Rohingya,
// named or implied by language_tag_script), and for the languages written
// in one by default (ar, fa, he, ur, ps, sd, ug, yi, dv, ckb, syr); left to
// right otherwise.
[[nodiscard]] GUI_FORMS_API HostTextDirection language_text_direction(std::string_view tag);

// The user's preferred languages as `locale` gives them: its `languages`,
// else its `name` normalized (unless the name is "und" or normalizes to
// nothing), else none.
[[nodiscard]] GUI_FORMS_API std::vector<std::string> host_preferred_languages(const HostLocale& locale);

// Fills `locale`'s languages from `tags` (each normalized; empty and
// repeated ones skipped; at most maximum_host_languages); a region still
// empty from `name`, else from the first language that names one; and the
// direction from the first of host_preferred_languages. Hosts call it after
// reading `name` and the platform's list, and may then set what their
// platform answers better.
GUI_FORMS_API void set_host_languages(HostLocale& locale, std::span<const std::string> tags);

} // namespace gui_forms
