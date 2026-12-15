#include "../../../collections/array.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/host/types/host_locale/host_locale.hpp"

#include "../../../json/json_text/json_text.hpp"

#include "gui_forms/text/types/text_types.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>
#include <string_view>

namespace gui_forms {
namespace {

bool valid_text(std::string_view text) {
    return validate_utf8(text).valid();
}

bool valid_named(std::string_view text) {
    return !text.empty() && valid_text(text);
}

template <std::size_t Count>
bool all_named(const std::array<std::string, Count>& names) {
    for (const std::string& name : names) {
        if (!valid_named(name)) {
            return false;
        }
    }
    return true;
}

// `text` as a JSON string body: '"' and '\\' escaped, control characters
// written as \u00XX.
void append_json_text(std::ostringstream& output, std::string_view text) {
    static constexpr char hexadecimal[] = "0123456789abcdef";
    output << '"';
    for (const char character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (character == '"' || character == '\\') {
            output << '\\' << character;
        } else if (byte < 0x20U) {
            output << "\\u00" << hexadecimal[byte >> 4U] << hexadecimal[byte & 0x0FU];
        } else {
            output << character;
        }
    }
    output << '"';
}

template <std::size_t Count>
void append_json_names(std::ostringstream& output, const std::array<std::string, Count>& names) {
    output << '[';
    for (std::size_t index = 0U; index < Count; ++index) {
        if (index != 0U) {
            output << ',';
        }
        append_json_text(output, names[index]);
    }
    output << ']';
}

bool ascii_letter(char character) noexcept {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

bool ascii_digit(char character) noexcept {
    return character >= '0' && character <= '9';
}

char ascii_lower(char character) noexcept {
    const char lowered = character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
    return lowered;
}

char ascii_upper(char character) noexcept {
    const char raised = character >= 'a' && character <= 'z' ? static_cast<char>(character - 'a' + 'A') : character;
    return raised;
}

// The subtags of a normalized tag, in order (views into `tag`).
std::vector<std::string_view> subtags_of(std::string_view tag) {
    std::vector<std::string_view> subtags;
    std::size_t start = 0U;
    while (start <= tag.size()) {
        const std::size_t end = std::min(tag.find('-', start), tag.size());
        subtags.push_back(tag.substr(start, end - start));
        if (end == tag.size()) {
            break;
        }
        start = end + 1U;
    }
    return subtags;
}

bool all_of_kind(std::string_view text, bool (*kind)(char) noexcept) noexcept {
    for (const char character : text) {
        if (!kind(character)) {
            return false;
        }
    }
    return true;
}

// A script subtag: four letters (the subtag after the language, or after an
// extended language).
bool script_subtag(std::string_view subtag) noexcept {
    return subtag.size() == 4U && all_of_kind(subtag, ascii_letter);
}

// A region subtag: two letters or three digits.
bool region_subtag(std::string_view subtag) noexcept {
    return (subtag.size() == 2U && all_of_kind(subtag, ascii_letter)) ||
           (subtag.size() == 3U && all_of_kind(subtag, ascii_digit));
}

// The region subtag of a normalized tag, lower case as written; empty when
// none. A region follows the language and an optional script; anything
// after it (variants, extensions) is ignored.
std::string_view region_of(const std::vector<std::string_view>& subtags GUI_FORMS_LIFETIMEBOUND) noexcept {
    for (std::size_t index = 1U; index < subtags.size() && index < 3U; ++index) {
        if (region_subtag(subtags[index])) {
            return subtags[index];
        }
        if (!script_subtag(subtags[index])) {
            break;
        }
    }
    return {};
}

bool valid_region(std::string_view region) noexcept {
    const bool letters = region.size() == 2U && region[0] >= 'A' && region[0] <= 'Z' && region[1] >= 'A' &&
                         region[1] <= 'Z';
    const bool digits = region.size() == 3U && all_of_kind(region, ascii_digit);
    return region.empty() || letters || digits;
}

bool valid_languages(const std::vector<std::string>& languages) {
    if (languages.size() > maximum_host_languages) {
        return false;
    }
    for (std::size_t index = 0U; index < languages.size(); ++index) {
        const std::string& tag = languages[index];
        if (tag.empty() || normalize_language_tag(tag) != tag) {
            return false;
        }
        for (std::size_t earlier = 0U; earlier < index; ++earlier) {
            if (languages[earlier] == tag) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

std::string normalize_language_tag(std::string_view tag) {
    const std::string_view spelled = tag.substr(0U, tag.find_first_of(".@"));
    std::string result;
    if (spelled.size() > maximum_language_tag_bytes) {
        return result;
    }
    for (const char character : spelled) {
        if (character == '_' || character == '-') {
            result.push_back('-');
        } else if (ascii_letter(character) || ascii_digit(character)) {
            result.push_back(ascii_lower(character));
        } else {
            result.clear();
            return result;
        }
    }
    if (result == "c" || result == "posix") {
        result.clear();
        return result;
    }
    if (result == "iw" || result.starts_with("iw-")) {
        result.replace(0U, 2U, "he");
    }
    if (result == "in" || result.starts_with("in-")) {
        result.replace(0U, 2U, "id");
    }
    const bool empty_subtag = result.empty() || result.front() == '-' || result.back() == '-' ||
                              result.find("--") != std::string::npos;
    if (empty_subtag) {
        result.clear();
        return result;
    }
    const std::string_view primary = std::string_view(result).substr(0U, result.find('-'));
    if (primary.size() < 2U || primary.size() > 8U || !all_of_kind(primary, ascii_letter)) {
        result.clear();
    }
    return result;
}

std::string language_tag_script(std::string_view tag) {
    const std::string normalized = normalize_language_tag(tag);
    std::string script;
    if (normalized.empty()) {
        return script;
    }
    const std::vector<std::string_view> subtags = subtags_of(normalized);
    if (subtags.size() > 1U && script_subtag(subtags[1])) {
        script = std::string(subtags[1]);
        return script;
    }
    const std::string_view language = subtags[0];
    const std::string_view region = region_of(subtags);
    if (language == "zh") {
        script = region == "tw" || region == "hk" || region == "mo" ? "hant" : "hans";
    } else if (language == "pa") {
        script = region == "pk" ? "arab" : "guru";
    } else if (language == "sr") {
        script = "cyrl";
    }
    return script;
}

std::string language_tag_region(std::string_view tag) {
    const std::string normalized = normalize_language_tag(tag);
    std::string region;
    if (normalized.empty()) {
        return region;
    }
    const std::vector<std::string_view> subtags = subtags_of(normalized);
    for (const char character : region_of(subtags)) {
        region.push_back(ascii_upper(character));
    }
    return region;
}

HostTextDirection language_text_direction(std::string_view tag) {
    const std::string normalized = normalize_language_tag(tag);
    if (normalized.empty()) {
        return HostTextDirection::left_to_right;
    }
    const std::string script = language_tag_script(normalized);
    static constexpr stx::Array<std::string_view, 7> right_to_left_scripts{"arab", "hebr", "thaa", "syrc",
                                                                            "nkoo", "adlm", "rohg"};
    if (!script.empty()) {
        const bool right = std::find(right_to_left_scripts.begin(), right_to_left_scripts.end(), script) !=
                           right_to_left_scripts.end();
        return right ? HostTextDirection::right_to_left : HostTextDirection::left_to_right;
    }
    const std::string_view language = std::string_view(normalized).substr(0U, normalized.find('-'));
    static constexpr stx::Array<std::string_view, 11> right_to_left_languages{
        "ar", "fa", "he", "ur", "ps", "sd", "ug", "yi", "dv", "ckb", "syr"};
    const bool right = std::find(right_to_left_languages.begin(), right_to_left_languages.end(), language) !=
                       right_to_left_languages.end();
    return right ? HostTextDirection::right_to_left : HostTextDirection::left_to_right;
}

std::vector<std::string> host_preferred_languages(const HostLocale& locale) {
    std::vector<std::string> preferred = locale.languages;
    if (!preferred.empty()) {
        return preferred;
    }
    if (locale.name == "und") {
        return preferred;
    }
    std::string named = normalize_language_tag(locale.name);
    if (!named.empty()) {
        preferred.push_back(std::move(named));
    }
    return preferred;
}

void set_host_languages(HostLocale& locale, std::span<const std::string> tags) {
    std::vector<std::string> languages;
    for (std::size_t index = 0U; index < tags.size() && languages.size() < maximum_host_languages; ++index) {
        std::string tag = normalize_language_tag(tags[index]);
        if (tag.empty() || std::find(languages.begin(), languages.end(), tag) != languages.end()) {
            continue;
        }
        languages.push_back(std::move(tag));
    }
    locale.languages = std::move(languages);
    if (locale.region.empty()) {
        locale.region = language_tag_region(locale.name);
    }
    for (std::size_t index = 0U; index < locale.languages.size() && locale.region.empty(); ++index) {
        locale.region = language_tag_region(locale.languages[index]);
    }
    const std::vector<std::string> preferred = host_preferred_languages(locale);
    locale.direction = preferred.empty() ? HostTextDirection::left_to_right : language_text_direction(preferred[0]);
}

HostLocale portable_host_locale() {
    const HostLocale defaults{};
    return defaults;
}

bool valid_host_locale(const HostLocale& locale) {
    const bool names = valid_named(locale.name) && all_named(locale.month_names) &&
                       all_named(locale.abbreviated_month_names) && all_named(locale.day_names) &&
                       all_named(locale.abbreviated_day_names);
    const bool patterns = valid_named(locale.long_date_pattern) && valid_named(locale.short_date_pattern) &&
                          valid_named(locale.time_pattern) && valid_text(locale.am_designator) &&
                          valid_text(locale.pm_designator);
    const bool separators = valid_named(locale.decimal_separator) && valid_text(locale.group_separator) &&
                            locale.decimal_separator != locale.group_separator;
    const bool weekday = static_cast<std::uint8_t>(locale.first_day_of_week) <=
                         static_cast<std::uint8_t>(HostWeekday::saturday);
    const bool preferences = valid_languages(locale.languages) && valid_region(locale.region) &&
                             static_cast<std::uint8_t>(locale.direction) <=
                                 static_cast<std::uint8_t>(HostTextDirection::right_to_left);
    return names && patterns && separators && weekday && preferences;
}

std::string host_locale_json(const HostLocale& locale) {
    std::ostringstream output;
    // Numbers in the classic locale whatever the global one (the pattern of
    // A-gf-core-11-F1).
    detail::prepare_json_stream(output);
    output << "{\"name\":";
    append_json_text(output, locale.name);
    output << ",\"month_names\":";
    append_json_names(output, locale.month_names);
    output << ",\"abbreviated_month_names\":";
    append_json_names(output, locale.abbreviated_month_names);
    output << ",\"day_names\":";
    append_json_names(output, locale.day_names);
    output << ",\"abbreviated_day_names\":";
    append_json_names(output, locale.abbreviated_day_names);
    output << ",\"long_date_pattern\":";
    append_json_text(output, locale.long_date_pattern);
    output << ",\"short_date_pattern\":";
    append_json_text(output, locale.short_date_pattern);
    output << ",\"time_pattern\":";
    append_json_text(output, locale.time_pattern);
    output << ",\"am_designator\":";
    append_json_text(output, locale.am_designator);
    output << ",\"pm_designator\":";
    append_json_text(output, locale.pm_designator);
    output << ",\"decimal_separator\":";
    append_json_text(output, locale.decimal_separator);
    output << ",\"group_separator\":";
    append_json_text(output, locale.group_separator);
    output << ",\"first_day_of_week\":" << static_cast<std::uint32_t>(locale.first_day_of_week);
    output << ",\"languages\":[";
    for (std::size_t index = 0U; index < locale.languages.size(); ++index) {
        if (index != 0U) {
            output << ',';
        }
        append_json_text(output, locale.languages[index]);
    }
    output << "],\"region\":";
    append_json_text(output, locale.region);
    output << ",\"direction\":"
           << (locale.direction == HostTextDirection::right_to_left ? "\"right_to_left\"" : "\"left_to_right\"")
           << '}';
    return output.str();
}

} // namespace gui_forms
