#include "../../../core/collections/vector.hpp"
#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/radio_button.hpp"
#include "../../basic/basic_control_rendering.hpp"
#include "../choice_indicator_property.hpp"
#include "gui_forms/engine/light_planes/light_planes.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <stdexcept>
#include <utility>
#include <vector>
#include <typeinfo>

namespace gui_forms {

RadioButton::RadioButton(StableId stable_id, std::string text)
    : ButtonBase(std::move(stable_id), std::move(text)) {
    // Hover and focus from the framework's facts (stage B, SB-9); its lamp
    // is composited at presenting through the light-plane raster pointer
    // its entries keep.
    follow_framework_states(typeid(RadioButton));
    // Its routine draws the parts its declaration gives (stage C, 2.10).
    paint_declared_parts(typeid(RadioButton));
    text_alignment = ContentAlignment::middle_left;
    image_alignment = ContentAlignment::middle_left;
}

void RadioButton::set_checked_without_exclusion(bool checked_value) {
    require_mutable();
    if (checked_ == checked_value) {
        return;
    }
    checked_ = checked_value;
    // A state-only change (stage C, 2.6): the checked state is all the
    // routines read of it (the lamp's power included), and it starts no
    // motion.
    invalidate(Dirty::semantics);
    invalidate_states();
    on_checked_changed();
}

void RadioButton::clear_checked_peer() {
    // Held, and the siblings copied, before any peer's checked_changed
    // runs: a handler may add or remove controls in the same parent (the
    // child list's storage moves) or drop this button (A-gf-controls-01-F1).
    const Control::Ptr retained = weak_from_this().lock();
    const Control::Ptr owner = parent();
    if (!owner) {
        return;
    }
    const std::size_t count = (*owner).child_count();
    stx::Vector<Control::Ptr> siblings;
    siblings.reserve_or_throw(count);
    for (std::size_t index = 0; index < count; ++index) {
        siblings.append_or_throw((*owner).child_at(index));
    }
    for (const Control::Ptr& sibling : siblings.view()) {
        std::shared_ptr<gui_forms::RadioButton> peer = std::dynamic_pointer_cast<RadioButton>(sibling);
        if (peer && peer.get() != this && (*peer).group_name.read() == group_name.read() &&
            (*peer).checked_) {
            (*peer).set_checked_without_exclusion(false);
            // Stop when this button died or left the parent it cleared for.
            if (!is_alive() || parent() != owner) {
                return;
            }
        }
    }
}

// Checking clears the group's checked sibling before this button stores
// and raises checked_changed, as set_checked did.
void RadioButton::write_view(const decltype(checked)&, bool incoming) {
    require_mutable();
    if (checked_ == incoming) {
        return;
    }
    // Held across the peers' handlers, so is_alive() below reads a live
    // object (A-gf-controls-01-F1).
    const Control::Ptr retained = weak_from_this().lock();
    if (incoming) {
        clear_checked_peer();
        if (!is_alive()) {
            return;
        }
    }
    set_checked_without_exclusion(incoming);
}

bool RadioButton::read_view(const decltype(checked)&) const {
    return checked_;
}

void RadioButton::prepare_write(const decltype(group_name)&, std::string&) {
    require_mutable();
}

// A checked button that joins a group clears that group's checked sibling.
void RadioButton::written(const decltype(group_name)&) {
    invalidate(Dirty::semantics);
    if (checked_) {
        clear_checked_peer();
    }
}

namespace {

constexpr stx::Array<PartField<RadioButton::Parts>, 6> radio_button_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &RadioButton::Parts::region},
    {.declaration = {.name = "well", .role = PartRole::well, .composed_from = {}, .states = {}},
     .member = &RadioButton::Parts::well},
    {.declaration = {.name = "indicator", .role = PartRole::indicator, .composed_from = {}, .states = {}},
     .member = &RadioButton::Parts::indicator},
    {.declaration = {.name = "icon", .role = PartRole::icon, .composed_from = {}, .states = {}},
     .member = &RadioButton::Parts::icon},
    {.declaration = {.name = "label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &RadioButton::Parts::label},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &RadioButton::Parts::focus},
}};

constexpr stx::Array<StateField<RadioButton::States>, 10> radio_button_state_fields{{
    {.state = AnatomyState::normal, .member = &RadioButton::States::normal},
    {.state = AnatomyState::hot, .member = &RadioButton::States::hot},
    {.state = AnatomyState::pressed, .member = &RadioButton::States::pressed},
    {.state = AnatomyState::checked, .member = &RadioButton::States::checked},
    {.state = AnatomyState::enabled, .member = &RadioButton::States::enabled},
    {.state = AnatomyState::disabled, .member = &RadioButton::States::disabled},
    {.state = AnatomyState::focused, .member = &RadioButton::States::focused},
    {.state = AnatomyState::focus_visible, .member = &RadioButton::States::focus_visible},
    {.state = AnatomyState::open, .member = &RadioButton::States::open},
    {.state = AnatomyState::closed, .member = &RadioButton::States::closed},
}};

constexpr stx::Array<PartDeclaration, 6> radio_button_parts =
    part_declarations(radio_button_part_fields);
constexpr stx::Array<AnatomyState, 10> radio_button_states =
    state_declarations(radio_button_state_fields);

// "lamp" names the lamp look (ChoiceIndicatorStyle::lamp) for a theme's
// selectors: `radio-button::part(well):state(lamp)` is the bezel and
// `radio-button:checked::part(indicator):state(lamp)` the lit lens.
constexpr stx::Array<CustomStateDeclaration, 2> radio_button_custom_states{{
    {.name = "lamp"},
    {.name = "toggle"},
}};
constexpr CustomStateIndex lamp_state{0U};
constexpr CustomStateIndex toggle_state{1U};

constexpr ControlAnatomy radio_button_anatomy{
    .control_id = "radio_button",
    .parts = radio_button_parts,
    .states = radio_button_states,
    .custom_states = radio_button_custom_states,
    .item_systems = {},
};

// The lamp look's bezel ring around the lens, in logical units: the lens
// is the 15-unit well less the ring on each side, as an IndicatorLamp's.
constexpr double lamp_bezel_ring = 2.0;

// The lamp look's jewel colour where lamp_color is empty: the study's
// green lamp (panel_lamps.html, PUMP READY in the dialog), lit for the
// chosen option and tinting the glass of the others.
constexpr engine_light::LampColour radio_lamp_colour = engine_light::lamp_green;

// The lamp look's lens inside the well laid out at `laid_well`.
Rect lamp_lens(Rect laid_well) noexcept {
    const Rect lens{laid_well.x + lamp_bezel_ring, laid_well.y + lamp_bezel_ring,
                    laid_well.width - 2.0 * lamp_bezel_ring, laid_well.height - 2.0 * lamp_bezel_ring};
    return lens;
}

} // namespace

