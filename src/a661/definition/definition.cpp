// The DF reader (definition.hpp). One pass over the flat document that
// GUI.Forms' bounded XML reader gives, with locations, fills the model in
// document order; a second pass over the model reads the properties the
// model interprets (identities, extents, the supplement), checks widget
// types against the widget map and indexes the idents. Refusals from both
// passes are sorted by position at the end.

#include "gui_forms/a661/definition/definition.hpp"

#include "gui_forms/a661/widget_types/widget_types.hpp"

#include "../values/values.hpp"

#include "../../core/xml/xml_document/xml_document.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#if defined(GUI_FORMS_HIGH_INTEGRITY)
#error "gui_forms.a661 is not built in a high-integrity build: its reader allocates per document"
#endif

namespace gui_forms::a661 {

namespace {

// The vocabulary's element and attribute names.
constexpr std::string_view definition_element = "a661_df";
constexpr std::string_view model_element = "model";
constexpr std::string_view layer_element = "a661_layer";
constexpr std::string_view widget_element = "a661_widget";
constexpr std::string_view property_element = "prop";
constexpr std::string_view array_element = "arrayprop";
constexpr std::string_view entry_element = "entry";
constexpr std::string_view name_attribute = "name";
constexpr std::string_view value_attribute = "value";
constexpr std::string_view type_attribute = "type";
constexpr std::string_view library_version_attribute = "library_version";
constexpr std::string_view supplement_attribute = "supp_version";

constexpr std::uint64_t largest_ident = 0xFFFFU;
constexpr std::uint64_t largest_library_version = 0xFFFFFFFFU;
constexpr std::uint64_t largest_supplement = 0xFFU;

// Line and column of a byte offset, as XmlSourcePosition counts them: lines
// end at CR LF, CR or LF; a column counts Unicode scalar values (bytes that
// are not UTF-8 continuation bytes) from the line's start. Made once per
// document: the line starts, and the scalar values before every block of
// block_bytes, so a lookup counts at most two partial blocks whatever the
// line's length (a DF on one line costs its elements, not elements x line).
class PositionFinder final {
public:
    explicit PositionFinder(std::string_view text) : text_(text) {
        starts_.push_back(0U);
        scalars_before_block_.reserve(text_.size() / block_bytes + 1U);
        std::uint32_t scalars = 0U;
        std::size_t index = 0U;
        while (index < text_.size()) {
            if (index % block_bytes == 0U) {
                scalars_before_block_.push_back(scalars);
            }
            const char character = text_[index];
            scalars += starts_scalar(character) ? 1U : 0U;
            ++index;
            if (character == '\r' && index < text_.size() && text_[index] == '\n') {
                if (index % block_bytes == 0U) {
                    scalars_before_block_.push_back(scalars);
                }
                scalars += 1U;
                ++index;
            }
            if (character == '\r' || character == '\n') {
                starts_.push_back(index);
            }
        }
        if (index % block_bytes == 0U) {
            scalars_before_block_.push_back(scalars);
        }
    }

    [[nodiscard]] XmlSourcePosition locate(std::size_t offset) const noexcept {
        const std::size_t bounded = std::min(offset, text_.size());
        const std::vector<std::size_t>::const_iterator after =
            std::upper_bound(starts_.begin(), starts_.end(), bounded);
        const std::size_t line_index = static_cast<std::size_t>(after - starts_.begin()) - 1U;
        const std::size_t line_start = starts_[line_index];
        const std::uint32_t column = 1U + (scalars_before(bounded) - scalars_before(line_start));
        XmlSourcePosition position{};
        position.byte_offset = bounded;
        position.line = static_cast<std::uint32_t>(line_index + 1U);
        position.column = column;
        return position;
    }

private:
    static constexpr std::size_t block_bytes = 64U;

    [[nodiscard]] static bool starts_scalar(const char character) noexcept {
        const unsigned char byte = static_cast<unsigned char>(character);
        const bool result = (byte & 0xC0U) != 0x80U;
        return result;
    }

