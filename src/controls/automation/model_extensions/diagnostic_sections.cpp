#include "../../../core/collections/array.hpp"
#include "diagnostic_sections.hpp"

#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/control/product/resolved_product.hpp"
#include "gui_forms/engine/part_table/engine_part_table.hpp"
#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"
#include "gui_forms/theme/theme_rules/cascade_facts.hpp"
#include "gui_forms/engine/theme_rules/theme_rules.hpp"
#include "gui_forms/metrics/types/metrics_types.hpp"
#include "gui_forms/surface_material/material_fill_layer/material_fill_layer.hpp"
#include "gui_forms/surface_material/types/surface_material_types.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/theme/types/theme_types.hpp"
#include "gui_forms/window/window.hpp"

#include <array>
#include <atomic>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace gui_forms::automation {

namespace {

// The version and the stx commit the build stamps (CMakeLists.txt,
// gui_forms_controls, as compile definitions); a build that stamps none
// says so. Read once into constants: no macro is defined here.
#ifdef GUI_FORMS_VERSION_STRING
constexpr std::string_view stamped_version{GUI_FORMS_VERSION_STRING};
#else
constexpr std::string_view stamped_version{"unversioned"};
#endif
#ifdef GUI_FORMS_STX_COMMIT
constexpr std::string_view stamped_stx_commit{GUI_FORMS_STX_COMMIT};
#else
constexpr std::string_view stamped_stx_commit{"unknown"};
#endif

// The launch's opt-in (set_automation_diagnostics_opted_in).
std::atomic<bool> diagnostics_opted_in{false};

// The parts one call lists at most; the section says how many it left out.
constexpr std::size_t maximum_listed_parts = 64U;

constexpr std::string_view diagnostics_off =
    "diagnostics are off in this release build: start the program with --mcp-diagnostics or "
    "GUI_FORMS_MCP_DIAGNOSTICS=1\n";

std::string count_text(std::uint64_t value) {
    return std::to_string(value);
}

std::string colour_text(Color colour) {
    stx::Array<char, 16> text{};
    const std::int32_t written =
        std::snprintf(text.data(), text.size(), "#%02x%02x%02x%02x", static_cast<std::uint32_t>(colour.red),
                      static_cast<std::uint32_t>(colour.green), static_cast<std::uint32_t>(colour.blue),
                      static_cast<std::uint32_t>(colour.alpha));
    if (written <= 0) {
        return std::string("#?");
    }
    return std::string(text.data(), static_cast<std::size_t>(written));
}

// Two decimals, or the shortest form when that does not fit the array (a
// theme number may be as large as 10^40): to_chars writes only inside the
// array and says when it could not.
std::string number_text(double value) {
    stx::Array<char, 32> text{};
    std::to_chars_result written =
        // index: to_chars takes the array's own end and writes only before it.
        std::to_chars(text.data(), text.data() + text.size(), value, std::chars_format::fixed, 2);
    if (written.ec != std::errc{}) {
        // index: the array's own end, as above.
        written = std::to_chars(text.data(), text.data() + text.size(), value);
    }
    if (written.ec != std::errc{}) {
        return std::string("?");
    }
    return std::string(text.data(), written.ptr);
}

std::string states_text(AnatomyStateSet states) {
    std::string text{};
    for (std::size_t index = 0U; index < anatomy_state_count; ++index) {
        const AnatomyState state = static_cast<AnatomyState>(index);
        if (!states.contains(state)) {
            continue;
        }
        if (!text.empty()) {
            text += ' ';
        }
        text += anatomy_state_name(state);
    }
    for (std::uint8_t index = 0U; index < 16U; ++index) {
        if (!states.contains(CustomStateIndex{index})) {
            continue;
        }
        if (!text.empty()) {
            text += ' ';
        }
        text += "custom" + std::to_string(index);
    }
    if (text.empty()) {
        text = "rest";
    }
    return text;
}

// A selector as a theme writes it, near enough to find the rule.
std::string selector_text(const RuleSelector& selector) {
    std::string text = selector.control_type;
    if (!selector.stable_id.empty()) {
        text += "#" + selector.stable_id;
    }
    for (const std::string& name : selector.classes) {
        text += "." + name;
    }
    if (!selector.family.empty()) {
        text += ":family(" + selector.family + ")";
    }
    if (!selector.part.empty()) {
        text += "::part(" + selector.part + ")";
    }
    if (selector.role.present()) {
        text += ":role(" + std::string(part_role_name(*selector.role.value())) + ")";
    }
    for (const AnatomyState state : selector.states) {
        text += ":" + std::string(anatomy_state_name(state));
    }
    for (const CustomStateIndex state : selector.custom_states) {
        text += ":custom" + std::to_string(state.value);
    }
    if (!selector.item_id.empty() || !selector.item_classes.empty()) {
        text += ":item(";
        if (!selector.item_id.empty()) {
            text += "#" + selector.item_id;
        }
        for (const std::string& name : selector.item_classes) {
            text += "." + name;
        }
        text += ")";
    }
    if (!selector.ancestors.empty()) {
        text += " (with ancestors)";
    }
    if (!selector.excluded.empty()) {
        text += " (with :not)";
    }
    if (text.empty()) {
        text = "*";
    }
    return text;
}

// Where one field came from: the winning rule, or the built-in value.
std::string field_source(const CompiledThemeRules::FieldProvenance& field) {
    if (!field.authored) {
        return std::string("built-in");
    }
    std::string text = std::string(cascade_level_name(field.level)) + " in " +
                       std::string(theme_layer_name(field.layer));
    if (field.source != nullptr) {
        const RuleProvenance& source = *field.source;
        text += " from ";
        if (!source.pack.empty()) {
            text += source.pack + ":";
        }
        text += source.file.empty() ? std::string("(no file)") : source.file;
        text += ":" + std::to_string(source.line) + ":" + std::to_string(source.column);
        if (!source.setter.empty()) {
            text += " set by " + source.setter;
        }
    }
    if (field.selector != nullptr) {
        text += " rule " + selector_text(*field.selector);
    }
    return text;
}

// What drew the part: its primitive and the level that chose it, or the
// built-in recipe and why.
std::string drawing_text(const CompiledThemeRules::Resolution& resolution, const EnginePartRecord& record) {
    std::string text{};
    switch (resolution.outcome) {
    case CompiledThemeRules::Outcome::primitive:
        text = "primitive ";
        text += resolution.primitive != nullptr ? std::string((*resolution.primitive).descriptor().name)
                                                : std::string("?");
        text += " chosen at " + std::string(cascade_level_name(resolution.level));
        break;
    case CompiledThemeRules::Outcome::no_rule: text = "built-in recipe: no rule selects a primitive"; break;
    case CompiledThemeRules::Outcome::built_in_selected:
        text = "built-in recipe: a rule at " + std::string(cascade_level_name(resolution.level)) +
               " selects built_in";
        break;
    case CompiledThemeRules::Outcome::role_mismatch:
        text = "built-in recipe: the selected primitive does not paint the role " +
               std::string(part_role_name(record.role));
        break;
    default:
        // An outcome outside the enumeration names no drawing; the flags below still show.
        break;
    }
    if (record.primitive_refused) {
        text += " (the primitive refused its last paint: the built-in recipe drew it)";
    }
    if (record.ambient) {
        text += record.ambient_refused ? " (ambient effect, refused)" : " (ambient effect)";
    }
    return text;
}

std::string material_text(const SurfaceMaterial& material) {
    std::string text{};
    if (material.fills.empty()) {
        text = "no fill";
    } else {
        const MaterialFillLayer& top = material.fills.back();
        text = top.kind == MaterialFillKind::solid ? "fill " + colour_text(top.color)
                                                   : "fill layers " + count_text(material.fills.size());
        if (material.fills.size() > 1U && top.kind == MaterialFillKind::solid) {
            text += " over " + count_text(material.fills.size() - 1U) + " more";
        }
    }
    if (material.border.present()) {
        const MaterialBorder& border = *material.border.value();
        text += ", border " + colour_text(border.color) + " " + number_text(border.width);
    }
    if (material.corner_radius > 0.0) {
        text += ", radius " + number_text(material.corner_radius);
    }
    if (!material.shadows.empty()) {
        text += ", shadows " + count_text(material.shadows.size());
    }
    return text;
}

void versions_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    if (!automation_diagnostics_served()) {
        text += diagnostics_off;
        return;
    }
    text += "GUI.Forms " + std::string(stamped_version) + "\n";
    text += "stx " + std::string(stamped_stx_commit) + " (STXlib pinned with it)\n";
    text += automation_diagnostics_built_in() ? "build debug\n" : "build release\n";
    if (request.window != nullptr) {
        text += "renderer " + (*request.window).metrics_snapshot().renderer_name + "\n";
    }
}

