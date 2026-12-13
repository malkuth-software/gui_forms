#pragma once

// GUI.Forms A661 definition files (gui_forms.a661, GUIForms::A661): an
// ARINC 661 definition file (DF) read into an indexed model.
//
//     const gui_forms::a661::DefinitionRead read = gui_forms::a661::read_definition_xml(text);
//     const gui_forms::a661::Definition* definition = read.definition();
//     if (definition == nullptr) {
//         // (*read.failure()).error, .xml_error, .position
//     }
//     for (const gui_forms::a661::Refusal& refusal : (*definition).refusals) {
//         // refusal.code, refusal.position, refusal.construct, refusal.detail
//     }
//
// The XML form of a DF, as the J661 project writes it (Supplements 2 to 7):
//
//     <a661_df name="..." library_version="0" supp_version="6">
//       <model><prop name="ApplicationId" value="1"/></model>
//       <a661_layer name="...">
//         <model><prop name="LayerId" value="1"/> ... </model>
//         <a661_widget name="..." type="A661_PUSH_BUTTON">
//           <model>
//             <prop name="WidgetIdent" value="2"/> ...
//             <arrayprop name="EntryList"><entry value="ONE"/> ... </arrayprop>
//           </model>
//           <a661_widget ...> ... </a661_widget>
//         </a661_widget>
//       </a661_layer>
//     </a661_df>
//
// The reader is GUI.Forms' bounded XML reader (xml_types.hpp) with source
// locations. It keeps every construct of that vocabulary in the model and
// records each one it does not take (extensions, symbol tables, structured
// properties, coordinate and structured array entries, any other element or
// attribute) as a Refusal with the place it was written. A model with
// refusals is complete for what it holds, and translate_definition
// (translation.hpp) refuses to translate it.
//
// The binary DF is not read. The J661 data GUI.Forms builds against gives
// each widget's creation structure (attribute order, sizes and padding) and
// the block codes, but not the DF and layer block headers or the widget
// creation command; a binary reader into this model waits for that text.
//
// Indices: widgets are in document order, so a widget's parent comes before
// it and a widget's descendants follow it before its next sibling. Each
// layer keeps its widgets' idents sorted for lookup by address.

#include "gui_forms/xml/types/xml_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace gui_forms::a661 {

// The supplements whose widget definitions GUI.Forms holds (the J661 data):
// a DF declaring another supplement is refused.
inline constexpr std::uint8_t earliest_supplement = 2U;
inline constexpr std::uint8_t latest_supplement = 7U;

// A widget's place in Definition::widgets.
struct WidgetIndex final {
    std::uint32_t value{};

    friend bool operator==(const WidgetIndex left, const WidgetIndex right) noexcept {
        return left.value == right.value;
    }
};

// A layer's place in Definition::layers.
struct LayerIndex final {
    std::uint32_t value{};

    friend bool operator==(const LayerIndex left, const LayerIndex right) noexcept {
        return left.value == right.value;
    }
};

// One `<prop name value/>`: the value as written, after XML decoding.
// position is the `<` of its element.
struct Property final {
    std::string name;
    std::string value;
    XmlSourcePosition position{};
};

// One `<arrayprop name>` of `<entry value/>` elements, in document order.
struct ArrayProperty final {
    std::string name;
    std::vector<std::string> entries;
    XmlSourcePosition position{};
};

// What a refusal concerns.
enum class RefusalCode : std::uint8_t {
    // The DF's supp_version is outside earliest_supplement..latest_supplement.
    unsupported_supplement,
    // An element the reader does not take (an extension, a symbol table, a
    // structured property or entry), or one in a place it does not admit.
    unsupported_element,
    // An attribute the vocabulary does not have on its element.
    unsupported_attribute,
    // A required attribute or property is absent.
    missing_property,
    // A value that is not of its property's kind (an integer, a decimal, a
    // flag) or outside its range.
    invalid_value,
    // One property name written twice in one model.
    repeated_property,
    // One WidgetIdent on two widgets of a layer, or one LayerId on two layers.
    repeated_ident,
    // A widget type that is no ARINC 661 widget of the data.
    unknown_widget_type,
    // A widget type the DF's supplement does not have.
    widget_type_not_in_supplement,
    // A child inside a widget type that holds none.
    child_not_admitted,
    // Translation: a widget type that GUI.Forms does not translate yet
    // (WidgetStatus other than translated, widget_types.hpp).
    unsupported_widget_type,
    // Translation: a property the widget type does not have.
    unsupported_property,
    // Translation: a value the form cannot express (a rotated label, a
    // vertical slider, a shown legend).
    unsupported_value,
};

[[nodiscard]] std::string_view refusal_code_name(RefusalCode code) noexcept;

