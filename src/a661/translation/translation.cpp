// The translation (translation.hpp). Each translated widget type has a rule
// table: every property its J661 definition gives, and what the form or the
// address table does with it. Widgets are visited in document order, so a
// parent's extent is known before its children are placed; the form's
// element tree is then assembled from the last widget to the first, moving
// each finished subtree into its parent, so nothing recurses and children
// keep document order.

#include "gui_forms/a661/translation/translation.hpp"

#include "gui_forms/a661/widget_types/widget_types.hpp"
#include "gui_forms/xml/xml_writer/xml_writer.hpp"

#include "../values/values.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms::a661 {

namespace {

// What a property rule does with the property's value.
enum class Rule : std::uint8_t {
    // WidgetIdent: the address.
    identity,
    // PosX, PosY, SizeX, SizeY: the bounds.
    position_x,
    position_y,
    size_x,
    size_y,
    // A661_TRUE, A661_FALSE to a boolean property.
    flag,
    // A661_SELECTED, A661_UNSELECTED to a boolean property.
    selection_state,
    // To a text property, as written.
    text,
    // A decimal to a number property.
    number,
    // An entry index to a selected index (TranslationOptions::first_entry_index).
    entry_index,
    // StyleSet: the class a661-style-<n>.
    style_set,
    // A661_LEFT, A661_CENTER, A661_RIGHT to start, center, end.
    horizontal_alignment,
    // A661_LEFT, A661_CENTER, A661_RIGHT to middle-left, middle-center, middle-right.
    content_alignment,
    // A661_LEFT_TO_RIGHT as written nothing, A661_RIGHT_TO_LEFT as
    // right-to-left, A661_BOTTOM_TO_TOP as a vertical track bar and
    // A661_TOP_TO_BOTTOM as a reversed vertical one (slider_attributes).
    slider_orientation,
    // NextFocusedWidget: AddressEntry::next_focus.
    next_focus,
    // Kept in the address table as written; no effect on the form.
    recorded,
    // Refused unless written as the rule's `accepted` literal.
    accepted_only,
    // An array property to a text collection property (items).
    entries,
    // An array property kept in the address table.
    recorded_array,
};

struct PropertyRule final {
    std::string_view name;
    Rule rule{Rule::recorded};
    // The GUI.Forms property, registered name.
    std::string_view property{};
    std::string_view accepted{};
};

// An attribute every widget of the type gets.
struct FixedAttribute final {
    std::string_view name;
    std::string_view value;
};

struct EventRule final {
    EventId event{EventId::selection};
    std::string_view interaction;
    PayloadKind payload{PayloadKind::none};
};

struct TypeRule final {
    std::string_view type;
    // The GUI.Forms type, registered name.
    std::string_view control;
    // Whether the widget has SizeX and SizeY; a container without them
    // extends to its parent's far edges.
    bool sized{};
    std::span<const PropertyRule> properties;
    std::span<const FixedAttribute> fixed;
    std::span<const EventRule> events;
};

constexpr PropertyRule ident{"WidgetIdent", Rule::identity};
constexpr PropertyRule enable{"Enable", Rule::flag, "enabled"};
constexpr PropertyRule visible{"Visible", Rule::flag, "visible"};
constexpr PropertyRule position_x{"PosX", Rule::position_x};
constexpr PropertyRule position_y{"PosY", Rule::position_y};
constexpr PropertyRule size_x{"SizeX", Rule::size_x};
constexpr PropertyRule size_y{"SizeY", Rule::size_y};
constexpr PropertyRule style_set{"StyleSet", Rule::style_set};
constexpr PropertyRule next_focus{"NextFocusedWidget", Rule::next_focus};
constexpr PropertyRule focus_motion{"AutomaticFocusMotion", Rule::recorded};
constexpr PropertyRule entry_validation{"EntryValidation", Rule::recorded};
constexpr PropertyRule maximum_string_length{"MaxStringLength", Rule::recorded};
constexpr PropertyRule label_string{"LabelString", Rule::text, "text"};
constexpr PropertyRule content_alignment{"Alignment", Rule::content_alignment, "text_alignment"};
constexpr PropertyRule recorded_alignment{"Alignment", Rule::recorded};
constexpr PropertyRule anonymous{"Anonymous", Rule::recorded};
constexpr PropertyRule picture_reference{"PictureReference", Rule::recorded};
constexpr PropertyRule picture_position{"PicturePosition", Rule::recorded};
constexpr PropertyRule minimum_value{"MinValue", Rule::number, "minimum"};
constexpr PropertyRule maximum_value{"MaxValue", Rule::number, "maximum"};
constexpr PropertyRule value{"Value", Rule::number, "value"};
constexpr PropertyRule report_all_changes{"ReportAllChanges", Rule::recorded};

constexpr std::array<PropertyRule, 8> panel_rules{
    {ident, enable, visible, position_x, position_y, size_x, size_y, style_set}};

constexpr std::array<PropertyRule, 5> basic_container_rules{{ident, enable, visible, position_x, position_y}};

constexpr std::array<PropertyRule, 15> label_rules{{
    ident,
    anonymous,
    visible,
    position_x,
    position_y,
    size_x,
    size_y,
    {"RotationAngle", Rule::number, "rotation"},
    style_set,
    maximum_string_length,
    {"MotionAllowed", Rule::recorded},
    {"Font", Rule::recorded},
    {"ColorIndex", Rule::recorded},
    {"Alignment", Rule::horizontal_alignment, "alignment"},
    label_string,
}};

constexpr std::array<PropertyRule, 14> push_button_rules{{
    ident, enable, visible, position_x, position_y, size_x, size_y, style_set, next_focus, maximum_string_length,
    focus_motion, content_alignment, label_string, entry_validation,
}};

constexpr std::array<PropertyRule, 16> picture_push_button_rules{{
    ident, enable, visible, position_x, position_y, size_x, size_y, style_set, next_focus, picture_reference,
    maximum_string_length, picture_position, focus_motion, content_alignment, label_string, entry_validation,
}};

constexpr std::array<PropertyRule, 16> check_button_rules{{
    ident,
    enable,
    visible,
    position_x,
    position_y,
    size_x,
    size_y,
    style_set,
    next_focus,
    maximum_string_length,
    {"CheckButtonState", Rule::selection_state, "checked"},
    content_alignment,
    focus_motion,
    picture_position,
    label_string,
    entry_validation,
}};

constexpr std::array<PropertyRule, 17> toggle_button_rules{{
    ident,
    enable,
    visible,
    position_x,
    position_y,
    size_x,
    size_y,
    style_set,
    next_focus,
    maximum_string_length,
    {"InnerState", Rule::selection_state, "checked"},
    // The alternate legend (AlternateString while selected) is recorded,
    // not shown: a check box has one text.
    {"AlternateFlag", Rule::recorded},
    focus_motion,
    content_alignment,
    {"String", Rule::text, "text"},
    {"AlternateString", Rule::recorded},
    entry_validation,
}};

// Minimum and maximum before value, so that the value is never clamped by
// the default range while the form is applied in order.
constexpr std::array<PropertyRule, 21> slider_rules{{
    ident,
    enable,
    visible,
    position_x,
    position_y,
    size_x,
    size_y,
    style_set,
    next_focus,
    minimum_value,
    maximum_value,
    value,
    {"MajorTickInterval", Rule::number, "tick_frequency"},
    {"ShowMajorLabels", Rule::recorded},
    {"Orientation", Rule::slider_orientation, "right_to_left"},
    recorded_alignment,
    focus_motion,
    {"LsbMultiple", Rule::recorded},
    {"MinorTickMultiple", Rule::recorded},
    {"MajorTickReference", Rule::recorded},
    entry_validation,
}};

// The items before the selected index, which indexes them.
constexpr std::array<PropertyRule, 21> combo_box_rules{{
    ident,
    enable,
    visible,
    position_x,
    position_y,
    size_x,
    size_y,
    {"SelectingAreaWidth", Rule::recorded},
    {"SelectingAreaHeight", Rule::recorded},
    style_set,
    next_focus,
    {"MaxNumberOfEntries", Rule::recorded},
    {"NumberOfEntries", Rule::recorded},
    maximum_string_length,
    {"OpeningEntry", Rule::recorded},
    recorded_alignment,
    {"OpeningMode", Rule::recorded},
    focus_motion,
    {"EntryList", Rule::entries, "items"},
    {"SelectedEntry", Rule::entry_index, "selected_index"},
    entry_validation,
}};

constexpr std::array<PropertyRule, 16> edit_box_text_rules{{
    ident,
    enable,
    visible,
    position_x,
    position_y,
    size_x,
    size_y,
    style_set,
    next_focus,
    {"StartCursorPos", Rule::recorded},
    maximum_string_length,
    focus_motion,
    report_all_changes,
    recorded_alignment,
    label_string,
    entry_validation,
}};

constexpr std::array<PropertyRule, 28> edit_box_numeric_rules{{
    ident,
    enable,
    visible,
    position_x,
    position_y,
    size_x,
    size_y,
    style_set,
    next_focus,
    minimum_value,
    maximum_value,
    value,
    {"TicsFine", Rule::number, "increment"},
    {"TicsCoarse", Rule::recorded},
    {"LegendAreaSizeX", Rule::recorded},
    {"StartCursorPosByte", Rule::recorded},
    {"MaxFormatStringLength", Rule::recorded},
    {"MaxLegendStringLength", Rule::recorded},
    {"LegendPosition", Rule::recorded},
    focus_motion,
    report_all_changes,
    {"Alignment", Rule::horizontal_alignment, "text_alignment"},
    // A shown legend needs a composite (a label beside the box).
    {"LegendRemoved", Rule::accepted_only, {}, "A661_TRUE"},
    {"NumericKeyFlag", Rule::recorded},
    {"CyclicFlag", Rule::recorded},
    {"FormatString", Rule::recorded},
    {"LegendString", Rule::recorded},
    entry_validation,
}};

// A list box has no selected index property; SelectedEntry stays in the
// table.
constexpr std::array<PropertyRule, 23> scroll_list_rules{{
    ident,
    enable,
    visible,
    position_x,
    position_y,
    size_x,
    size_y,
    style_set,
    next_focus,
    {"MaxNumberOfEntries", Rule::recorded},
    {"NumberOfEntries", Rule::recorded},
    {"SelectedEntry", Rule::recorded},
    maximum_string_length,
    {"FirstAccessibleEntry", Rule::recorded},
    {"FirstVisibleEntry", Rule::recorded},
    {"ShiftFirstVisibleEntry", Rule::recorded},
    {"VerticalScroll", Rule::recorded},
    recorded_alignment,
    {"FlagReportVisibleEntry", Rule::recorded},
    focus_motion,
    {"DefaultStyleText", Rule::recorded},
    {"EnableArray", Rule::recorded_array},
    {"LabelStringArray", Rule::entries, "items"},
}};

constexpr std::array<PropertyRule, 9> picture_rules{
    {ident, anonymous, visible, position_x, position_y, size_x, size_y, style_set, picture_reference}};

constexpr std::array<PropertyRule, 10> active_area_rules{
    {ident, enable, visible, position_x, position_y, size_x, size_y, style_set, next_focus, focus_motion}};

// The bounds come from the DF, never from the text (placed layout only).
constexpr std::array<FixedAttribute, 1> fixed_size{{{"auto-size", "false"}}};

// The flow layout's panels (TranslationLayout::flow): the display stacks
// its layers, a layer stacks its widgets, and a container wraps its own.
// The gaps are the form's geometry, not the theme's.
constexpr std::string_view display_flow_style = "flex-direction: column; align-items: stretch; row-gap: 12px";
constexpr std::string_view layer_flow_style = "flex-direction: column; align-items: flex-start; row-gap: 8px";
constexpr std::string_view container_flow_style =
    "flex-direction: row; flex-wrap: wrap; align-items: center; column-gap: 8px; row-gap: 8px";

constexpr std::array<EventRule, 1> selection_on_clicked{{{EventId::selection, "clicked", PayloadKind::none}}};
constexpr std::array<EventRule, 1> selection_on_click{{{EventId::selection, "click", PayloadKind::none}}};
constexpr std::array<EventRule, 1> state_on_checked{{{EventId::state_change, "checked_changed", PayloadKind::state}}};
constexpr std::array<EventRule, 1> value_on_value{{{EventId::value_change, "value_changed", PayloadKind::value}}};
constexpr std::array<EventRule, 1> entry_on_selection{
    {{EventId::selected_entry_change, "selected_index_changed", PayloadKind::entry}}};
// A list's first visible entry is its top row (ListBox::top_index_changed).
constexpr std::array<EventRule, 2> scroll_list_events{{
    {EventId::selected_entry_change, "selected_index_changed", PayloadKind::entry},
    {EventId::first_visible_entry_change, "top_index_changed", PayloadKind::entry},
}};
// An edit box is an edit session the display keeps over the control's text
// field (display.hpp, Edit sessions): the edit_ interactions are the
// session's, not a control's.
constexpr std::array<EventRule, 4> edit_box_events{{
    {EventId::string_change_aborted, "edit_aborted", PayloadKind::text},
    {EventId::string_change, "edit_changed", PayloadKind::text},
    {EventId::string_confirmed, "edit_confirmed", PayloadKind::text},
    {EventId::edit_box_opened, "edit_opened", PayloadKind::none},
}};

constexpr std::span<const FixedAttribute> no_fixed{};
constexpr std::span<const EventRule> no_events{};

// Every type whose widget_types.hpp status is translated.
constexpr std::array<TypeRule, 14> type_rules{{
    {"A661_PANEL", "panel", true, panel_rules, no_fixed, no_events},
    {"A661_BASIC_CONTAINER", "panel", false, basic_container_rules, no_fixed, no_events},
    {"A661_LABEL", "label", true, label_rules, fixed_size, no_events},
    {"A661_PUSH_BUTTON", "button", true, push_button_rules, fixed_size, selection_on_clicked},
    {"A661_PICTURE_PUSH_BUTTON", "button", true, picture_push_button_rules, fixed_size, selection_on_clicked},
    {"A661_CHECK_BUTTON", "check_box", true, check_button_rules, fixed_size, state_on_checked},
    {"A661_TOGGLE_BUTTON", "check_box", true, toggle_button_rules, fixed_size, state_on_checked},
    {"A661_SLIDER", "track_bar", true, slider_rules, no_fixed, value_on_value},
    {"A661_COMBO_BOX", "combo_box", true, combo_box_rules, no_fixed, entry_on_selection},
    {"A661_EDIT_BOX_TEXT", "text_box", true, edit_box_text_rules, no_fixed, edit_box_events},
    {"A661_EDIT_BOX_NUMERIC", "numeric_up_down", true, edit_box_numeric_rules, no_fixed, edit_box_events},
    {"A661_SCROLL_LIST", "list_box", true, scroll_list_rules, no_fixed, scroll_list_events},
    {"A661_PICTURE", "picture_box", true, picture_rules, no_fixed, no_events},
    {"A661_ACTIVE_AREA", "panel", true, active_area_rules, no_fixed, selection_on_click},
}};

[[nodiscard]] const TypeRule* find_type_rule(const std::string_view type) noexcept {
    for (const TypeRule& rule : type_rules) {
        if (rule.type == type) {
            return &rule;
        }
    }
    return nullptr;
}

// The rule at its index in `rules`, or rules.size() for none.
[[nodiscard]] std::size_t find_rule(const std::span<const PropertyRule> rules, const std::string_view name) noexcept {
    for (std::size_t index = 0U; index < rules.size(); ++index) {
        if (rules[index].name == name) {
            return index;
        }
    }
    return rules.size();
}

[[nodiscard]] std::optional<ParameterConversion> conversion_of(const Rule rule) noexcept {
    switch (rule) {
    case Rule::flag:
        return ParameterConversion::flag;
    case Rule::selection_state:
        return ParameterConversion::selection_state;
    case Rule::text:
        return ParameterConversion::text;
    case Rule::number:
        return ParameterConversion::number;
    case Rule::entry_index:
        return ParameterConversion::entry_index;
    case Rule::identity:
    case Rule::position_x:
    case Rule::position_y:
    case Rule::size_x:
    case Rule::size_y:
    case Rule::style_set:
    case Rule::horizontal_alignment:
    case Rule::content_alignment:
    case Rule::slider_orientation:
    case Rule::next_focus:
    case Rule::recorded:
    case Rule::accepted_only:
    case Rule::entries:
    case Rule::recorded_array:
        return std::nullopt;
    }
    return std::nullopt;
}

// The tokens Rule::slider_orientation gives, and the track bar attributes
// each writes: right-to-left (the horizontal bar mirrored), vertical (the
// minimum at the bottom) and vertical reversed (the minimum at the top).
constexpr std::string_view slider_right_to_left = "right-to-left";
constexpr std::string_view slider_vertical = "vertical";
constexpr std::string_view slider_vertical_reversed = "vertical-reversed";

void slider_attributes(const std::string_view token, XmlElement& element) {
    if (token == slider_right_to_left) {
        element.attributes.push_back(XmlAttribute{"right-to-left", "yes"});
        return;
    }
    element.attributes.push_back(XmlAttribute{"orientation", "vertical"});
    if (token == slider_vertical_reversed) {
        element.attributes.push_back(XmlAttribute{"reversed", "true"});
    }
}

// A registered name in the form's spelling: each '_' becomes '-'.
[[nodiscard]] std::string kebab(const std::string_view registered) {
    std::string written(registered);
    std::replace(written.begin(), written.end(), '_', '-');
    return written;
}

// A type's class for the theme: A661_PUSH_BUTTON is a661-push-button.
[[nodiscard]] std::string type_class(const std::string_view type) {
    constexpr std::string_view prefix = "A661_";
    const std::string_view stem = type.starts_with(prefix) ? type.substr(prefix.size()) : type;
    std::string written = "a661-";
    written.reserve(written.size() + stem.size());
    for (const char character : stem) {
        const bool upper = character >= 'A' && character <= 'Z';
        const char lowered = upper ? static_cast<char>(character - 'A' + 'a') : character;
        written.push_back(lowered == '_' ? '-' : lowered);
    }
    return written;
}

// The shortest text that reads back as `number`; zero is written `0`.
[[nodiscard]] std::string format_number(const double number) {
    const double written = number == 0.0 ? 0.0 : number;
    std::array<char, 32> digits{};
    const std::to_chars_result result = std::to_chars(digits.data(), digits.data() + digits.size(), written);
    if (result.ec != std::errc{}) {
        return "0";
    }
    std::string text(digits.data(), static_cast<std::size_t>(result.ptr - digits.data()));
    return text;
}

[[nodiscard]] bool needs_quotes(const std::string_view item) noexcept {
    if (item.empty() || item.front() == '\'' || item.front() == '"') {
        return true;
    }
    for (const char character : item) {
        const bool space = character == ' ' || character == '\t' || character == '\n' || character == '\r';
        if (space) {
            return true;
        }
    }
    return false;
}

// One item of a text collection, quoted when it must be (forms.md, Lists).
void append_list_item(std::string& list, const std::string_view item) {
    if (!list.empty()) {
        list.push_back(' ');
    }
    if (!needs_quotes(item)) {
        list.append(item);
        return;
    }
    list.push_back('\'');
    for (const char character : item) {
        switch (character) {
        case '\\':
            list.append("\\\\");
            break;
        case '\'':
            list.append("\\'");
            break;
        case '\n':
            list.append("\\n");
            break;
        case '\r':
            list.append("\\r");
            break;
        case '\t':
            list.append("\\t");
            break;
        default:
            list.push_back(character);
            break;
        }
    }
    list.push_back('\'');
}

// A widget's extent in screen units, the frame its children are placed in.
struct Extent final {
    std::int64_t width{};
    std::int64_t height{};
};

// A widget's geometry as written.
struct Geometry final {
    std::optional<std::int64_t> x{};
    std::optional<std::int64_t> y{};
    std::optional<std::int64_t> width{};
    std::optional<std::int64_t> height{};
};

struct EntryAddressOrder final {
    [[nodiscard]] bool operator()(const AddressEntry& left, const AddressEntry& right) const noexcept {
        return left.address < right.address;
    }
};

struct EntryBelow final {
    [[nodiscard]] bool operator()(const AddressEntry& entry, const Address& address) const noexcept {
        return entry.address < address;
    }
};

struct RefusalOrder final {
    [[nodiscard]] bool operator()(const Refusal& left, const Refusal& right) const noexcept {
        return left.position.byte_offset < right.position.byte_offset;
    }
};

class Translator final {
public:
    Translator(const Definition& definition, const TranslationOptions& options) noexcept
        : definition_(definition), options_(options) {}

