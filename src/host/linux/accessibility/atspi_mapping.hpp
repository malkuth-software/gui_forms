#pragma once
// How GUI.Forms' AT-SPI bridge (src/surface/linux/accessibility/
// atspi_bridge.cpp) publishes a SemanticNode: role, states, interfaces,
// attributes, description, relations, locale and actions, each decided in
// exactly one function here, so a new SemanticNode field joins AT-SPI in
// one place per interface. Pure: no bus, no display; the tests read it on
// every platform.
//
// The numbers are AT-SPI's own (at-spi2-core atspi-constants.h: AtspiRole,
// AtspiStateType, AtspiRelationType, AtspiCoordType, AtspiTextGranularity,
// AtspiComponentLayer); they are the wire values a client compares.
//
// Where each node fact goes (gui-study items 3 to 13):
// - shortcuts (item 3): Action.GetKeyBinding of the default action, the
//   shortcut part of "mnemonic;sequence;shortcut" (atspi_keybinding), and
//   the "keyshortcuts" attribute (atspi_attributes).
// - language (item 4): Accessible.Locale (atspi_locale; empty inherits).
// - required (item 5): the REQUIRED state (atspi_states); current_length and
//   maximum_length: the description (atspi_description, through
//   semantic_extended_description) and the "maxlength" attribute; error_by:
//   the ERROR_MESSAGE relation (atspi_relations).
// - described_by (item 6): DESCRIBED_BY (atspi_relations).
// - controlled_nodes, controlled_by (item 7): CONTROLLER_FOR, CONTROLLED_BY.
// - item_status, item_type (item 8): the description; landmark: the
//   LANDMARK or FORM role (atspi_role) with "xml-roles" (atspi_attributes).
// - peripheral (item 9): AT-SPI has no slot; not published.
// - custom_actions (item 11): one Action entry each after the node's own
//   actions, named by ID, described by label (atspi_actions).
// - scroll (item 13): Action entries scroll up, down, left and right on an
//   axis that scrolls (atspi_actions), and the "scroll-x"/"scroll-y"
//   percentage attributes.
// - source_file, source_line (item 17, debug builds): the "source" attribute.
#include "gui_forms/semantics/types/semantic_types.hpp"

#include <cstdint>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::host::linux_detail::atspi {

// AtspiRole values the bridge publishes.
namespace role {
inline constexpr std::uint32_t calendar = 5;
inline constexpr std::uint32_t check_box = 7;
inline constexpr std::uint32_t column_header = 10;
inline constexpr std::uint32_t combo_box = 11;
inline constexpr std::uint32_t date_editor = 12;
inline constexpr std::uint32_t dialog = 16;
inline constexpr std::uint32_t frame = 23;
inline constexpr std::uint32_t image = 27;
inline constexpr std::uint32_t label = 29;
inline constexpr std::uint32_t list = 31;
inline constexpr std::uint32_t list_item = 32;
inline constexpr std::uint32_t menu = 33;
inline constexpr std::uint32_t menu_bar = 34;
inline constexpr std::uint32_t menu_item = 35;
inline constexpr std::uint32_t page_tab = 37;
inline constexpr std::uint32_t page_tab_list = 38;
inline constexpr std::uint32_t panel = 39;
inline constexpr std::uint32_t password_text = 40;
inline constexpr std::uint32_t progress_bar = 42;
inline constexpr std::uint32_t push_button = 43;
inline constexpr std::uint32_t radio_button = 44;
inline constexpr std::uint32_t row_header = 47;
inline constexpr std::uint32_t scroll_bar = 48;
inline constexpr std::uint32_t scroll_pane = 49;
inline constexpr std::uint32_t separator = 50;
inline constexpr std::uint32_t slider = 51;
inline constexpr std::uint32_t spin_button = 52;
inline constexpr std::uint32_t split_pane = 53;
inline constexpr std::uint32_t status_bar = 54;
inline constexpr std::uint32_t table = 55;
inline constexpr std::uint32_t table_cell = 56;
inline constexpr std::uint32_t toggle_button = 62;
inline constexpr std::uint32_t tool_bar = 63;
inline constexpr std::uint32_t tool_tip = 64;
inline constexpr std::uint32_t tree = 65;
inline constexpr std::uint32_t tree_table = 66;
inline constexpr std::uint32_t application = 75;
inline constexpr std::uint32_t entry = 79;
inline constexpr std::uint32_t chart = 80;
inline constexpr std::uint32_t document_frame = 82;
inline constexpr std::uint32_t heading = 83;
inline constexpr std::uint32_t form = 87;
inline constexpr std::uint32_t link = 88;
inline constexpr std::uint32_t table_row = 90;
inline constexpr std::uint32_t tree_item = 91;
inline constexpr std::uint32_t grouping = 99;
inline constexpr std::uint32_t notification = 101;
inline constexpr std::uint32_t level_bar = 103;
inline constexpr std::uint32_t landmark = 110;
inline constexpr std::uint32_t log = 111;
} // namespace role

