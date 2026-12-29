#include "../../core/binding/property_table/local_entries.hpp"
#include "../../core/collections/array.hpp"
#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/label.hpp"
#include "gui_forms/binding/property_spec/property_spec.hpp"
#include "horizontal_alignment_property.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "../basic/basic_control_rendering.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../platform/stxlib_bridge.hpp"
#include "label_ic_checks.hpp"
#include "gui_forms/control/product/resolved_product.hpp"
#include "../../core/types/painter/text_turn.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>
#include <typeinfo>

namespace gui_forms {
namespace ic = detail::ic::label;
namespace {
// The label's text insets (audit F6), named once for measure, layout and
// paint. Logical units.
// The text sits this far inside the left and right edges.
constexpr double horizontal_inset = 2.0;
// Both horizontal insets: the width measure adds and wrapping subtracts.
constexpr double horizontal_insets = 2.0 * horizontal_inset;
// The text block sits at least this far inside the top and bottom edges.
constexpr double vertical_inset = 1.0;
// The height the measure adds around the text block.
constexpr double vertical_allowance = 4.0;

// These resolvers borrow their host only for the synchronous label_lines call.
struct LabelWidth final {
    const Label& label;
    FontSpec font{};
    double operator()(const std::string_view value) const {
        const TextExtent extent = label.measure_text_extent_utf8(value, font);
        return extent.logical_size.width;
    }
};

struct PainterLabelWidth final {
    Painter& painter;
    FontSpec font{};
    double operator()(const std::string_view value) const {
        const TextExtent extent = painter.measure_text_extent_utf8(value, font);
        return extent.logical_size.width;
    }
};
constexpr stx::Array<PropertyEnumChoiceSpec, 3U> vertical_alignment_enum_choices{{{"start", 0}, {"center", 1}, {"end", 2}}};
constexpr PropertyEnumerationSpec vertical_alignment_enum_spec{"vertical_alignment", vertical_alignment_enum_choices, false};
constexpr PropertyEnumerationSource vertical_alignment_enum = &property_enumeration<vertical_alignment_enum_spec>;

constexpr stx::Array<PropertyEnumChoiceSpec, 2U> text_wrapping_enum_choices{{{"no_wrap", 0}, {"word", 1}}};
constexpr PropertyEnumerationSpec text_wrapping_enum_spec{"text_wrapping", text_wrapping_enum_choices, false};
constexpr PropertyEnumerationSource text_wrapping_enum = &property_enumeration<text_wrapping_enum_spec>;

// Label's fore_color entry (it replaces Control's in Label's table): the
// resolved text colour, as Label's registration described it before M-S.
constexpr PropertySpec label_fore_color_spec{
    .name = "fore_color",
    .kind = BindingValueKind::color,
    .category = "Appearance",
    .description = "Effective text color; reset resumes inherited theme color.",
    .effects = Dirty::paint | Dirty::semantics,
    .operations = {true, true, true, false},
    .bindable = false,
};

} // namespace

namespace {

constexpr stx::Array<PropertyEnumChoiceSpec, 3U> horizontal_alignment_enum_choices{{
    {"start", 0}, {"center", 1}, {"end", 2},
}};
constexpr PropertyEnumerationSpec horizontal_alignment_enum_spec{
    "horizontal_alignment", horizontal_alignment_enum_choices, false};

} // namespace

std::shared_ptr<const PropertyEnumDescriptor> label_detail::horizontal_alignment_enum() {
    std::shared_ptr<const PropertyEnumDescriptor> held = property_enumeration<horizontal_alignment_enum_spec>();
    return held;
}

Label::Label(StableId stable_id, std::string initial_text) : Control(std::move(stable_id)) {
    follow_framework_states(typeid(Label));
    paint_declared_parts(typeid(Label));
    text = std::move(initial_text);
}

FontSpec Label::layout_font() const noexcept {
    const FontSpec font_used = text_font(resolved_font());
    return font_used;
}

FontSpec Label::resolved_font() const noexcept {
    const FontSpec* own = font.read().value();
    if (own != nullptr) {
        return *own;
    }
    const ThemeTypographyTokens& typography = product::typography(*this);
    switch (text_style_role.read()) {
    case TextStyleRole::body: return typography.field;
    case TextStyleRole::control: return typography.control;
    case TextStyleRole::caption: return typography.caption;
    case TextStyleRole::heading: return typography.heading;
    case TextStyleRole::title: return typography.title;
    case TextStyleRole::monospace: return typography.monospace;
    }
    return typography.field;
}

// The text colour paint_label_text draws: the authored fore_color, or the
// theme's text with the fields of the rules that select this label (its
// type, stable ID, classes and states) in place (G3).
Color Label::foreground() const {
    const Color* own = fore_color.read().value();
    if (own != nullptr) {
        return *own;
    }
    const ResolvedControlRecipe resolved =
        product::part_recipe(*this, ControlVisualRole::panel, visual_context());
    const Color theme_text = resolved.recipe().text;
    return theme_text;
}

BindingValue Label::font_property_value() const {
    const FontSpec resolved = resolved_font();
    return BindingValue{resolved};
}

void Label::reset_font() {
    font = stxlib::Optional<FontSpec>::none();
}

bool Label::font_serialized() const {
    const bool own = font.read().present();
    return own;
}

PropertyValueOrigin Label::font_property_origin() const noexcept {
    return font.read().present() ? PropertyValueOrigin::local : PropertyValueOrigin::inherited;
}

BindingValue Label::fore_color_property_value() const {
    const Color resolved = foreground();
    return BindingValue{resolved};
}

void Label::write_fore_color_property(const BindingValue& value) {
    fore_color = stxlib::Optional<Color>::of(std::get<Color>(value));
}

void Label::reset_fore_color_property() {
    fore_color = stxlib::Optional<Color>::none();
}

bool Label::fore_color_serialized() const {
    const bool own = fore_color.read().present();
    return own;
}

PropertyValueOrigin Label::fore_color_property_origin() const noexcept {
    return fore_color.read().present() ? PropertyValueOrigin::local : PropertyValueOrigin::inherited;
}

// Text only changes retained geometry when this label is content-sized.
// Fixed labels are a common high-rate telemetry surface; making every text
// update a measure request needlessly invalidates every layout ancestor.
void Label::prepare_write(const decltype(text)&, std::string&) {
    require_mutable();
}

void Label::written(const decltype(text)&) {
    const Rect requested = requested_bounds();
    Dirty effects = Dirty::paint | Dirty::semantics | Dirty::accessibility;
    if (auto_size.read() || requested.width <= 0.0 || requested.height <= 0.0) {
        effects |= Dirty::measure | Dirty::arrange;
    }
    invalidate(effects);
    on_text_changed();
}

// A present font must be valid; writing one records that code chose it,
// and clearing it lets the theme's typography return.
void Label::prepare_write(const decltype(font)&, stxlib::Optional<FontSpec>& incoming) {
    require_mutable();
    const FontSpec* face = incoming.value();
    if (face != nullptr && !valid_font_spec(*face)) {
        throw std::invalid_argument("Label font specification is invalid");
    }
    set_font_from_code(face != nullptr);
}

void Label::written(const decltype(font)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_font_changed();
}

void Label::prepare_write(const decltype(text_style_role)&, TextStyleRole& incoming) {
    require_mutable();
    switch (incoming) {
    case TextStyleRole::body:
    case TextStyleRole::control:
    case TextStyleRole::caption:
    case TextStyleRole::heading:
    case TextStyleRole::title:
    case TextStyleRole::monospace:
        return;
    default:
        throw std::invalid_argument("Label text style role is invalid");
    }
}

// The role chooses the font only while the label has none of its own.
void Label::written(const decltype(text_style_role)&) {
    if (font.read().absent()) {
        invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    } else {
        invalidate(Dirty::semantics);
    }
}

Size Label::measure(const Size available) {
    const Rect requested = requested_bounds();
    if (requested.width > 0.0 && requested.height > 0.0) {
        // Neither dimension depends on text. Painting still resolves wrapping
        // against the arranged width, with the current font and complete text.
        const Size measured{std::min(available.width, requested.width),
                            std::min(available.height, requested.height)};
        return measured;
    }
    const double wrap_width = requested.width > 0.0
        ? requested.width : available.width;
    const Size measured = measure_wrapped_text(std::max(0.0, wrap_width - horizontal_insets), available);
    return measured;
}

bool Label::sizes_unrequested_extents_from_content() const noexcept { return true; }

Size Label::measure_intrinsic(const LayoutConstraint& constraint) {
    const AvailableExtentKind kind = constraint.width.kind;
    const bool content_query = kind == AvailableExtentKind::min_content ||
                               kind == AvailableExtentKind::max_content;
    if (!content_query || requested_bounds().width > 0.0 ||
        text_wrapping.read() == TextWrapping::no_wrap) {
        const Size measured = Control::measure_intrinsic(constraint);
        return measured;
    }
    const Size available = measure_available_size(constraint);
    double content_width_limit = practical_unbounded_extent;
    if (kind == AvailableExtentKind::min_content) {
        const std::string shown = display_text();
        content_width_limit = widest_unbreakable_segment(shown, text_font(resolved_font()));
    }
    Size measured = measure_wrapped_text(content_width_limit, available);
    // A container that lays the label out at this width hands it back as a
    // definite width, and measure and paint wrap at that width less the
    // inset. Adding and then subtracting the inset can round below the
    // widest word, which would then break inside it; step up by the unit in
    // the last place until it cannot. One step corrects the rounding of one
    // addition; four bound the loop.
    if (kind == AvailableExtentKind::min_content) {
        for (std::int32_t step = 0; step < 4 && measured.width - horizontal_insets < content_width_limit; ++step) {
            measured.width = std::nextafter(measured.width, practical_unbounded_extent);
        }
    }
    if (constraint.height.kind == AvailableExtentKind::definite) {
        measured.height = constraint.height.extent.value();
    }
    return measured;
}

double Label::widest_unbreakable_segment(const std::string_view shown,
                                         const FontSpec face) const {
    // The same segments label_lines wraps between: runs of bytes that are
    // not ASCII whitespace. A newline is whitespace, so paragraphs need no
    // separate pass.
    double widest = 0.0;
    std::size_t cursor = 0U;
    while (cursor < shown.size()) {
        while (cursor < shown.size() &&
               is_wrap_space(shown[cursor])) {
            ++cursor;
        }
        std::size_t word_end = cursor;
        while (word_end < shown.size() &&
               !is_wrap_space(shown[word_end])) {
            ++word_end;
        }
        if (word_end > cursor) {
            const TextExtent word =
                measure_text_extent_utf8(shown.substr(cursor, word_end - cursor), face);
            widest = std::max(widest, word.logical_size.width);
        }
        cursor = word_end;
    }
    return widest;
}

Size Label::measure_wrapped_text(const double content_width_limit,
                                 const Size available) const {
    const Rect requested = requested_bounds();
    const std::string shown = display_text();
    const FontSpec face = text_font(resolved_font());
    const TextWidthResolver resolve{LabelWidth{*this, face}};
    std::vector<std::string> lines = label_lines(
        shown, face, content_width_limit, text_wrapping.read(), resolve, maximum_lines.read());
    double content_width{};
    double line_height{};
    for (const std::string& line : lines) {
        const TextExtent metrics = measure_text_extent_utf8(line, face);
        content_width = std::max(content_width, metrics.logical_size.width);
        line_height = std::max(
            line_height, std::max(face.size, metrics.logical_size.height) *
                             line_spacing.read());
    }
    if (line_height <= 0.0) {
        line_height = face.size * line_spacing.read();
    }
    const double preferred_width = requested.width > 0.0
        ? requested.width : content_width + horizontal_insets;
    const double preferred_height = requested.height > 0.0
        ? requested.height
        : static_cast<double>(lines.size()) * line_height + vertical_allowance;
    const Size measured{std::min(available.width, preferred_width),
                        std::min(available.height, preferred_height)};
    return measured;
}

std::string Label::display_text() const {
    std::string display = use_mnemonic.read()
        ? parse_mnemonic_text(text.read()).display_text : text.read();
    for (char& character : display) {
        if (text_case_transform.read() == TextCaseTransform::uppercase_ascii &&
            character >= 'a' && character <= 'z') {
            character = static_cast<char>(character - 'a' + 'A');
        } else if (text_case_transform.read() == TextCaseTransform::lowercase_ascii &&
                   character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return display;
}

Label::TextLayout Label::layout_label_text(const std::string_view shown,
                                           Painter* painter) const {
    const Rect arranged = committed_arranged_bounds();
    TextLayout layout = layout_label_text_in(shown, painter, Size{arranged.width, arranged.height});
    return layout;
}

stxlib::Optional<double> Label::first_baseline(const double width) {
    const std::string shown = display_text();
    if (shown.empty()) {
        return stxlib::Optional<double>::none();
    }
    const double height = measure_for_layout(width_given_query(width)).height;
    const TextLayout layout = layout_label_text_in(shown, nullptr, Size{width, height});
    if (layout.origins.empty()) {
        return stxlib::Optional<double>::none();
    }
    return stxlib::Optional<double>::of(layout.origins.front().y);
}

stxlib::Optional<double> Label::last_baseline(const double width) {
    const std::string shown = display_text();
    if (shown.empty()) {
        return stxlib::Optional<double>::none();
    }
    const double height = measure_for_layout(width_given_query(width)).height;
    const TextLayout layout = layout_label_text_in(shown, nullptr, Size{width, height});
    if (layout.origins.empty()) {
        return stxlib::Optional<double>::none();
    }
    return stxlib::Optional<double>::of(layout.origins.back().y);
}

Label::TextLayout Label::layout_label_text_in(const std::string_view shown, Painter* painter,
                                              const Size arranged) const {
    const FontSpec face = text_font(resolved_font());
    const TextWidthResolver resolve = painter != nullptr
        ? TextWidthResolver{PainterLabelWidth{*painter, face}}
        : TextWidthResolver{LabelWidth{*this, face}};
    TextLayout layout;
    layout.lines = label_lines(
        shown, face, std::max(0.0, arranged.width - horizontal_insets), text_wrapping.read(), resolve, maximum_lines.read());
    std::vector<TextExtent> metrics{};
    metrics.reserve(layout.lines.size());
    double line_height{};
    for (const std::string& line : layout.lines) {
        if (painter != nullptr) {
            metrics.push_back((*painter).measure_text_extent_utf8(line, face));
        } else {
            metrics.push_back(measure_text_extent_utf8(line, face));
        }
        line_height = std::max(
            line_height,
            std::max(face.size, metrics.back().logical_size.height) *
                line_spacing.read());
    }
    if (line_height <= 0.0) {
        line_height = face.size * line_spacing.read();
    }
    const double block_height = static_cast<double>(layout.lines.size()) * line_height;
    double top = vertical_inset;
    if (vertical_alignment.read() == VerticalAlignment::center) {
        top = std::max(vertical_inset, (arranged.height - block_height) * 0.5);
    } else if (vertical_alignment.read() == VerticalAlignment::end) {
        top = std::max(vertical_inset, arranged.height - block_height - vertical_inset);
    }
    layout.origins.reserve(layout.lines.size());
    layout.widths.reserve(layout.lines.size());
    double block_left = arranged.width;
    double block_right = 0.0;
    // Near is the right edge under RightToLeft (Windows Forms mirrors a
    // label's TextAlign).
    const HorizontalAlignment placed_alignment = directed_alignment(alignment.read(), effective_layout_direction());
    for (std::size_t index = 0; index < layout.lines.size(); ++index) {
        const double text_width = metrics[index].logical_size.width;
        double x = horizontal_inset;
        if (placed_alignment == HorizontalAlignment::center) {
            x = std::max(horizontal_inset, (arranged.width - text_width) * 0.5);
        } else if (placed_alignment == HorizontalAlignment::end) {
            x = std::max(horizontal_inset, arranged.width - text_width - horizontal_inset);
        }
        const double leading = std::max(
            0.0, line_height - metrics[index].logical_size.height);
        const double baseline = snap_text_baseline(
            top + leading * 0.5 + metrics[index].ascent +
                static_cast<double>(index) * line_height);
        layout.origins.push_back({x, baseline});
        layout.widths.push_back(text_width);
        block_left = std::min(block_left, x);
        block_right = std::max(block_right, x + text_width);
    }
    if (!layout.lines.empty() && block_right > block_left) {
        layout.block = {block_left, top, block_right - block_left, block_height};
    }
    return layout;
}

// Each line is a label part placed by its baseline, in the theme's text
// (disabled text while disabled) or the authored foreground (T4-1). A
// turned label (`rotation`) lays its lines out as an unturned one does and
// turns them together about the box's centre: each line's box is moved to
// where the turn takes its centre, and the part's turn (PartPaint::
// text_angle) turns the line about that centre, through the turn turned
// text is drawn with (detail::text_turn_entries), so the moved centre and
// the drawn run agree.
void Label::paint_label_text(Painter& painter, const std::string_view shown) const {
    const FontSpec face = text_font(resolved_font());
    const TextLayout layout = layout_label_text(shown, &painter);
    const double degrees = rotation.read();
    const bool turned = degrees != 0.0;
    const detail::TextTurnEntries turn = detail::text_turn_entries(degrees);
    const Rect box = client_rectangle();
    const Point centre{box.x + box.width * 0.5, box.y + box.height * 0.5};
    PartPaint line;
    line.family = ControlVisualRole::panel;
    line.role = PartRole::label;
    line.font = face;
    line.authored_foreground = fore_color.read();
    line.text_angle = degrees;
    for (std::size_t index = 0; index < layout.lines.size(); ++index) {
        line.text = lend_paint_text(layout.lines[index]);
        // Each laid line is a piece of the label part (its declared
        // rectangle is the block), told apart by its line.
        line.key.set(PartKey{"label", {}, stxlib::Optional<std::size_t>::of(index)});
        Point origin = layout.origins[index];
        if (turned) {
            // The line box paint_text_part_at makes: from the baseline
            // origin, the ascent above it and the line height down.
            const Size measured = painter.measure_text_utf8(layout.lines[index], face);
            const double line_height = std::max(measured.height, face.size * 1.2);
            const double ascent = std::max(face.size, line_height * 0.82);
            const double line_width = std::max(layout.widths[index], measured.width);
            const double offset_x = origin.x + line_width * 0.5 - centre.x;
            const double offset_y = origin.y - ascent + line_height * 0.5 - centre.y;
            const double moved_x = offset_x * turn.cosine + offset_y * turn.sine;
            const double moved_y = -offset_x * turn.sine + offset_y * turn.cosine;
            origin = Point{origin.x + moved_x - offset_x, origin.y + moved_y - offset_y};
            line.measured_text.set(measured);
        }
        paint_text_part_at(painter, *this, line, origin, layout.widths[index]);
    }
}

Insets Label::visual_outsets() const noexcept {
    Insets outsets = Control::visual_outsets();
    const double degrees = rotation.read();
    if (degrees == 0.0) {
        return outsets;
    }
    // The box turned about its centre: its bounding rectangle, through the
    // turn the text is drawn with; one unit more for the run's edge pixels.
    const detail::TextTurnEntries turn = detail::text_turn_entries(degrees);
    const Rect box = client_rectangle();
    const double turned_width = std::abs(box.width * turn.cosine) + std::abs(box.height * turn.sine);
    const double turned_height = std::abs(box.width * turn.sine) + std::abs(box.height * turn.cosine);
    const double across = std::max(0.0, (turned_width - box.width) * 0.5) + 1.0;
    const double down = std::max(0.0, (turned_height - box.height) * 0.5) + 1.0;
    outsets.left = std::max(outsets.left, across);
    outsets.right = std::max(outsets.right, across);
    outsets.top = std::max(outsets.top, down);
    outsets.bottom = std::max(outsets.bottom, down);
    return outsets;
}

namespace {

constexpr stx::Array<PartField<Label::Parts>, 2> label_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &Label::Parts::region},
    {.declaration = {.name = "label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &Label::Parts::label},
}};

constexpr stx::Array<PartDeclaration, 2> label_parts = part_declarations(label_part_fields);

constexpr stx::Array<AnatomyState, 5> label_states{
    AnatomyState::normal,
    AnatomyState::enabled,
    AnatomyState::disabled,
    AnatomyState::focused,
    AnatomyState::focus_visible,
};

constexpr ControlAnatomy label_anatomy{
    .control_id = "label",
    .parts = label_parts,
    .states = label_states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& Label::anatomy() const noexcept {
    return label_anatomy;
}

void Label::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const TextLayout layout = layout_label_text(display_text(), nullptr);
    Parts record;
    record.region = PartGeometry::from_bounds(client_rectangle());
    record.label = PartGeometry::from_bounds(layout.block);
    write_parts(anatomy(), label_part_fields, record, geometry);
}

Label::Parts Label::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), label_part_fields, published.parts(), record);
    return record;
}

