#include "../../../core/collections/array.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "../../../core/failure/proven_calls.hpp"
#include "gui_forms/controls/color_value_editor.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/detail/weak_member_callback.hpp"
#include "../panel_anatomy.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/layout/types/layout_types.hpp"
#include "color_value_editor_ic_checks.hpp"
#include "../../../core/binding/property_table/local_entries.hpp"

#include <stxlib/optional.hpp>
#include <array>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace ic = detail::ic::color_value_editor;

ColorValueEditor::ColorValueEditor(StableId stable_id, Color initial_value)
    : Panel(std::move(stable_id)), value_(initial_value) {
    set_paint_plane(PaintPlane::control);
    border_style = BorderStyle::none;
    paint_declared_parts(typeid(ColorValueEditor));
    // Its routine reads its published states, its value and the built-in
    // scroll bars, whose hover changes with paint marks.
    follow_framework_states(typeid(ColorValueEditor));
}

void ColorValueEditor::initialize_control_tree() {
    if (editor_) {
        return;
    }
    editor_ = make_control<TextBox>(
        StableId(std::string(stable_id().value()) + ".text"),
        format_value(value_));
    (*editor_).font = FontSpec{FontRole::monospace, 9.5, 400, false};
    // The field is a control of its own in the tree: it needs its own name.
    (*editor_).accessible_name = "Colour value";
    // Enter commits the text (commit_text) and Escape restores the value
    // (cancel); neither goes further.
    (*editor_).accepts_enter = true;
    (*editor_).accepts_escape = true;
    add_child(editor_);
    const std::weak_ptr<ColorValueEditor> weak =
        std::static_pointer_cast<ColorValueEditor>(shared_from_this());
    committed_ = (*editor_).committed().subscribe(
        *this, detail::WeakMemberCallback<
            void (ColorValueEditor::*)(const std::string&)>(
                weak, &ColorValueEditor::commit_text));
    cancelled_ = (*editor_).cancelled().subscribe(
        *this, detail::WeakMemberCallback<void (ColorValueEditor::*)()>(
            weak, &ColorValueEditor::cancel));
}

std::string ColorValueEditor::format_value(Color colour) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string result{"#00000000"};
    const std::uint8_t channels[]{colour.red, colour.green, colour.blue, colour.alpha};
    for (std::size_t index = 0U; index < 4U; ++index) {
        result[1U + index * 2U] = digits[channels[index] >> 4U];
        result[2U + index * 2U] = digits[channels[index] & 0x0fU];
    }
    return result;
}

stxlib::Optional<Color> ColorValueEditor::parse_value(std::string_view text) {
    const std::string_view::size_type first =
        text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return stxlib::Optional<Color>::none();
    }
    const std::string_view::size_type last =
        text.find_last_not_of(" \t\r\n");
    text = text_slice(text, first, last - first + 1U);
    if ((text.size() != 7U && text.size() != 9U) || text.front() != '#') {
        return stxlib::Optional<Color>::none();
    }
    std::uint8_t channels[4]{0U, 0U, 0U, 255U};
    const std::size_t count = text.size() == 9U ? 4U : 3U;
    for (std::size_t index = 0U; index < count; ++index) {
        const stxlib::Optional<std::uint8_t> high =
            parse_nibble(text[1U + index * 2U]);
        const stxlib::Optional<std::uint8_t> low =
            parse_nibble(text[2U + index * 2U]);
        if (high.absent() || low.absent()) {
            return stxlib::Optional<Color>::none();
        }
        channels[index] = static_cast<std::uint8_t>(((*high.value()) << 4U) | (*low.value()));
    }
    const Color parsed = Color::rgba(channels[0], channels[1], channels[2], channels[3]);
    return stxlib::Optional<Color>::of(parsed);
}

stxlib::Optional<std::uint8_t> ColorValueEditor::parse_nibble(
    char digit) noexcept {
    if (digit >= '0' && digit <= '9') {
        return stxlib::Optional<std::uint8_t>::of(static_cast<std::uint8_t>(digit - '0'));
    }
    if (digit >= 'a' && digit <= 'f') {
        return stxlib::Optional<std::uint8_t>::of(static_cast<std::uint8_t>(digit - 'a' + 10));
    }
    if (digit >= 'A' && digit <= 'F') {
        return stxlib::Optional<std::uint8_t>::of(static_cast<std::uint8_t>(digit - 'A' + 10));
    }
    return {};
}