// AtspiStateType values.
enum class State : std::uint32_t {
    active = 1, busy = 3, checked = 4, defunct = 6, editable = 7, enabled = 8, expandable = 9, expanded = 10,
    focusable = 11, focused = 12, horizontal = 14, modal = 16, multi_line = 17, multiselectable = 18,
    selectable = 22, selected = 23, sensitive = 24, showing = 25, single_line = 26, vertical = 29, visible = 30,
    indeterminate = 32, required = 33, invalid_entry = 36, checkable = 41, has_popup = 42, read_only = 43,
};
inline constexpr std::uint32_t state_count = 44;

// The states as AT-SPI's two 32-bit words (GetState's au).
struct StateSet final {
    std::uint32_t words[2]{};
    void add(State state) noexcept {
        const std::uint32_t bit = static_cast<std::uint32_t>(state);
        words[bit / 32U] |= 1U << (bit % 32U);
    }
    [[nodiscard]] bool has(State state) const noexcept {
        const std::uint32_t bit = static_cast<std::uint32_t>(state);
        const bool held = (words[bit / 32U] & (1U << (bit % 32U))) != 0U;
        return held;
    }
    friend bool operator==(const StateSet& left, const StateSet& right) noexcept {
        const bool same = left.words[0] == right.words[0] && left.words[1] == right.words[1];
        return same;
    }
};

// The name a StateChanged event carries for a state ("focused",
// "invalid-entry"); null for a state the bridge never announces.
[[nodiscard]] const char* state_name(std::uint32_t state) noexcept;

// AtspiRelationType values.
namespace relation {
inline constexpr std::uint32_t label_for = 1;
inline constexpr std::uint32_t labelled_by = 2;
inline constexpr std::uint32_t controller_for = 3;
inline constexpr std::uint32_t controlled_by = 4;
inline constexpr std::uint32_t described_by = 18;
inline constexpr std::uint32_t error_message = 21;
} // namespace relation

// AtspiCoordType, AtspiTextGranularity and AtspiComponentLayer values.
inline constexpr std::uint32_t coordinates_screen = 0;
inline constexpr std::uint32_t coordinates_window = 1;
inline constexpr std::uint32_t coordinates_parent = 2;
inline constexpr std::uint32_t granularity_char = 0;
inline constexpr std::uint32_t granularity_word = 1;
inline constexpr std::uint32_t granularity_sentence = 2;
inline constexpr std::uint32_t granularity_line = 3;
inline constexpr std::uint32_t granularity_paragraph = 4;
inline constexpr std::uint32_t layer_widget = 3;
inline constexpr std::uint32_t layer_window = 7;

// The interfaces an object implements, as bits; Accessible and Component
// always.
inline constexpr unsigned action_interface = 1U;
inline constexpr unsigned value_interface = 2U;
inline constexpr unsigned text_interface = 4U;
inline constexpr unsigned selection_interface = 8U;
inline constexpr unsigned table_interface = 16U;
inline constexpr unsigned table_cell_interface = 32U;