void frame_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    if (!automation_diagnostics_served()) {
        text += diagnostics_off;
        return;
    }
    if (request.window == nullptr) {
        text += "no window\n";
        return;
    }
    const Window& window = *request.window;
    const MetricsSnapshot figures = window.metrics_snapshot();
    // The frame meter: the invalidation overlay card's figures.
    text += "meter: renderer " + figures.renderer_name + "; controls " + count_text(figures.control_count) +
            "; measure " + count_text(figures.measure_passes) + " arrange " + count_text(figures.arrange_passes) +
            "; paint " + count_text(figures.paint_passes) + " damage " +
            count_text(figures.damage_rectangles_painted) + " whole-window " +
            count_text(figures.full_window_paints) + "; input " + count_text(figures.input_events) + "; wake " +
            count_text(figures.scheduler_wakes) + " ticks " + count_text(figures.ui_timer_ticks) + "; present " +
            count_text(figures.frames_presented) + " worst " +
            number_text(static_cast<double>(figures.worst_present_duration_nanoseconds) / 1'000'000.0) + " ms\n";
    // The frame's phases summed over its frames, and the declared damage
    // they took by plane (MetricsSnapshot).
    text += "phases: settle " + number_text(static_cast<double>(figures.settle_nanoseconds) / 1'000'000.0) +
            " ms, record " + number_text(static_cast<double>(figures.record_nanoseconds) / 1'000'000.0) +
            " ms, present " + number_text(static_cast<double>(figures.present_duration_nanoseconds) / 1'000'000.0) +
            " ms; damage overlay " + number_text(figures.overlay_damage_area) + ", content " +
            number_text(figures.content_damage_area) + "\n";
    const FrameDrawCounts drawn = window.frame_draw_counts();
    std::string route = "walk";
    if (drawn.through_plan) {
        route = "planned";
    }
    if (drawn.through_transaction) {
        route = "transaction (recorded, then replayed)";
    }
    text += "last frame: route " + route + "; controls scanned " + count_text(drawn.controls_scanned) +
            ", commands " + count_text(drawn.commands) + ", state calls " + count_text(drawn.state_calls) +
            ", items " + count_text(drawn.items) + " (" + count_text(drawn.batch_bytes) + " bytes), runs " +
            count_text(drawn.runs) + ", calls left out " + count_text(drawn.dropped_calls) + "\n";
    text += "plan: items " + count_text(drawn.plan_items) + ", placed again " + count_text(drawn.plan_items_placed) +
            ", gather touched " + count_text(drawn.gather_touched) + ", gathered " +
            count_text(drawn.gathered_items) + "; legacy items " + count_text(drawn.legacy_items) + "\n";
    const FrameEngineCounts engines = window.frame_engine_counts();
    text += "engines: visited " + count_text(engines.visited) + ", described " + count_text(engines.described) +
            ", presented " + count_text(engines.presented) + "\n";
    const EnginePartTable& parts = window.engine_parts();
    const RasterCacheStatistics cache = parts.cache_statistics();
    text += "parts: records " + count_text(parts.record_count()) + " (items " + count_text(parts.item_record_count()) +
            "); raster cache " + count_text(cache.rasters) + " rasters, " + count_text(cache.bytes) + " bytes, hits " +
            count_text(cache.hits) + ", bakes " + count_text(cache.bakes) + ", evictions " +
            count_text(cache.evictions) + "\n";
}