void ColorValueEditor::commit_text(const std::string& text) {
    commit(text);
}

Color ColorValueEditor::read_view(const decltype(value)&) const {
    return value_;
}

// An equal write still restores the text and the normal status.
void ColorValueEditor::write_view(const decltype(value)&, Color incoming) {
    require_mutable();
    if (value_ == incoming) {
        if (editor_ && (*editor_).text.read() != format_value(incoming)) {
            synchronizing_ = true;
            (*editor_).text = format_value(incoming);
            synchronizing_ = false;
        }
        if (editor_) {
            (*editor_).set_visual_status(ControlVisualStatus::normal);
        }
        set_visual_status(ControlVisualStatus::normal);
        invalidate(Dirty::paint | Dirty::semantics);
        return;
    }
    value_ = incoming;
    if (editor_) {
        synchronizing_ = true;
        (*editor_).text = format_value(value_);
        (*editor_).set_visual_status(ControlVisualStatus::normal);
        synchronizing_ = false;
    }
    set_visual_status(ControlVisualStatus::normal);
    invalidate(Dirty::paint | Dirty::semantics);
}

void ColorValueEditor::commit(std::string_view text) {
    if (synchronizing_) {
        return;
    }
    const stxlib::Optional<Color> parsed = parse_value(text);
    if (parsed.absent()) {
        set_visual_status(ControlVisualStatus::invalid);
        if (editor_) {
            (*editor_).set_visual_status(ControlVisualStatus::invalid);
        }
        const PropertyEditorInputError failure{
            std::string(text), "Color must be #RRGGBB or #RRGGBBAA"};
        gui_forms::detail::call_out_last(edit_failed_, failure);
        return;
    }
    accept_colour(*parsed.value());
}

void ColorValueEditor::accept_colour(Color incoming) {
    const bool changed = incoming != value_;
    value_ = incoming;
    set_visual_status(ControlVisualStatus::normal);
    if (editor_) {
        synchronizing_ = true;
        (*editor_).text = format_value(value_);
        (*editor_).set_visual_status(ControlVisualStatus::normal);
        synchronizing_ = false;
    }
    if (presentation_.is_shown() && picker_ && (*picker_).value.read() != value_) {
        synchronizing_ = true;
        (*picker_).value = value_;
        synchronizing_ = false;
    }
    invalidate(Dirty::paint | Dirty::semantics);
    if (changed) {
        publish_change(value_changed_, value_);
    }
}

// -- drop-down picker -----------------------------------------------------------

Rect ColorValueEditor::swatch_bounds() const noexcept {
    const Rect bounds = local_bounds();
    const double swatch_extent = std::min(swatch_width.read(), bounds.width);
    const Rect swatch{2.0, 2.0, std::max(0.0, swatch_extent - 5.0), std::max(0.0, bounds.height - 4.0)};
    return swatch;
}

bool ColorValueEditor::open_picker() {
    require_mutable();
    Window* const window = attached_window();
    if (!presentation_.is_closed() || window == nullptr || !effectively_enabled()) {
        return false;
    }
    const Control::Ptr self = shared_from_this();
    AnchoredOverlayPlacement placement;
    placement.horizontal_alignment = OverlayHorizontalAlignment::start;
    placement.vertical_preference = OverlayVerticalPreference::below;
    placement.gap = 1.0;
    placement.preferred_size = Size{220.0, 180.0};
    if (!picker_) {
        const std::string prefix(stable_id().value());
        picker_ = make_control<ColorPicker>(StableId(prefix + ".picker"), value_);
        layer_ = make_control<AnchoredOverlayLayer>(StableId(prefix + ".picker.layer"), self, placement);
        (*layer_).set_content(picker_);
        picker_changed_ = (*picker_).value_changed().subscribe(
            Delegate<Color>::bind<ColorValueEditor, &ColorValueEditor::on_picker_changed>(*this));
        layer_dismissed_ = (*layer_).dismiss_requested().subscribe(
            Delegate<OverlayDismissReason>::bind<ColorValueEditor, &ColorValueEditor::on_layer_dismissed>(*this));
    }
    (*layer_).placement = placement;
    (*picker_).accessible_name = accessible_name.read();
    synchronizing_ = true;
    (*picker_).value = value_;
    synchronizing_ = false;
    const Size client = (*window).client_size();
    (*layer_).set_requested_bounds({0.0, 0.0, client.width, client.height});
    AnchoredOpening opening{};
    opening.lease.overlay = (*window).open_overlay(self, layer_, OverlayOptions{.transient = true});
    if (Event<>* closed = opening.lease.overlay.closed_event()) {
        opening.lease.overlay_closed =
            (*closed).subscribe(*this, Delegate<>::bind<ColorValueEditor, &ColorValueEditor::on_overlay_revoked>(*this));
    }
    presentation_ = AnchoredPresentation::opening(std::move(opening));
    // Beginning the scope runs focus and validation handlers; one may close
    // the picker, and then the scope begun here is ended here. A refused
    // scope (state hunt N3: a containing scope, the nesting limit) closes
    // the picker again before the refusal leaves, so a failed open leaves
    // nothing shown.
    FocusScopeId started{};
    try {
        started = (*window).begin_focus_scope(layer_, picker_);
    } catch (...) {
        close_picker();
        throw;
    }
    if (!presentation_.settle_open()) {
        Window* const still = attached_window();
        if (started && still != nullptr) {
            static_cast<void>((*still).end_focus_scope(started));
        }
        return true;
    }
    (*presentation_.open_state()).lease.scope = started;
    invalidate(Dirty::semantics);
    invalidate_states();
    return true;
}