    [[nodiscard]] Translation run();

private:
    void translate_layer(std::uint32_t layer);
    void translate_widget(std::uint32_t widget);
    // Reads `widget`'s properties under `type`; false when one is refused.
    [[nodiscard]] bool apply_rules(const Widget& widget, const TypeRule& type, XmlElement& element,
                                   AddressEntry& entry, Geometry& geometry, std::string& classes);
    // The attribute value `rule` gives `property`, or none: nothing written,
    // or refused (refused is then set).
    [[nodiscard]] std::optional<std::string> attribute_value(const Property& property, const PropertyRule& rule,
                                                             bool& refused);
    [[nodiscard]] bool place(const Widget& widget, const TypeRule& type, const Geometry& geometry,
                             std::uint32_t index, XmlElement& element);
    [[nodiscard]] Extent parent_extent(const Widget& widget) const noexcept;
    [[nodiscard]] std::string scaled(std::int64_t units) const;
    [[nodiscard]] std::string bounds_text(std::int64_t x, std::int64_t y, std::int64_t width,
                                          std::int64_t height) const;
    [[nodiscard]] Translation assemble();
    [[nodiscard]] bool flow() const noexcept { return options_.layout == TranslationLayout::flow; }
    void refuse(RefusalCode code, XmlSourcePosition position, std::string construct, std::string detail);