[[nodiscard]] std::uint32_t atspi_role(const SemanticNode& node) noexcept;
// The role's name for GetRoleName (AT-SPI's own names: "push button").
[[nodiscard]] const char* atspi_role_name(std::uint32_t role) noexcept;
[[nodiscard]] StateSet atspi_states(const SemanticNode& node) noexcept;
[[nodiscard]] unsigned atspi_interfaces(const SemanticNode& node) noexcept;
// GetAttributes' a{ss}, in a fixed order.
void atspi_attributes(const SemanticNode& node, std::vector<std::pair<std::string, std::string>>& attributes);
// The Description property.
[[nodiscard]] std::string atspi_description(const SemanticNode& node);

// One relation: its type and the stable identity of its target, which the
// bridge resolves to a published object (a target it does not publish is
// left out).
struct Relation final {
    std::uint32_t type{};
    std::string target;
};
void atspi_relations(const SemanticNode& node, std::vector<Relation>& relations);

// The node's own Locale: its language as POSIX spells a locale ("en-GB" as
// "en_GB"); empty when it inherits, and the bridge then asks its parent.
[[nodiscard]] std::string atspi_locale(const SemanticNode& node);

// One published action: what it performs, with the value it passes, its
// name (GetName), description (GetDescription) and key binding.
struct Action final {
    SemanticAction action{SemanticAction::press};
    std::string value;
    std::string name;
    std::string description;
    std::string keybinding;
};
// The node's actions in published order: the default action first (the
// first activating one, else focus, else the first other than set_value),
// then the rest; scroll and custom expanded into one entry per direction
// and per custom action.
void atspi_actions(const SemanticNode& node, std::vector<Action>& actions);
// The default action's key binding, "mnemonic;sequence;shortcut": the
// access key as "<Alt>k" and the first shortcut as a GTK accelerator
// ("<Control><Shift>s"); empty when the node has neither.
[[nodiscard]] std::string atspi_keybinding(const SemanticNode& node);

// A screen coordinate: `device` clamped to the X protocol's 16-bit range,
// NaN as 0.
[[nodiscard]] int atspi_coordinate(double device) noexcept;

// -- the wire contract ----------------------------------------------------------
//
// Every method the bridge answers, every method it calls on the registry
// and the session bus, every signal it emits and every property it
// publishes, with its D-Bus signatures: one table, which the bridge checks
// each call and reply against (a call of another signature is refused, a
// reply of another signature is a defect reported as an error), which its
// Introspect answers from, and which atspi_introspection_client.py compares
// with the registry's own introspection and at-spi2-core's interface XML.
struct MethodSignature final {
    const char* interface;
    const char* member;
    const char* in;
    const char* out;
};
struct SignalSignature final {
    const char* interface;
    const char* member;
    const char* signature;
};
struct PropertySignature final {
    const char* interface;
    const char* name;
    const char* type;
    bool writable;
};

[[nodiscard]] std::size_t served_method_count() noexcept;
[[nodiscard]] const MethodSignature& served_method(std::size_t index) noexcept;
[[nodiscard]] std::size_t called_method_count() noexcept;
[[nodiscard]] const MethodSignature& called_method(std::size_t index) noexcept;
[[nodiscard]] std::size_t signal_count() noexcept;
[[nodiscard]] const SignalSignature& signal_signature(std::size_t index) noexcept;
[[nodiscard]] std::size_t property_count() noexcept;
[[nodiscard]] const PropertySignature& property_signature(std::size_t index) noexcept;
// The served method `member` of `interface`, or null.
[[nodiscard]] const MethodSignature* find_served_method(std::string_view interface, std::string_view member) noexcept;
// The called method `member` of `interface`, or null.
[[nodiscard]] const MethodSignature* find_called_method(std::string_view interface, std::string_view member) noexcept;
// `signature` cut into its single complete types ("ii(so)" as "i", "i",
// "(so)"); empty for an empty or malformed signature.
void split_signature(std::string_view signature, std::vector<std::string>& types);
// The introspection document of an object implementing `interfaces` (with
// Properties and Introspectable, which every object answers; Peer is the
// connection's own).
[[nodiscard]] std::string introspection_xml(const std::vector<std::string>& interfaces);

} // namespace gui_forms::host::linux_detail::atspi