void ColorValueEditor::close_picker() noexcept {
    // Closing from here on: a handler the steps run can neither close nor
    // open the picker again until it is closed.
    if (!presentation_.begin_closing()) {
        return;
    }
    OverlayLease& closing = (*presentation_.closing_state()).lease;
    Window* const window = attached_window();
    if (window != nullptr && closing.scope) {
        try {
            static_cast<void>((*window).end_focus_scope(closing.scope));
        } catch (...) {
        }
    }
    closing.scope = {};
    closing.overlay_closed.disconnect();
    closing.overlay.disconnect();
    presentation_.finish_closing();
    if (!is_alive()) {
        return;
    }
    try {
        invalidate(Dirty::semantics);
        invalidate_states();
    } catch (...) {
    }
}

void ColorValueEditor::on_picker_changed(Color colour) {
    if (synchronizing_ || !presentation_.is_shown()) {
        return;
    }
    accept_colour(colour);
}

void ColorValueEditor::on_layer_dismissed(OverlayDismissReason) {
    close_picker();
}

// The window closed the overlay (it closed, or the editor left it): the
// lease and scope are gone with it.
void ColorValueEditor::on_overlay_revoked() {
    if (!presentation_.is_shown()) {
        return;
    }
    presentation_.finish_closing();
    invalidate(Dirty::semantics);
    invalidate_states();
}

void ColorValueEditor::on_mouse_down(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary && swatch_bounds().contains(arguments.location)) {
        if (presentation_.is_shown()) {
            close_picker();
        } else {
            static_cast<void>(open_picker());
        }
        arguments.handled = true;
    }
    Panel::on_mouse_down(arguments);
}

void ColorValueEditor::on_key_down(KeyEventArgs& arguments) {
    Panel::on_key_down(arguments);
    if (arguments.handled) {
        return;
    }
    const bool alt_down = arguments.physical_key == PhysicalKey::down && has_modifier(arguments.modifiers, Modifier::alt);
    if (!alt_down && arguments.physical_key != PhysicalKey::f4) {
        return;
    }
    if (open_picker()) {
        arguments.handled = true;
    }
}

void ColorValueEditor::cancel() {
    if (!editor_) {
        return;
    }
    synchronizing_ = true;
    (*editor_).text = format_value(value_);
    (*editor_).set_visual_status(ControlVisualStatus::normal);
    synchronizing_ = false;
    set_visual_status(ControlVisualStatus::normal);
    invalidate(Dirty::paint | Dirty::semantics);
}

Size ColorValueEditor::measure(Size available) {
    const double height = 28.0 * effective_text_scale();
    // Offered no width: the swatch and its editor's natural width.
    double natural = swatch_width.read();
    if (unconstrained_extent(available.width) && editor_) {
        const Size editor = (*editor_).get_preferred_size({0.0, height});
        natural += offered_or_natural(editor.width, 0.0);
    }
    const Size desired{std::max(0.0, offered_or_natural(available.width, natural)), height};
    return desired;
}

void ColorValueEditor::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    const double swatch = std::min(
        swatch_width.read(), std::max(0.0, final_bounds.width));
    if (editor_) {
        set_child_layout(editor_, {swatch, 0.0,
            std::max(0.0, final_bounds.width - swatch), final_bounds.height});
    }
}