    const Definition& definition_;
    const TranslationOptions& options_;
    std::vector<Refusal> refusals_{};
    // Per layer and per widget, by index.
    std::vector<XmlElement> layer_elements_{};
    std::vector<XmlElement> widget_elements_{};
    std::vector<Extent> extents_{};
    // 1 for a widget not translated (refused, or under one refused).
    std::vector<std::uint8_t> skipped_{};
    std::vector<AddressEntry> entries_{};
};

Translation Translator::run() {
    refusals_ = definition_.refusals;
    if (!std::isfinite(options_.pixels_per_unit) || options_.pixels_per_unit <= 0.0) {
        refuse(RefusalCode::invalid_value, XmlSourcePosition{}, "pixels_per_unit", "must be finite and above zero");
    }
    if (!refusals_.empty()) {
        std::stable_sort(refusals_.begin(), refusals_.end(), RefusalOrder{});
        return Translation::refused(std::move(refusals_));
    }
    layer_elements_.resize(definition_.layers.size());
    widget_elements_.resize(definition_.widgets.size());
    extents_.resize(definition_.widgets.size());
    skipped_.assign(definition_.widgets.size(), 0U);
    entries_.reserve(definition_.layers.size() + definition_.widgets.size());
    for (std::uint32_t layer = 0U; layer < definition_.layers.size(); ++layer) {
        translate_layer(layer);
    }
    for (std::uint32_t widget = 0U; widget < definition_.widgets.size(); ++widget) {
        translate_widget(widget);
    }
    if (!refusals_.empty()) {
        std::stable_sort(refusals_.begin(), refusals_.end(), RefusalOrder{});
        return Translation::refused(std::move(refusals_));
    }
    Translation translation = assemble();
    return translation;
}

void Translator::translate_layer(const std::uint32_t index) {
    const Layer& layer = definition_.layers[index];
    Address address{};
    address.application = definition_.application_id;
    address.layer = layer.layer_id;
    address.widget = 0U;
    XmlElement& element = layer_elements_[index];
    element.attributes.push_back(XmlAttribute{"id", stable_id_for(address)});
    if (flow()) {
        element.name = "flex-panel";
        element.attributes.push_back(XmlAttribute{"margin", "0"});
        element.attributes.push_back(XmlAttribute{"style", std::string(layer_flow_style)});
    } else {
        element.name = "panel";
        element.attributes.push_back(XmlAttribute{"bounds", bounds_text(0, 0, layer.width, layer.height)});
    }
    element.attributes.push_back(XmlAttribute{"classes", "a661-layer"});
    AddressEntry entry{};
    entry.address = address;
    entry.stable_id = stable_id_for(address);
    entry.widget_type = "A661_LAYER";
    entry.control_type = flow() ? "flex_panel" : "panel";
    entry.recorded = layer.properties;
    entries_.push_back(std::move(entry));
}

void Translator::translate_widget(const std::uint32_t index) {
    const Widget& widget = definition_.widgets[index];
    if (widget.parent.has_value() && skipped_[(*widget.parent).value] != 0U) {
        skipped_[index] = 1U;
        return;
    }
    const TypeRule* const type = find_type_rule(widget.type);
    if (type == nullptr) {
        skipped_[index] = 1U;
        const WidgetType* const known = find_widget_type(widget.type);
        std::string detail = "not translated";
        if (known != nullptr) {
            detail = std::string(widget_status_name((*known).status)) + ": " + std::string((*known).note);
        }
        refuse(RefusalCode::unsupported_widget_type, widget.position, widget.type, std::move(detail));
        return;
    }
    Address address{};
    address.application = definition_.application_id;
    address.layer = definition_.layers[widget.layer.value].layer_id;
    address.widget = widget.ident;
    // In the flow layout a container is a wrapping flex panel.
    const WidgetType* const mapped = find_widget_type(widget.type);
    const bool flowed_container = flow() && mapped != nullptr && (*mapped).container;
    const std::string_view control = flowed_container ? std::string_view("flex_panel") : (*type).control;
    XmlElement& element = widget_elements_[index];
    element.name = kebab(control);
    element.attributes.push_back(XmlAttribute{"id", stable_id_for(address)});
    AddressEntry entry{};
    entry.address = address;
    entry.stable_id = stable_id_for(address);
    entry.widget_type = widget.type;
    entry.control_type = std::string(control);
    entry.widget = WidgetIndex{index};
    Geometry geometry{};
    std::string classes = type_class(widget.type);
    const bool applied = apply_rules(widget, *type, element, entry, geometry, classes);
    const bool placed = place(widget, *type, geometry, index, element);
    if (!applied || !placed) {
        skipped_[index] = 1U;
        return;
    }
    if (flow()) {
        element.attributes.push_back(XmlAttribute{"margin", "0"});
        if (flowed_container) {
            element.attributes.push_back(XmlAttribute{"style", std::string(container_flow_style)});
        }
    } else {
        for (const FixedAttribute& fixed : (*type).fixed) {
            element.attributes.push_back(XmlAttribute{std::string(fixed.name), std::string(fixed.value)});
        }
    }
    element.attributes.push_back(XmlAttribute{"classes", std::move(classes)});
    for (const PropertyRule& rule : (*type).properties) {
        const std::optional<ParameterConversion> conversion = conversion_of(rule.rule);
        if (!conversion.has_value()) {
            continue;
        }
        ParameterRoute route{};
        route.parameter = std::string(rule.name);
        route.property = std::string(rule.property);
        route.conversion = *conversion;
        entry.parameters.push_back(std::move(route));
    }
    for (const EventRule& rule : (*type).events) {
        EventRoute route{};
        route.event = rule.event;
        route.interaction = std::string(rule.interaction);
        route.payload = rule.payload;
        entry.events.push_back(std::move(route));
    }
    entries_.push_back(std::move(entry));
}

bool Translator::apply_rules(const Widget& widget, const TypeRule& type, XmlElement& element, AddressEntry& entry,
                             Geometry& geometry, std::string& classes) {
    const std::span<const PropertyRule> rules = type.properties;
    // Each rule's attribute value, written in rule order after the bounds,
    // so the document does not depend on the DF's property order.
    std::vector<std::optional<std::string>> values(rules.size());
    bool refused = false;
    for (const Property& property : widget.properties) {
        const std::size_t found = find_rule(rules, property.name);
        if (found == rules.size()) {
            refuse(RefusalCode::unsupported_property, property.position, property.name,
                   widget.type + " has no such property");
            refused = true;
            continue;
        }
        const PropertyRule& rule = rules[found];
        switch (rule.rule) {
        case Rule::identity:
            break;
        case Rule::position_x:
        case Rule::position_y:
        case Rule::size_x:
        case Rule::size_y: {
            const std::optional<std::int64_t> units = detail::parse_signed(property.value);
            if (!units.has_value()) {
                refuse(RefusalCode::invalid_value, property.position, property.name, "not an integer");
                refused = true;
                break;
            }
            if (rule.rule == Rule::position_x) {
                geometry.x = units;
            } else if (rule.rule == Rule::position_y) {
                geometry.y = units;
            } else if (rule.rule == Rule::size_x) {
                geometry.width = units;
            } else {
                geometry.height = units;
            }
            break;
        }
        case Rule::style_set: {
            const std::optional<std::uint64_t> style = detail::parse_unsigned(property.value, 0xFFFFU);
            if (!style.has_value()) {
                refuse(RefusalCode::invalid_value, property.position, property.name, "not a style set number");
                refused = true;
                break;
            }
            classes.append(" a661-style-");
            classes.append(std::to_string(*style));
            break;
        }
        case Rule::next_focus: {
            const std::optional<std::uint64_t> next = detail::parse_unsigned(property.value, 0xFFFFU);
            if (!next.has_value()) {
                refuse(RefusalCode::invalid_value, property.position, property.name, "not a widget ident");
                refused = true;
                break;
            }
            entry.next_focus = static_cast<std::uint16_t>(*next);
            break;
        }
        case Rule::recorded:
            entry.recorded.push_back(property);
            break;
        case Rule::entries:
        case Rule::recorded_array:
            refuse(RefusalCode::unsupported_property, property.position, property.name,
                   "written as an array property in " + widget.type);
            refused = true;
            break;
        case Rule::flag:
        case Rule::selection_state:
        case Rule::text:
        case Rule::number:
        case Rule::entry_index:
        case Rule::horizontal_alignment:
        case Rule::content_alignment:
        case Rule::slider_orientation:
        case Rule::accepted_only: {
            bool value_refused = false;
            values[found] = attribute_value(property, rule, value_refused);
            refused = refused || value_refused;
            break;
        }
        default:
            // A rule outside the enumeration translates nothing: refused.
            refuse(RefusalCode::invalid_value, property.position, property.name, "not a value of its kind");
            refused = true;
            break;
        }
    }
    for (const ArrayProperty& array : widget.arrays) {
        const std::size_t found = find_rule(rules, array.name);
        const bool array_rule =
            found != rules.size() && (rules[found].rule == Rule::entries || rules[found].rule == Rule::recorded_array);
        if (!array_rule) {
            refuse(RefusalCode::unsupported_property, array.position, array.name,
                   widget.type + " has no such array property");
            refused = true;
            continue;
        }
        if (rules[found].rule == Rule::recorded_array) {
            entry.recorded_arrays.push_back(array);
            continue;
        }
        std::string list{};
        for (const std::string& item : array.entries) {
            append_list_item(list, item);
        }
        values[found] = std::move(list);
    }
    if (refused) {
        return false;
    }
    // The bounds first (place adds them), then each rule's value.
    for (std::size_t index = 0U; index < rules.size(); ++index) {
        if (!values[index].has_value()) {
            continue;
        }
        if (rules[index].rule == Rule::slider_orientation) {
            slider_attributes(*values[index], element);
            continue;
        }
        element.attributes.push_back(XmlAttribute{kebab(rules[index].property), std::move(*values[index])});
    }
    return true;
}

std::optional<std::string> Translator::attribute_value(const Property& property, const PropertyRule& rule,
                                                       bool& refused) {
    switch (rule.rule) {
    case Rule::flag: {
        const std::optional<bool> flag = detail::parse_flag(property.value);
        if (!flag.has_value()) {
            break;
        }
        return std::string(*flag ? "true" : "false");
    }
    case Rule::selection_state: {
        const std::optional<bool> selected = detail::parse_selection_state(property.value);
        if (!selected.has_value()) {
            break;
        }
        return std::string(*selected ? "true" : "false");
    }
    case Rule::text:
        return property.value;
    case Rule::number: {
        const std::optional<double> number = detail::parse_decimal(property.value);
        if (!number.has_value()) {
            break;
        }
        return format_number(*number);
    }
    case Rule::entry_index: {
        const std::optional<std::uint64_t> written = detail::parse_unsigned(property.value, 0xFFFFU);
        if (!written.has_value()) {
            break;
        }
        const std::int64_t selected = *written >= options_.first_entry_index
                                          ? static_cast<std::int64_t>(*written - options_.first_entry_index)
                                          : std::int64_t{-1};
        return std::to_string(selected);
    }
    case Rule::horizontal_alignment:
    case Rule::content_alignment: {
        const bool content = rule.rule == Rule::content_alignment;
        if (property.value == "A661_LEFT") {
            return std::string(content ? "middle-left" : "start");
        }
        if (property.value == "A661_CENTER") {
            return std::string(content ? "middle-center" : "center");
        }
        if (property.value == "A661_RIGHT") {
            return std::string(content ? "middle-right" : "end");
        }
        refuse(RefusalCode::unsupported_value, property.position, property.name,
               "only A661_LEFT, A661_CENTER and A661_RIGHT have a GUI.Forms alignment");
        refused = true;
        return std::nullopt;
    }
    case Rule::slider_orientation:
        // The orientation's token; slider_attributes writes its attributes.
        if (property.value == "A661_LEFT_TO_RIGHT") {
            return std::nullopt;
        }
        if (property.value == "A661_RIGHT_TO_LEFT") {
            return std::string(slider_right_to_left);
        }
        if (property.value == "A661_BOTTOM_TO_TOP") {
            return std::string(slider_vertical);
        }
        if (property.value == "A661_TOP_TO_BOTTOM") {
            return std::string(slider_vertical_reversed);
        }
        refuse(RefusalCode::unsupported_value, property.position, property.name,
               "only A661_LEFT_TO_RIGHT, A661_RIGHT_TO_LEFT, A661_BOTTOM_TO_TOP and A661_TOP_TO_BOTTOM have a "
               "track bar orientation");
        refused = true;
        return std::nullopt;
    case Rule::accepted_only:
        if (property.value == rule.accepted) {
            return std::nullopt;
        }
        refuse(RefusalCode::unsupported_value, property.position, property.name,
               "only " + std::string(rule.accepted) + " is translated");
        refused = true;
        return std::nullopt;
    case Rule::identity:
    case Rule::position_x:
    case Rule::position_y:
    case Rule::size_x:
    case Rule::size_y:
    case Rule::style_set:
    case Rule::next_focus:
    case Rule::recorded:
    case Rule::entries:
    case Rule::recorded_array:
        return std::nullopt;
    default:
        // A rule outside the enumeration: refused below.
        break;
    }
    refuse(RefusalCode::invalid_value, property.position, property.name, "not a value of its kind");
    refused = true;
    return std::nullopt;
}

bool Translator::place(const Widget& widget, const TypeRule& type, const Geometry& geometry, const std::uint32_t index,
                       XmlElement& element) {
    const bool positioned = geometry.x.has_value() && geometry.y.has_value();
    const bool sized = geometry.width.has_value() && geometry.height.has_value();
    if (!positioned || (type.sized && !sized)) {
        refuse(RefusalCode::missing_property, widget.position, widget.type,
               type.sized ? "PosX, PosY, SizeX and SizeY place it" : "PosX and PosY place it");
        return false;
    }
    const Extent parent = parent_extent(widget);
    Extent extent{};
    if (type.sized) {
        extent.width = *geometry.width;
        extent.height = *geometry.height;
    } else {
        // A container without a size extends to its parent's far edges.
        extent.width = parent.width - *geometry.x;
        extent.height = parent.height - *geometry.y;
    }
    if (extent.width <= 0 || extent.height <= 0) {
        refuse(RefusalCode::invalid_value, widget.position, widget.type, "its extent is empty");
        return false;
    }
    extents_[index] = extent;
    if (flow()) {
        // A widget with no natural size (a picture, an active area) keeps
        // its DF size as its item style's width and height (a child of a
        // flex panel takes no bounds, E822), scaled to pixels as the placed
        // layout's bounds are (scaled); the rest measure themselves, and the
        // flex panels place them.
        const bool natural = type.control != "picture_box" && type.type != "A661_ACTIVE_AREA";
        if (!natural) {
            const XmlAttribute size{"item-style", "width: " + scaled(extent.width) + "px; height: " +
                                                      scaled(extent.height) + "px"};
            // The id is the element's first attribute, written before the rules and placement run.
            // index: the size goes after the id, its first attribute.
            element.attributes.insert(element.attributes.begin() + 1, size);
        }
        return true;
    }
    // ARINC 661 places from the parent's bottom left, y upwards.
    const std::int64_t top = parent.height - *geometry.y - extent.height;
    const XmlAttribute bounds{"bounds", bounds_text(*geometry.x, top, extent.width, extent.height)};
    // After the id, before the properties.
    element.attributes.insert(element.attributes.begin() + 1, bounds);
    return true;
}

Extent Translator::parent_extent(const Widget& widget) const noexcept {
    if (widget.parent.has_value()) {
        return extents_[(*widget.parent).value];
    }
    const Layer& layer = definition_.layers[widget.layer.value];
    Extent extent{};
    extent.width = layer.width;
    extent.height = layer.height;
    return extent;
}

std::string Translator::scaled(const std::int64_t units) const {
    const double pixels = static_cast<double>(units) * options_.pixels_per_unit;
    std::string text = format_number(pixels);
    return text;
}

std::string Translator::bounds_text(const std::int64_t x, const std::int64_t y, const std::int64_t width,
                                    const std::int64_t height) const {
    std::string text = scaled(x);
    text.push_back(' ');
    text.append(scaled(y));
    text.push_back(' ');
    text.append(scaled(width));
    text.push_back(' ');
    text.append(scaled(height));
    return text;
}

Translation Translator::assemble() {
    // Children have higher indices than their parents: from the last widget
    // to the first, each one's children are complete when it is reached.
    for (std::size_t reversed = widget_elements_.size(); reversed > 0U; --reversed) {
        const std::size_t index = reversed - 1U;
        const Widget& widget = definition_.widgets[index];
        XmlElement& element = widget_elements_[index];
        element.children.reserve(widget.children.size());
        for (const WidgetIndex child : widget.children) {
            element.children.push_back(std::move(widget_elements_[child.value]));
        }
    }
    std::int64_t width = 0;
    std::int64_t height = 0;
    XmlElement display{};
    display.name = flow() ? "flex-panel" : "panel";
    Address root{};
    root.application = definition_.application_id;
    const std::string root_id = "a661.ua" + std::to_string(root.application);
    const bool control_root = options_.root == TranslationRoot::control;
    if (control_root) {
        display.attributes.push_back(XmlAttribute{"xmlns", "urn:gui-forms:form:1"});
    }
    display.attributes.push_back(XmlAttribute{"id", root_id + ".display"});
    for (std::size_t index = 0U; index < layer_elements_.size(); ++index) {
        const Layer& layer = definition_.layers[index];
        width = std::max(width, layer.width);
        height = std::max(height, layer.height);
        XmlElement& element = layer_elements_[index];
        element.children.reserve(layer.roots.size());
        for (const WidgetIndex child : layer.roots) {
            element.children.push_back(std::move(widget_elements_[child.value]));
        }
        display.children.push_back(std::move(element));
    }
    if (flow()) {
        display.attributes.push_back(XmlAttribute{"margin", "0"});
        display.attributes.push_back(XmlAttribute{"style", std::string(display_flow_style)});
    } else {
        display.attributes.push_back(XmlAttribute{"bounds", bounds_text(0, 0, width, height)});
    }
    display.attributes.push_back(XmlAttribute{"classes", "a661-display"});
    // A control root is the display panel alone.
    XmlElement form{};
    form.name = "form";
    form.attributes.push_back(XmlAttribute{"xmlns", "urn:gui-forms:form:1"});
    form.attributes.push_back(XmlAttribute{"id", root_id});
    std::string title = options_.title;
    if (title.empty()) {
        title = definition_.name.empty() ? "ARINC 661 application " + std::to_string(root.application)
                                         : definition_.name;
    }
    form.attributes.push_back(XmlAttribute{"text", std::move(title)});
    form.attributes.push_back(XmlAttribute{"client-size", scaled(width) + " " + scaled(height)});
    form.children.push_back(std::move(display));
    if (control_root) {
        XmlElement panel = std::move(form.children.front());
        form = std::move(panel);
    }
    // The form is three levels deeper than the widgets' nesting, and its
    // lists can be longer than one input value: limits above the reader's.
    XmlLimits limits{};
    limits.maximum_input_bytes = 64U * 1024U * 1024U;
    limits.maximum_depth = 128U;
    limits.maximum_elements = 1U << 20U;
    limits.maximum_value_bytes = 4U * 1024U * 1024U;
    XmlWriteOptions write_options{};
    const XmlWriteResult written = write_xml(form, write_options, limits);
    if (!written) {
        std::vector<Refusal> refusals{};
        Refusal refusal{};
        refusal.code = RefusalCode::unsupported_value;
        refusal.construct = "form";
        refusal.detail = "the form exceeds the writer's limits: " + std::string(xml_error_name(written.error));
        refusals.push_back(std::move(refusal));
        return Translation::refused(std::move(refusals));
    }
    TranslatedForm translated{};
    translated.form_text = written.text;
    translated.table = AddressTable(std::move(entries_), options_.first_entry_index);
    return Translation::translated(std::move(translated));
}

void Translator::refuse(const RefusalCode code, const XmlSourcePosition position, std::string construct,
                        std::string detail) {
    Refusal refusal{};
    refusal.code = code;
    refusal.position = position;
    refusal.construct = std::move(construct);
    refusal.detail = std::move(detail);
    refusals_.push_back(std::move(refusal));
}

} // namespace