// A registered style property's resolved value (StyleValue) as text.
std::string style_value_text(const StylePropertyDeclaration& registered, const StyleValue& value) {
    switch (registered.kind) {
    case StylePropertyKind::number:
    case StylePropertyKind::integer: return number_text(value.number);
    case StylePropertyKind::length: return number_text(value.number) + "px";
    case StylePropertyKind::angle: return number_text(value.number) + "deg";
    case StylePropertyKind::colour: return colour_text(value.colour);
    case StylePropertyKind::choice:
        if (value.choice < registered.choices.size()) {
            return std::string(registered.choices[value.choice]);
        }
        return std::string("?");
    case StylePropertyKind::boolean: return value.boolean ? std::string("true") : std::string("false");
    }
    return std::string("?");
}

// The control's registered style properties (the theme extension), each
// with the value it reads in its published states and the rule that set
// it in those states, as the parts' fields list theirs, read without
// effect (product::observe_value): nothing is resolved into its kept
// answers and no motion is started or stepped.
void style_properties_text(const Control& control, std::string& text) {
    const ControlAnatomy& anatomy = control.anatomy();
    if (anatomy.style_properties.empty()) {
        return;
    }
    for (const StylePropertyDeclaration& registered : anatomy.style_properties) {
        const ObservedStyleValue observed = product::observe_value(control, registered.part, registered.name);
        text += "style " + std::string(registered.name);
        if (!registered.part.empty()) {
            text += " of " + std::string(registered.part);
        }
        text += " (" + std::string(style_property_kind_name(registered.kind)) + ", " +
                std::string(style_property_use_name(registered.use)) + "): " +
                style_value_text(registered, observed.value);
        if (observed.moving) {
            text += ", moving to " + style_value_text(registered, observed.destination);
        }
        if (observed.pending) {
            text += ", changed to " + style_value_text(registered, observed.destination) +
                    " (its transition starts when the control next reads it)";
        }
        text += "; " + (observed.destination.authored ? field_source(observed.provenance) : std::string("initial")) +
                "\n";
    }
}