void Label::on_paint(Painter& painter, Rect) {
    paint_label_text(painter, display_text());
}

bool Label::mnemonic_matches(char32_t character) const noexcept {
    return use_mnemonic.read() && is_mnemonic(character, text.read());
}

bool Label::process_mnemonic_self(char32_t character) {
    if (!mnemonic_matches(character)) {
        return false;
    }
    // The control it labels takes the focus (a pair's subject, gui-study
    // item 18); with none set, or one that cannot take it, the next Tab
    // stop after the label, as a Windows Forms label's mnemonic.
    const Control::Ptr labelled = labelled_control();
    SurfaceRoot* const root = attached_surface_root();
    if (labelled && (*labelled).is_alive() && root != nullptr && (*root).request_focus(labelled)) {
        return true;
    }
    static_cast<void>(focus_next_after_self());
    return true;
}

bool Label::hit_test_local(Point) const {
    return false;
}

void Label::set_labelled_control(const Control::Ptr& control) {
    if (control.get() == this) {
        throw std::invalid_argument("GUI.Forms Label cannot label itself");
    }
    if (labelled_control_.lock() == control) {
        return;
    }
    labelled_control_ = control;
    invalidate(Dirty::semantics);
}

Control::Ptr Label::labelled_control() const noexcept {
    Control::Ptr control = labelled_control_.lock();
    return control;
}