std::string stable_id_for(const Address& address) {
    std::string id = "a661.ua" + std::to_string(address.application) + ".layer" + std::to_string(address.layer);
    if (address.widget != 0U) {
        id.append(".w");
        id.append(std::to_string(address.widget));
    }
    return id;
}

std::string_view event_id_name(const EventId event) noexcept {
    switch (event) {
    case EventId::first_visible_entry_change:
        return "A661_EVT_FIRST_VIS_ENTRY_CHANGE";
    case EventId::selected_entry_change:
        return "A661_EVT_SEL_ENTRY_CHANGE";
    case EventId::selection:
        return "A661_EVT_SELECTION";
    case EventId::state_change:
        return "A661_EVT_STATE_CHANGE";
    case EventId::string_change:
        return "A661_EVT_STRING_CHANGE";
    case EventId::string_change_aborted:
        return "A661_EVT_STRING_CHANGE_ABORTED";
    case EventId::string_confirmed:
        return "A661_EVT_STRING_CONFIRMED";
    case EventId::tabbed_panel_change:
        return "A661_EVT_TABBED_PANEL_CHANGE";
    case EventId::value_change:
        return "A661_EVT_VALUE_CHANGE";
    case EventId::edit_box_opened:
        return "A661_EVT_EDITBOX_OPENED";
    }
    return std::string_view{};
}