// One construct refused, where it was written. construct names it (the
// element, attribute, property or widget type); detail says what is wrong.
struct Refusal final {
    RefusalCode code{RefusalCode::unsupported_element};
    XmlSourcePosition position{};
    std::string construct;
    std::string detail;
};

// One `<a661_widget>`. ident is its WidgetIdent, 0 when that is absent or
// refused (a refusal says so). type is as written (`A661_PUSH_BUTTON`).
struct Widget final {
    std::string type;
    std::string name;
    std::uint16_t ident{};
    LayerIndex layer{};
    // None for a widget directly in its layer.
    std::optional<WidgetIndex> parent{};
    // In document order.
    std::vector<WidgetIndex> children{};
    std::vector<Property> properties{};
    std::vector<ArrayProperty> arrays{};
    XmlSourcePosition position{};

    // The property named `property_name`, or null. Borrows from this widget.
    [[nodiscard]] const Property* find_property(std::string_view property_name) const& noexcept;
    const Property* find_property(std::string_view property_name) const&& = delete;
    [[nodiscard]] const ArrayProperty* find_array(std::string_view array_name) const& noexcept;
    const ArrayProperty* find_array(std::string_view array_name) const&& = delete;
};

// A layer's widget with one ident.
struct IdentEntry final {
    std::uint16_t ident{};
    WidgetIndex widget{};
};

// One `<a661_layer>`. layer_id is its LayerId, 0 when absent or refused.
// width and height are its Width and Height in the DF's screen units, 0 when
// absent or refused.
struct Layer final {
    std::string name;
    std::uint16_t layer_id{};
    std::uint16_t context_number{};
    std::int64_t width{};
    std::int64_t height{};
    // Its widgets without a parent widget, in document order.
    std::vector<WidgetIndex> roots{};
    // Every widget of the layer with an ident, sorted by ident; the first
    // of a repeated ident only.
    std::vector<IdentEntry> idents{};
    std::vector<Property> properties{};
    XmlSourcePosition position{};

    [[nodiscard]] const Property* find_property(std::string_view property_name) const& noexcept;
    const Property* find_property(std::string_view property_name) const&& = delete;
};

// One DF. application_id is its ApplicationId, 0 when absent or refused;
// supplement its supp_version, 0 when absent or refused.
struct Definition final {
    std::string name;
    std::uint32_t library_version{};
    std::uint8_t supplement{};
    std::uint16_t application_id{};
    std::vector<Property> properties{};
    std::vector<Layer> layers{};
    std::vector<Widget> widgets{};
    // Sorted by position.
    std::vector<Refusal> refusals{};

    // The layer with LayerId `layer_id`, or none.
    [[nodiscard]] std::optional<LayerIndex> find_layer(std::uint16_t layer_id) const noexcept;
    // The widget with WidgetIdent `ident` in `layer`, or none.
    [[nodiscard]] std::optional<WidgetIndex> find_widget(LayerIndex layer, std::uint16_t ident) const noexcept;
};

// Why a read produced no model.
enum class ReadError : std::uint8_t {
    // The text is not a document of the bounded XML subset: xml_error and
    // position say what and where.
    xml_invalid,
    // The root element is not `a661_df`.
    not_a_definition,
};

[[nodiscard]] std::string_view read_error_name(ReadError error) noexcept;

struct ReadFailure final {
    ReadError error{ReadError::xml_invalid};
    // XmlError::none unless error is xml_invalid.
    XmlError xml_error{XmlError::none};
    XmlSourcePosition position{};
};

// A read: its definition or its failure, never both.
class DefinitionRead final {
public:
    [[nodiscard]] static DefinitionRead read(Definition definition);
    [[nodiscard]] static DefinitionRead failed(ReadFailure failure);

    // The definition, or null after a failure. Borrows from this read.
    [[nodiscard]] const Definition* definition() const& noexcept;
    const Definition* definition() const&& = delete;
    // The failure, or null after a read.
    [[nodiscard]] const ReadFailure* failure() const& noexcept;
    const ReadFailure* failure() const&& = delete;

private:
    explicit DefinitionRead(std::variant<Definition, ReadFailure> state) noexcept;

    std::variant<Definition, ReadFailure> state_;
};

// The limits a DF is read under: XmlLimits' defaults (4 MiB, 64 levels,
// 65536 elements), which bound the model's storage to a small multiple of
// the input.
[[nodiscard]] XmlLimits definition_xml_limits() noexcept;

// Reads `utf8` (a DF's XML form) into a model. Expected faults in the input
// never throw: a text that is not XML, or not a DF, is a failure; every
// construct the model does not take is a refusal inside the definition.
// Allocation failure propagates as std::bad_alloc. UI thread or any other:
// the read keeps no shared state.
[[nodiscard]] DefinitionRead read_definition_xml(std::string_view utf8,
                                                 const XmlLimits& limits = definition_xml_limits());

} // namespace gui_forms::a661