// The swatch is the value's colour as content (owner decision W-7) over a
// checkerboard that shows its transparency, inside a well that frames it.
// The checkerboard's squares are content colours too: they are the
// backdrop the value is judged against, the same in every theme.
void ColorValueEditor::on_paint(Painter& painter, Rect) {
    const ColorValueEditor::Parts declared = parts();
    const Rect swatch = declared.swatch.bounds;
    const AnatomyStateSet states = anatomy_states();
    PartPaint well;
    well.family = ControlVisualRole::editor;
    well.role = PartRole::well;
    well.states = declared.swatch.drawn_state_set();
    well.bounds = swatch;
    well.corner_radius.set(0.0);
    well.key.set(PartKey{"swatch", {}, {}});
    paint_part(painter, *this, well);
    const Rect inside{swatch.x + 1.0, swatch.y + 1.0, std::max(0.0, swatch.width - 2.0),
                      std::max(0.0, swatch.height - 2.0)};
    const double half_width = inside.width * 0.5;
    const double half_height = inside.height * 0.5;
    const Color light = Color::rgba(232, 232, 232);
    const Color dark = Color::rgba(178, 178, 178);
    const stx::Array<Rect, 4> squares{{
        {inside.x, inside.y, half_width, half_height},
        {inside.x + half_width, inside.y, half_width, half_height},
        {inside.x, inside.y + half_height, half_width, half_height},
        {inside.x + half_width, inside.y + half_height, half_width, half_height},
    }};
    const std::array<Color, 4> shades{{light, dark, dark, light}};
    PartPaint fill;
    fill.family = ControlVisualRole::editor;
    fill.role = PartRole::fill;
    fill.states = states;
    // The checker squares and the value fill are no anatomy part: keyed
    // outside the anatomy, so that the checked comparison passes them by.
    std::size_t next_squares_position = 0;
    for (const Rect& squares_item : squares.view()) {
        const std::size_t index = next_squares_position;
        ++next_squares_position;
        fill.bounds = squares_item;
        fill.content_color.set(shades[index]);
        fill.key.set(PartKey{"checker", {}, stxlib::Optional<std::size_t>::of(index)});
        paint_part(painter, *this, fill);
    }
    fill.bounds = inside;
    fill.content_color.set(value_);
    fill.key.set(PartKey{"value_fill", {}, {}});
    paint_part(painter, *this, fill);
}

SemanticDescriptor ColorValueEditor::semantic_descriptor() const {
    SemanticDescriptor result;
    result.role = SemanticRole::group;
    result.name = accessible_name.read();
    result.value = format_value(value_);
    result.description = accessible_description.read();
    result.exposed = true;
    if (visual_status() == ControlVisualStatus::invalid) {
        result.states |= SemanticState::invalid;
    }
    return result;
}

void ColorValueEditor::on_dispose() noexcept {
    close_picker();
    picker_changed_.disconnect();
    layer_dismissed_.disconnect();
    picker_.reset();
    layer_.reset();
    committed_.disconnect();
    cancelled_.disconnect();
    editor_.reset();
    Control::on_dispose();
}

namespace {

constexpr stx::Array<PartField<ColorValueEditor::Parts>, 2> color_value_editor_extra_part_fields{{
    {.declaration = {.name = "swatch", .role = PartRole::chip, .composed_from = {}, .states = {}},
     .member = &ColorValueEditor::Parts::swatch},
    {.declaration = {.name = "field", .role = PartRole::well, .composed_from = "text_box", .states = {}},
     .member = &ColorValueEditor::Parts::field},
}};

constexpr stx::Array<StateField<ColorValueEditor::States>, 9> color_value_editor_state_fields{{
    {.state = AnatomyState::normal, .member = &ColorValueEditor::States::normal},
    {.state = AnatomyState::pressed, .member = &ColorValueEditor::States::pressed},
    {.state = AnatomyState::captured, .member = &ColorValueEditor::States::captured},
    {.state = AnatomyState::enabled, .member = &ColorValueEditor::States::enabled},
    {.state = AnatomyState::disabled, .member = &ColorValueEditor::States::disabled},
    {.state = AnatomyState::focused, .member = &ColorValueEditor::States::focused},
    {.state = AnatomyState::focus_visible, .member = &ColorValueEditor::States::focus_visible},
    {.state = AnatomyState::invalid, .member = &ColorValueEditor::States::invalid},
    {.state = AnatomyState::pending, .member = &ColorValueEditor::States::pending},
}};

constexpr stx::Array<PartDeclaration, scrollable_detail::part_count + 2>
    color_value_editor_parts = joined_declarations(scrollable_detail::parts,
                                         part_declarations(color_value_editor_extra_part_fields));
constexpr stx::Array<AnatomyState, 9> color_value_editor_states =
    state_declarations(color_value_editor_state_fields);

constexpr ControlAnatomy color_value_editor_anatomy{
    .control_id = "color_value_editor",
    .parts = color_value_editor_parts,
    .states = color_value_editor_states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& ColorValueEditor::anatomy() const noexcept {
    return color_value_editor_anatomy;
}

void ColorValueEditor::publish_part_geometry(std::span<PartGeometry> geometry) const {

    const Rect swatch = swatch_bounds();
    Parts record;
    record.scrollable = scrollable_parts();
    record.swatch = PartGeometry::from_bounds(swatch);
    if (editor_) {
        record.field = PartGeometry::from_bounds((*editor_).committed_arranged_bounds());
    }
    // The swatch's well is drawn with the control's states.
    record.swatch.drawn_states.set(anatomy_states());
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), color_value_editor_extra_part_fields, record, geometry);
}