SemanticDescriptor Label::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::static_text;
    descriptor.name = accessible_name.read().empty()
        ? (use_mnemonic.read() ? parse_mnemonic_text(text.read()).display_text : text.read())
        : accessible_name.read();
    descriptor.description = accessible_description.read();
    // The mnemonic moves the focus to the next control; the label publishes
    // it, as a Win32 static control does.
    if (use_mnemonic.read()) {
        descriptor.access_key = mnemonic_access_key(text.read());
    }
    descriptor.exposed = !descriptor.name.empty();
    // The control it labels: the one set, else the one its mnemonic focuses.
    Control::Ptr labelled = labelled_control_.lock();
    if (!labelled && use_mnemonic.read() && descriptor.exposed) {
        labelled = focus_target_after_self();
    }
    // A mnemonic's focus target can be a part of a composite field (a
    // NumericUpDown's or a MaskedTextBox's inner editor) that publishes no
    // node: the relation names the control whose node stands for it, the
    // outermost ancestor that publishes no descendants, else the nearest
    // exposed one, and never one that holds this label.
    if (labelled && (*labelled).is_alive()) {
        Control::Ptr standing = (*labelled).semantic_descriptor().exposed ? labelled : Control::Ptr{};
        for (Control::Ptr owner = (*labelled).parent(); owner && !(*owner).contains(*this);
             owner = (*owner).parent()) {
            const SemanticDescriptor above = (*owner).semantic_descriptor();
            if (!standing && above.exposed) {
                standing = owner;
            }
            if (above.exposed && !above.include_descendants) {
                standing = owner;
            }
        }
        labelled = standing;
    }
    if (labelled && (*labelled).is_alive()) {
        descriptor.label_for.assign((*labelled).stable_id().value());
    }
    return descriptor;
}