const ControlAnatomy& RadioButton::anatomy() const noexcept {
    return radio_button_anatomy;
}

std::shared_ptr<const engine_light::LightPlanes> RadioButton::lamp_bake() const {
    const SurfaceRoot* const root = attached_surface_root();
    if (root == nullptr) {
        return nullptr;
    }
    if (part_visual_context(*this, anatomy_states()).high_contrast) {
        return nullptr;
    }
    const std::shared_ptr<ApplicationResources> resources = (*root).resources();
    if (!resources) {
        return nullptr;
    }
    std::shared_ptr<const engine_light::LightPlanes> bake =
        (*resources).lend_light_planes(engine_light::jewel_lamp_bake);
    return bake;
}

void RadioButton::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect bounds = local_bounds();
    const double indicator_width = button_base_detail::choice_well_width(indicator_style.read());
    const double top = std::max(1.0, (bounds.height - 15.0) * 0.5);
    const Rect laid_well{1.0, top, indicator_width, 15.0};
    // The toggle's knob, the lamp's lens (shown dark or lit, so always
    // present), or the round dot drawn inside the 15-unit disc.
    Rect laid_mark{};
    if (indicator_style.read() == ChoiceIndicatorStyle::toggle) {
        const double knob_x = checked_ ? laid_well.x + laid_well.width - 13.0 : laid_well.x + 2.0;
        laid_mark = {knob_x, laid_well.y + 2.0, 11.0, 11.0};
    } else if (indicator_style.read() == ChoiceIndicatorStyle::lamp) {
        laid_mark = lamp_lens(laid_well);
    } else if (checked_) {
        laid_mark = {laid_well.x + 4.0, laid_well.y + 4.0, 7.0, 7.0};
    }
    const Rect laid_face{laid_well.x + laid_well.width + 1.0, 0.0,
                         std::max(0.0, bounds.width - laid_well.x - laid_well.width - 1.0),
                         bounds.height};
    // Mirrored as on_paint mirrors them.
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    const Rect well = mirrored ? horizontally_mirrored(laid_well, bounds) : laid_well;
    const Rect mark = mirrored && !laid_mark.empty() ? horizontally_mirrored(laid_mark, bounds) : laid_mark;
    const Rect content_face = mirrored ? horizontally_mirrored(laid_face, bounds) : laid_face;
    const ContentLayout layout =
        published_content_layout(content_face, checked_, false);
    Parts record;
    record.region = PartGeometry::from_bounds(bounds);
    record.well = PartGeometry::from_bounds(well);
    record.indicator = PartGeometry::from_bounds(mark);
    if (layout.image.present()) {
        record.icon = PartGeometry::from_bounds(*layout.image.value());
    }
    if (layout.text.present()) {
        record.label = PartGeometry::from_bounds(*layout.text.value());
    }
    record.focus = PartGeometry::from_bounds(well);
    // Drawn in the control's states; the content as laid out here.
    const AnatomyStateSet drawn_states = anatomy_states();
    record.well.drawn_states.set(drawn_states);
    record.indicator.drawn_states.set(drawn_states);
    record.focus.drawn_states.set(drawn_states);
    declare_content_drawn(record.icon, record.label, content_face, checked_, false, Point{}, drawn_states);
    write_parts(anatomy(), radio_button_part_fields, record, geometry);
}

