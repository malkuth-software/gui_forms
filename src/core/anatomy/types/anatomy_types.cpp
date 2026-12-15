#include "../../collections/array.hpp"
#include "../../failure/proven_calls.hpp"
#include "gui_forms/anatomy/types/anatomy_types.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace gui_forms {
namespace {

// Indexed by the enumerator's value; the static_asserts keep the tables and
// the enumerations the same length.
constexpr stx::Array<std::string_view, part_role_count> part_role_names{
    "region",
    "shadow",
    "face",
    "edge",
    "keyline",
    "perimeter",
    "sheen",
    "seam",
    "divider",
    "caption",
    "cap",
    "well",
    "track",
    "fill",
    "thumb",
    "actuator",
    "indicator",
    "activity",
    "glyph",
    "icon",
    "label",
    "content",
    "caret",
    "disclosure",
    "grip",
    "chip",
    "focus",
    "preselect",
    "selection",
    "validation",
    "drop",
    "image",
    "plot",
    "graticule",
    "trace",
    "axis",
    "tick",
    "tick_label",
    "grid_major",
    "grid_minor",
    "legend",
    "legend_entry",
    "marker",
    "crosshair",
    "annotation",
    "color_scale",
    "series",
    "arc",
    "needle",
    "beak",
    "scrim",
    "node",
    "header",
    "port",
    "link",
    "lamp",
    "marquee",
};
static_assert(part_role_names.size() == part_role_count);

constexpr stx::Array<std::string_view, anatomy_state_count> anatomy_state_names{
    "normal",
    "hot",
    "pressed",
    "captured",
    "focused",
    "focus_visible",
    "preselect",
    "selected",
    "checked",
    "indeterminate",
    "current",
    "active_tool",
    "enabled",
    "disabled",
    "unavailable",
    "read_only",
    "invalid",
    "pending",
    "open",
    "closed",
    "expanding",
    "collapsing",
    "interrupted",
    "drop_accepted",
    "drop_rejected",
    "key",
    "secondary_participating",
    "drag_proximate",
    "deactivated",
    "high_contrast",
    "reduced_motion",
    "within_well",
    "depth_1",
    "depth_2",
    "depth_3",
    "depth_4",
    "edge_top_free",
    "edge_top_seam",
    "edge_top_well",
    "edge_top_joined",
    "edge_end_free",
    "edge_end_seam",
    "edge_end_well",
    "edge_end_joined",
    "edge_bottom_free",
    "edge_bottom_seam",
    "edge_bottom_well",
    "edge_bottom_joined",
    "edge_start_free",
    "edge_start_seam",
    "edge_start_well",
    "edge_start_joined",
    "on_shelf",
    "near_fold",
    "lead",
    "subject",
};
static_assert(anatomy_state_names.size() == anatomy_state_count);

constexpr stx::Array<std::string_view, 41> anatomy_defect_names{
    "none",
    "control_id_not_snake_case",
    "no_parts",
    "too_many_parts",
    "part_name_not_snake_case",
    "duplicate_part_name",
    "part_role_out_of_range",
    "composed_from_not_snake_case",
    "state_out_of_range",
    "duplicate_state",
    "too_many_custom_states",
    "custom_state_not_snake_case",
    "custom_state_shadows_standard_state",
    "duplicate_custom_state",
    "too_many_item_parts",
    "item_part_name_not_snake_case",
    "duplicate_item_part_name",
    "item_part_role_out_of_range",
    "item_state_out_of_range",
    "duplicate_item_state",
    "too_many_item_custom_states",
    "item_custom_state_not_snake_case",
    "item_custom_state_shadows_standard_state",
    "duplicate_item_custom_state",
    "too_many_item_systems",
    "item_system_name_not_snake_case",
    "duplicate_item_system_name",
    "item_system_without_parts",
    "part_state_out_of_range",
    "duplicate_part_state",
    "too_many_style_properties",
    "style_property_name_invalid",
    "duplicate_style_property",
    "style_property_part_undeclared",
    "style_property_name_reserved",
    "style_property_kind_out_of_range",
    "style_property_use_out_of_range",
    "style_property_range_invalid",
    "style_property_initial_out_of_range",
    "style_property_choices_invalid",
    "style_property_not_animatable",
};
static_assert(anatomy_defect_names.size() ==
              static_cast<std::size_t>(AnatomyDefect::style_property_not_animatable) + 1U);

// Indexed by StylePropertyKind and StylePropertyUse.
constexpr stx::Array<std::string_view, 7> style_property_kind_names{
    "number", "length", "angle", "integer", "colour", "choice", "boolean",
};
static_assert(style_property_kind_names.size() == static_cast<std::size_t>(StylePropertyKind::boolean) + 1U);
constexpr stx::Array<std::string_view, 2> style_property_use_names{"paint", "arrangement"};
static_assert(style_property_use_names.size() == static_cast<std::size_t>(StylePropertyUse::arrangement) + 1U);

// Whether `text` is kebab case: [a-z][a-z0-9]*(-[a-z0-9]+)*.
[[nodiscard]] bool is_kebab_name(const std::string_view text) noexcept {
    if (text.empty()) {
        return false;
    }
    const char first = text.front();
    if (first < 'a' || first > 'z') {
        return false;
    }
    bool after_hyphen = false;
    for (std::size_t index = 1U; index < text.size(); ++index) {
        const char letter = text[index];
        const bool lower = letter >= 'a' && letter <= 'z';
        const bool digit = letter >= '0' && letter <= '9';
        if (letter == '-') {
            if (after_hyphen) {
                return false;
            }
            after_hyphen = true;
            continue;
        }
        if (!lower && !digit) {
            return false;
        }
        after_hyphen = false;
    }
    const bool complete = !after_hyphen;
    return complete;
}

// Whether `name` is `--` followed by a kebab-case name.
[[nodiscard]] bool is_style_property_name(const std::string_view name) noexcept {
    if (name.size() < 3U || name[0] != '-' || name[1] != '-') {
        return false;
    }
    const bool kebab = is_kebab_name(text_slice(name, 2U));
    return kebab;
}

// Whether `name` (with its `--`) is an engine input's, as sheets write it
// (`--pointer-x` for pointer_x).
[[nodiscard]] bool names_engine_input(const std::string_view name) noexcept {
    if (name.size() < 2U) {
        return false;
    }
    const std::string_view written = text_slice(name, 2U);
    for (std::size_t input = 0U; input < engine_input_count; ++input) {
        const std::string_view registered = engine_input_name(static_cast<EngineInput>(input));
        if (registered.size() != written.size()) {
            continue;
        }
        bool same = true;
        for (std::size_t index = 0U; index < written.size(); ++index) {
            const char stored = registered[index] == '_' ? '-' : registered[index];
            if (stored != written[index]) {
                same = false;
                break;
            }
        }
        if (same) {
            return true;
        }
    }
    return false;
}

// Whether the kind carries a range (number, length, angle, integer).
[[nodiscard]] bool kind_has_range(const StylePropertyKind kind) noexcept {
    switch (kind) {
    case StylePropertyKind::number:
    case StylePropertyKind::length:
    case StylePropertyKind::angle:
    case StylePropertyKind::integer: return true;
    case StylePropertyKind::colour:
    case StylePropertyKind::choice:
    case StylePropertyKind::boolean: return false;
    }
    return false;
}

[[nodiscard]] bool is_whole(const double value) noexcept {
    const bool whole = std::isfinite(value) && std::floor(value) == value;
    return whole;
}

[[nodiscard]] AnatomyValidation defect_at(AnatomyDefect defect,
                                          std::size_t index) noexcept {
    AnatomyValidation result;
    result.defect = defect;
    result.index = index;
    return result;
}

[[nodiscard]] AnatomyValidation item_defect_at(AnatomyDefect defect, std::size_t system,
                                               std::size_t index) noexcept {
    AnatomyValidation result;
    result.defect = defect;
    result.index = index;
    result.item_system = system;
    return result;
}

// The value checks of one style property (kind, use, range, initial value,
// choices, animatable): the defect, or none.
[[nodiscard]] AnatomyDefect style_property_value_defect(const StylePropertyDeclaration& property) noexcept {
    if (static_cast<std::size_t>(property.kind) >= style_property_kind_names.size()) {
        return AnatomyDefect::style_property_kind_out_of_range;
    }
    if (static_cast<std::size_t>(property.use) >= style_property_use_names.size()) {
        return AnatomyDefect::style_property_use_out_of_range;
    }
    if (kind_has_range(property.kind)) {
        const bool finite = std::isfinite(property.minimum) && std::isfinite(property.maximum);
        if (!finite || property.minimum >= property.maximum) {
            return AnatomyDefect::style_property_range_invalid;
        }
        const bool integer = property.kind == StylePropertyKind::integer;
        if (integer && (!is_whole(property.minimum) || !is_whole(property.maximum))) {
            return AnatomyDefect::style_property_range_invalid;
        }
        const bool inside = std::isfinite(property.initial_number) && property.initial_number >= property.minimum &&
                            property.initial_number <= property.maximum;
        if (!inside || (integer && !is_whole(property.initial_number))) {
            return AnatomyDefect::style_property_initial_out_of_range;
        }
    }
    if (property.kind == StylePropertyKind::choice) {
        if (property.choices.empty()) {
            return AnatomyDefect::style_property_choices_invalid;
        }
        for (std::size_t index = 0U; index < property.choices.size(); ++index) {
            if (!is_kebab_name(property.choices[index])) {
                return AnatomyDefect::style_property_choices_invalid;
            }
            for (std::size_t earlier = 0U; earlier < index; ++earlier) {
                if (property.choices[earlier] == property.choices[index]) {
                    return AnatomyDefect::style_property_choices_invalid;
                }
            }
        }
        if (property.initial_choice >= property.choices.size()) {
            return AnatomyDefect::style_property_initial_out_of_range;
        }
    }
    if (property.animatable && !style_property_kind_animatable(property.kind)) {
        return AnatomyDefect::style_property_not_animatable;
    }
    return AnatomyDefect::none;
}

// The checks of validate_control_anatomy for the style properties, after
// the parts are known to be valid.
[[nodiscard]] AnatomyValidation validate_style_properties(const ControlAnatomy& anatomy) noexcept {
    if (anatomy.style_properties.size() > maximum_style_properties) {
        return defect_at(AnatomyDefect::too_many_style_properties, 0U);
    }
    for (std::size_t index = 0U; index < anatomy.style_properties.size(); ++index) {
        const StylePropertyDeclaration& property = anatomy.style_properties[index];
        if (!is_style_property_name(property.name)) {
            return defect_at(AnatomyDefect::style_property_name_invalid, index);
        }
        if (names_engine_input(property.name)) {
            return defect_at(AnatomyDefect::style_property_name_reserved, index);
        }
        if (!property.part.empty() && find_part(anatomy, property.part).absent()) {
            return defect_at(AnatomyDefect::style_property_part_undeclared, index);
        }
        for (std::size_t earlier = 0U; earlier < index; ++earlier) {
            const StylePropertyDeclaration& before = anatomy.style_properties[earlier];
            if (before.name == property.name && before.part == property.part) {
                return defect_at(AnatomyDefect::duplicate_style_property, index);
            }
        }
        const AnatomyDefect value_defect = style_property_value_defect(property);
        if (value_defect != AnatomyDefect::none) {
            return defect_at(value_defect, index);
        }
    }
    AnatomyValidation valid;
    return valid;
}

// The part-state check of validate_control_anatomy for one part: the
// defect, or none.
[[nodiscard]] AnatomyDefect part_states_defect(const PartDeclaration& part) noexcept {
    for (std::size_t index = 0; index < part.states.size(); ++index) {
        const AnatomyState state = part.states[index];
        if (static_cast<std::size_t>(state) >= anatomy_state_count) {
            return AnatomyDefect::part_state_out_of_range;
        }
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            if (part.states[earlier] == state) {
                return AnatomyDefect::duplicate_part_state;
            }
        }
    }
    return AnatomyDefect::none;
}

