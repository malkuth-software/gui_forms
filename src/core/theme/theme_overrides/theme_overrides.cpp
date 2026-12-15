#include "../../collections/array.hpp"
#include "gui_forms/theme/theme_overrides/theme_overrides.hpp"

#include "gui_forms/theme/stock_anatomies/stock_anatomies.hpp"
#include "gui_forms/theme/types/theme_types.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

namespace gui_forms {

namespace {

// The standard pseudo-classes the theme language writes for a state
// (theme_selector.cpp); every other state is written `:state(name)`.
struct PseudoClassName final {
    AnatomyState state{AnatomyState::normal};
    std::string_view name{};
};

constexpr stx::Array<PseudoClassName, 12> pseudo_class_names{{
    {AnatomyState::hot, "hover"},
    {AnatomyState::pressed, "active"},
    {AnatomyState::focused, "focus"},
    {AnatomyState::focus_visible, "focus-visible"},
    {AnatomyState::checked, "checked"},
    {AnatomyState::indeterminate, "indeterminate"},
    {AnatomyState::disabled, "disabled"},
    {AnatomyState::enabled, "enabled"},
    {AnatomyState::read_only, "read-only"},
    {AnatomyState::invalid, "invalid"},
    {AnatomyState::open, "open"},
    {AnatomyState::preselect, "default"},
}};

[[nodiscard]] bool colour_property(ThemeOverrideProperty property) noexcept {
    const bool colour = property == ThemeOverrideProperty::background_colour ||
                        property == ThemeOverrideProperty::border_colour ||
                        property == ThemeOverrideProperty::text_colour;
    return colour;
}

// The largest value a length property takes (its smallest is 0).
[[nodiscard]] double length_maximum(ThemeOverrideProperty property) noexcept {
    double maximum = 0.0;
    switch (property) {
    case ThemeOverrideProperty::corner_radius:
        maximum = 64.0;
        break;
    case ThemeOverrideProperty::border_width:
        maximum = 16.0;
        break;
    case ThemeOverrideProperty::opacity:
        maximum = 1.0;
        break;
    case ThemeOverrideProperty::background_colour:
    case ThemeOverrideProperty::border_colour:
    case ThemeOverrideProperty::text_colour:
        // Colour properties have no length (colour_property routes them).
        maximum = 0.0;
        break;
    default:
        // No other property exists; a value outside the enumeration takes no length.
        maximum = 0.0;
        break;
    }
    return maximum;
}

[[nodiscard]] std::string_view property_name(ThemeOverrideProperty property) noexcept {
    std::string_view name{};
    switch (property) {
    case ThemeOverrideProperty::background_colour:
        name = "background-color";
        break;
    case ThemeOverrideProperty::border_colour:
        name = "border-color";
        break;
    case ThemeOverrideProperty::text_colour:
        name = "color";
        break;
    case ThemeOverrideProperty::corner_radius:
        name = "border-radius";
        break;
    case ThemeOverrideProperty::border_width:
        name = "border-width";
        break;
    case ThemeOverrideProperty::opacity:
        name = "opacity";
        break;
    default:
        name = "opacity";
        break;
    }
    return name;
}

// A registered snake_case name in the theme language's kebab case.
void append_kebab(std::string& out, std::string_view name) {
    for (const char character : name) {
        out.push_back(character == '_' ? '-' : character);
    }
}

// `#rrggbb`, or `rgb(r g b / a%)` for a translucent colour. The fraction
// is written by std::to_chars, never through LC_NUMERIC (A-gf-core-14-F2:
// snprintf's %f wrote a decimal comma under such a locale, which the sheet
// compiler then refused or read otherwise); the integer forms of snprintf
// take nothing from the locale.
void append_colour(std::string& out, Color colour) {
    stx::Array<char, 48> buffer{};
    if (colour.alpha == 255U) {
        // The buffer fits the longest text this format writes; the count is used below.
        const std::int32_t written =
            std::snprintf(buffer.data(), buffer.size(), "#%02x%02x%02x", colour.red, colour.green, colour.blue);
        if (written > 0) {
            out.append(buffer.data(), static_cast<std::size_t>(written));
        }
        return;
    }
    const std::int32_t channels = std::snprintf(buffer.data(), buffer.size(), "rgb(%u %u %u / ", colour.red, colour.green,
                                       colour.blue);
    if (channels <= 0) {
        return;
    }
    out.append(buffer.data(), static_cast<std::size_t>(channels));
    const double percent = static_cast<double>(colour.alpha) * 100.0 / 255.0;
    const std::to_chars_result fraction =
        std::to_chars(buffer.data(), buffer.data() + buffer.size(), percent, std::chars_format::fixed, 2);
    if (fraction.ec == std::errc{}) {
        out.append(buffer.data(), static_cast<std::size_t>(fraction.ptr - buffer.data()));
    }
    out.append("%)");
}

// A length as %.4g would write it in the C locale, by std::to_chars
// (A-gf-core-14-F2), then its unit.
void append_length(std::string& out, ThemeOverrideProperty property, double value) {
    stx::Array<char, 48> buffer{};
    const std::to_chars_result written =
        std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::general, 4);
    if (written.ec != std::errc{}) {
        return;
    }
    out.append(buffer.data(), static_cast<std::size_t>(written.ptr - buffer.data()));
    if (property != ThemeOverrideProperty::opacity) {
        out.append("px");
    }
}

void append_state(std::string& out, AnatomyState state) {
    for (const PseudoClassName& entry : pseudo_class_names.view()) {
        if (entry.state != state) {
            continue;
        }
        out.push_back(':');
        out.append(entry.name);
        return;
    }
    out.append(":state(");
    append_kebab(out, anatomy_state_name(state));
    out.push_back(')');
}

[[nodiscard]] bool holds_state(std::span<const AnatomyState> states, AnatomyState state) noexcept {
    for (const AnatomyState candidate : states) {
        if (candidate == state) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool registered_family(std::string_view family) noexcept {
    for (std::size_t index = 0U; index < control_visual_role_count; ++index) {
        if (control_visual_role_name(static_cast<ControlVisualRole>(index)) == family) {
            return true;
        }
    }
    return false;
}

// A family target: a registered family, a part some stock control
// declares, and no control type beside it.
[[nodiscard]] ThemeOverrideCheck check_family_target(const ThemeOverrideTarget& target) noexcept {
    if (!target.control.empty() || !registered_family(target.family)) {
        return ThemeOverrideCheck::unknown_family;
    }
    if (target.part.empty()) {
        return ThemeOverrideCheck::accepted;
    }
    for (const ControlAnatomy& anatomy : stock_control_anatomies()) {
        for (const PartDeclaration& candidate : anatomy.parts) {
            if (candidate.name == target.part) {
                return ThemeOverrideCheck::accepted;
            }
        }
    }
    return ThemeOverrideCheck::unknown_part;
}

} // namespace

ThemeOverrideCheck ThemeOverrides::check_target(const ThemeOverrideTarget& target) noexcept {
    // A family target's state is any standard one: a family is drawn by
    // many control types, which take different states.
    if (!target.family.empty()) {
        const ThemeOverrideCheck family = check_family_target(target);
        return family;
    }
    const std::span<const ControlAnatomy> anatomies = stock_control_anatomies();
    const ControlAnatomy* anatomy = nullptr;
    for (const ControlAnatomy& candidate : anatomies) {
        if (candidate.control_id == target.control) {
            anatomy = &candidate;
            break;
        }
    }
    if (anatomy == nullptr) {
        return ThemeOverrideCheck::unknown_control;
    }
    const PartDeclaration* part = nullptr;
    if (!target.part.empty()) {
        for (const PartDeclaration& candidate : (*anatomy).parts) {
            if (candidate.name == target.part) {
                part = &candidate;
                break;
            }
        }
        if (part == nullptr) {
            return ThemeOverrideCheck::unknown_part;
        }
    }
    if (target.state.present()) {
        const AnatomyState state = *target.state.value();
        const bool control_state = holds_state((*anatomy).states, state);
        const bool part_state = part != nullptr && holds_state((*part).states, state);
        if (!control_state && !part_state) {
            return ThemeOverrideCheck::unknown_state;
        }
    }
    return ThemeOverrideCheck::accepted;
}

ThemeOverrideCheck ThemeOverrides::set_role_colour(ColourRole role, Color foreground, stxlib::Optional<Color> background) {
    if (role == ColourRole::count) {
        return ThemeOverrideCheck::wrong_value_kind;
    }
    const bool paired = colour_role_paired(role);
    if (paired != background.present()) {
        return ThemeOverrideCheck::wrong_value_kind;
    }
    for (RoleEntry& entry : roles_) {
        if (entry.role != role) {
            continue;
        }
        entry.foreground = foreground;
        entry.background = background;
        return ThemeOverrideCheck::accepted;
    }
    if (size() >= maximum_entries) {
        return ThemeOverrideCheck::too_many;
    }
    roles_.push_back(RoleEntry{role, foreground, background});
    return ThemeOverrideCheck::accepted;
}

ThemeOverrideCheck ThemeOverrides::set_colour(const ThemeOverrideTarget& target, ThemeOverrideProperty property,
                                              Color colour) {
    if (!colour_property(property)) {
        return ThemeOverrideCheck::wrong_value_kind;
    }
    const ThemeOverrideCheck check = check_target(target);
    if (check != ThemeOverrideCheck::accepted) {
        return check;
    }
    PropertyEntry entry{};
    entry.target = target;
    entry.property = property;
    entry.colour = colour;
    const ThemeOverrideCheck stored = store(std::move(entry));
    return stored;
}

ThemeOverrideCheck ThemeOverrides::set_length(const ThemeOverrideTarget& target, ThemeOverrideProperty property,
                                              double value) {
    if (colour_property(property)) {
        return ThemeOverrideCheck::wrong_value_kind;
    }
    if (!std::isfinite(value) || value < 0.0 || value > length_maximum(property)) {
        return ThemeOverrideCheck::value_out_of_range;
    }
    const ThemeOverrideCheck check = check_target(target);
    if (check != ThemeOverrideCheck::accepted) {
        return check;
    }
    PropertyEntry entry{};
    entry.target = target;
    entry.property = property;
    entry.length = value;
    const ThemeOverrideCheck stored = store(std::move(entry));
    return stored;
}

ThemeOverrideCheck ThemeOverrides::store(PropertyEntry entry) {
    for (PropertyEntry& existing : properties_) {
        if (existing.target == entry.target && existing.property == entry.property) {
            existing = std::move(entry);
            return ThemeOverrideCheck::accepted;
        }
    }
    if (size() >= maximum_entries) {
        return ThemeOverrideCheck::too_many;
    }
    properties_.push_back(std::move(entry));
    return ThemeOverrideCheck::accepted;
}

void ThemeOverrides::clear() noexcept {
    roles_.clear();
    properties_.clear();
}

bool ThemeOverrides::empty() const noexcept {
    const bool none = roles_.empty() && properties_.empty();
    return none;
}

std::size_t ThemeOverrides::size() const noexcept {
    const std::size_t count = roles_.size() + properties_.size();
    return count;
}

std::string ThemeOverrides::sheet_text() const {
    std::string out{};
    if (!roles_.empty()) {
        out.append(":root {\n");
        for (const RoleEntry& entry : roles_) {
            out.append("  ");
            out.append(colour_role_name(entry.role));
            out.append(": ");
            append_colour(out, entry.foreground);
            if (entry.background.present()) {
                out.append(" on ");
                append_colour(out, *entry.background.value());
            }
            out.append(";\n");
        }
        out.append("}\n");
    }
    // One rule per target, in the order targets were first set: a target's
    // properties are gathered from every later entry naming it.
    std::vector<bool> written(properties_.size(), false);
    for (std::size_t first = 0U; first < properties_.size(); ++first) {
        if (written[first]) {
            continue;
        }
        const ThemeOverrideTarget& target = properties_[first].target;
        if (!target.family.empty()) {
            out.append(":family(");
            append_kebab(out, target.family);
            out.push_back(')');
        } else {
            append_kebab(out, target.control);
        }
        if (!target.part.empty()) {
            out.append("::part(");
            append_kebab(out, target.part);
            out.push_back(')');
        }
        if (target.state.present()) {
            append_state(out, *target.state.value());
        }
        out.append(" {\n");
        for (std::size_t index = first; index < properties_.size(); ++index) {
            const PropertyEntry& entry = properties_[index];
            if (written[index] || !(entry.target == target)) {
                continue;
            }
            written[index] = true;
            out.append("  ");
            out.append(property_name(entry.property));
            out.append(": ");
            if (colour_property(entry.property)) {
                append_colour(out, entry.colour);
            } else {
                append_length(out, entry.property, entry.length);
            }
            out.append(";\n");
        }
        out.append("}\n");
    }
    return out;
}

UserThemeFiles ThemeOverrides::user_theme_files(std::string_view name) const {
    UserThemeFiles files{};
    files.name = std::string(name);
    files.main_sheet = sheet_text();
    files.header_implied = true;
    return files;
}

ThemePackage ThemeOverrides::package(std::string_view name) const {
    ThemePackage made = theme_sheet_package(sheet_text(), name);
    return made;
}

} // namespace gui_forms