Size RadioButton::measure(Size available) {
    const double width = button_base_detail::choice_well_width(indicator_style.read());
    const Size measured = measure_button(available, width + 2.0);
    return measured;
}

AnatomyStateSet RadioButton::anatomy_states() const {
    AnatomyStateSet states = button_anatomy_states();
    if (checked_) {
        states.insert(AnatomyState::checked);
    }
    if (indicator_style.read() == ChoiceIndicatorStyle::lamp) {
        states.insert(lamp_state);
    } else if (indicator_style.read() == ChoiceIndicatorStyle::toggle) {
        states.insert(toggle_state);
    }
    return states;
}

RadioButton::Parts RadioButton::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), radio_button_part_fields, published.parts(), record);
    return record;
}

RadioButton::States RadioButton::states() const {
    States record;
    read_states(radio_button_state_fields, anatomy_states(), record);
    return record;
}

// The well, its mark (the dot, the toggle's knob or the lamp's lens) and
// the focus cue are parts the theme's engine draws, in the control's
// anatomy states; a style override supplies the well's ground and the ink
// of the mark and the label as authored colours (T4-1), and a disabled
// radio button keeps the theme's disabled text.
//
// The lamp look (owner, 2026-11-21; redrawn 2026-11-22 from the owner's
// jewel lamp) draws the well as the jewel lamp (engine_light::
// jewel_lamp_bake through a dot, LightShape::jewel): unlit, tinted glass
// in radio_lamp_colour, while the option is not chosen, and lit at the
// study's jewel power while it is. In forced high contrast, or where the
// jewel is not held, the theme draws it instead: the well as a lamp's
// bezel (the panel family) and the mark as its lens, dark or lit in the
// checked state and, for a theme without lamp rules, the progress family.
// The row still takes the click, as every radio button's does; the lamp
// only shows the choice. A lit lamp comes on at once: a radio choice
// answers the click, so it has no warm-up.
void RadioButton::on_paint(Painter& painter, Rect) {
    const RadioButton::Parts declared = parts();
    const Rect bounds = local_bounds();
    const bool toggle = indicator_style.read() == ChoiceIndicatorStyle::toggle;
    const bool lamp = indicator_style.read() == ChoiceIndicatorStyle::lamp;
    const double indicator_width = toggle ? 30.0 : 15.0;
    const double top = std::max(1.0, (bounds.height - 15.0) * 0.5);
    // The declaration lays the parts out left to right and mirrors them for
    // a radio button that resolves right to left: the well, its mark and
    // the content face, putting the disc at the right (Windows Forms'
    // CheckAlign follows RightToLeft). The unmirrored well sizes the lens's
    // corners.
    const Rect laid_box{1.0, top, indicator_width, 15.0};
    const Rect box = declared.well.bounds;
    const AnatomyStateSet states = anatomy_states();
    stxlib::Optional<Color> ground{};
    stxlib::Optional<Color> ink{};
    if (has_style_override()) {
        const BasicControlStyle& colors = style();
        ground.set(colors.paper);
        ink.set(colors.text);
    }
    std::shared_ptr<const engine_light::LightPlanes> jewel = lamp ? lamp_bake() : nullptr;
    // The jewel is the whole lamp: no bezel and no lens with it. (Where its
    // composite cannot be made the part's recipe stands in, lit or dark by
    // its family.)
    const bool jewel_drawn = jewel != nullptr;
    if (jewel) {
        PartPaint lamp_well;
        lamp_well.family = checked_ ? ControlVisualRole::progress : ControlVisualRole::panel;
        lamp_well.role = PartRole::well;
        lamp_well.bounds = box;
        lamp_well.states = declared.well.drawn_state_set();
        lamp_well.key.set(PartKey{"well", {}, {}});
        // The bake is achromatic: the option's colour tints the glass and
        // drives the lamp at run time (owner, 2026-11-22).
        const Color* chosen = lamp_color.read().value();
        const engine_light::LampColour colour =
            chosen != nullptr ? engine_light::lamp_colour_from_srgb(*chosen) : radio_lamp_colour;
        engine_light::LightComposite settings{};
        settings.shape = engine_light::LightShape::jewel;
        settings.filter = engine_light::jewel_filter(colour);
        const double power = checked_ ? engine_light::jewel_lamp_power : 0.0;
        lamp_well.light_planes.set(PartLightPlanes{.planes = std::move(jewel),
                                                   .drive = engine_light::LampDrive{colour, power},
                                                   .settings = settings});
        paint_part(painter, *this, lamp_well);
    }
    PartPaint well;
    well.family = lamp ? ControlVisualRole::panel : ControlVisualRole::choice;
    well.role = PartRole::well;
    well.bounds = box;
    well.states = declared.well.drawn_state_set();
    well.corner_radius.set(7.5);
    well.authored_background = ground;
    well.key.set(PartKey{"well", {}, {}});
    if (!jewel_drawn) {
        paint_part(painter, *this, well);
    }
    if (lamp && !jewel_drawn) {
        const Rect laid_lens = lamp_lens(laid_box);
        PartPaint lens;
        lens.family = checked_ ? ControlVisualRole::progress : ControlVisualRole::choice;
        lens.role = PartRole::indicator;
        lens.states = declared.indicator.drawn_state_set();
        lens.bounds = declared.indicator.bounds;
        lens.corner_radius.set(laid_lens.width * 0.5);
        // The lit lens keeps its own record, so the dark lens's stays.
        if (checked_) {
            lens.key.set(PartKey{"indicator", "lit", {}});
        } else {
            lens.key.set(PartKey{"indicator", {}, {}});
        }
        paint_part(painter, *this, lens);
    } else if (!lamp && (toggle || checked_)) {
        PartPaint indicator;
        indicator.family = ControlVisualRole::choice;
        indicator.role = PartRole::indicator;
        indicator.states = declared.indicator.drawn_state_set();
        indicator.authored_foreground = ink;
        indicator.key.set(PartKey{"indicator", {}, {}});
        indicator.mark = toggle ? PartMark::toggle_knob : PartMark::radio_dot;
        indicator.bounds = declared.indicator.bounds;
        paint_part(painter, *this, indicator);
    }
    ButtonContentInk content_ink;
    content_ink.family = ControlVisualRole::choice;
    content_ink.states = states;
    content_ink.authored = ink;
    paint_button_content(painter, declared.icon, declared.label, display_text(), content_ink, checked_);
    PartPaint focus;
    focus.family = ControlVisualRole::choice;
    focus.role = PartRole::focus;
    focus.bounds = declared.focus.bounds;
    focus.states = declared.focus.drawn_state_set();
    focus.key.set(PartKey{"focus", {}, {}});
    paint_part(painter, *this, focus);
}