// True when `name` is one of the control's own parts or a part of an item
// system declared before `system`.
[[nodiscard]] bool part_name_taken(const ControlAnatomy& anatomy, std::size_t system,
                                   std::string_view name) noexcept {
    if (find_part(anatomy, name).present()) {
        return true;
    }
    for (std::size_t earlier = 0; earlier < system; ++earlier) {
        if (find_item_part(anatomy.item_systems[earlier], name).present()) {
            return true;
        }
    }
    return false;
}

// The checks of validate_control_anatomy for one item system.
[[nodiscard]] AnatomyValidation validate_item_system(const ControlAnatomy& anatomy,
                                                     std::size_t system_index) noexcept {
    const ItemSystemDeclaration& system = anatomy.item_systems[system_index];
    if (!is_registered_name(system.name)) {
        return item_defect_at(AnatomyDefect::item_system_name_not_snake_case, system_index, 0U);
    }
    for (std::size_t earlier = 0; earlier < system_index; ++earlier) {
        if (anatomy.item_systems[earlier].name == system.name) {
            return item_defect_at(AnatomyDefect::duplicate_item_system_name, system_index, 0U);
        }
    }
    if (system.parts.empty()) {
        return item_defect_at(AnatomyDefect::item_system_without_parts, system_index, 0U);
    }
    if (system.parts.size() > maximum_control_parts) {
        return item_defect_at(AnatomyDefect::too_many_item_parts, system_index, 0U);
    }
    for (std::size_t index = 0; index < system.parts.size(); ++index) {
        const PartDeclaration& part = system.parts[index];
        if (!is_registered_name(part.name)) {
            return item_defect_at(AnatomyDefect::item_part_name_not_snake_case, system_index, index);
        }
        if (static_cast<std::size_t>(part.role) >= part_role_count) {
            return item_defect_at(AnatomyDefect::item_part_role_out_of_range, system_index, index);
        }
        if (!part.composed_from.empty() && !is_registered_name(part.composed_from)) {
            return item_defect_at(AnatomyDefect::composed_from_not_snake_case, system_index, index);
        }
        const AnatomyDefect states_defect = part_states_defect(part);
        if (states_defect != AnatomyDefect::none) {
            return item_defect_at(states_defect, system_index, index);
        }
        // An item part may repeat neither another item part nor one of the
        // control's own parts.
        if (part_name_taken(anatomy, system_index, part.name)) {
            return item_defect_at(AnatomyDefect::duplicate_item_part_name, system_index, index);
        }
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            if (system.parts[earlier].name == part.name) {
                return item_defect_at(AnatomyDefect::duplicate_item_part_name, system_index, index);
            }
        }
    }
    for (std::size_t index = 0; index < system.states.size(); ++index) {
        const AnatomyState state = system.states[index];
        if (static_cast<std::size_t>(state) >= anatomy_state_count) {
            return item_defect_at(AnatomyDefect::item_state_out_of_range, system_index, index);
        }
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            if (system.states[earlier] == state) {
                return item_defect_at(AnatomyDefect::duplicate_item_state, system_index, index);
            }
        }
    }
    if (system.custom_states.size() > maximum_custom_states) {
        return item_defect_at(AnatomyDefect::too_many_item_custom_states, system_index, 0U);
    }
    for (std::size_t index = 0; index < system.custom_states.size(); ++index) {
        const std::string_view name = system.custom_states[index].name;
        if (!is_registered_name(name)) {
            return item_defect_at(AnatomyDefect::item_custom_state_not_snake_case, system_index, index);
        }
        const stxlib::Optional<AnatomyState> standard = anatomy_state_from_name(name);
        if (standard.present()) {
            return item_defect_at(AnatomyDefect::item_custom_state_shadows_standard_state,
                                  system_index, index);
        }
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            if (system.custom_states[earlier].name == name) {
                return item_defect_at(AnatomyDefect::duplicate_item_custom_state, system_index, index);
            }
        }
    }
    AnatomyValidation valid;
    return valid;
}

} // namespace