    // The scalar values in text_[0, offset): the block's count, then the
    // bytes of its partial block.
    [[nodiscard]] std::uint32_t scalars_before(const std::size_t offset) const noexcept {
        const std::size_t block = offset / block_bytes;
        std::uint32_t scalars = scalars_before_block_[block];
        for (std::size_t index = block * block_bytes; index < offset; ++index) {
            scalars += starts_scalar(text_[index]) ? 1U : 0U;
        }
        return scalars;
    }

    std::string_view text_;
    std::vector<std::size_t> starts_{};
    // scalars_before_block_[k]: the scalar values before byte k x block_bytes,
    // for every k up to text_.size() / block_bytes.
    std::vector<std::uint32_t> scalars_before_block_{};
};

// What an open element is, by its walk depth.
enum class FrameKind : std::uint8_t {
    definition,
    definition_model,
    layer,
    layer_model,
    widget,
    widget_model,
    array,
};

struct Frame final {
    FrameKind kind{FrameKind::definition};
    // The layer or widget; for an array, the widget whose last array it is.
    std::uint32_t index{};
    // Whether a model was read inside this element.
    bool model_read{};
};

// Orders property indices by name, then by document order.
struct PropertyNameOrder final {
    const std::vector<Property>* properties{};

    [[nodiscard]] bool operator()(const std::uint32_t left, const std::uint32_t right) const noexcept {
        const std::string& left_name = (*properties)[left].name;
        const std::string& right_name = (*properties)[right].name;
        if (left_name != right_name) {
            return left_name < right_name;
        }
        return left < right;
    }
};

struct IdentOrder final {
    [[nodiscard]] bool operator()(const IdentEntry& left, const IdentEntry& right) const noexcept {
        if (left.ident != right.ident) {
            return left.ident < right.ident;
        }
        return left.widget.value < right.widget.value;
    }
};

struct IdentBelow final {
    [[nodiscard]] bool operator()(const IdentEntry& entry, const std::uint16_t ident) const noexcept {
        return entry.ident < ident;
    }
};

struct RefusalOrder final {
    [[nodiscard]] bool operator()(const Refusal& left, const Refusal& right) const noexcept {
        return left.position.byte_offset < right.position.byte_offset;
    }
};

class DefinitionReader final {
public:
    DefinitionReader(const stxlib::xml::Document& document, const PositionFinder& positions,
                     const XmlLimits& limits) noexcept
        : document_(document), positions_(positions), limits_(limits) {}

    // Fills `definition` from the document, whose root is a661_df.
    void read(Definition& definition);

private:
    void read_root(stxlib::xml::NodeRef root, Definition& definition);
    void read_child(stxlib::xml::NodeRef node, std::uint32_t depth, std::vector<Frame>& frames,
                    Definition& definition);
    void read_property(stxlib::xml::NodeRef node, std::vector<Property>& properties);
    void read_entry(stxlib::xml::NodeRef node, ArrayProperty& array);
    // Refuses every attribute of `node` but the admitted ones (an empty
    // name admits nothing).
    void check_attributes(stxlib::xml::NodeRef node, std::string_view first_admitted,
                          std::string_view second_admitted, std::string_view third_admitted);
    void refuse_element(stxlib::xml::NodeRef node, std::string_view place);

    void interpret(Definition& definition);
    void interpret_layer(std::uint32_t layer, Definition& definition);
    void interpret_widget(std::uint32_t widget, Definition& definition);
    // The property `name` of an owner as an ident (1..65535), or 0 with a
    // refusal; `required` refuses its absence.
    [[nodiscard]] std::uint16_t ident_property(const std::vector<Property>& properties, std::string_view name,
                                               XmlSourcePosition owner, bool required);
    [[nodiscard]] std::int64_t extent_property(const std::vector<Property>& properties, std::string_view name,
                                               XmlSourcePosition owner);
    void refuse_repeated_properties(const std::vector<Property>& properties);
    void index_idents(Definition& definition);
    void refuse_repeated_layers(const Definition& definition);