namespace {

// The events Label adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 1> label_interactions{{
    {.name = "text_changed", .payload = "std::string", .mutable_payload = false},
}};

} // namespace

void Label::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), label_interactions.begin(), label_interactions.end());
}

// property_codemod begin Label (tools/property_families/label.json; generated, do not edit)

namespace {

constexpr PropertySpec label_text_spec{
    .name = "text",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "Text displayed by the label.",
    .default_value = PropertyDefault::text(""),
    .effects = invalidation::text_content,
    .operations = {true, true, false, true},
    .assignable_member = true,
};

constexpr PropertySpec label_font_spec{
    .name = "font",
    .kind = BindingValueKind::font,
    .category = "Appearance",
    .description = "Effective font; reset resumes inherited theme typography.",
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .operations = {true, true, true, false},
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec label_alignment_spec{
    .name = "alignment",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "Horizontal placement of the text: start, center or end.",
    .default_value = PropertyDefault::enumerator("horizontal_alignment", "start", 0),
    .effects = Dirty::paint | Dirty::semantics,
    .enumeration = label_detail::horizontal_alignment_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec label_vertical_alignment_spec{
    .name = "vertical_alignment",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "Vertical placement of the text: start, center or end.",
    .default_value = PropertyDefault::enumerator("vertical_alignment", "center", 1),
    .effects = Dirty::paint | Dirty::semantics,
    .enumeration = vertical_alignment_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec label_text_wrapping_spec{
    .name = "text_wrapping",
    .kind = BindingValueKind::enumeration,
    .category = "Layout",
    .description = "Whether the text wraps at word boundaries: no_wrap or word.",
    .default_value = PropertyDefault::enumerator("text_wrapping", "no_wrap", 0),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .enumeration = text_wrapping_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec label_maximum_lines_spec{
    .name = "maximum_lines",
    .kind = BindingValueKind::unsigned_integer,
    .category = "Layout",
    .description = "Maximum painted and measured line count; zero keeps every line.",
    .default_value = PropertyDefault::unsigned_integer(0),
    .effects = Dirty::measure | Dirty::paint,
    .range = PropertyRange::between(0.0, 4096.0),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec label_rotation_spec{
    .name = "rotation",
    .kind = BindingValueKind::number,
    .category = "Appearance",
    .description = "The text's turn in degrees, anticlockwise as seen, about the box's centre.",
    .default_value = PropertyDefault::number(0.0),
    .effects = Dirty::paint,
    .range = PropertyRange::finite(),
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<VerticalAlignment>::type() {
    return PropertyType{BindingValueKind::enumeration, false, vertical_alignment_enum()};
}

BindingValue PropertyValueTraits<VerticalAlignment>::to_binding(VerticalAlignment value) {
    BindingValue general = enumeration_value_to_binding(value, vertical_alignment_enum());
    return general;
}

VerticalAlignment PropertyValueTraits<VerticalAlignment>::from_binding(const BindingValue& value) {
    const VerticalAlignment typed = enumeration_value_from_binding<VerticalAlignment>(value);
    return typed;
}

PropertyType PropertyValueTraits<TextWrapping>::type() {
    return PropertyType{BindingValueKind::enumeration, false, text_wrapping_enum()};
}

BindingValue PropertyValueTraits<TextWrapping>::to_binding(TextWrapping value) {
    BindingValue general = enumeration_value_to_binding(value, text_wrapping_enum());
    return general;
}

TextWrapping PropertyValueTraits<TextWrapping>::from_binding(const BindingValue& value) {
    const TextWrapping typed = enumeration_value_from_binding<TextWrapping>(value);
    return typed;
}

const std::array<PropertyEntry, Label::label_property_count>& Label::label_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 1U> overrides{{
        {"fore_color", &describe_property<label_fore_color_spec>,
         &read_member_entry<Label, decltype(&Label::fore_color_property_value), &Label::fore_color_property_value>,
         &write_member_entry<Label, decltype(&Label::write_fore_color_property), &Label::write_fore_color_property>,
         &reset_member_entry<Label, decltype(&Label::reset_fore_color_property), &Label::reset_fore_color_property>,
         &should_serialize_member_entry<Label, decltype(&Label::fore_color_serialized), &Label::fore_color_serialized>,
         &origin_member_entry<Label, decltype(&Label::fore_color_property_origin), &Label::fore_color_property_origin>,
         nullptr},
    }};
    static constexpr stx::Array<PropertyEntry, 7U> own{{
        {"text", &describe_property<label_text_spec>,
         &read_cell_entry<Label, decltype(&Label::text), &Label::text>,
         &write_cell_entry<Label, decltype(&Label::text), &Label::text>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<Label, decltype(&Label::text_changed_), &Label::text_changed_>},
        {"font", &describe_property<label_font_spec>,
         &read_member_entry<Label, decltype(&Label::font_property_value), &Label::font_property_value>,
         &write_cell_entry<Label, decltype(&Label::font), &Label::font>,
         &reset_member_entry<Label, decltype(&Label::reset_font), &Label::reset_font>, &should_serialize_member_entry<Label, decltype(&Label::font_serialized), &Label::font_serialized>, &origin_member_entry<Label, decltype(&Label::font_property_origin), &Label::font_property_origin>,
         nullptr},
        {"alignment", &describe_property<label_alignment_spec>,
         &read_cell_entry<Label, decltype(&Label::alignment), &Label::alignment>,
         &write_cell_entry<Label, decltype(&Label::alignment), &Label::alignment>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"vertical_alignment", &describe_property<label_vertical_alignment_spec>,
         &read_cell_entry<Label, decltype(&Label::vertical_alignment), &Label::vertical_alignment>,
         &write_cell_entry<Label, decltype(&Label::vertical_alignment), &Label::vertical_alignment>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"text_wrapping", &describe_property<label_text_wrapping_spec>,
         &read_cell_entry<Label, decltype(&Label::text_wrapping), &Label::text_wrapping>,
         &write_cell_entry<Label, decltype(&Label::text_wrapping), &Label::text_wrapping>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"maximum_lines", &describe_property<label_maximum_lines_spec>,
         &read_cell_entry<Label, decltype(&Label::maximum_lines), &Label::maximum_lines>,
         &write_cell_entry<Label, decltype(&Label::maximum_lines), &Label::maximum_lines>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"rotation", &describe_property<label_rotation_spec>,
         &read_cell_entry<Label, decltype(&Label::rotation), &Label::rotation>,
         &write_cell_entry<Label, decltype(&Label::rotation), &Label::rotation>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "Label's property table names a property twice");
    static const std::array<PropertyEntry, label_property_count> entries =
        join_property_tables(override_property_entries(Control::control_property_entries(), overrides), own);
    return entries;
}

std::span<const PropertyEntry> Label::property_table() const noexcept {
    const std::array<PropertyEntry, label_property_count>& entries = label_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void Label::on_text_changed() {
    publish_change(text_changed_, text.read());
}

void Label::on_font_changed() {}

void Label::prepare_write(const decltype(alignment)&, HorizontalAlignment& incoming) {
    require_mutable();
    if (static_cast<std::uint8_t>(incoming) > static_cast<std::uint8_t>(HorizontalAlignment::end)) {
        throw std::invalid_argument("Label horizontal alignment is invalid");
    }
}

void Label::written(const decltype(alignment)&) {
    invalidate(Dirty::paint | Dirty::semantics);
    on_alignment_changed();
}

void Label::on_alignment_changed() {}

void Label::prepare_write(const decltype(vertical_alignment)&, VerticalAlignment& incoming) {
    require_mutable();
    if (static_cast<std::uint8_t>(incoming) > static_cast<std::uint8_t>(VerticalAlignment::end)) {
        throw std::invalid_argument("Label vertical alignment is invalid");
    }
}

void Label::written(const decltype(vertical_alignment)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void Label::prepare_write(const decltype(text_wrapping)&, TextWrapping& incoming) {
    require_mutable();
    if (static_cast<std::uint8_t>(incoming) > static_cast<std::uint8_t>(TextWrapping::word)) {
        throw std::invalid_argument("Label text wrapping mode is invalid");
    }
}

void Label::written(const decltype(text_wrapping)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void Label::prepare_write(const decltype(maximum_lines)&, std::uint32_t& incoming) {
    require_mutable();
    if (incoming > 4096U) {
        throw std::out_of_range("Label maximum lines must be zero or at most 4096");
    }
}

void Label::written(const decltype(maximum_lines)&) {
    invalidate(Dirty::measure | Dirty::paint);
}

void Label::prepare_write(const decltype(line_spacing)&, double& incoming) {
    require_mutable();
    if (!ic::admits_line_spacing(incoming)) {
        throw std::invalid_argument("Label line spacing must be finite and between 0.75 and 3.0");
    }
}

void Label::written(const decltype(line_spacing)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void Label::prepare_write(const decltype(text_case_transform)&, TextCaseTransform& incoming) {
    require_mutable();
    if (static_cast<std::uint8_t>(incoming) > static_cast<std::uint8_t>(TextCaseTransform::lowercase_ascii)) {
        throw std::invalid_argument("Label text case transform is invalid");
    }
}

void Label::written(const decltype(text_case_transform)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void Label::prepare_write(const decltype(use_mnemonic)&, bool&) {
    require_mutable();
}

void Label::written(const decltype(use_mnemonic)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void Label::prepare_write(const decltype(rotation)&, double& incoming) {
    require_mutable();
    if (!std::isfinite(incoming)) {
        throw std::invalid_argument("Label rotation must be finite");
    }
}

void Label::written(const decltype(rotation)&) {
    invalidate(Dirty::paint);
}

// property_codemod end Label

} // namespace gui_forms