Insets RadioButton::visual_outsets() const noexcept {
    const ControlVisualContext context = visual_context({.hovered = hovered_visual(), .pressed = pressed_visual(), .selected = checked_, .focused = focus_cue_visible()});
    // The control's box encloses the glyph's (surface_material_painting.hpp).
    const Rect arranged = committed_arranged_bounds();
    return surface_material_visual_outsets(
        product::floor_recipe(*this, ControlVisualRole::choice, context).material,
        Size{arranged.width, arranged.height});
}

void RadioButton::on_activate() {
    if (auto_check.read() && !checked_) {
        checked = true;
        if (!is_alive()) {
            return;
        }
    }
    ButtonBase::on_activate();
}

SemanticDescriptor RadioButton::semantic_descriptor() const {
    SemanticDescriptor descriptor = ButtonBase::semantic_descriptor();
    descriptor.role = SemanticRole::radio_button;
    descriptor.value = checked_ ? "selected" : "not selected";
    if (checked_) {
        descriptor.states |= SemanticState::checked;
        descriptor.states |= SemanticState::selected;
    }
    return descriptor;
}

namespace {

// The events RadioButton adds to those of ButtonBase, in declaration order.
constexpr stx::Array<InteractionDeclaration, 1> radio_button_interactions{{
    {.name = "checked_changed", .payload = "bool", .mutable_payload = false},
}};

} // namespace