void parts_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    if (!automation_diagnostics_served()) {
        text += diagnostics_off;
        return;
    }
    if (request.window == nullptr || request.control == nullptr) {
        text += "name a target: parts are a control's\n";
        return;
    }
    const Control& control = *request.control;
    const std::string_view id = control.stable_id().value();
    text += "[" + std::string(id) + "]\n";
    const EnginePartTable& table = (*request.window).engine_parts();
    // Provenance is the theme area's own work, not a look: the theme
    // through the product (product::theme_of).
    const Theme& theme = product::theme_of(control);
    std::size_t listed = 0U;
    std::size_t left_out = 0U;
    for (std::size_t slot = 0U; slot < table.slot_count(); ++slot) {
        const EnginePartRecord* const record = table.record_in_slot(slot);
        if (record == nullptr || (*record).control != id) {
            continue;
        }
        if (listed == maximum_listed_parts) {
            ++left_out;
            continue;
        }
        ++listed;
        text += "part " + ((*record).part.empty() ? std::string("(unkeyed)") : (*record).part);
        if (!(*record).item.empty()) {
            text += " item " + (*record).item;
        }
        if ((*record).item_index.present()) {
            text += " index " + count_text(*(*record).item_index.value());
        }
        text += ": states " + states_text((*record).states) + "; family " +
                std::string(control_visual_role_name((*record).family)) + ", role " +
                std::string(part_role_name((*record).role)) + "\n";
        Theme::PartQuery query{};
        query.control_type = (*record).control_type;
        query.part = (*record).part;
        query.role = (*record).role;
        query.family = (*record).family;
        query.states = (*record).states;
        CompiledThemeRules::Resolution resolution{};
        CompiledThemeRules::PartProvenance provenance{};
        theme.part_provenance(control, query, resolution, provenance);
        text += "  drawn by " + drawing_text(resolution, *record) + "\n";
        if ((*record).assembled_material) {
            text += "  material " + material_text((*(*record).assembled_material).material) + "\n";
        }
        for (const PrimitiveParameterIndex position : PrimitiveParameterIndices(provenance.parameter_count)) {
            const std::size_t index = position.value();
            const CompiledThemeRules::FieldProvenance& field = provenance.parameters[position];
            if (!field.authored) {
                continue;
            }
            std::string name = "parameter " + std::to_string(index);
            if (resolution.primitive != nullptr) {
                const PrimitiveDescriptor& descriptor = (*resolution.primitive).descriptor();
                if (index < descriptor.parameters.size()) {
                    name = std::string(descriptor.parameters[index].name);
                }
            }
            text += "  " + name + ": " + field_source(field) + "\n";
        }
        for (std::size_t index = 0U; index < material_field_count; ++index) {
            const CompiledThemeRules::FieldProvenance& field = provenance.materials[index];
            if (!field.authored) {
                continue;
            }
            text += "  " + std::string(material_field_name(static_cast<MaterialField>(index))) + ": " +
                    field_source(field) + "\n";
        }
        for (std::size_t index = 0U; index < recipe_field_count; ++index) {
            const CompiledThemeRules::FieldProvenance& field = provenance.recipe_fields[index];
            if (!field.authored) {
                continue;
            }
            text += "  " + std::string(recipe_field_name(static_cast<RecipeField>(index))) + ": " +
                    field_source(field) + "\n";
        }
    }
    if (listed == 0U) {
        text += "no part painted by the theme engine is recorded for it\n";
    }
    if (left_out != 0U) {
        text += "... and " + std::to_string(left_out) + " more parts\n";
    }
    style_properties_text(control, text);
}

} // namespace