std::string_view part_role_name(PartRole role) noexcept {
    const std::size_t index = static_cast<std::size_t>(role);
    if (index >= part_role_names.size()) {
        return {};
    }
    return *(part_role_names.begin() + static_cast<std::ptrdiff_t>(index));
}

std::string_view anatomy_state_name(AnatomyState state) noexcept {
    const std::size_t index = static_cast<std::size_t>(state);
    if (index >= anatomy_state_names.size()) {
        return {};
    }
    return *(anatomy_state_names.begin() + static_cast<std::ptrdiff_t>(index));
}

std::string_view engine_input_name(EngineInput input) noexcept {
    switch (input) {
    case EngineInput::pointer_x: return "pointer_x";
    case EngineInput::pointer_y: return "pointer_y";
    case EngineInput::time_in_state: return "time_in_state";
    case EngineInput::display_scale: return "display_scale";
    case EngineInput::text_scale: return "text_scale";
    case EngineInput::count: return {};
    }
    return {};
}

stxlib::Optional<PartRole> part_role_from_name(std::string_view name) noexcept {
    std::size_t index = 0;
    for (const std::string_view candidate : part_role_names.view()) {
        if (candidate == name) {
            return stxlib::Optional<PartRole>::of(static_cast<PartRole>(index));
        }
        ++index;
    }
    return stxlib::Optional<PartRole>::none();
}