void RadioButton::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    ButtonBase::append_interactions(interactions);
    interactions.insert(interactions.end(), radio_button_interactions.begin(), radio_button_interactions.end());
}

// property_codemod begin RadioButton (tools/property_families/radio_button.json; generated, do not edit)

namespace {

constexpr PropertySpec radio_button_checked_spec{
    .name = "checked",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether the radio button is selected within its group.",
    .default_value = PropertyDefault::boolean(false),
    .effects = Dirty::paint | Dirty::semantics,
    .operations = {true, true, false, true},
    .assignable_member = true,
};

constexpr PropertySpec radio_button_group_name_spec{
    .name = "group_name",
    .kind = BindingValueKind::text,
    .category = "Behavior",
    .description = "The exclusion group among the parent's radio buttons; empty is the parent's own group.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec radio_button_indicator_style_spec{
    .name = "indicator_style",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "How the choice mark draws: classic, modern, toggle or lamp.",
    .default_value = PropertyDefault::enumerator("indicator_style", "classic", 0),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .enumeration = button_base_detail::choice_indicator_style_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec radio_button_lamp_color_spec{
    .name = "lamp_color",
    .kind = BindingValueKind::color,
    .category = "Appearance",
    .description = "The color the lamp look's jewel lights in.",
    .default_value = PropertyDefault::null(),
    .effects = Dirty::paint,
    .nullable = true,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, RadioButton::radio_button_property_count>& RadioButton::radio_button_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 4U> own{{
        {"checked", &describe_property<radio_button_checked_spec>,
         &read_cell_entry<RadioButton, decltype(&RadioButton::checked), &RadioButton::checked>,
         &write_cell_entry<RadioButton, decltype(&RadioButton::checked), &RadioButton::checked>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<RadioButton, decltype(&RadioButton::checked_changed_), &RadioButton::checked_changed_>},
        {"group_name", &describe_property<radio_button_group_name_spec>,
         &read_cell_entry<RadioButton, decltype(&RadioButton::group_name), &RadioButton::group_name>,
         &write_cell_entry<RadioButton, decltype(&RadioButton::group_name), &RadioButton::group_name>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"indicator_style", &describe_property<radio_button_indicator_style_spec>,
         &read_cell_entry<RadioButton, decltype(&RadioButton::indicator_style), &RadioButton::indicator_style>,
         &write_cell_entry<RadioButton, decltype(&RadioButton::indicator_style), &RadioButton::indicator_style>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"lamp_color", &describe_property<radio_button_lamp_color_spec>,
         &read_cell_entry<RadioButton, decltype(&RadioButton::lamp_color), &RadioButton::lamp_color>,
         &write_cell_entry<RadioButton, decltype(&RadioButton::lamp_color), &RadioButton::lamp_color>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "RadioButton's property table names a property twice");
    static const std::array<PropertyEntry, radio_button_property_count> entries =
        join_property_tables(ButtonBase::button_base_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> RadioButton::property_table() const noexcept {
    const std::array<PropertyEntry, radio_button_property_count>& entries = radio_button_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void RadioButton::on_checked_changed() {
    publish_change(checked_changed_, checked.read());
}

void RadioButton::prepare_write(const decltype(auto_check)&, bool&) {
    require_mutable();
}

void RadioButton::written(const decltype(auto_check)&) {
    invalidate(Dirty::semantics);
}

void RadioButton::prepare_write(const decltype(indicator_style)&, ChoiceIndicatorStyle& incoming) {
    require_mutable();
    if (static_cast<std::uint8_t>(incoming) > static_cast<std::uint8_t>(ChoiceIndicatorStyle::lamp)) {
        throw std::invalid_argument("RadioButton indicator style is invalid");
    }
}

void RadioButton::written(const decltype(indicator_style)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void RadioButton::prepare_write(const decltype(lamp_color)&, stxlib::Optional<Color>&) {
    require_mutable();
}

void RadioButton::written(const decltype(lamp_color)&) {
    invalidate(Dirty::paint);
}

// property_codemod end RadioButton

} // namespace gui_forms
