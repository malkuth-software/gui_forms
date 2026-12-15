#pragma once

// GUI.Forms A661 translation: a definition (definition.hpp) written as a
// GUI.Forms form document, with the table that addresses its controls by
// ARINC 661 address and says which parameters and events each one carries.
//
//     const gui_forms::a661::Translation translation =
//         gui_forms::a661::translate_definition(*read.definition());
//     const gui_forms::a661::TranslatedForm* form = translation.form();
//     // (*form).form_text: a .form document (forms.md), for the form
//     // compiler, load_form_document_window or a mockup.
//     // (*form).table: one entry per layer and widget, sorted by address.
//
// The form: one `form` (or, for TranslationRoot::control, its panel alone)
// whose root panel holds one panel per layer, holding the layer's widgets
// in document order: placed, each layer at the window's origin with its
// layer's extent; or flowed (TranslationLayout::flow), the layers and
// containers as flex panels. Every object's stable ID is a function of its address
// alone (stable_id_for), so it is unique within a display of several
// applications and does not change when other widgets are added, removed or
// reordered. ARINC 661 places a widget from the bottom left corner of its
// parent with y upwards; the form places it from the top left with y
// downwards, scaled by TranslationOptions::pixels_per_unit. A widget's
// StyleSet becomes the class `a661-style-<n>`, for the theme. Presentation
// the form does not hold (fonts, colour indices, pictures) and behaviour
// the controls do not have stay in the table as recorded properties.
//
// The translation refuses, writing nothing, a definition with refusals,
// a widget type that is not translated (widget_types.hpp), a property the
// type does not have, and a value the form cannot express. Every refusal
// is reported together, in document order.

#include "gui_forms/a661/definition/definition.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace gui_forms::a661 {

// A widget's address: its application (the DF's ApplicationId), its layer
// (LayerId) and its WidgetIdent. A layer's own address has widget 0, which
// ARINC 661 gives no widget.
struct Address final {
    std::uint16_t application{};
    std::uint16_t layer{};
    std::uint16_t widget{};

    friend bool operator==(const Address& left, const Address& right) noexcept {
        return left.application == right.application && left.layer == right.layer && left.widget == right.widget;
    }
    friend bool operator<(const Address& left, const Address& right) noexcept {
        if (left.application != right.application) {
            return left.application < right.application;
        }
        if (left.layer != right.layer) {
            return left.layer < right.layer;
        }
        return left.widget < right.widget;
    }
};

// The stable ID of the object at `address`: `a661.ua<application>.layer<layer>`
// for a layer, with `.w<widget>` after it for a widget.
[[nodiscard]] std::string stable_id_for(const Address& address);

// The ARINC 661 widget events, by their codes.
enum class EventId : std::uint16_t {
    first_visible_entry_change = 0xE020U,
    selected_entry_change = 0xE050U,
    selection = 0xE060U,
    state_change = 0xE070U,
    string_change = 0xE080U,
    string_change_aborted = 0xE090U,
    string_confirmed = 0xE0A0U,
    tabbed_panel_change = 0xE0B0U,
    value_change = 0xE0C0U,
    edit_box_opened = 0xE110U,
};

// `A661_EVT_SELECTION` and the rest; empty for a value outside the enum.
[[nodiscard]] std::string_view event_id_name(EventId event) noexcept;

// What an event carries in process.
enum class PayloadKind : std::uint8_t {
    none,
    // Selected or unselected (A661_SELECTED, A661_UNSELECTED).
    state,
    // An entry index, counted from AddressTable::first_entry_index.
    entry,
    // A number (a slider's or a numeric edit box's value).
    value,
    // A string (an edit box's text).
    text,
};

// How a parameter's value becomes the control's property.
enum class ParameterConversion : std::uint8_t {
    // A flag (A661_TRUE, A661_FALSE) to a boolean property.
    flag,
    // A661_SELECTED, A661_UNSELECTED to a boolean property.
    selection_state,
    text,
    number,
    // An entry index to a selected index: minus first_entry_index, and -1
    // below it (no entry).
    entry_index,
};

// One parameter an application may set at run time: its ARINC 661 name
// (`LabelString`) and the GUI.Forms property it sets (registered name:
// `text`).
struct ParameterRoute final {
    std::string parameter;
    std::string property;
    ParameterConversion conversion{ParameterConversion::text};
};

