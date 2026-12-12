#include "../../core/binding/property_table/local_entries.hpp"
#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/badge.hpp"

#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "badge_ic_checks.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <typeinfo>

namespace gui_forms {
namespace ic = detail::ic::badge;
namespace {

// The BadgeMode enumeration, numbered as declared. Static storage; any
// thread may read it.
constexpr stx::Array<PropertyEnumChoiceSpec, 2U> badge_mode_enum_choices{{{"count", 0}, {"dot", 1}}};
constexpr PropertyEnumerationSpec badge_mode_enum_spec{"badge_mode", badge_mode_enum_choices, false};
constexpr PropertyEnumerationSource badge_mode_enum = &property_enumeration<badge_mode_enum_spec>;

// The chip's metrics, in logical units: the space between the text and the
// pill's ends and edges, and a dot's side.
constexpr double chip_inline_padding = 5.0;
constexpr double chip_block_padding = 1.0;
constexpr double dot_side = 8.0;

constexpr stx::Array<PartField<Badge::Parts>, 3> badge_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &Badge::Parts::region},
    {.declaration = {.name = "chip", .role = PartRole::chip, .composed_from = {}, .states = {}},
     .member = &Badge::Parts::chip},
    {.declaration = {.name = "label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &Badge::Parts::label},
}};

constexpr stx::Array<PartDeclaration, 3> badge_parts = part_declarations(badge_part_fields);

constexpr stx::Array<AnatomyState, 5> badge_states{
    AnatomyState::normal, AnatomyState::enabled, AnatomyState::disabled, AnatomyState::focused,
    AnatomyState::focus_visible,
};

// "dot" names dot mode for a theme's selectors (`:family(badge):state(dot)`).
constexpr stx::Array<CustomStateDeclaration, 1> badge_custom_states{{
    {.name = "dot"},
}};
constexpr CustomStateIndex dot_state{0U};

constexpr ControlAnatomy badge_anatomy{
    .control_id = "badge",
    .parts = badge_parts,
    .states = badge_states,
    .custom_states = badge_custom_states,
    .item_systems = {},
};

} // namespace

Badge::Badge(StableId stable_id) : Control(std::move(stable_id)) {
    follow_framework_states(typeid(Badge));
    paint_declared_parts(typeid(Badge));
}

std::string Badge::display_text() const {
    if (!showing() || mode.read() == BadgeMode::dot) {
        return std::string{};
    }
    const std::uint32_t shown = count.read();
    const std::uint32_t limit = maximum.read();
    if (shown > limit) {
        std::string capped = std::to_string(limit);
        capped.push_back('+');
        return capped;
    }
    std::string text = std::to_string(shown);
    return text;
}

bool Badge::showing() const noexcept {
    if (mode.read() == BadgeMode::dot) {
        return true;
    }
    const bool shown = count.read() != 0U || show_zero.read();
    return shown;
}

FontSpec Badge::chip_font() const noexcept {
    const FontSpec font = text_font(product::typography(*this).caption);
    return font;
}

Size Badge::chip_size(const std::string& shown) const {
    if (!showing()) {
        return Size{};
    }
    if (mode.read() == BadgeMode::dot) {
        return Size{dot_side, dot_side};
    }
    const ResolvedTextLayout layout = resolve_text_layout_utf8(shown, chip_font());
    const double height = layout.logical_size.height + 2.0 * chip_block_padding;
    const double width = std::max(height, layout.logical_size.width + 2.0 * chip_inline_padding);
    const Size size{std::ceil(width), std::ceil(height)};
    return size;
}

Rect Badge::chip_bounds(const std::string& shown) const {
    const Rect client = client_rectangle();
    const Size size = chip_size(shown);
    const double top = client.y + std::max(0.0, (client.height - size.height) * 0.5);
    const Rect placed{client.x, std::floor(top), std::min(size.width, client.width), std::min(size.height, client.height)};
    return placed;
}

// The chip's size, or the requested size where one is set; a hidden badge
// measures empty, so a layout closes up around it.
Size Badge::measure(Size available) {
    const Rect requested = requested_bounds();
    const Size chip = chip_size(display_text());
    const double width = requested.width > 0.0 ? requested.width : chip.width;
    const double height = requested.height > 0.0 ? requested.height : chip.height;
    const Size measured{std::min(available.width, width), std::min(available.height, height)};
    return measured;
}

void Badge::on_paint(Painter& painter, Rect) {
    if (!showing()) {
        return;
    }
    const Badge::Parts declared = parts();
    const std::string shown = display_text();
    const Rect chip = declared.chip.bounds;
    PartPaint face{.role = PartRole::chip,
                   .bounds = chip,
                   .states = declared.chip.drawn_state_set(),
                   .family = ControlVisualRole::badge};
    face.corner_radius.set(std::min(chip.width, chip.height) * 0.5);
    face.key.set(PartKey{"chip", {}, {}});
    paint_part(painter, *this, face);
    if (shown.empty()) {
        return;
    }
    PartPaint label{.role = PartRole::label,
                    .bounds = declared.label.bounds,
                    .states = declared.label.drawn_state_set(),
                    .family = ControlVisualRole::badge};
    label.text = lend_paint_text(shown);
    label.font = chip_font();
    label.alignment = PartTextAlignment::center;
    label.key.set(PartKey{"label", {}, {}});
    paint_part(painter, *this, label);
}