stxlib::Optional<AnatomyState> anatomy_state_from_name(std::string_view name) noexcept {
    std::size_t index = 0;
    for (const std::string_view candidate : anatomy_state_names.view()) {
        if (candidate == name) {
            return stxlib::Optional<AnatomyState>::of(static_cast<AnatomyState>(index));
        }
        ++index;
    }
    return stxlib::Optional<AnatomyState>::none();
}

stxlib::Optional<PartIndex> find_declared_part(std::span<const PartDeclaration> declared,
                                            std::string_view part_name) noexcept {
    for (std::size_t index = 0; index < declared.size(); ++index) {
        if (declared[index].name == part_name) {
            PartIndex found;
            found.value = static_cast<std::uint8_t>(index);
            return stxlib::Optional<PartIndex>::of(found);
        }
    }
    return stxlib::Optional<PartIndex>::none();
}

stxlib::Optional<PartIndex> find_part(const ControlAnatomy& anatomy,
                                   std::string_view part_name) noexcept {
    const stxlib::Optional<PartIndex> found = find_declared_part(anatomy.parts, part_name);
    return found;
}

stxlib::Optional<ItemSystemIndex> find_item_system(const ControlAnatomy& anatomy,
                                                std::string_view system_name) noexcept {
    for (std::size_t index = 0; index < anatomy.item_systems.size(); ++index) {
        if (anatomy.item_systems[index].name == system_name) {
            ItemSystemIndex found;
            found.value = static_cast<std::uint8_t>(index);
            return stxlib::Optional<ItemSystemIndex>::of(found);
        }
    }
    return stxlib::Optional<ItemSystemIndex>::none();
}