    void refuse(RefusalCode code, XmlSourcePosition position, std::string construct, std::string detail);
    [[nodiscard]] XmlSourcePosition element_position(stxlib::xml::NodeRef node) const noexcept;
    [[nodiscard]] XmlSourcePosition attribute_position(stxlib::xml::NodeRef node, std::uint32_t attribute) const noexcept;

    const stxlib::xml::Document& document_;
    const PositionFinder& positions_;
    const XmlLimits& limits_;
    std::vector<Refusal> refusals_{};
};

const Property* find_named(std::vector<Property>&& properties, std::string_view name) = delete;

[[nodiscard]] const Property* find_named(const std::vector<Property>& properties, const std::string_view name) noexcept {
    for (const Property& property : properties) {
        if (property.name == name) {
            return &property;
        }
    }
    return nullptr;
}

void DefinitionReader::read(Definition& definition) {
    const stxlib::xml::NodeRef root = document_.root();
    read_root(root, definition);
    // One frame per open element, by walk depth (1 for the root); the
    // reader admitted at most limits_.maximum_depth levels.
    std::vector<Frame> frames(static_cast<std::size_t>(limits_.maximum_depth) + 1U);
    frames[1].kind = FrameKind::definition;
    stxlib::xml::Walk walk(document_, root);
    stxlib::xml::WalkStep step = walk.next();
    while (step.event != stxlib::xml::WalkEvent::finished) {
        if (step.event == stxlib::xml::WalkEvent::start_element && step.depth > 1U) {
            read_child(step.node, step.depth, frames, definition);
            // A child the reader does not descend into is skipped whole.
            if (frames[step.depth].kind == FrameKind::definition) {
                walk.skip_content();
            }
        }
        step = walk.next();
    }
    interpret(definition);
    std::stable_sort(refusals_.begin(), refusals_.end(), RefusalOrder{});
    definition.refusals = std::move(refusals_);
}

void DefinitionReader::read_root(const stxlib::xml::NodeRef root, Definition& definition) {
    const XmlSourcePosition position = element_position(root);
    check_attributes(root, name_attribute, library_version_attribute, supplement_attribute);
    const std::optional<std::string_view> name = gui_forms::detail::xml_find_attribute(document_, root, name_attribute);
    if (name.has_value()) {
        definition.name = std::string(*name);
    }
    const std::optional<std::string_view> library =
        gui_forms::detail::xml_find_attribute(document_, root, library_version_attribute);
    if (library.has_value()) {
        const std::optional<std::uint64_t> version = a661::detail::parse_unsigned(*library, largest_library_version);
        if (version.has_value()) {
            definition.library_version = static_cast<std::uint32_t>(*version);
        } else {
            refuse(RefusalCode::invalid_value, position, std::string(library_version_attribute),
                   "not an unsigned 32-bit integer");
        }
    }
    const std::optional<std::string_view> supplement =
        gui_forms::detail::xml_find_attribute(document_, root, supplement_attribute);
    if (!supplement.has_value()) {
        refuse(RefusalCode::missing_property, position, std::string(supplement_attribute),
               "a DF names the supplement it is written to");
        return;
    }
    const std::optional<std::uint64_t> number = a661::detail::parse_unsigned(*supplement, largest_supplement);
    if (!number.has_value()) {
        refuse(RefusalCode::invalid_value, position, std::string(supplement_attribute), "not a supplement number");
        return;
    }
    definition.supplement = static_cast<std::uint8_t>(*number);
    if (definition.supplement < earliest_supplement || definition.supplement > latest_supplement) {
        refuse(RefusalCode::unsupported_supplement, position, std::string(supplement_attribute),
               "GUI.Forms holds the widget definitions of Supplements 2 to 7");
    }
}

// Reads the element `node` at `depth` under the frame at depth - 1, and
// sets the frame at `depth` to what it opens. A frame of kind definition at
// `depth` (no element opens one below the root) means the element is not
// descended into.
void DefinitionReader::read_child(const stxlib::xml::NodeRef node, const std::uint32_t depth,
                                  std::vector<Frame>& frames, Definition& definition) {
    Frame& parent = frames[depth - 1U];
    Frame& opened = frames[depth];
    opened = Frame{};
    const std::string_view name = gui_forms::detail::xml_name(document_, node);
    const XmlSourcePosition position = element_position(node);
    switch (parent.kind) {
    case FrameKind::definition:
        if (name == model_element && !parent.model_read) {
            parent.model_read = true;
            check_attributes(node, std::string_view{}, std::string_view{}, std::string_view{});
            opened.kind = FrameKind::definition_model;
            return;
        }
        if (name == layer_element) {
            check_attributes(node, name_attribute, std::string_view{}, std::string_view{});
            Layer layer{};
            const std::optional<std::string_view> written = gui_forms::detail::xml_find_attribute(document_, node, name_attribute);
            layer.name = written.has_value() ? std::string(*written) : std::string();
            layer.position = position;
            opened.kind = FrameKind::layer;
            opened.index = static_cast<std::uint32_t>(definition.layers.size());
            definition.layers.push_back(std::move(layer));
            return;
        }
        refuse_element(node, "a DF holds one model and its layers");
        return;
    case FrameKind::layer:
    case FrameKind::widget:
        if (name == model_element && !parent.model_read) {
            parent.model_read = true;
            check_attributes(node, std::string_view{}, std::string_view{}, std::string_view{});
            opened.kind = parent.kind == FrameKind::layer ? FrameKind::layer_model : FrameKind::widget_model;
            opened.index = parent.index;
            return;
        }
        if (name == widget_element) {
            check_attributes(node, name_attribute, type_attribute, std::string_view{});
            Widget widget{};
            const std::optional<std::string_view> written = gui_forms::detail::xml_find_attribute(document_, node, name_attribute);
            widget.name = written.has_value() ? std::string(*written) : std::string();
            const std::optional<std::string_view> type = gui_forms::detail::xml_find_attribute(document_, node, type_attribute);
            if (type.has_value()) {
                widget.type = std::string(*type);
            } else {
                refuse(RefusalCode::missing_property, position, std::string(type_attribute),
                       "a widget names its type");
            }
            widget.position = position;
            const WidgetIndex index{static_cast<std::uint32_t>(definition.widgets.size())};
            if (parent.kind == FrameKind::layer) {
                widget.layer = LayerIndex{parent.index};
                definition.layers[parent.index].roots.push_back(index);
            } else {
                Widget& owner = definition.widgets[parent.index];
                widget.layer = owner.layer;
                widget.parent = WidgetIndex{parent.index};
                owner.children.push_back(index);
            }
            opened.kind = FrameKind::widget;
            opened.index = index.value;
            definition.widgets.push_back(std::move(widget));
            return;
        }
        refuse_element(node, parent.kind == FrameKind::layer ? "a layer holds one model and its widgets"
                                                             : "a widget holds one model and its child widgets");
        return;
    case FrameKind::definition_model:
        if (name == property_element) {
            read_property(node, definition.properties);
            return;
        }
        refuse_element(node, "a model holds properties");
        return;
    case FrameKind::layer_model:
        if (name == property_element) {
            read_property(node, definition.layers[parent.index].properties);
            return;
        }
        refuse_element(node, "a layer's model holds properties");
        return;
    case FrameKind::widget_model:
        if (name == property_element) {
            read_property(node, definition.widgets[parent.index].properties);
            return;
        }
        if (name == array_element) {
            check_attributes(node, name_attribute, std::string_view{}, std::string_view{});
            ArrayProperty array{};
            const std::optional<std::string_view> written = gui_forms::detail::xml_find_attribute(document_, node, name_attribute);
            if (written.has_value()) {
                array.name = std::string(*written);
            } else {
                refuse(RefusalCode::missing_property, position, std::string(name_attribute),
                       "an array property is named");
            }
            array.position = position;
            definition.widgets[parent.index].arrays.push_back(std::move(array));
            opened.kind = FrameKind::array;
            opened.index = parent.index;
            return;
        }
        refuse_element(node, "a widget's model holds properties and array properties");
        return;
    case FrameKind::array:
        if (name == entry_element) {
            read_entry(node, definition.widgets[parent.index].arrays.back());
            return;
        }
        refuse_element(node, "an array property holds value entries");
        return;
    }
    refuse_element(node, "an element the reader does not take");
}

void DefinitionReader::read_property(const stxlib::xml::NodeRef node, std::vector<Property>& properties) {
    check_attributes(node, name_attribute, value_attribute, std::string_view{});
    if (gui_forms::detail::xml_has_element_children(document_, node)) {
        refuse_element(node, "a property holds no elements");
    }
    const XmlSourcePosition position = element_position(node);
    const std::optional<std::string_view> name = gui_forms::detail::xml_find_attribute(document_, node, name_attribute);
    const std::optional<std::string_view> value = gui_forms::detail::xml_find_attribute(document_, node, value_attribute);
    if (!name.has_value()) {
        refuse(RefusalCode::missing_property, position, std::string(name_attribute), "a property is named");
        return;
    }
    if (!value.has_value()) {
        refuse(RefusalCode::missing_property, position, std::string(*name), "a property has a value");
        return;
    }
    Property property{};
    property.name = std::string(*name);
    property.value = std::string(*value);
    property.position = position;
    properties.push_back(std::move(property));
}

void DefinitionReader::read_entry(const stxlib::xml::NodeRef node, ArrayProperty& array) {
    check_attributes(node, value_attribute, std::string_view{}, std::string_view{});
    if (gui_forms::detail::xml_has_element_children(document_, node)) {
        refuse_element(node, "an entry holds no elements");
    }
    const std::optional<std::string_view> value = gui_forms::detail::xml_find_attribute(document_, node, value_attribute);
    if (!value.has_value()) {
        refuse(RefusalCode::missing_property, element_position(node), std::string(value_attribute),
               "an entry has a value");
        return;
    }
    array.entries.push_back(std::string(*value));
}

void DefinitionReader::check_attributes(const stxlib::xml::NodeRef node, const std::string_view first_admitted,
                                        const std::string_view second_admitted,
                                        const std::string_view third_admitted) {
    const std::uint32_t count = static_cast<std::uint32_t>(document_.attribute_count(node));
    for (std::uint32_t attribute = 0U; attribute < count; ++attribute) {
        const std::string_view name = gui_forms::detail::xml_attribute_name(document_, node, attribute);
        const bool admitted = (!first_admitted.empty() && name == first_admitted) ||
                              (!second_admitted.empty() && name == second_admitted) ||
                              (!third_admitted.empty() && name == third_admitted);
        if (admitted) {
            continue;
        }
        refuse(RefusalCode::unsupported_attribute, attribute_position(node, attribute), std::string(name),
               "the element " + std::string(gui_forms::detail::xml_name(document_, node)) + " has no such attribute");
    }
}

void DefinitionReader::refuse_element(const stxlib::xml::NodeRef node, const std::string_view place) {
    refuse(RefusalCode::unsupported_element, element_position(node), std::string(gui_forms::detail::xml_name(document_, node)),
           std::string(place));
}

void DefinitionReader::interpret(Definition& definition) {
    refuse_repeated_properties(definition.properties);
    const XmlSourcePosition root = element_position(document_.root());
    definition.application_id = ident_property(definition.properties, "ApplicationId", root, true);
    for (std::uint32_t layer = 0U; layer < definition.layers.size(); ++layer) {
        interpret_layer(layer, definition);
    }
    for (std::uint32_t widget = 0U; widget < definition.widgets.size(); ++widget) {
        interpret_widget(widget, definition);
    }
    refuse_repeated_layers(definition);
    index_idents(definition);
}

void DefinitionReader::interpret_layer(const std::uint32_t index, Definition& definition) {
    Layer& layer = definition.layers[index];
    refuse_repeated_properties(layer.properties);
    layer.layer_id = ident_property(layer.properties, "LayerId", layer.position, true);
    const Property* const context = find_named(layer.properties, "ContextNumber");
    if (context != nullptr) {
        const std::optional<std::uint64_t> number = a661::detail::parse_unsigned((*context).value, largest_ident);
        if (number.has_value()) {
            layer.context_number = static_cast<std::uint16_t>(*number);
        } else {
            refuse(RefusalCode::invalid_value, (*context).position, (*context).name, "not an unsigned 16-bit integer");
        }
    }
    layer.width = extent_property(layer.properties, "Width", layer.position);
    layer.height = extent_property(layer.properties, "Height", layer.position);
}

void DefinitionReader::interpret_widget(const std::uint32_t index, Definition& definition) {
    Widget& widget = definition.widgets[index];
    refuse_repeated_properties(widget.properties);
    widget.ident = ident_property(widget.properties, "WidgetIdent", widget.position, true);
    if (widget.type.empty()) {
        return;
    }
    const WidgetType* const type = find_widget_type(widget.type);
    if (type == nullptr) {
        refuse(RefusalCode::unknown_widget_type, widget.position, widget.type,
               "no widget type of Supplements 2 to 7 has this name");
        return;
    }
    const bool supplement_valid =
        definition.supplement >= earliest_supplement && definition.supplement <= latest_supplement;
    if (supplement_valid && !widget_type_in_supplement(*type, definition.supplement)) {
        refuse(RefusalCode::widget_type_not_in_supplement, widget.position, widget.type,
               "the DF's supplement has no such widget type");
    }
    if (!(*type).container) {
        for (const WidgetIndex child : widget.children) {
            refuse(RefusalCode::child_not_admitted, definition.widgets[child.value].position,
                   definition.widgets[child.value].type, widget.type + " holds no widgets");
        }
    }
}

std::uint16_t DefinitionReader::ident_property(const std::vector<Property>& properties, const std::string_view name,
                                               const XmlSourcePosition owner, const bool required) {
    const Property* const property = find_named(properties, name);
    if (property == nullptr) {
        if (required) {
            refuse(RefusalCode::missing_property, owner, std::string(name), "required");
        }
        return 0U;
    }
    const std::optional<std::uint64_t> value = a661::detail::parse_unsigned((*property).value, largest_ident);
    if (!value.has_value() || *value == 0U) {
        refuse(RefusalCode::invalid_value, (*property).position, (*property).name, "not an ident from 1 to 65535");
        return 0U;
    }
    const std::uint16_t ident = static_cast<std::uint16_t>(*value);
    return ident;
}

std::int64_t DefinitionReader::extent_property(const std::vector<Property>& properties, const std::string_view name,
                                               const XmlSourcePosition owner) {
    const Property* const property = find_named(properties, name);
    if (property == nullptr) {
        refuse(RefusalCode::missing_property, owner, std::string(name), "required");
        return 0;
    }
    const std::optional<std::int64_t> value = a661::detail::parse_signed((*property).value);
    if (!value.has_value() || *value <= 0) {
        refuse(RefusalCode::invalid_value, (*property).position, (*property).name, "not a positive extent");
        return 0;
    }
    return *value;
}

void DefinitionReader::refuse_repeated_properties(const std::vector<Property>& properties) {
    if (properties.size() < 2U) {
        return;
    }
    std::vector<std::uint32_t> order(properties.size());
    for (std::uint32_t index = 0U; index < order.size(); ++index) {
        order[index] = index;
    }
    PropertyNameOrder by_name{};
    by_name.properties = &properties;
    std::sort(order.begin(), order.end(), by_name);
    for (std::size_t index = 1U; index < order.size(); ++index) {
        const Property& previous = properties[order[index - 1U]];
        const Property& current = properties[order[index]];
        if (previous.name == current.name) {
            refuse(RefusalCode::repeated_property, current.position, current.name, "written before in this model");
        }
    }
}

void DefinitionReader::index_idents(Definition& definition) {
    for (std::uint32_t index = 0U; index < definition.widgets.size(); ++index) {
        const Widget& widget = definition.widgets[index];
        if (widget.ident == 0U) {
            continue;
        }
        IdentEntry entry{};
        entry.ident = widget.ident;
        entry.widget = WidgetIndex{index};
        definition.layers[widget.layer.value].idents.push_back(entry);
    }
    for (Layer& layer : definition.layers) {
        std::sort(layer.idents.begin(), layer.idents.end(), IdentOrder{});
        std::vector<IdentEntry> kept{};
        kept.reserve(layer.idents.size());
        for (const IdentEntry& entry : layer.idents) {
            if (!kept.empty() && kept.back().ident == entry.ident) {
                const Widget& repeated = definition.widgets[entry.widget.value];
                refuse(RefusalCode::repeated_ident, repeated.position, "WidgetIdent",
                       "ident " + std::to_string(entry.ident) + " names another widget of this layer");
                continue;
            }
            kept.push_back(entry);
        }
        layer.idents = std::move(kept);
    }
}

void DefinitionReader::refuse_repeated_layers(const Definition& definition) {
    std::vector<IdentEntry> layers{};
    layers.reserve(definition.layers.size());
    for (std::uint32_t index = 0U; index < definition.layers.size(); ++index) {
        if (definition.layers[index].layer_id == 0U) {
            continue;
        }
        IdentEntry entry{};
        entry.ident = definition.layers[index].layer_id;
        entry.widget = WidgetIndex{index};
        layers.push_back(entry);
    }
    std::sort(layers.begin(), layers.end(), IdentOrder{});
    for (std::size_t index = 1U; index < layers.size(); ++index) {
        if (layers[index].ident == layers[index - 1U].ident) {
            refuse(RefusalCode::repeated_ident, definition.layers[layers[index].widget.value].position, "LayerId",
                   "layer " + std::to_string(layers[index].ident) + " is another layer of this DF");
        }
    }
}

void DefinitionReader::refuse(const RefusalCode code, const XmlSourcePosition position, std::string construct,
                              std::string detail) {
    Refusal refusal{};
    refusal.code = code;
    refusal.position = position;
    refusal.construct = std::move(construct);
    refusal.detail = std::move(detail);
    refusals_.push_back(std::move(refusal));
}

XmlSourcePosition DefinitionReader::element_position(const stxlib::xml::NodeRef node) const noexcept {
    const std::size_t offset = document_.location(node).start_offset;
    const XmlSourcePosition position = positions_.locate(offset);
    return position;
}

XmlSourcePosition DefinitionReader::attribute_position(const stxlib::xml::NodeRef node,
                                                       const std::uint32_t attribute) const noexcept {
    const std::size_t offset = document_.attribute_location(node, attribute).name_offset;
    const XmlSourcePosition position = positions_.locate(offset);
    return position;
}

} // namespace

std::string_view refusal_code_name(const RefusalCode code) noexcept {
    switch (code) {
    case RefusalCode::unsupported_supplement:
        return "unsupported_supplement";
    case RefusalCode::unsupported_element:
        return "unsupported_element";
    case RefusalCode::unsupported_attribute:
        return "unsupported_attribute";
    case RefusalCode::missing_property:
        return "missing_property";
    case RefusalCode::invalid_value:
        return "invalid_value";
    case RefusalCode::repeated_property:
        return "repeated_property";
    case RefusalCode::repeated_ident:
        return "repeated_ident";
    case RefusalCode::unknown_widget_type:
        return "unknown_widget_type";
    case RefusalCode::widget_type_not_in_supplement:
        return "widget_type_not_in_supplement";
    case RefusalCode::child_not_admitted:
        return "child_not_admitted";
    case RefusalCode::unsupported_widget_type:
        return "unsupported_widget_type";
    case RefusalCode::unsupported_property:
        return "unsupported_property";
    case RefusalCode::unsupported_value:
        return "unsupported_value";
    }
    return std::string_view{};
}

std::string_view read_error_name(const ReadError error) noexcept {
    switch (error) {
    case ReadError::xml_invalid:
        return "xml_invalid";
    case ReadError::not_a_definition:
        return "not_a_definition";
    }
    return std::string_view{};
}

const Property* Widget::find_property(const std::string_view property_name) const& noexcept {
    const Property* const found = find_named(properties, property_name);
    return found;
}

const ArrayProperty* Widget::find_array(const std::string_view array_name) const& noexcept {
    for (const ArrayProperty& array : arrays) {
        if (array.name == array_name) {
            return &array;
        }
    }
    return nullptr;
}

const Property* Layer::find_property(const std::string_view property_name) const& noexcept {
    const Property* const found = find_named(properties, property_name);
    return found;
}

std::optional<LayerIndex> Definition::find_layer(const std::uint16_t layer_id) const noexcept {
    for (std::uint32_t index = 0U; index < layers.size(); ++index) {
        if (layers[index].layer_id == layer_id) {
            return LayerIndex{index};
        }
    }
    return std::nullopt;
}

std::optional<WidgetIndex> Definition::find_widget(const LayerIndex layer, const std::uint16_t ident) const noexcept {
    if (layer.value >= layers.size()) {
        return std::nullopt;
    }
    const std::vector<IdentEntry>& idents = layers[layer.value].idents;
    const std::vector<IdentEntry>::const_iterator found =
        std::lower_bound(idents.begin(), idents.end(), ident, IdentBelow{});
    if (found == idents.end() || (*found).ident != ident) {
        return std::nullopt;
    }
    return (*found).widget;
}

DefinitionRead::DefinitionRead(std::variant<Definition, ReadFailure> state) noexcept : state_(std::move(state)) {}

DefinitionRead DefinitionRead::read(Definition definition) {
    DefinitionRead result(std::variant<Definition, ReadFailure>(std::in_place_type<Definition>, std::move(definition)));
    return result;
}

DefinitionRead DefinitionRead::failed(const ReadFailure failure) {
    DefinitionRead result(std::variant<Definition, ReadFailure>(std::in_place_type<ReadFailure>, failure));
    return result;
}

const Definition* DefinitionRead::definition() const& noexcept {
    const Definition* const definition = std::get_if<Definition>(&state_);
    return definition;
}

const ReadFailure* DefinitionRead::failure() const& noexcept {
    const ReadFailure* const failure = std::get_if<ReadFailure>(&state_);
    return failure;
}

XmlLimits definition_xml_limits() noexcept {
    const XmlLimits limits{};
    return limits;
}

DefinitionRead read_definition_xml(const std::string_view utf8, const XmlLimits& limits) {
    gui_forms::detail::XmlHeldDocument held{};
    const gui_forms::detail::XmlDocumentRead read =
        gui_forms::detail::read_xml_document(gui_forms::detail::XmlReader::form, utf8, limits, held);
    if (!read.succeeded()) {
        ReadFailure failure{};
        failure.error = ReadError::xml_invalid;
        failure.xml_error = gui_forms::detail::public_xml_error(read);
        failure.position = read.position;
        return DefinitionRead::failed(failure);
    }
    const stxlib::xml::Document& document = held.document();
    const PositionFinder positions(utf8);
    const stxlib::xml::NodeRef root = document.root();
    if (gui_forms::detail::xml_name(document, root) != definition_element) {
        ReadFailure failure{};
        failure.error = ReadError::not_a_definition;
        failure.position = positions.locate(document.location(root).start_offset);
        return DefinitionRead::failed(failure);
    }
    Definition definition{};
    DefinitionReader reader(document, positions, limits);
    reader.read(definition);
    return DefinitionRead::read(std::move(definition));
}

} // namespace gui_forms::a661