// One event a widget raises and the GUI.Forms interaction (registered name)
// it comes from: `clicked`, `checked_changed`, `selected_index_changed`,
// `top_index_changed`; or, beginning `edit_`, the edit session the display
// keeps over an edit box (display.hpp): `edit_opened`, `edit_changed`,
// `edit_confirmed`, `edit_aborted`.
// An empty interaction is an event GUI.Forms has no counterpart for yet; it
// is listed so the table is the widget's whole contract.
struct EventRoute final {
    EventId event{EventId::selection};
    std::string interaction;
    PayloadKind payload{PayloadKind::none};
};

// One addressed object. widget_type is the ARINC 661 type, control_type the
// GUI.Forms registered type (`panel` for a layer). recorded holds the
// widget's properties the form does not express, as written; next_focus is
// its NextFocusedWidget (0 for none).
struct AddressEntry final {
    Address address{};
    std::string stable_id;
    std::string widget_type;
    std::string control_type;
    // The widget in the definition; none for a layer.
    std::optional<WidgetIndex> widget{};
    std::uint16_t next_focus{};
    std::vector<ParameterRoute> parameters{};
    std::vector<EventRoute> events{};
    std::vector<Property> recorded{};
    std::vector<ArrayProperty> recorded_arrays{};
};

// Every addressed object of a translation, sorted by address; addresses and
// stable IDs are unique.
class AddressTable final {
public:
    AddressTable() noexcept = default;
    AddressTable(std::vector<AddressEntry> entries, std::uint32_t first_entry_index) noexcept;

    [[nodiscard]] std::span<const AddressEntry> entries() const& noexcept;
    std::span<const AddressEntry> entries() const&& = delete;
    // The entry at `address`, or null. Borrows from this table.
    [[nodiscard]] const AddressEntry* find(const Address& address) const& noexcept;
    const AddressEntry* find(const Address& address) const&& = delete;
    // The index ARINC 661 gives the first entry of a list.
    [[nodiscard]] std::uint32_t first_entry_index() const noexcept { return first_entry_index_; }

private:
    std::vector<AddressEntry> entries_{};
    std::uint32_t first_entry_index_{1U};
};

// How the form places the widgets.
enum class TranslationLayout : std::uint8_t {
    // As the DF does: each widget at its PosX and PosY, its SizeX by SizeY,
    // in absolute bounds. Reproduces the DF's display; text that grows
    // with the text scale is clipped by the DF's sizes.
    placed,
    // In reading order: each layer a flex column, each container a
    // wrapping flex row, in document order; a widget with a natural size
    // (text, a list, a slider) takes it and grows with the text scale, one
    // without (a picture, an active area) keeps its DF size. Positions are
    // checked as in placed, then not written.
    flow,
};

// What the form document's root is.
enum class TranslationRoot : std::uint8_t {
    // A `form`, with the title and a client size: a window
    // (load_form_document_window, the form compiler's window class).
    form,
    // The display panel itself (stable ID `a661.ua<A>.display`): a control
    // tree to mount in another form or page (load_form_document_controls).
    control,
};

struct TranslationOptions final {
    // Pixels per screen unit of the DF. 0.048 shows a 10000-unit layer at
    // 480 pixels. Must be finite and above zero.
    double pixels_per_unit{0.048};
    // The index of a list's first entry in SelectedEntry and in the entry
    // events: 1, with 0 for no entry, by default.
    std::uint32_t first_entry_index{1U};
    // The form's title; the DF's name when empty. Not written for a
    // control root.
    std::string title{};
    TranslationLayout layout{TranslationLayout::placed};
    TranslationRoot root{TranslationRoot::form};
};

struct TranslatedForm final {
    std::string form_text;
    AddressTable table;
};

// A translation: its form or its refusals, never both.
class Translation final {
public:
    [[nodiscard]] static Translation translated(TranslatedForm form);
    [[nodiscard]] static Translation refused(std::vector<Refusal> refusals);

    [[nodiscard]] const TranslatedForm* form() const& noexcept;
    const TranslatedForm* form() const&& = delete;
    // Sorted by position; never empty.
    [[nodiscard]] const std::vector<Refusal>* refusals() const& noexcept;
    const std::vector<Refusal>* refusals() const&& = delete;

private:
    explicit Translation(std::variant<TranslatedForm, std::vector<Refusal>> state) noexcept;

    std::variant<TranslatedForm, std::vector<Refusal>> state_;
};

// `definition` as a form document and its table. Nothing is kept: the
// result owns what it holds. A pixels_per_unit that is not finite and above
// zero is refused with an invalid_value refusal at the start of the input.
[[nodiscard]] Translation translate_definition(const Definition& definition, const TranslationOptions& options = {});

} // namespace gui_forms::a661