stxlib::Optional<PartIndex> find_item_part(const ItemSystemDeclaration& system,
                                        std::string_view part_name) noexcept {
    const stxlib::Optional<PartIndex> found = find_declared_part(system.parts, part_name);
    return found;
}

stxlib::Optional<CustomStateIndex> find_custom_state(
    const ControlAnatomy& anatomy, std::string_view state_name) noexcept {
    for (std::size_t index = 0; index < anatomy.custom_states.size(); ++index) {
        if (anatomy.custom_states[index].name == state_name) {
            CustomStateIndex found;
            found.value = static_cast<std::uint8_t>(index);
            return stxlib::Optional<CustomStateIndex>::of(found);
        }
    }
    return stxlib::Optional<CustomStateIndex>::none();
}

stxlib::Optional<CustomStateIndex> find_item_custom_state(
    const ItemSystemDeclaration& system, std::string_view state_name) noexcept {
    for (std::size_t index = 0; index < system.custom_states.size(); ++index) {
        if (system.custom_states[index].name == state_name) {
            CustomStateIndex found;
            found.value = static_cast<std::uint8_t>(index);
            return stxlib::Optional<CustomStateIndex>::of(found);
        }
    }
    return stxlib::Optional<CustomStateIndex>::none();
}

bool declares_state(const ControlAnatomy& anatomy, AnatomyState state) noexcept {
    for (std::size_t index = 0; index < anatomy.states.size(); ++index) {
        if (anatomy.states[index] == state) {
            return true;
        }
    }
    return false;
}

bool declares_item_state(const ItemSystemDeclaration& system, AnatomyState state) noexcept {
    for (std::size_t index = 0; index < system.states.size(); ++index) {
        if (system.states[index] == state) {
            return true;
        }
    }
    return false;
}

bool declares_part_state(const PartDeclaration& part, AnatomyState state) noexcept {
    for (std::size_t index = 0; index < part.states.size(); ++index) {
        if (part.states[index] == state) {
            return true;
        }
    }
    return false;
}

std::string_view style_property_kind_name(const StylePropertyKind kind) noexcept {
    const std::size_t index = static_cast<std::size_t>(kind);
    if (index >= style_property_kind_names.size()) {
        return {};
    }
    return *(style_property_kind_names.begin() + static_cast<std::ptrdiff_t>(index));
}

std::string_view style_property_use_name(const StylePropertyUse use) noexcept {
    const std::size_t index = static_cast<std::size_t>(use);
    if (index >= style_property_use_names.size()) {
        return {};
    }
    return *(style_property_use_names.begin() + static_cast<std::ptrdiff_t>(index));
}

stxlib::Optional<StylePropertyKind> style_property_kind_from_name(const std::string_view name) noexcept {
    std::size_t index = 0;
    for (const std::string_view candidate : style_property_kind_names.view()) {
        if (candidate == name) {
            return stxlib::Optional<StylePropertyKind>::of(static_cast<StylePropertyKind>(index));
        }
        ++index;
    }
    return stxlib::Optional<StylePropertyKind>::none();
}