// A badge takes no input: the pointer reaches whatever lies beneath it.
bool Badge::hit_test_local(Point) const {
    return false;
}

SemanticDescriptor Badge::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::static_text;
    descriptor.name = accessible_name.read().empty() ? display_text() : accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.exposed = showing() && !descriptor.name.empty();
    return descriptor;
}

const ControlAnatomy& Badge::anatomy() const noexcept {
    return badge_anatomy;
}

AnatomyStateSet Badge::anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    if (mode.read() == BadgeMode::dot) {
        states.insert(dot_state);
    }
    return states;
}

void Badge::publish_part_geometry(std::span<PartGeometry> geometry) const {
    Parts record;
    record.region = PartGeometry::from_bounds(client_rectangle());
    if (showing()) {
        const std::string shown = display_text();
        const Rect chip = chip_bounds(shown);
        record.chip = PartGeometry::from_bounds(chip);
        if (!shown.empty()) {
            record.label = PartGeometry::from_bounds(chip);
        }
    }
    record.chip.drawn_states.set(anatomy_states());
    record.label.drawn_states.set(anatomy_states());
    write_parts(anatomy(), badge_part_fields, record, geometry);
}

Badge::Parts Badge::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), badge_part_fields, published.parts(), record);
    return record;
}

// property_codemod begin Badge (tools/property_families/badge.json; generated, do not edit)

namespace {

constexpr PropertySpec badge_count_spec{
    .name = "count",
    .kind = BindingValueKind::unsigned_integer,
    .category = "Appearance",
    .description = "The number the badge shows.",
    .default_value = PropertyDefault::unsigned_integer(0U),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .range = PropertyRange::between(0.0, 4294967295.0),
    .assignable_member = true,
};

constexpr PropertySpec badge_maximum_spec{
    .name = "maximum",
    .kind = BindingValueKind::unsigned_integer,
    .category = "Appearance",
    .description = "The largest count shown as it is; a larger count shows it followed by +.",
    .default_value = PropertyDefault::unsigned_integer(99U),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .range = PropertyRange::at_least(1.0),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec badge_mode_spec{
    .name = "mode",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "Whether the badge shows a count or a dot.",
    .default_value = PropertyDefault::enumerator("badge_mode", "count", 0),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .enumeration = badge_mode_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec badge_show_zero_spec{
    .name = "show_zero",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether a zero count still shows its chip.",
    .default_value = PropertyDefault::boolean(false),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<BadgeMode>::type() {
    return PropertyType{BindingValueKind::enumeration, false, badge_mode_enum()};
}

BindingValue PropertyValueTraits<BadgeMode>::to_binding(BadgeMode value) {
    BindingValue general = enumeration_value_to_binding(value, badge_mode_enum());
    return general;
}

BadgeMode PropertyValueTraits<BadgeMode>::from_binding(const BindingValue& value) {
    const BadgeMode typed = enumeration_value_from_binding<BadgeMode>(value);
    return typed;
}

const std::array<PropertyEntry, Badge::badge_property_count>& Badge::badge_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 4U> own{{
        {"count", &describe_property<badge_count_spec>,
         &read_cell_entry<Badge, decltype(&Badge::count), &Badge::count>,
         &write_cell_entry<Badge, decltype(&Badge::count), &Badge::count>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"maximum", &describe_property<badge_maximum_spec>,
         &read_cell_entry<Badge, decltype(&Badge::maximum), &Badge::maximum>,
         &write_cell_entry<Badge, decltype(&Badge::maximum), &Badge::maximum>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"mode", &describe_property<badge_mode_spec>,
         &read_cell_entry<Badge, decltype(&Badge::mode), &Badge::mode>,
         &write_cell_entry<Badge, decltype(&Badge::mode), &Badge::mode>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"show_zero", &describe_property<badge_show_zero_spec>,
         &read_cell_entry<Badge, decltype(&Badge::show_zero), &Badge::show_zero>,
         &write_cell_entry<Badge, decltype(&Badge::show_zero), &Badge::show_zero>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "Badge's property table names a property twice");
    static const std::array<PropertyEntry, badge_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> Badge::property_table() const noexcept {
    const std::array<PropertyEntry, badge_property_count>& entries = badge_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void Badge::prepare_write(const decltype(count)&, std::uint32_t&) {
    require_mutable();
}

void Badge::written(const decltype(count)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void Badge::prepare_write(const decltype(maximum)&, std::uint32_t& incoming) {
    require_mutable();
    if (!ic::admits_maximum(incoming)) {
        throw std::invalid_argument("Badge maximum must be at least 1");
    }
}

void Badge::written(const decltype(maximum)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void Badge::prepare_write(const decltype(mode)&, BadgeMode&) {
    require_mutable();
}

void Badge::written(const decltype(mode)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void Badge::prepare_write(const decltype(show_zero)&, bool&) {
    require_mutable();
}

void Badge::written(const decltype(show_zero)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

// property_codemod end Badge

} // namespace gui_forms