ColorValueEditor::Parts ColorValueEditor::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(),
               record.scrollable);
    read_parts(anatomy(), color_value_editor_extra_part_fields, published.parts(), record);
    return record;
}

AnatomyStateSet ColorValueEditor::anatomy_states() const {
    AnatomyStateSet states = ScrollableControl::anatomy_states();
    if (visual_status() == ControlVisualStatus::invalid) {
        states.insert(AnatomyState::invalid);
    } else if (visual_status() == ControlVisualStatus::pending) {
        states.insert(AnatomyState::pending);
    }
    return states;
}

ColorValueEditor::States ColorValueEditor::states() const {
    States record;
    read_states(color_value_editor_state_fields, anatomy_states(), record);
    return record;
}

namespace {

// The events ColorValueEditor adds to those of Panel, in declaration order.
constexpr stx::Array<InteractionDeclaration, 2> color_value_editor_interactions{{
    {.name = "value_changed", .payload = "Color", .mutable_payload = false},
    {.name = "edit_failed", .payload = "PropertyEditorInputError", .mutable_payload = false},
}};

} // namespace

void ColorValueEditor::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), color_value_editor_interactions.begin(), color_value_editor_interactions.end());
}

// property_codemod begin ColorValueEditor (tools/property_families/color_value_editor.json; generated, do not edit)

namespace {

constexpr PropertySpec color_value_editor_value_spec{
    .name = "value",
    .kind = BindingValueKind::color,
    .category = "Data",
    .description = "The edited color.",
    .default_value = PropertyDefault::color(Color::rgba(0, 0, 0)),
    .effects = Dirty::paint | Dirty::semantics,
    .operations = {true, true, false, true},
    .content_value = true,
    .assignable_member = true,
    .binding_direction = PropertyBindingDirection::two_way,
};

} // namespace

const std::array<PropertyEntry, ColorValueEditor::color_value_editor_property_count>& ColorValueEditor::color_value_editor_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 1U> own{{
        {"value", &describe_property<color_value_editor_value_spec>,
         &read_cell_entry<ColorValueEditor, decltype(&ColorValueEditor::value), &ColorValueEditor::value>,
         &write_cell_entry<ColorValueEditor, decltype(&ColorValueEditor::value), &ColorValueEditor::value>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<ColorValueEditor, decltype(&ColorValueEditor::value_changed_), &ColorValueEditor::value_changed_>},
    }};
    static_assert(property_names_distinct(own), "ColorValueEditor's property table names a property twice");
    static const std::array<PropertyEntry, color_value_editor_property_count> entries =
        join_property_tables(Panel::panel_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> ColorValueEditor::property_table() const noexcept {
    const std::array<PropertyEntry, color_value_editor_property_count>& entries = color_value_editor_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void ColorValueEditor::prepare_write(const decltype(swatch_width)&, double& incoming) {
    require_mutable();
    if (!ic::admits_swatch_width(incoming)) {
        throw std::invalid_argument("color editor swatch width must be within [12, 96]");
    }
}

void ColorValueEditor::written(const decltype(swatch_width)&) {
    invalidate(Dirty::layout | Dirty::paint | Dirty::hit_test);
}

// property_codemod end ColorValueEditor

} // namespace gui_forms