AddressTable::AddressTable(std::vector<AddressEntry> entries, const std::uint32_t first_entry_index) noexcept
    : entries_(std::move(entries)), first_entry_index_(first_entry_index) {
    std::sort(entries_.begin(), entries_.end(), EntryAddressOrder{});
}

std::span<const AddressEntry> AddressTable::entries() const& noexcept {
    const std::span<const AddressEntry> all(entries_.data(), entries_.size());
    return all;
}

const AddressEntry* AddressTable::find(const Address& address) const& noexcept {
    const std::vector<AddressEntry>::const_iterator found =
        std::lower_bound(entries_.begin(), entries_.end(), address, EntryBelow{});
    if (found == entries_.end() || !((*found).address == address)) {
        return nullptr;
    }
    return &(*found);
}

Translation::Translation(std::variant<TranslatedForm, std::vector<Refusal>> state) noexcept
    : state_(std::move(state)) {}

Translation Translation::translated(TranslatedForm form) {
    Translation result(std::variant<TranslatedForm, std::vector<Refusal>>(std::in_place_type<TranslatedForm>,
                                                                           std::move(form)));
    return result;
}

Translation Translation::refused(std::vector<Refusal> refusals) {
    Translation result(std::variant<TranslatedForm, std::vector<Refusal>>(std::in_place_type<std::vector<Refusal>>,
                                                                           std::move(refusals)));
    return result;
}

const TranslatedForm* Translation::form() const& noexcept {
    const TranslatedForm* const form = std::get_if<TranslatedForm>(&state_);
    return form;
}

const std::vector<Refusal>* Translation::refusals() const& noexcept {
    const std::vector<Refusal>* const refusals = std::get_if<std::vector<Refusal>>(&state_);
    return refusals;
}

Translation translate_definition(const Definition& definition, const TranslationOptions& options) {
    Translator translator(definition, options);
    Translation translation = translator.run();
    return translation;
}

} // namespace gui_forms::a661
