#include "gui_forms/controls/up_down_base.hpp"
#include "../../basic/basic_control_rendering.hpp"
#include "spin_buttons.hpp"

#include <algorithm>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms {

namespace {

// The edit field's text insets (TextBox: 6 before the text, 4 after it, 4
// above and below the line) and the caret's room.
constexpr double editor_text_insets = 10.0;
constexpr double editor_vertical_insets = 8.0;
constexpr double editor_caret_room = 1.0;
constexpr double empty_field_columns = 20.0;

} // namespace

// Panel's record under "up_down_base": a type that published its base's
// record matched no `up-down-base` selector, as subject or ancestor.
const ControlAnatomy& UpDownBase::anatomy() const noexcept {
    static const ControlAnatomy own{
        .control_id = "up_down_base",
        .parts = Panel::anatomy().parts,
        .states = Panel::anatomy().states,
        .custom_states = Panel::anatomy().custom_states,
        .item_systems = Panel::anatomy().item_systems,
        .style_properties = Panel::anatomy().style_properties,
    };
    return own;
}

UpDownBase::UpDownBase(StableId stable_id) : Panel(std::move(stable_id)) {}

UpDownBase::~UpDownBase() = default;

double UpDownBase::field_inset() const noexcept {
    const double inset = border_style.read() == BorderStyle::none ? 0.0 : 1.0;
    return inset;
}

Size UpDownBase::measure_intrinsic(const LayoutConstraint& constraint) {
    if (!editor_) {
        const Size measured = Control::measure_intrinsic(constraint);
        return measured;
    }
    const std::shared_ptr<TextBox> editor = editor_;
    const FontSpec field_font = (*editor).text_font((*editor).font.read());
    const FieldTextMetrics metrics = field_text_metrics(*editor, field_font);
    const std::vector<std::string> samples = natural_samples();
    double text_width = widest_text_width(*editor, std::span<const std::string>(samples), field_font);
    if (text_width <= 0.0) {
        text_width = empty_field_columns * metrics.character_advance;
    }
    const double inset = field_inset();
    const Size natural{2.0 * inset + text_width + editor_caret_room + editor_text_insets + spin_column_width(),
                       2.0 * inset + metrics.line_height + editor_vertical_insets};
    const Size measured = leaf_intrinsic_size(*this, constraint, natural, natural);
    return measured;
}

stxlib::Optional<double> UpDownBase::first_baseline(const double width) {
    if (!editor_) {
        return stxlib::Optional<double>::none();
    }
    const std::shared_ptr<TextBox> editor = editor_;
    const double height = measure_for_layout(width_given_query(width)).height;
    const double inset = field_inset();
    const FontSpec field_font = (*editor).text_font((*editor).font.read());
    const double field_height = std::max(0.0, height - 2.0 * inset);
    return stxlib::Optional<double>::of(inset + field_text_baseline(field_height, field_font));
}

stxlib::Optional<double> UpDownBase::last_baseline(const double width) {
    const stxlib::Optional<double> single = first_baseline(width);
    return single;
}

void UpDownBase::make_editor() {
    const std::string prefix(stable_id().value());
    editor_ = make_control<TextBox>(StableId(prefix + ".editor"));
    (*editor_).border_style = BorderStyle::none;
}

void UpDownBase::make_spinner() {
    const std::string prefix(stable_id().value());
    spinner_ = make_control<SpinButtons>(StableId(prefix + ".spinner"));
}

void UpDownBase::attach_parts() {
    add_child(editor_);
    add_child(spinner_);
}

} // namespace gui_forms