bool automation_diagnostics_built_in() noexcept {
#if defined(NDEBUG)
    return false;
#else
    return true;
#endif
}

void set_automation_diagnostics_opted_in(bool opted_in) noexcept {
    diagnostics_opted_in.store(opted_in, std::memory_order_relaxed);
}

bool automation_diagnostics_served() noexcept {
    if (automation_diagnostics_built_in()) {
        return true;
    }
    return diagnostics_opted_in.load(std::memory_order_relaxed);
}

std::size_t register_diagnostic_sections(ToolRegistry& tools) {
    void* const context = nullptr;
    std::size_t added = 0U;
    if (tools.add_inspect_section("versions", "GUI.Forms' version, the stx commit, the build and the renderer",
                                  &string_section<&versions_section>, context) == ToolRegistration::added) {
        added = added + 1U;
    }
    if (tools.add_inspect_section("frame",
                                  "the frame meter, the last frame's route (planned or transaction) and draw counts, "
                                  "the engines' counts and the part raster cache",
                                  &string_section<&frame_section>, context) == ToolRegistration::added) {
        added = added + 1U;
    }
    if (tools.add_inspect_section("parts",
                                  "the target's painted parts: states, what drew each, its material and the rule "
                                  "each field came from; and its type's registered style properties with their "
                                  "resolved values and the rule that set each",
                                  &string_section<&parts_section>, context) == ToolRegistration::added) {
        added = added + 1U;
    }
    return added;
}

} // namespace gui_forms::automation
