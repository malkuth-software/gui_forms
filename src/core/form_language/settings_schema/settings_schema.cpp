// A settings schema document: read, checked and located, then generated
// into a typed class and a settings form (settings_schema.hpp).

#include "settings_schema.hpp"

#include "../form_generator/form_generator.hpp"
#include "../form_model/form_model.hpp"
#include "../form_xml/form_xml.hpp"

#include "../../collections/array.hpp"
#include "../../failure/proven_calls.hpp"

#include "gui_forms/control/stable_id/stable_id.hpp"

#include <stxlib/numeric_text.hpp>
#include <stxlib/text.hpp>

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

namespace gui_forms::form_language {

namespace {

using theme_language::ByteOffset;
using theme_language::DiagnosticCode;
using theme_language::SourcePosition;
using theme_language::ThemeDiagnostic;

constexpr std::string_view root_element = "settings";
constexpr std::string_view setting_element = "setting";
constexpr std::string_view option_element = "option";

constexpr std::size_t maximum_key_bytes = 64U;
constexpr std::size_t maximum_options = 256U;
constexpr std::size_t largest_text_bytes = 65536U;
constexpr std::size_t text_default_bytes = 1024U;
constexpr std::size_t path_default_bytes = 4096U;
constexpr std::uint32_t most_decimal_places = 12U;
constexpr std::int64_t integer_limit = std::int64_t{1} << 53U;

// The last segments a key may not end in: stxlib::settings never keeps a
// secret, in either spelling of a compound word.
constexpr stx::Array<std::string_view, 8> secret_segments{
    {"password", "passphrase", "secret", "token", "api-key", "private-key", "api_key", "private_key"}};

[[nodiscard]] bool xml_space(char byte) noexcept {
    const bool space = byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n';
    return space;
}

[[nodiscard]] bool xml_space_only(std::string_view text) noexcept {
    for (const char byte : text) {
        if (!xml_space(byte)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool lower_letter(char c) noexcept {
    const bool result = c >= 'a' && c <= 'z';
    return result;
}

[[nodiscard]] bool digit(char c) noexcept {
    const bool result = c >= '0' && c <= '9';
    return result;
}

// Segments of [a-z0-9]+(-[a-z0-9]+)* joined by `separator` ('.' for a key,
// none for an option's name), the first byte a letter.
[[nodiscard]] bool segment_spelling(std::string_view text, bool dotted) noexcept {
    if (text.empty() || !lower_letter(text.front())) {
        return false;
    }
    bool run_open = false;
    char previous = '.';
    for (const char c : text) {
        if (lower_letter(c) || digit(c)) {
            run_open = true;
        } else if ((c == '-' || (dotted && c == '.')) && run_open) {
            run_open = false;
        } else {
            return false;
        }
        previous = c;
    }
    const bool result = previous != '-' && previous != '.';
    return result;
}

// Why a key is refused, or empty when it is admitted.
[[nodiscard]] std::string key_refusal(std::string_view key) {
    if (key.size() > maximum_key_bytes || !segment_spelling(key, true)) {
        return "a key is dotted segments of lowercase letters and digits joined by '-', beginning with a letter, "
               "at most 64 bytes: " + std::string(key);
    }
    if (key.starts_with("ribbon.") || key.starts_with("bookmarks.")) {
        return "ribbon. and bookmarks. are gui_forms::Settings' own: " + std::string(key);
    }
    if (key.starts_with("gui-forms.")) {
        return "gui-forms. is the settings layer's own: " + std::string(key);
    }
    const std::size_t dot = key.rfind('.');
    const std::string_view last = dot == std::string_view::npos ? key : key.substr(dot + 1U);
    for (const std::string_view secret : secret_segments.view()) {
        if (last == secret) {
            return "settings never keep a secret: " + std::string(key);
        }
    }
    return {};
}

[[nodiscard]] std::optional<std::int64_t> integer_text(std::string_view text) noexcept {
    std::int64_t value{};
    // index: the view's own end, the bound from_chars reads to.
    const char* const end = text.data() + text.size();
    const std::from_chars_result read = std::from_chars(text.data(), end, value);
    if (text.empty() || read.ec != std::errc{} || read.ptr != end) {
        return std::nullopt;
    }
    return value;
}

[[nodiscard]] std::optional<double> number_text(std::string_view text) noexcept {
    const stxlib::OperationResult<stxlib::TextView> checked = stxlib::validate_utf8(text.data(), text.size());
    if (text.empty() || checked.failed()) {
        return std::nullopt;
    }
    const stxlib::text::Parsed<double> parsed = stxlib::text::parse_double(*checked.value());
    if (!parsed.succeeded() || !std::isfinite(*parsed.value())) {
        return std::nullopt;
    }
    const double result = *parsed.value();
    return result;
}

[[nodiscard]] std::optional<std::uint8_t> nibble(char c) noexcept {
    if (digit(c)) {
        return static_cast<std::uint8_t>(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return static_cast<std::uint8_t>(c - 'a' + 10);
    }
    if (c >= 'A' && c <= 'F') {
        return static_cast<std::uint8_t>(c - 'A' + 10);
    }
    return std::nullopt;
}

// The channel written as two hexadecimal digits at `offset`.
[[nodiscard]] std::optional<std::uint8_t> channel_at(std::string_view text, std::size_t offset) noexcept {
    const std::optional<std::uint8_t> high = nibble(text[offset]);
    // index: colour_text checks the text's length (7 or 9) before asking for offsets 1 to 7.
    const std::optional<std::uint8_t> low = nibble(text[offset + 1U]);
    if (!high || !low) {
        return std::nullopt;
    }
    const std::uint8_t result = static_cast<std::uint8_t>((*high << 4U) | *low);
    return result;
}

// #RRGGBB (opaque) or #RRGGBBAA.
[[nodiscard]] std::optional<Color> colour_text(std::string_view text) noexcept {
    if ((text.size() != 7U && text.size() != 9U) || text.front() != '#') {
        return std::nullopt;
    }
    const std::optional<std::uint8_t> red = channel_at(text, 1U);
    const std::optional<std::uint8_t> green = channel_at(text, 3U);
    const std::optional<std::uint8_t> blue = channel_at(text, 5U);
    const std::optional<std::uint8_t> alpha =
        text.size() == 9U ? channel_at(text, 7U) : std::optional<std::uint8_t>(std::uint8_t{255U});
    if (!red || !green || !blue || !alpha) {
        return std::nullopt;
    }
    const Color result = Color::rgba(*red, *green, *blue, *alpha);
    return result;
}

[[nodiscard]] bool holds_control_byte(std::string_view text) noexcept {
    for (const char c : text) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte < 0x20U || byte == 0x7FU) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::optional<SchemaSettingType> type_named(std::string_view name) noexcept {
    if (name == "bool") {
        return SchemaSettingType::boolean;
    }
    if (name == "integer") {
        return SchemaSettingType::integer;
    }
    if (name == "number") {
        return SchemaSettingType::number;
    }
    if (name == "text") {
        return SchemaSettingType::text;
    }
    if (name == "choice") {
        return SchemaSettingType::choice;
    }
    if (name == "colour") {
        return SchemaSettingType::colour;
    }
    if (name == "path") {
        return SchemaSettingType::path;
    }
    return std::nullopt;
}

// The attributes each type takes beside key, type, default, label and
// description.
[[nodiscard]] std::string_view type_attributes(SchemaSettingType type) noexcept {
    switch (type) {
    case SchemaSettingType::integer:
        return "minimum maximum";
    case SchemaSettingType::number:
        return "minimum maximum decimal-places";
    case SchemaSettingType::text:
    case SchemaSettingType::path:
        return "maximum-bytes";
    case SchemaSettingType::boolean:
    case SchemaSettingType::choice:
    case SchemaSettingType::colour:
    default:
        break;
    }
    return {};
}

[[nodiscard]] bool listed(std::string_view admitted, std::string_view name) noexcept {
    std::size_t start = 0U;
    while (start < admitted.size()) {
        const std::size_t end = admitted.find(' ', start);
        const std::string_view candidate =
            text_slice(admitted, start, end == std::string_view::npos ? std::string_view::npos : end - start);
        if (candidate == name) {
            return true;
        }
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1U;
    }
    return false;
}

class SchemaReader final {
public:
    SchemaReader(const theme_language::ThemeSource& source, const FormSyntax& syntax,
                 theme_language::ThemeDiagnosticList& diagnostics) noexcept
        : source_(source), document_(syntax.document()), diagnostics_(diagnostics),
          cursor_(syntax.lines, source.text) {}

    // Fills `scratch`; returns whether nothing was refused.
    [[nodiscard]] bool run(SettingsSchemaDocument& scratch);

private:
    void read_setting(std::uint32_t index, SettingsSchemaDocument& scratch);
    // A choice's options, the default named by `fallback`.
    void read_options(std::uint32_t index, std::string_view fallback, SchemaSetting& setting);
    // The default and the type's own attributes; false when refused.
    [[nodiscard]] bool read_values(std::uint32_t index, SchemaSetting& setting, std::string_view fallback);
    [[nodiscard]] std::optional<std::uint32_t> find(std::uint32_t index, std::string_view name) const noexcept;
    [[nodiscard]] std::optional<std::string_view> required(std::uint32_t index, std::string_view name);
    void check_text(std::uint32_t index);
    [[nodiscard]] std::string_view name_of(std::uint32_t index) const noexcept {
        return detail::xml_name(document_, stxlib::xml::NodeRef{index});
    }
    [[nodiscard]] std::string_view attribute_value(std::uint32_t index, std::uint32_t attribute) const noexcept {
        return detail::xml_attribute_value(document_, stxlib::xml::NodeRef{index}, attribute);
    }
    [[nodiscard]] SourcePosition element_position(std::uint32_t index) noexcept;
    [[nodiscard]] SourcePosition attribute_position(std::uint32_t index, std::uint32_t attribute) noexcept;
    // The position of the named attribute, or of the element without it.
    [[nodiscard]] SourcePosition named_position(std::uint32_t index, std::string_view name) noexcept;
    void report(DiagnosticCode code, SourcePosition position, std::string_view rule, std::string_view property,
                std::string detail);

    const theme_language::ThemeSource& source_;
    const stxlib::xml::Document& document_;
    theme_language::ThemeDiagnosticList& diagnostics_;
    theme_language::SourcePositionCursor cursor_;
    std::unordered_set<std::string> keys_{};
    std::unordered_set<std::string> members_{};
    bool defective_{};
};

bool SchemaReader::run(SettingsSchemaDocument& scratch) {
    const stxlib::xml::NodeRef root = document_.root();
    const std::uint32_t root_index = root.index;
    const std::string_view root_name = name_of(root_index);
    if (root_name != root_element) {
        report(DiagnosticCode::form_root_invalid, element_position(root_index), root_name, {},
               "a settings schema's root is <settings>");
        return false;
    }
    const std::optional<std::string_view> declared =
        detail::xml_find_attribute(document_, root, form_namespace_attribute);
    if (!declared.has_value() || *declared != settings_schema_namespace) {
        report(DiagnosticCode::form_xml_invalid, element_position(root_index), root_name, form_namespace_attribute,
               "the root declares xmlns=\"" + std::string(settings_schema_namespace) + "\"");
    }
    const std::uint32_t attribute_count = static_cast<std::uint32_t>(document_.attribute_count(root));
    for (std::uint32_t attribute = 0U; attribute < attribute_count; ++attribute) {
        const std::string_view name = detail::xml_attribute_name(document_, root, attribute);
        if (name == form_namespace_attribute) {
            continue;
        }
        report(DiagnosticCode::form_property_unknown, attribute_position(root_index, attribute), root_name, name,
               "a settings schema's root has only xmlns");
    }
    check_text(root_index);
    for (std::optional<stxlib::xml::NodeRef> child = detail::xml_first_element(document_, root); child.has_value();
         child = detail::xml_next_element(document_, *child)) {
        const std::uint32_t index = (*child).index;
        const std::string_view name = name_of(index);
        if (name == setting_element) {
            read_setting(index, scratch);
        } else {
            report(DiagnosticCode::form_type_unknown, element_position(index), name, {},
                   "a settings schema holds setting elements");
        }
    }
    return !defective_;
}

void SchemaReader::read_setting(std::uint32_t index, SettingsSchemaDocument& scratch) {
    check_text(index);
    SchemaSetting setting{};
    setting.position = element_position(index);
    const std::optional<std::string_view> key = required(index, "key");
    const std::optional<std::string_view> type_name = required(index, "type");
    const std::optional<std::string_view> fallback = required(index, "default");
    const std::optional<std::string_view> label = required(index, "label");
    bool usable = key && type_name && fallback && label;
    const std::string_view rule = key ? *key : setting_element;
    std::optional<SchemaSettingType> type{};
    if (type_name) {
        type = type_named(*type_name);
        if (!type) {
            report(DiagnosticCode::form_value_invalid, named_position(index, "type"), rule, "type",
                   "type is bool, integer, number, text, choice, colour or path: " + std::string(*type_name));
            usable = false;
        }
    }
    // Every attribute is one the element or its type takes.
    const stxlib::xml::NodeRef element{index};
    const std::uint32_t attribute_count = static_cast<std::uint32_t>(document_.attribute_count(element));
    for (std::uint32_t attribute = 0U; attribute < attribute_count; ++attribute) {
        const std::string_view name = detail::xml_attribute_name(document_, element, attribute);
        const bool common = listed("key type default label description", name);
        const bool own = type && listed(type_attributes(*type), name);
        if (!common && !own) {
            report(DiagnosticCode::form_property_unknown, attribute_position(index, attribute), rule, name,
                   type ? "a setting of type " + std::string(*type_name) + " does not take " + std::string(name)
                        : "a setting takes key, type, default, label, description and its type's own");
        }
    }
    if (key) {
        const std::string refused = key_refusal(*key);
        if (!refused.empty()) {
            report(DiagnosticCode::form_value_invalid, named_position(index, "key"), rule, "key", refused);
            usable = false;
        } else if (!keys_.insert(std::string(*key)).second) {
            report(DiagnosticCode::form_identity_repeated, named_position(index, "key"), rule, "key",
                   "a key is declared once: " + std::string(*key));
            usable = false;
        } else {
            // A getter and a setter per key: neither may spell another's.
            const std::string member = setting_member_name(*key);
            const bool reserved = member == "declarations" || member == "declare" || member == "fields" ||
                                  !form_identifier(member);
            const bool getter_free = members_.insert(member).second;
            const bool setter_free = members_.insert("set_" + member).second;
            if (reserved || !getter_free || !setter_free) {
                report(DiagnosticCode::form_identity_repeated, named_position(index, "key"), rule, "key",
                       "the key's C++ members (" + member + ", set_" + member +
                           ") are reserved or spell another key's");
                usable = false;
            }
        }
    }
    if (label && (*label).empty()) {
        report(DiagnosticCode::form_value_invalid, named_position(index, "label"), rule, "label",
               "a setting's label is not empty: the settings form shows it");
        usable = false;
    }
    if (!type) {
        return;
    }
    setting.type = *type;
    if (*type == SchemaSettingType::choice) {
        read_options(index, fallback ? *fallback : std::string_view{}, setting);
    } else {
        for (std::optional<stxlib::xml::NodeRef> child = detail::xml_first_element(document_, element);
             child.has_value(); child = detail::xml_next_element(document_, *child)) {
            report(DiagnosticCode::form_type_unknown, element_position((*child).index), name_of((*child).index), {},
                   "only a choice holds option elements");
            usable = false;
        }
    }
    if (fallback && !read_values(index, setting, *fallback)) {
        usable = false;
    }
    if (!usable) {
        return;
    }
    setting.key = std::string(*key);
    setting.label = std::string(*label);
    const std::optional<std::uint32_t> description = find(index, "description");
    if (description) {
        setting.description = std::string(attribute_value(index, *description));
    }
    scratch.settings.push_back(std::move(setting));
}

void SchemaReader::read_options(std::uint32_t index, std::string_view fallback, SchemaSetting& setting) {
    const stxlib::xml::NodeRef element{index};
    std::unordered_set<std::string> names{};
    bool found_default = false;
    for (std::optional<stxlib::xml::NodeRef> child = detail::xml_first_element(document_, element);
         child.has_value(); child = detail::xml_next_element(document_, *child)) {
        const std::uint32_t option_index = (*child).index;
        const std::string_view element_name = name_of(option_index);
        if (element_name != option_element) {
            report(DiagnosticCode::form_type_unknown, element_position(option_index), element_name, {},
                   "a choice holds option elements");
            continue;
        }
        check_text(option_index);
        for (std::optional<stxlib::xml::NodeRef> inner = detail::xml_first_element(document_, *child);
             inner.has_value(); inner = detail::xml_next_element(document_, *inner)) {
            report(DiagnosticCode::form_children_not_admitted, element_position((*inner).index),
                   name_of((*inner).index), {}, "an option holds nothing");
        }
        const stxlib::xml::NodeRef option{option_index};
        const std::uint32_t attribute_count = static_cast<std::uint32_t>(document_.attribute_count(option));
        for (std::uint32_t attribute = 0U; attribute < attribute_count; ++attribute) {
            const std::string_view name = detail::xml_attribute_name(document_, option, attribute);
            if (name != "name" && name != "label") {
                report(DiagnosticCode::form_property_unknown, attribute_position(option_index, attribute),
                       option_element, name, "an option takes name and label");
            }
        }
        const std::optional<std::string_view> name = required(option_index, "name");
        const std::optional<std::string_view> label = required(option_index, "label");
        if (!name || !label) {
            continue;
        }
        if (!segment_spelling(*name, false) || (*name).size() > maximum_key_bytes) {
            report(DiagnosticCode::form_value_invalid, named_position(option_index, "name"), option_element, "name",
                   "an option's name is lowercase letters and digits joined by '-', beginning with a letter: " +
                       std::string(*name));
            continue;
        }
        if (!names.insert(std::string(*name)).second) {
            report(DiagnosticCode::form_identity_repeated, named_position(option_index, "name"), option_element,
                   "name", "an option's name is used once: " + std::string(*name));
            continue;
        }
        if ((*label).empty()) {
            report(DiagnosticCode::form_value_invalid, named_position(option_index, "label"), option_element,
                   "label", "an option's label is not empty");
            continue;
        }
        if (*name == fallback) {
            setting.choice_default = setting.options.size();
            found_default = true;
        }
        setting.options.push_back(SchemaSettingOption{.name = std::string(*name), .label = std::string(*label)});
    }
    if (setting.options.empty() || setting.options.size() > maximum_options) {
        report(DiagnosticCode::form_value_invalid, element_position(index), setting_element, "option",
               "a choice holds 1 to 256 options");
        return;
    }
    if (!found_default) {
        report(DiagnosticCode::form_value_invalid, named_position(index, "default"), setting_element, "default",
               "a choice's default names one of its options: " + std::string(fallback));
    }
}

bool SchemaReader::read_values(std::uint32_t index, SchemaSetting& setting, std::string_view fallback) {
    const std::string_view rule = setting_element;
    switch (setting.type) {
    case SchemaSettingType::boolean: {
        if (fallback != "true" && fallback != "false") {
            report(DiagnosticCode::form_value_invalid, named_position(index, "default"), rule, "default",
                   "a bool's default is true or false");
            return false;
        }
        setting.boolean_default = fallback == "true";
        return true;
    }
    case SchemaSettingType::integer: {
        const std::optional<std::string_view> minimum_text = required(index, "minimum");
        const std::optional<std::string_view> maximum_text = required(index, "maximum");
        if (!minimum_text || !maximum_text) {
            return false;
        }
        const std::optional<std::int64_t> minimum = integer_text(*minimum_text);
        const std::optional<std::int64_t> maximum = integer_text(*maximum_text);
        const std::optional<std::int64_t> value = integer_text(fallback);
        const bool bounded = minimum && maximum && *minimum >= -integer_limit && *maximum <= integer_limit &&
                             *minimum < *maximum;
        if (!bounded) {
            report(DiagnosticCode::form_value_invalid, named_position(index, "minimum"), rule, "minimum",
                   "an integer's minimum is below its maximum, both within plus or minus 2^53");
            return false;
        }
        if (!value || *value < *minimum || *value > *maximum) {
            report(DiagnosticCode::form_value_invalid, named_position(index, "default"), rule, "default",
                   "an integer's default is an integer within its range: " + std::string(fallback));
            return false;
        }
        setting.integer_minimum = *minimum;
        setting.integer_maximum = *maximum;
        setting.integer_default = *value;
        return true;
    }
    case SchemaSettingType::number: {
        const std::optional<std::string_view> minimum_text = required(index, "minimum");
        const std::optional<std::string_view> maximum_text = required(index, "maximum");
        if (!minimum_text || !maximum_text) {
            return false;
        }
        const std::optional<double> minimum = number_text(*minimum_text);
        const std::optional<double> maximum = number_text(*maximum_text);
        const std::optional<double> value = number_text(fallback);
        if (!minimum || !maximum || !(*minimum < *maximum)) {
            report(DiagnosticCode::form_value_invalid, named_position(index, "minimum"), rule, "minimum",
                   "a number's minimum is below its maximum, both finite");
            return false;
        }
        if (!value || *value < *minimum || *value > *maximum) {
            report(DiagnosticCode::form_value_invalid, named_position(index, "default"), rule, "default",
                   "a number's default is a number within its range: " + std::string(fallback));
            return false;
        }
        const std::optional<std::uint32_t> places_attribute = find(index, "decimal-places");
        if (places_attribute) {
            const std::optional<std::int64_t> places = integer_text(attribute_value(index, *places_attribute));
            if (!places || *places < 0 || *places > static_cast<std::int64_t>(most_decimal_places)) {
                report(DiagnosticCode::form_value_invalid, attribute_position(index, *places_attribute), rule,
                       "decimal-places", "decimal-places is 0 to 12");
                return false;
            }
            setting.decimal_places = static_cast<std::uint32_t>(*places);
        }
        setting.number_minimum = *minimum;
        setting.number_maximum = *maximum;
        setting.number_default = *value;
        return true;
    }
    case SchemaSettingType::text:
    case SchemaSettingType::path: {
        const bool path = setting.type == SchemaSettingType::path;
        setting.maximum_bytes = path ? path_default_bytes : text_default_bytes;
        const std::optional<std::uint32_t> bytes_attribute = find(index, "maximum-bytes");
        if (bytes_attribute) {
            const std::optional<std::int64_t> bytes = integer_text(attribute_value(index, *bytes_attribute));
            if (!bytes || *bytes < 1 || *bytes > static_cast<std::int64_t>(largest_text_bytes)) {
                report(DiagnosticCode::form_value_invalid, attribute_position(index, *bytes_attribute), rule,
                       "maximum-bytes", "maximum-bytes is 1 to 65536");
                return false;
            }
            setting.maximum_bytes = static_cast<std::size_t>(*bytes);
        }
        if (fallback.size() > setting.maximum_bytes || (path && holds_control_byte(fallback))) {
            report(DiagnosticCode::form_value_invalid, named_position(index, "default"), rule, "default",
                   path ? "a path's default is within maximum-bytes and holds no control character"
                        : "a text's default is within maximum-bytes");
            return false;
        }
        setting.text_default = std::string(fallback);
        return true;
    }
    case SchemaSettingType::choice:
        // read_options found the default.
        return true;
    case SchemaSettingType::colour: {
        const std::optional<Color> colour = colour_text(fallback);
        if (!colour) {
            report(DiagnosticCode::form_value_invalid, named_position(index, "default"), rule, "default",
                   "a colour's default is #RRGGBB or #RRGGBBAA: " + std::string(fallback));
            return false;
        }
        setting.colour_default = *colour;
        return true;
    }
    default:
        break;
    }
    return false;
}

std::optional<std::uint32_t> SchemaReader::find(std::uint32_t index, std::string_view name) const noexcept {
    const stxlib::xml::NodeRef element{index};
    const std::uint32_t attribute_count = static_cast<std::uint32_t>(document_.attribute_count(element));
    for (std::uint32_t attribute = 0U; attribute < attribute_count; ++attribute) {
        if (detail::xml_attribute_name(document_, element, attribute) == name) {
            return attribute;
        }
    }
    return std::nullopt;
}

std::optional<std::string_view> SchemaReader::required(std::uint32_t index, std::string_view name) {
    const std::optional<std::uint32_t> attribute = find(index, name);
    if (attribute) {
        const std::string_view value = attribute_value(index, *attribute);
        return value;
    }
    const std::string_view element_name = name_of(index);
    report(DiagnosticCode::form_value_invalid, element_position(index), element_name, name,
           std::string(element_name) + " needs " + std::string(name));
    return std::nullopt;
}

void SchemaReader::check_text(std::uint32_t index) {
    if (xml_space_only(detail::xml_element_text(document_, stxlib::xml::NodeRef{index}))) {
        return;
    }
    report(DiagnosticCode::form_xml_invalid, element_position(index), name_of(index), {},
           "a settings schema's elements hold no text: write values in attributes");
}

SourcePosition SchemaReader::element_position(std::uint32_t index) noexcept {
    if (index >= document_.node_count()) {
        return SourcePosition{};
    }
    const std::size_t offset = document_.location(stxlib::xml::NodeRef{index}).start_offset;
    const SourcePosition position = cursor_.locate(ByteOffset{static_cast<std::uint32_t>(offset)});
    return position;
}

SourcePosition SchemaReader::attribute_position(std::uint32_t index, std::uint32_t attribute) noexcept {
    if (index >= document_.node_count()) {
        return SourcePosition{};
    }
    const stxlib::xml::NodeRef element{index};
    if (attribute >= document_.attribute_count(element)) {
        return element_position(index);
    }
    const std::size_t offset = document_.attribute_location(element, attribute).name_offset;
    const SourcePosition position = cursor_.locate(ByteOffset{static_cast<std::uint32_t>(offset)});
    return position;
}

SourcePosition SchemaReader::named_position(std::uint32_t index, std::string_view name) noexcept {
    const std::optional<std::uint32_t> attribute = find(index, name);
    if (!attribute) {
        return element_position(index);
    }
    const SourcePosition position = attribute_position(index, *attribute);
    return position;
}

void SchemaReader::report(DiagnosticCode code, SourcePosition position, std::string_view rule,
                          std::string_view property, std::string detail) {
    ThemeDiagnostic diagnostic{};
    diagnostic.code = code;
    diagnostic.file = std::string(source_.file);
    diagnostic.position = position;
    diagnostic.rule = std::string(rule);
    diagnostic.property = std::string(property);
    diagnostic.detail = std::move(detail);
    diagnostics_.add(std::move(diagnostic));
    defective_ = true;
}

// -- generation -----------------------------------------------------------------

// A string as a C++ literal: printable ASCII as itself, '\\' and '"'
// escaped, every other byte as a three-digit octal escape.
std::string string_literal(std::string_view text) {
    std::string literal{"\""};
    literal.reserve(text.size() + 2U);
    for (const char character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (character == '\\' || character == '"') {
            literal += '\\';
            literal += character;
        } else if (byte >= 0x20U && byte < 0x7FU) {
            literal += character;
        } else {
            literal += '\\';
            literal += static_cast<char>('0' + ((byte >> 6U) & 7U));
            literal += static_cast<char>('0' + ((byte >> 3U) & 7U));
            literal += static_cast<char>('0' + (byte & 7U));
        }
    }
    literal += '"';
    return literal;
}

// A double as C++ source: the shortest spelling that reads back the same
// value, with a '.' or an exponent so that it stays a double.
std::string double_literal(double value) {
    stx::Array<char, 64> buffer{};
    // index: the buffer's own end, the bound to_chars writes to.
    const std::to_chars_result written = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    std::string text(buffer.data(), written.ptr);
    if (text.find_first_of(".e") == std::string::npos) {
        text += ".0";
    }
    return text;
}

// A double as a form document writes it: the shortest spelling.
std::string double_text(double value) {
    stx::Array<char, 64> buffer{};
    // index: the buffer's own end, the bound to_chars writes to.
    const std::to_chars_result written = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    std::string text(buffer.data(), written.ptr);
    return text;
}

// Text for a one-line `//` comment: control bytes as spaces.
std::string comment_text(std::string_view text) {
    std::string line(text);
    for (char& character : line) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (byte < 0x20U || byte == 0x7FU) {
            character = ' ';
        }
    }
    return line;
}

std::string integer_literal(std::int64_t value) {
    std::string literal = "std::int64_t{" + std::to_string(value) + "}";
    return literal;
}

// Text as an XML attribute value between double quotes.
std::string xml_attribute(std::string_view text) {
    std::string escaped{};
    escaped.reserve(text.size());
    for (const char character : text) {
        if (character == '&') {
            escaped += "&amp;";
        } else if (character == '<') {
            escaped += "&lt;";
        } else if (character == '>') {
            escaped += "&gt;";
        } else if (character == '"') {
            escaped += "&quot;";
        } else if (character == '\n') {
            escaped += "&#10;";
        } else if (character == '\t') {
            escaped += "&#9;";
        } else if (character == '\r') {
            escaped += "&#13;";
        } else {
            escaped += character;
        }
    }
    return escaped;
}

std::string type_spelling(SchemaSettingType type) {
    switch (type) {
    case SchemaSettingType::boolean:
        return "gui_forms::SettingType::boolean";
    case SchemaSettingType::integer:
        return "gui_forms::SettingType::integer";
    case SchemaSettingType::number:
        return "gui_forms::SettingType::number";
    case SchemaSettingType::text:
        return "gui_forms::SettingType::text";
    case SchemaSettingType::choice:
        return "gui_forms::SettingType::choice";
    case SchemaSettingType::colour:
        return "gui_forms::SettingType::colour";
    case SchemaSettingType::path:
        return "gui_forms::SettingType::path";
    default:
        break;
    }
    return "gui_forms::SettingType::boolean";
}

// The getter's value type, the read and write SettingsFields calls, and
// the setter's parameter.
struct Accessors final {
    std::string value_type{};
    std::string read{};
    std::string write{};
    std::string parameter{};
    // A borrowed text: the getter is lvalue-only.
    bool borrowed{};
};

Accessors accessors_of(SchemaSettingType type) {
    switch (type) {
    case SchemaSettingType::boolean:
        return Accessors{.value_type = "bool", .read = "boolean", .write = "set_boolean", .parameter = "bool",
                         .borrowed = false};
    case SchemaSettingType::integer:
        return Accessors{.value_type = "std::int64_t", .read = "integer", .write = "set_integer",
                         .parameter = "std::int64_t", .borrowed = false};
    case SchemaSettingType::number:
        return Accessors{.value_type = "double", .read = "number", .write = "set_number", .parameter = "double",
                         .borrowed = false};
    case SchemaSettingType::text:
        return Accessors{.value_type = "std::string_view", .read = "text", .write = "set_text",
                         .parameter = "std::string_view", .borrowed = true};
    case SchemaSettingType::choice:
        return Accessors{.value_type = "std::size_t", .read = "choice", .write = "set_choice",
                         .parameter = "std::size_t", .borrowed = false};
    case SchemaSettingType::colour:
        return Accessors{.value_type = "gui_forms::Color", .read = "colour", .write = "set_colour",
                         .parameter = "gui_forms::Color", .borrowed = false};
    case SchemaSettingType::path:
        return Accessors{.value_type = "std::string_view", .read = "path", .write = "set_path",
                         .parameter = "std::string_view", .borrowed = true};
    default:
        break;
    }
    return Accessors{};
}

void check_options(const SettingsGeneratorOptions& options) {
    if (!form_identifier(options.class_name)) {
        throw std::invalid_argument("a settings class name is a C++ identifier the generator may declare");
    }
    if (!options.namespace_name.empty() && !form_qualified_name(options.namespace_name)) {
        throw std::invalid_argument("a settings namespace is ::-separated identifiers");
    }
    if (!valid_stable_id(options.form_root_id)) {
        throw std::invalid_argument("a settings form's root is a stable ID");
    }
    if (!form_identifier(options.form_source)) {
        throw std::invalid_argument("a settings form's source is a C++ identifier");
    }
}

// One declaration's initializer, its fields in SettingDeclaration's order.
std::string declaration_initializer(const SchemaSetting& setting) {
    std::string out = "        {.key = " + string_literal(setting.key) + ",\n";
    out += "         .type = " + type_spelling(setting.type) + ",\n";
    out += "         .label = " + string_literal(setting.label) + ",\n";
    out += "         .description = " + string_literal(setting.description);
    switch (setting.type) {
    case SchemaSettingType::boolean:
        out += ",\n         .boolean_default = " + std::string(setting.boolean_default ? "true" : "false");
        break;
    case SchemaSettingType::integer:
        out += ",\n         .integer_minimum = " + integer_literal(setting.integer_minimum);
        out += ",\n         .integer_maximum = " + integer_literal(setting.integer_maximum);
        out += ",\n         .integer_default = " + integer_literal(setting.integer_default);
        break;
    case SchemaSettingType::number:
        out += ",\n         .number_minimum = " + double_literal(setting.number_minimum);
        out += ",\n         .number_maximum = " + double_literal(setting.number_maximum);
        out += ",\n         .number_default = " + double_literal(setting.number_default);
        out += ",\n         .decimal_places = " + std::to_string(setting.decimal_places) + "U";
        break;
    case SchemaSettingType::text:
    case SchemaSettingType::path:
        out += ",\n         .text_default = " + string_literal(setting.text_default);
        out += ",\n         .maximum_bytes = " + std::to_string(setting.maximum_bytes) + "U";
        break;
    case SchemaSettingType::choice:
        out += ",\n         .choices = std::span<const gui_forms::SettingChoice>(" +
               setting_member_name(setting.key) + "_choices_)";
        out += ",\n         .choice_default = " + std::to_string(setting.choice_default) + "U";
        break;
    case SchemaSettingType::colour: {
        const Color colour = setting.colour_default;
        out += ",\n         .colour_default = gui_forms::Color::rgba(" + std::to_string(colour.red) + ", " +
               std::to_string(colour.green) + ", " + std::to_string(colour.blue) + ", " +
               std::to_string(colour.alpha) + ")";
        break;
    }
    default:
        break;
    }
    out += "},\n";
    return out;
}

void write_accessors(std::string& out, const SchemaSetting& setting) {
    const std::string member = setting_member_name(setting.key);
    const Accessors accessors = accessors_of(setting.type);
    const std::string key = string_literal(setting.key);
    const std::string described =
        setting.description.empty() ? std::string() : ": " + comment_text(setting.description);
    out += "    // " + setting.key + described + "\n";
    const std::string qualifier = accessors.borrowed ? " const&" : " const";
    out += "    [[nodiscard]] " + accessors.value_type + " " + member + "()" + qualifier + " {\n";
    out += "        const " + accessors.value_type + " result = fields_." + accessors.read + "(" + key + ");\n";
    out += "        return result;\n";
    out += "    }\n";
    if (accessors.borrowed) {
        out += "    " + accessors.value_type + " " + member + "() const&& = delete;\n";
    }
    out += "    [[nodiscard]] stxlib::OperationStatus set_" + member + "(" + accessors.parameter + " value) {\n";
    out += "        const stxlib::OperationStatus result = fields_." + accessors.write + "(" + key + ", value);\n";
    out += "        return result;\n";
    out += "    }\n";
}

// The editor a setting's pair holds, with its attributes and its bound
// property.
struct Editor final {
    std::string element{};
    std::string attributes{};
    std::string property{};
};

Editor editor_of(const SchemaSetting& setting) {
    switch (setting.type) {
    case SchemaSettingType::boolean:
        return Editor{.element = "check-box", .attributes = {}, .property = "checked"};
    case SchemaSettingType::integer:
        return Editor{.element = "numeric-up-down",
                      .attributes = " minimum=\"" + std::to_string(setting.integer_minimum) + "\" maximum=\"" +
                                    std::to_string(setting.integer_maximum) + "\" decimal-places=\"0\"",
                      .property = "value"};
    case SchemaSettingType::number:
        return Editor{.element = "numeric-up-down",
                      .attributes = " minimum=\"" + double_text(setting.number_minimum) + "\" maximum=\"" +
                                    double_text(setting.number_maximum) + "\" decimal-places=\"" +
                                    std::to_string(setting.decimal_places) + "\"",
                      .property = "value"};
    case SchemaSettingType::text:
    case SchemaSettingType::path:
        return Editor{.element = "text-box", .attributes = {}, .property = "text"};
    case SchemaSettingType::choice: {
        std::string items{};
        for (std::size_t index = 0U; index < setting.options.size(); ++index) {
            if (index != 0U) {
                items += ' ';
            }
            items += quote_form_string(setting.options[index].label);
        }
        return Editor{.element = "combo-box", .attributes = " items=\"" + xml_attribute(items) + "\"",
                      .property = "selected-index"};
    }
    case SchemaSettingType::colour:
        return Editor{.element = "color-value-editor", .attributes = {}, .property = "value"};
    default:
        break;
    }
    return Editor{};
}

} // namespace

SettingsSchemaOutcome read_settings_schema(const theme_language::ThemeSource& source,
                                           SettingsSchemaDocument& document,
                                           theme_language::ThemeDiagnosticList& diagnostics) {
    // Read into the form reader and given back before returning, so a
    // schema read never keeps it.
    FormSyntax syntax{};
    if (read_form_syntax(source, syntax, diagnostics) != FormSyntaxOutcome::read) {
        return SettingsSchemaOutcome::refused;
    }
    SettingsSchemaDocument scratch{};
    SchemaReader reader(source, syntax, diagnostics);
    const bool read = reader.run(scratch);
    syntax.release();
    if (!read) {
        return SettingsSchemaOutcome::refused;
    }
    document = std::move(scratch);
    return SettingsSchemaOutcome::read;
}

std::string setting_member_name(std::string_view key) {
    std::string member(key);
    for (char& character : member) {
        if (character == '.' || character == '-') {
            character = '_';
        }
    }
    return member;
}

void generate_settings_cpp(const SettingsSchemaDocument& document, const SettingsGeneratorOptions& options,
                           std::string& generated) {
    check_options(options);
    std::string out{};
    out += "// Generated by the GUI.Forms form compiler from " + options.source_name + "; do not edit.\n";
    out += "// A declared settings schema's typed class (gui_forms/controls/settings_schema.hpp).\n\n";
    out += "#pragma once\n\n";
    out += "#include \"gui_forms/controls/settings.hpp\"\n";
    out += "#include \"gui_forms/controls/settings_schema.hpp\"\n";
    out += "#include \"gui_forms/types/paint_types/paint_types.hpp\"\n\n";
    out += "#include <stxlib/result.hpp>\n\n";
    out += "#include <array>\n#include <cstddef>\n#include <cstdint>\n#include <span>\n#include <string_view>\n\n";
    if (!options.namespace_name.empty()) {
        out += "namespace " + options.namespace_name + " {\n\n";
    }
    out += "class " + options.class_name + " final {\n";
    out += "public:\n";
    out += "    // Every setting's declaration, in document order.\n";
    out += "    [[nodiscard]] static std::span<const gui_forms::SettingDeclaration> declarations() noexcept {\n";
    out += "        const std::span<const gui_forms::SettingDeclaration> result(declared_);\n";
    out += "        return result;\n";
    out += "    }\n\n";
    out += "    // Declares every setting among `plan`'s preferences, before Settings::open.\n";
    out += "    [[nodiscard]] static stxlib::OperationStatus declare(gui_forms::SettingsPlan& plan) {\n";
    out += "        const stxlib::OperationStatus result = gui_forms::declare_settings(plan, declarations());\n";
    out += "        return result;\n";
    out += "    }\n\n";
    out += "    // Borrows `settings`, opened with a plan declare() filled; it outlives this.\n";
    out += "    explicit " + options.class_name +
           "(gui_forms::Settings& settings) : fields_(settings, declarations()) {}\n\n";
    for (const SchemaSetting& setting : document.settings) {
        write_accessors(out, setting);
        out += "\n";
    }
    out += "    // The record a settings form binds (SettingsFields::make_binding_source).\n";
    out += "    [[nodiscard]] gui_forms::SettingsFields& fields() & noexcept { return fields_; }\n";
    out += "    gui_forms::SettingsFields& fields() && = delete;\n\n";
    out += "private:\n";
    for (const SchemaSetting& setting : document.settings) {
        if (setting.type != SchemaSettingType::choice) {
            continue;
        }
        const std::size_t option_count = setting.options.size();
        out += "    static constexpr std::array<gui_forms::SettingChoice, " + std::to_string(option_count) +
               "> " + setting_member_name(setting.key) + "_choices_{{\n";
        for (const SchemaSettingOption& option : setting.options) {
            out += "        {.name = " + string_literal(option.name) + ", .label = " + string_literal(option.label) +
                   "},\n";
        }
        out += "    }};\n";
    }
    out += "    static constexpr std::array<gui_forms::SettingDeclaration, " +
           std::to_string(static_cast<std::size_t>(document.settings.size())) + "> declared_{{\n";
    for (const SchemaSetting& setting : document.settings) {
        out += declaration_initializer(setting);
    }
    out += "    }};\n\n";
    out += "    gui_forms::SettingsFields fields_;\n";
    out += "};\n";
    if (!options.namespace_name.empty()) {
        out += "\n} // namespace " + options.namespace_name + "\n";
    }
    generated = std::move(out);
}

void generate_settings_form(const SettingsSchemaDocument& document, const SettingsGeneratorOptions& options,
                            std::string& generated) {
    check_options(options);
    const std::string root = options.form_root_id;
    std::string out{};
    out += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out += "<grid-panel xmlns=\"" + std::string(form_namespace) + "\" id=\"" + root + "\"\n";
    out += "    style=\"grid-template-columns: auto 1fr; column-gap: 0.5rem; row-gap: 0.25rem\">\n";
    for (const SchemaSetting& setting : document.settings) {
        const std::string field = root + "." + setting.key;
        const Editor editor = editor_of(setting);
        out += "  <pair>\n";
        out += "    <label id=\"" + field + ".caption\" text=\"" + xml_attribute(setting.label) + "\"/>\n";
        out += "    <" + editor.element + " id=\"" + field + "\"" + editor.attributes;
        if (!setting.description.empty()) {
            out += " accessible-description=\"" + xml_attribute(setting.description) + "\"";
        }
        out += ">\n";
        out += "      <bind property=\"" + editor.property + "\" to=\"" + options.form_source + "\" field=\"" +
               setting.key + "\"/>\n";
        out += "    </" + editor.element + ">\n";
        out += "  </pair>\n";
    }
    out += "</grid-panel>\n";
    generated = std::move(out);
}

} // namespace gui_forms::form_language