stxlib::Optional<StylePropertyUse> style_property_use_from_name(const std::string_view name) noexcept {
    std::size_t index = 0;
    for (const std::string_view candidate : style_property_use_names.view()) {
        if (candidate == name) {
            return stxlib::Optional<StylePropertyUse>::of(static_cast<StylePropertyUse>(index));
        }
        ++index;
    }
    return stxlib::Optional<StylePropertyUse>::none();
}

stxlib::Optional<std::size_t> find_style_property(const ControlAnatomy& anatomy, const std::string_view part,
                                                  const std::string_view name) noexcept {
    for (std::size_t index = 0U; index < anatomy.style_properties.size(); ++index) {
        const StylePropertyDeclaration& property = anatomy.style_properties[index];
        if (property.name == name && property.part == part) {
            return stxlib::Optional<std::size_t>::of(index);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

bool style_property_kind_animatable(const StylePropertyKind kind) noexcept {
    switch (kind) {
    case StylePropertyKind::number:
    case StylePropertyKind::length:
    case StylePropertyKind::angle:
    case StylePropertyKind::colour: return true;
    case StylePropertyKind::integer:
    case StylePropertyKind::choice:
    case StylePropertyKind::boolean: return false;
    }
    return false;
}

std::string_view anatomy_defect_name(AnatomyDefect defect) noexcept {
    const std::size_t index = static_cast<std::size_t>(defect);
    if (index >= anatomy_defect_names.size()) {
        return {};
    }
    return *(anatomy_defect_names.begin() + static_cast<std::ptrdiff_t>(index));
}

AnatomyValidation validate_control_anatomy(const ControlAnatomy& anatomy) noexcept {
    if (!is_registered_name(anatomy.control_id)) {
        return defect_at(AnatomyDefect::control_id_not_snake_case, 0U);
    }
    if (anatomy.parts.empty()) {
        return defect_at(AnatomyDefect::no_parts, 0U);
    }
    if (anatomy.parts.size() > maximum_control_parts) {
        return defect_at(AnatomyDefect::too_many_parts, 0U);
    }
    for (std::size_t index = 0; index < anatomy.parts.size(); ++index) {
        const PartDeclaration& part = anatomy.parts[index];
        if (!is_registered_name(part.name)) {
            return defect_at(AnatomyDefect::part_name_not_snake_case, index);
        }
        if (static_cast<std::size_t>(part.role) >= part_role_count) {
            return defect_at(AnatomyDefect::part_role_out_of_range, index);
        }
        if (!part.composed_from.empty() && !is_registered_name(part.composed_from)) {
            return defect_at(AnatomyDefect::composed_from_not_snake_case, index);
        }
        const AnatomyDefect states_defect = part_states_defect(part);
        if (states_defect != AnatomyDefect::none) {
            return defect_at(states_defect, index);
        }
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            if (anatomy.parts[earlier].name == part.name) {
                return defect_at(AnatomyDefect::duplicate_part_name, index);
            }
        }
    }
    for (std::size_t index = 0; index < anatomy.states.size(); ++index) {
        const AnatomyState state = anatomy.states[index];
        if (static_cast<std::size_t>(state) >= anatomy_state_count) {
            return defect_at(AnatomyDefect::state_out_of_range, index);
        }
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            if (anatomy.states[earlier] == state) {
                return defect_at(AnatomyDefect::duplicate_state, index);
            }
        }
    }
    if (anatomy.custom_states.size() > maximum_custom_states) {
        return defect_at(AnatomyDefect::too_many_custom_states, 0U);
    }
    for (std::size_t index = 0; index < anatomy.custom_states.size(); ++index) {
        const std::string_view name = anatomy.custom_states[index].name;
        if (!is_registered_name(name)) {
            return defect_at(AnatomyDefect::custom_state_not_snake_case, index);
        }
        const stxlib::Optional<AnatomyState> standard = anatomy_state_from_name(name);
        if (standard.present()) {
            return defect_at(AnatomyDefect::custom_state_shadows_standard_state, index);
        }
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            if (anatomy.custom_states[earlier].name == name) {
                return defect_at(AnatomyDefect::duplicate_custom_state, index);
            }
        }
    }
    if (anatomy.item_systems.size() > maximum_item_systems) {
        return defect_at(AnatomyDefect::too_many_item_systems, 0U);
    }
    for (std::size_t system = 0; system < anatomy.item_systems.size(); ++system) {
        const AnatomyValidation item_validation = validate_item_system(anatomy, system);
        if (item_validation.defect != AnatomyDefect::none) {
            return item_validation;
        }
    }
    const AnatomyValidation style_validation = validate_style_properties(anatomy);
    return style_validation;
}

} // namespace gui_forms
