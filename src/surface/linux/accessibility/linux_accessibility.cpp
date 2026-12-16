// Before any X11 header, as it was when Xlib's `#define Status int` broke
// STXlib's Status (now OperationStatus, which no X11 macro names); kept.
#include "../../../core/failure/fail_fast.hpp"
#include "linux_accessibility.hpp"
#include "../services/x11_foreign_window.hpp"

#include <atk/atk.h>
#include <atk-bridge.h>
#include <gio/gio.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <locale>
#include <map>
#include <optional>
#include <poll.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::host::linux_detail {
namespace {
// Every function in this file runs on the UI thread: ATK entry points are
// called by the AT-SPI bridge from the default GLib main context, which the
// host iterates there (see linux_accessibility.hpp).

// A published object's identity: the runtime identity of the control that
// publishes it and, for a virtual child (is_virtual_semantic_runtime_id),
// the child's stable identity (empty for the control's own node). Controls
// that show one model repeat their virtual children's identities, so a
// virtual child's identity alone does not name it. Unique within one
// window's tree.
struct NodeKey final {
    std::uint64_t control{};
    std::string virtual_child;
};
bool operator<(const NodeKey& left, const NodeKey& right) {
    if (left.control != right.control) {
        return left.control < right.control;
    }
    return left.virtual_child < right.virtual_child;
}

// The interfaces an object type implements, as bits of its type flags.
constexpr unsigned action_interface = 1U;
constexpr unsigned value_interface = 2U;
constexpr unsigned text_interface = 4U;
constexpr unsigned selection_interface = 8U;
constexpr unsigned table_interface = 16U;
constexpr unsigned table_cell_interface = 32U;

struct NodeData {
    LinuxAccessibility::Impl* owner = nullptr;
    SemanticNode node;
    NodeKey key;
    // The node's actions in published order: the default action first.
    std::vector<SemanticAction> actions;
    // The default action's key binding (action_keybinding), from the node's
    // access key; empty without one. Rebuilt with the node.
    std::string keybinding;
    AtkObject* parent = nullptr;
    std::vector<AtkObject*> children;
    int index = 0;
    bool application = false;
    bool frame = false;
    bool live = true;
    unsigned flags = 0;
    // The byte offset where each character (Unicode scalar value) of
    // node.value starts, then the value's size: rebuilt whenever the value
    // changes (index_characters), so AT-SPI character queries cost O(1) or
    // O(log n) rather than a walk from the start (audit P6). An empty value
    // holds just {0}.
    std::vector<std::size_t> character_starts{0U};
};
// The instance layout of every published object type: GObject allocates
// and zero-fills it; instance_init creates `data`, finalize deletes it.
struct NativeAccessible {
    AtkObject parent;
    NodeData* data;
};
NodeData& data(gpointer object) {
    NativeAccessible& accessible = *static_cast<NativeAccessible*>(object);
    return *accessible.data;
}
AtkObject* application_root = nullptr;
std::size_t bridge_count = 0;
AtkObject* root_object() {
    return application_root;
}

// The session bus's accessibility status, org.a11y.Status on org.a11y.Bus
// at /org/a11y/bus (audit N103): while neither IsEnabled nor
// ScreenReaderEnabled is true, no assistive client is listening, so the
// host's per-step update is skipped (a client's own query still publishes,
// publish_on_query). Read asynchronously when the bridge starts and kept
// by PropertiesChanged; until the bus answers, and when it cannot be read,
// updates run as before. Process-wide, like the bridge: started with the
// first window and stopped with the last (bus_status_stop). Its callbacks
// run on the default main context, which the host iterates on the UI
// thread; a stopped read is cancelled, and a cancelled callback touches
// nothing.
struct AccessibilityBusStatus final {
    bool is_enabled = true;
    bool screen_reader_enabled = true;
    GCancellable* cancellable = nullptr;
    GDBusConnection* connection = nullptr;
    guint subscription = 0U;
};
AccessibilityBusStatus bus_status{};
constexpr const gchar* bus_status_name = "org.a11y.Bus";
constexpr const gchar* bus_status_path = "/org/a11y/bus";
constexpr const gchar* bus_status_interface = "org.a11y.Status";

bool bus_status_listening() {
    const bool listening = bus_status.is_enabled || bus_status.screen_reader_enabled;
    return listening;
}
// Takes the two properties `properties` (a{sv}) holds; one it lacks keeps
// its value.
void read_bus_status(GVariant* properties) {
    gboolean value = FALSE;
    if (g_variant_lookup(properties, "IsEnabled", "b", &value)) {
        bus_status.is_enabled = value != FALSE;
    }
    if (g_variant_lookup(properties, "ScreenReaderEnabled", "b", &value)) {
        bus_status.screen_reader_enabled = value != FALSE;
    }
}
// PropertiesChanged: (s a{sv} as).
void answer_bus_status_changed(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*,
                               GVariant* parameters, gpointer) {
    const gchar* changed_interface = nullptr;
    GVariant* changed = nullptr;
    GVariant* invalidated = nullptr;
    g_variant_get(parameters, "(&s@a{sv}@as)", &changed_interface, &changed, &invalidated);
    if (g_strcmp0(changed_interface, bus_status_interface) == 0) {
        read_bus_status(changed);
    }
    g_variant_unref(changed);
    g_variant_unref(invalidated);
}
void bus_status_changed(GDBusConnection* unnamed_0, const gchar* unnamed_1, const gchar* unnamed_2,
                        const gchar* unnamed_3, const gchar* unnamed_4, GVariant* parameters,
                        gpointer unnamed_6) {
    gui_forms::detail::call_failing_fast("linux.atk.bus_status_changed", &answer_bus_status_changed, unnamed_0,
                                         unnamed_1, unnamed_2, unnamed_3, unnamed_4, parameters, unnamed_6);
}
// GetAll's reply: (a{sv}). A failed or cancelled read keeps the status.
void answer_bus_status_received(GObject* source, GAsyncResult* result, gpointer) {
    GError* error = nullptr;
    GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    if (reply == nullptr) {
        g_error_free(error);
        return;
    }
    GVariant* properties = nullptr;
    g_variant_get(reply, "(@a{sv})", &properties);
    read_bus_status(properties);
    g_variant_unref(properties);
    g_variant_unref(reply);
}
void bus_status_received(GObject* source, GAsyncResult* result, gpointer unnamed_2) {
    gui_forms::detail::call_failing_fast("linux.atk.bus_status_received", &answer_bus_status_received, source,
                                         result, unnamed_2);
}
// The session bus, once connected: subscribes to the status and reads it.
void answer_bus_status_connected(GObject*, GAsyncResult* result, gpointer) {
    GError* error = nullptr;
    GDBusConnection* connection = g_bus_get_finish(result, &error);
    if (connection == nullptr) {
        g_error_free(error);
        return;
    }
    if (bus_status.cancellable == nullptr || g_cancellable_is_cancelled(bus_status.cancellable) ||
        bus_status.connection != nullptr) {
        g_object_unref(connection);
        return;
    }
    bus_status.connection = connection;
    bus_status.subscription = g_dbus_connection_signal_subscribe(
        connection, bus_status_name, "org.freedesktop.DBus.Properties", "PropertiesChanged", bus_status_path,
        bus_status_interface, G_DBUS_SIGNAL_FLAGS_NONE, bus_status_changed, nullptr, nullptr);
    GVariant* const arguments = g_variant_new("(s)", bus_status_interface);
    g_dbus_connection_call(connection, bus_status_name, bus_status_path, "org.freedesktop.DBus.Properties", "GetAll",
                           arguments, G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NO_AUTO_START, -1,
                           bus_status.cancellable, bus_status_received, nullptr);
}
void bus_status_connected(GObject* unnamed_0, GAsyncResult* result, gpointer unnamed_2) {
    gui_forms::detail::call_failing_fast("linux.atk.bus_status_connected", &answer_bus_status_connected, unnamed_0,
                                         result, unnamed_2);
}
void bus_status_start() {
    if (bus_status.cancellable != nullptr) {
        return;
    }
    bus_status.is_enabled = true;
    bus_status.screen_reader_enabled = true;
    bus_status.cancellable = g_cancellable_new();
    g_bus_get(G_BUS_TYPE_SESSION, bus_status.cancellable, bus_status_connected, nullptr);
}
void bus_status_stop() {
    if (bus_status.cancellable == nullptr) {
        return;
    }
    g_cancellable_cancel(bus_status.cancellable);
    if (bus_status.connection != nullptr) {
        if (bus_status.subscription != 0U) {
            g_dbus_connection_signal_unsubscribe(bus_status.connection, bus_status.subscription);
        }
        g_object_unref(bus_status.connection);
    }
    g_object_unref(bus_status.cancellable);
    bus_status = AccessibilityBusStatus{};
}
const gchar* toolkit_name() {
    return "GUI.Forms";
}
const gchar* toolkit_version() {
    // The package's major.minor (project(GUIForms VERSION) in CMakeLists.txt).
    return "0.6";
}

AtkRole native_role(SemanticRole role) {
    switch (role) {
    case SemanticRole::button: return ATK_ROLE_PUSH_BUTTON;
    case SemanticRole::check_box:
    case SemanticRole::check_list_item: return ATK_ROLE_CHECK_BOX;
    // ATK has no switch role; GTK publishes its switch as a toggle button.
    case SemanticRole::toggle_switch: return ATK_ROLE_TOGGLE_BUTTON;
    case SemanticRole::radio_button: return ATK_ROLE_RADIO_BUTTON;
    case SemanticRole::toolbar: return ATK_ROLE_TOOL_BAR;
    case SemanticRole::radio_group: return ATK_ROLE_PANEL;
    // ATK has no search role: a search box is an entry, its fallback.
    case SemanticRole::text_box:
    case SemanticRole::search_box: return ATK_ROLE_ENTRY;
    case SemanticRole::numeric_field: return ATK_ROLE_SPIN_BUTTON;
    case SemanticRole::list: return ATK_ROLE_LIST;
    case SemanticRole::list_item: return ATK_ROLE_LIST_ITEM;
    case SemanticRole::combo_box: return ATK_ROLE_COMBO_BOX;
    case SemanticRole::slider: return ATK_ROLE_SLIDER;
    case SemanticRole::scroll_bar: return ATK_ROLE_SCROLL_BAR;
    case SemanticRole::progress_bar: return ATK_ROLE_PROGRESS_BAR;
    case SemanticRole::static_text: return ATK_ROLE_LABEL;
    case SemanticRole::image: return ATK_ROLE_IMAGE;
    case SemanticRole::figure: return ATK_ROLE_CHART;
    case SemanticRole::document: return ATK_ROLE_DOCUMENT_FRAME;
    case SemanticRole::heading: return ATK_ROLE_HEADING;
    case SemanticRole::tab: return ATK_ROLE_PAGE_TAB;
    case SemanticRole::tab_group: return ATK_ROLE_PAGE_TAB_LIST;
    case SemanticRole::menu_bar: return ATK_ROLE_MENU_BAR;
    case SemanticRole::menu: return ATK_ROLE_MENU;
    case SemanticRole::menu_item:
    case SemanticRole::menu_bar_item: return ATK_ROLE_MENU_ITEM;
    case SemanticRole::tool_tip: return ATK_ROLE_TOOL_TIP;
    case SemanticRole::separator: return ATK_ROLE_SEPARATOR;
    case SemanticRole::link: return ATK_ROLE_LINK;
    // ATK's push-button-menu role is too recent for the ATK versions CI
    // builds against; a push button with the has-popup state says the same.
    case SemanticRole::split_button: return ATK_ROLE_PUSH_BUTTON;
    case SemanticRole::menu_button: return ATK_ROLE_PUSH_BUTTON;
    // A tool panel is a panel; a tab's content is a scroll pane, as GTK and
    // the ARIA core mapping publish a tab panel on ATK.
    case SemanticRole::pane: return ATK_ROLE_PANEL;
    case SemanticRole::tab_panel: return ATK_ROLE_SCROLL_PANE;
    // The stage A vocabulary (12.13). A tree grid is ATK's tree table; ATK
    // has no live-region role, so a live region is a panel with the
    // "live" and "container-live" attributes, as browsers publish one.
    case SemanticRole::tree: return ATK_ROLE_TREE;
    case SemanticRole::tree_item: return ATK_ROLE_TREE_ITEM;
    case SemanticRole::table: return ATK_ROLE_TABLE;
    case SemanticRole::row: return ATK_ROLE_TABLE_ROW;
    case SemanticRole::cell: return ATK_ROLE_TABLE_CELL;
    case SemanticRole::column_header: return ATK_ROLE_COLUMN_HEADER;
    case SemanticRole::row_header: return ATK_ROLE_ROW_HEADER;
    case SemanticRole::tree_grid: return ATK_ROLE_TREE_TABLE;
    case SemanticRole::dialog: return ATK_ROLE_DIALOG;
    case SemanticRole::status_bar: return ATK_ROLE_STATUSBAR;
    // A polite live region is a log; an assertive one (answer_role) a
    // notification.
    case SemanticRole::live_region: return ATK_ROLE_LOG;
    case SemanticRole::meter: return ATK_ROLE_LEVEL_BAR;
    case SemanticRole::split_pane: return ATK_ROLE_SPLIT_PANE;
    case SemanticRole::date_picker: return ATK_ROLE_DATE_EDITOR;
    case SemanticRole::calendar: return ATK_ROLE_CALENDAR;
    // A calendar's day, as GTK publishes one.
    case SemanticRole::date_cell: return ATK_ROLE_TABLE_CELL;
    // A property grid publishes rows, not the Table interface, so its rows
    // are list items of a list; a category is a grouping.
    case SemanticRole::property_grid: return ATK_ROLE_LIST;
    case SemanticRole::property_group: return ATK_ROLE_GROUPING;
    case SemanticRole::property_row: return ATK_ROLE_LIST_ITEM;
    // The ARIA core mapping publishes a group as a panel.
    case SemanticRole::group: return ATK_ROLE_PANEL;
    case SemanticRole::generic: return ATK_ROLE_PANEL;
    case SemanticRole::count: return ATK_ROLE_PANEL;
    }
    return ATK_ROLE_PANEL;
}

// The semantic states and the ATK states that publish them. The semantic
// enabled state is both ATK's enabled and sensitive, and visible is both
// visible and showing, as GTK publishes them.
struct StateMapping final {
    SemanticState source;
    AtkStateType target;
};
constexpr StateMapping state_mappings[] = {
    {SemanticState::enabled, ATK_STATE_ENABLED},
    {SemanticState::enabled, ATK_STATE_SENSITIVE},
    {SemanticState::visible, ATK_STATE_VISIBLE},
    {SemanticState::visible, ATK_STATE_SHOWING},
    {SemanticState::focusable, ATK_STATE_FOCUSABLE},
    {SemanticState::focused, ATK_STATE_FOCUSED},
    {SemanticState::selected, ATK_STATE_SELECTED},
    {SemanticState::checked, ATK_STATE_CHECKED},
    {SemanticState::mixed, ATK_STATE_INDETERMINATE},
    {SemanticState::expanded, ATK_STATE_EXPANDED},
    {SemanticState::busy, ATK_STATE_BUSY},
    {SemanticState::read_only, ATK_STATE_READ_ONLY},
    {SemanticState::invalid, ATK_STATE_INVALID_ENTRY},
    {SemanticState::checkable, ATK_STATE_CHECKABLE},
    {SemanticState::multiselectable, ATK_STATE_MULTISELECTABLE}};

// The ATK states of a live node, one bit per AtkStateType.
using StateBits = std::uint64_t;
static_assert(static_cast<int>(ATK_STATE_LAST_DEFINED) <= 64, "every ATK state fits one bit of StateBits");

StateBits state_bit(AtkStateType state) {
    const StateBits bit = StateBits{1} << static_cast<unsigned>(state);
    return bit;
}

bool has_action(const std::vector<SemanticAction>& actions, SemanticAction wanted) {
    const bool found = std::find(actions.begin(), actions.end(), wanted) != actions.end();
    return found;
}

// The mapped semantic states, and the states ATK derives from the role and
// actions: editable and single- or multi-line for a text box, checkable for
// the check and radio roles, expandable for a node that expands or
// collapses, selectable for one that can be selected, has-popup, and the
// tab list's orientation.
StateBits state_bits(const SemanticNode& node) {
    StateBits bits = 0U;
    for (const StateMapping& mapping : state_mappings) {
        if (has_semantic_state(node.states, mapping.source)) {
            bits |= state_bit(mapping.target);
        }
    }
    // A node scrolled wholly out of view (SemanticNode::clipped) is visible
    // and not showing, as GTK publishes a scrolled-away widget.
    if (node.clipped) {
        bits &= ~state_bit(ATK_STATE_SHOWING);
    }
    const SemanticRole acting = semantic_role_fallback(node.role);
    if (acting == SemanticRole::text_box && !has_semantic_state(node.states, SemanticState::read_only)) {
        bits |= state_bit(ATK_STATE_EDITABLE);
    }
    if (acting == SemanticRole::text_box) {
        bits |= state_bit(node.multiline ? ATK_STATE_MULTI_LINE : ATK_STATE_SINGLE_LINE);
    }
    if (acting == SemanticRole::check_box || acting == SemanticRole::check_list_item ||
        acting == SemanticRole::radio_button) {
        bits |= state_bit(ATK_STATE_CHECKABLE);
    }
    if (has_semantic_state(node.states, SemanticState::expanded) || has_action(node.actions, SemanticAction::expand) ||
        has_action(node.actions, SemanticAction::collapse)) {
        bits |= state_bit(ATK_STATE_EXPANDABLE);
    }
    if (has_action(node.actions, SemanticAction::select)) {
        bits |= state_bit(ATK_STATE_SELECTABLE);
    }
    if (node.has_popup) {
        bits |= state_bit(ATK_STATE_HAS_POPUP);
    }
    if (node.modal) {
        bits |= state_bit(ATK_STATE_MODAL);
    }
    if (node.orientation.present()) {
        const bool row = *node.orientation.value() == SemanticOrientation::horizontal;
        bits |= state_bit(row ? ATK_STATE_HORIZONTAL : ATK_STATE_VERTICAL);
    }
    return bits;
}

// Whether `action` activates a node (press, select, expand, collapse, show
// menu), as opposed to focusing, adjusting, closing or setting its value.
bool activates(SemanticAction action) {
    const bool result = action == SemanticAction::press || action == SemanticAction::select ||
                        action == SemanticAction::expand || action == SemanticAction::collapse ||
                        action == SemanticAction::show_menu;
    return result;
}

// The index of the action AT-SPI clients get as action 0, the default: the
// first activating action; else focus; else the first action other than
// set_value, which needs a value a default action does not carry; else
// set_value. `semantic` is not empty.
std::size_t default_action(const std::vector<SemanticAction>& semantic) {
    for (std::size_t index = 0; index < semantic.size(); ++index) {
        if (activates(semantic[index])) {
            return index;
        }
    }
    for (std::size_t index = 0; index < semantic.size(); ++index) {
        if (semantic[index] == SemanticAction::focus) {
            return index;
        }
    }
    for (std::size_t index = 0; index < semantic.size(); ++index) {
        if (semantic[index] != SemanticAction::set_value) {
            return index;
        }
    }
    return 0U;
}

// Fills `published` with the node's actions in published order: the default
// action first, then the rest in semantic order.
void order_actions(const std::vector<SemanticAction>& semantic, std::vector<SemanticAction>& published) {
    published.clear();
    if (semantic.empty()) {
        return;
    }
    const std::size_t primary = default_action(semantic);
    published.push_back(semantic[primary]);
    for (std::size_t index = 0; index < semantic.size(); ++index) {
        if (index != primary) {
            published.push_back(semantic[index]);
        }
    }
}

// The interfaces a node's object implements: Action when it has actions;
// Value when it has a numeric value or (other than a text box, whose value
// is its text) a value string, read through the Value interface's text; Text
// and EditableText for a text box; Selection, Table and TableCell as below.
unsigned interface_flags(const SemanticNode& node) {
    unsigned flags = 0U;
    if (!node.actions.empty()) {
        flags |= action_interface;
    }
    const bool text = semantic_node_edits_text(node);
    if (node.numeric_value.present() || (!node.value.empty() && !text)) {
        flags |= value_interface;
    }
    if (text) {
        flags |= text_interface;
    }
    // Selection for the containers whose children are chosen; Table for a
    // table or tree grid; TableCell for its cells and headers.
    const SemanticRole acting = semantic_role_fallback(node.role);
    if (acting == SemanticRole::list || acting == SemanticRole::tab_group || acting == SemanticRole::tree ||
        acting == SemanticRole::table || acting == SemanticRole::tree_grid) {
        flags |= selection_interface;
    }
    if (acting == SemanticRole::table || acting == SemanticRole::tree_grid) {
        flags |= table_interface;
    }
    if (node.role == SemanticRole::cell || node.role == SemanticRole::column_header ||
        node.role == SemanticRole::row_header) {
        flags |= table_cell_interface;
    }
    return flags;
}

void answer_finalize(GObject* object) {
    delete (*reinterpret_cast<NativeAccessible*>(object)).data;
    GObjectClass* parent = G_OBJECT_CLASS(g_type_class_peek(ATK_TYPE_OBJECT));
    (*parent).finalize(object);
}

void finalize(GObject* object) {
    gui_forms::detail::call_failing_fast("linux.atk.finalize", &answer_finalize, object);
}
const gchar* answer_name(AtkObject* object) {
    const gchar* const result = data(object).node.name.c_str();
    return result;
}
const gchar* name(AtkObject* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.name", &answer_name, object);
}
const gchar* answer_description(AtkObject* object) {
    // The validation message of an invalid field, else the description (M9).
    const gchar* const result = gui_forms::semantic_help_text(data(object).node).c_str();
    return result;
}
const gchar* description(AtkObject* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.description", &answer_description, object);
}
AtkObject* answer_parent(AtkObject* object) {
    const NodeData& value = data(object);
    AtkObject* const result = value.live ? value.parent : nullptr;
    return result;
}
AtkObject* parent(AtkObject* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.parent", &answer_parent, object);
}
gint answer_index_in_parent(AtkObject* object) {
    const NodeData& value = data(object);
    const gint result = value.live ? value.index : -1;
    return result;
}
gint index_in_parent(AtkObject* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.index_in_parent", &answer_index_in_parent, object);
}
// Defined after LinuxAccessibility::Impl: publishes the window's tree the
// first time a client asks a frame for its children (K.1: the tree is
// built on the first client query, not when the window opens).
void publish_on_query(AtkObject* object);
gint answer_child_count(AtkObject* object) {
    publish_on_query(object);
    const NodeData& value = data(object);
    const gint result = value.live ? static_cast<gint>(value.children.size()) : 0;
    return result;
}
gint child_count(AtkObject* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.child_count", &answer_child_count, object);
}
AtkObject* answer_child_at(AtkObject* object, gint index) {
    publish_on_query(object);
    const NodeData& value = data(object);
    if (!value.live || index < 0 || static_cast<std::size_t>(index) >= value.children.size()) {
        return nullptr;
    }
    AtkObject* const child = value.children[index];
    AtkObject* const referenced = ATK_OBJECT(g_object_ref(child));
    return referenced;
}
AtkObject* child_at(AtkObject* object, gint index) {
    return gui_forms::detail::call_failing_fast("linux.atk.child_at", &answer_child_at, object, index);
}
AtkRole answer_role(AtkObject* object) {
    const NodeData& value = data(object);
    if (value.application) {
        return ATK_ROLE_APPLICATION;
    }
    if (value.frame) {
        return ATK_ROLE_FRAME;
    }
    if (has_semantic_state(value.node.states, SemanticState::protected_content)) {
        return ATK_ROLE_PASSWORD_TEXT;
    }
    if (value.node.role == SemanticRole::live_region && value.node.assertive) {
        return ATK_ROLE_NOTIFICATION;
    }
    const AtkRole result = native_role(value.node.role);
    return result;
}
AtkRole role(AtkObject* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.role", &answer_role, object);
}
AtkStateSet* answer_states(AtkObject* object) {
    AtkStateSet* result = atk_state_set_new();
    const NodeData& value = data(object);
    if (!value.live) {
        atk_state_set_add_state(result, ATK_STATE_DEFUNCT);
        return result;
    }
    const StateBits bits = state_bits(value.node);
    for (int state = 0; state < static_cast<int>(ATK_STATE_LAST_DEFINED); ++state) {
        const AtkStateType type = static_cast<AtkStateType>(state);
        if ((bits & state_bit(type)) != 0U) {
            atk_state_set_add_state(result, type);
        }
    }
    return result;
}
AtkStateSet* states(AtkObject* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.states", &answer_states, object);
}
AtkObject* panel_object(const NodeData& value);
AtkObject* object_with_stable_id(const NodeData& value, const std::string& stable_id);
// The tab-to-panel relation as ATK's controller-for relation, to the panel's
// object when the window publishes the panel; a field's label as
// labelled-by and the label's field as label-for (SemanticNode::labelled_by,
// label_for). A new set per call; the caller releases it.
AtkRelationSet* answer_relations(AtkObject* object) {
    AtkRelationSet* set = atk_relation_set_new();
    const NodeData& value = data(object);
    if (!value.live) {
        return set;
    }
    if (!value.node.controlled_panel.empty()) {
        AtkObject* panel = panel_object(value);
        if (panel != nullptr) {
            atk_relation_set_add_relation_by_type(set, ATK_RELATION_CONTROLLER_FOR, panel);
        }
    }
    if (!value.node.labelled_by.empty()) {
        AtkObject* const label = object_with_stable_id(value, value.node.labelled_by);
        if (label != nullptr) {
            atk_relation_set_add_relation_by_type(set, ATK_RELATION_LABELLED_BY, label);
        }
    }
    if (!value.node.label_for.empty()) {
        AtkObject* const target = object_with_stable_id(value, value.node.label_for);
        if (target != nullptr) {
            atk_relation_set_add_relation_by_type(set, ATK_RELATION_LABEL_FOR, target);
        }
    }
    return set;
}
AtkRelationSet* relations(AtkObject* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.relations", &answer_relations, object);
}
// The object attributes AT-SPI clients read, as browsers publish them:
// "posinset" and "setsize" (published together), a tree item's "level", a
// table's "rowcount" and "colcount", a row's, cell's or header's
// "rowindex" and "colindex" (all counting from one), a live region's
// "live" and "container-live" ("polite", or "assertive" for an assertive
// one, SemanticNode::assertive), and a field's "placeholder-text".
AtkAttributeSet* add_attribute(AtkAttributeSet* set, const char* name, const char* text) {
    AtkAttribute* attribute = g_new(AtkAttribute, 1);
    (*attribute).name = g_strdup(name);
    (*attribute).value = g_strdup(text);
    AtkAttributeSet* const result = g_slist_prepend(set, attribute);
    return result;
}
AtkAttributeSet* add_count(AtkAttributeSet* set, const char* name, const stxlib::Optional<std::size_t>& number) {
    const std::size_t* const count = number.value();
    if (count == nullptr) {
        return set;
    }
    const std::string text = std::to_string(*count);
    AtkAttributeSet* result = add_attribute(set, name, text.c_str());
    return result;
}
AtkAttributeSet* answer_attributes(AtkObject* object) {
    const NodeData& value = data(object);
    AtkAttributeSet* set = nullptr;
    if (!value.live) {
        return set;
    }
    const SemanticNode& node = value.node;
    if (node.position_in_set.present() && node.set_size.present()) {
        set = add_count(set, "setsize", node.set_size);
        set = add_count(set, "posinset", node.position_in_set);
    }
    set = add_count(set, "level", node.level);
    set = add_count(set, "rowindex", node.row_index);
    set = add_count(set, "colindex", node.column_index);
    set = add_count(set, "rowcount", node.row_count);
    set = add_count(set, "colcount", node.column_count);
    if (node.role == SemanticRole::live_region) {
        const char* const politeness = node.assertive ? "assertive" : "polite";
        set = add_attribute(set, "live", politeness);
        set = add_attribute(set, "container-live", politeness);
    }
    if (!node.placeholder.empty()) {
        set = add_attribute(set, "placeholder-text", node.placeholder.c_str());
    }
    return set;
}
AtkAttributeSet* attributes(AtkObject* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.attributes", &answer_attributes, object);
}
// Asks a screen reader to speak a live region's latest announcement
// (DK-51), its new name. ATK 2.46 and later carry the "announcement" signal
// (AT-SPI object:announcement); it is looked up at run time, so that an
// older ATK, which has none, publishes the name change alone.
// An assertive region (an error toast) uses ATK 2.50's "notification"
// signal with the assertive politeness (ATK_LIVE_ASSERTIVE, 2) where ATK has
// it, so the reader interrupts.
void announce_live_region(AtkObject* object, const SemanticNode& node) {
    if (node.assertive) {
        const guint notification = g_signal_lookup("notification", ATK_TYPE_OBJECT);
        if (notification != 0U) {
            constexpr gint assertive_politeness = 2;
            g_signal_emit(object, notification, 0U, node.name.c_str(), assertive_politeness);
            return;
        }
    }
    const guint signal = g_signal_lookup("announcement", ATK_TYPE_OBJECT);
    if (signal == 0U) {
        return;
    }
    g_signal_emit(object, signal, 0U, node.name.c_str());
}
void class_init(gpointer raw, gpointer) noexcept {
    AtkObjectClass& object = *static_cast<AtkObjectClass*>(raw);
    object.get_name = name;
    object.get_description = description;
    object.get_parent = parent;
    object.get_index_in_parent = index_in_parent;
    object.get_n_children = child_count;
    object.ref_child = child_at;
    object.get_role = role;
    object.ref_state_set = states;
    object.get_attributes = attributes;
    object.ref_relation_set = relations;
    (*G_OBJECT_CLASS(raw)).finalize = finalize;
}
void answer_instance_init(GTypeInstance* instance, gpointer) {
    (*reinterpret_cast<NativeAccessible*>(instance)).data = new NodeData;
}
void instance_init(GTypeInstance* instance, gpointer unnamed_1) {
    gui_forms::detail::call_failing_fast("linux.atk.instance_init", &answer_instance_init, instance, unnamed_1);
}
gboolean perform(gpointer object, SemanticAction action, const std::string& value = {});
gint answer_action_count(AtkAction* object) {
    const gint count = static_cast<gint>(data(object).actions.size());
    return count;
}
gint action_count(AtkAction* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.action_count", &answer_action_count, object);
}
const gchar* answer_action_name(AtkAction* object, gint index) {
    const std::vector<SemanticAction>& actions = data(object).actions;
    if (index < 0 || static_cast<std::size_t>(index) >= actions.size()) {
        return nullptr;
    }
    const gchar* const result = semantic_action_name(actions[index]);
    return result;
}
const gchar* action_name(AtkAction* object, gint index) {
    return gui_forms::detail::call_failing_fast("linux.atk.action_name", &answer_action_name, object, index);
}
// The default action's key binding, "<Alt>key;;" (mnemonic, no sequence, no
// shortcut), for a node with an access key; the others have none.
const gchar* answer_action_keybinding(AtkAction* object, gint index) {
    const NodeData& value = data(object);
    if (index != 0 || value.keybinding.empty()) {
        return nullptr;
    }
    return value.keybinding.c_str();
}
const gchar* action_keybinding(AtkAction* object, gint index) {
    return gui_forms::detail::call_failing_fast("linux.atk.action_keybinding", &answer_action_keybinding, object,
                                                index);
}
gboolean answer_do_action(AtkAction* object, gint index) {
    const std::vector<SemanticAction>& actions = data(object).actions;
    if (index < 0 || static_cast<std::size_t>(index) >= actions.size()) {
        return false;
    }
    const SemanticAction action = actions[index];
    const gboolean result = perform(object, action);
    return result;
}
gboolean do_action(AtkAction* object, gint index) {
    return gui_forms::detail::call_failing_fast("linux.atk.do_action", &answer_do_action, object, index);
}
void action_init(gpointer raw, gpointer) noexcept {
    AtkActionIface& face = *static_cast<AtkActionIface*>(raw);
    face.get_n_actions = action_count;
    face.get_name = action_name;
    face.get_localized_name = action_name;
    face.do_action = do_action;
    face.get_keybinding = action_keybinding;
}
void extents(AtkComponent* object, gint* x, gint* y, gint* width, gint* height, AtkCoordType coordinates);
gboolean answer_contains(AtkComponent* object, gint x, gint y, AtkCoordType coordinates) {
    gint left = 0;
    gint top = 0;
    gint width = 0;
    gint height = 0;
    extents(object, &left, &top, &width, &height, coordinates);
    const bool inside = x >= left && y >= top && x < left + width && y < top + height;
    return inside;
}
gboolean contains(AtkComponent* object, gint x, gint y, AtkCoordType coordinates) {
    return gui_forms::detail::call_failing_fast("linux.atk.contains", &answer_contains, object, x, y, coordinates);
}
AtkObject* at_point(AtkComponent* object, gint x, gint y, AtkCoordType coordinates);
// The deepest object at the point, last child first (the topmost), with a
// new reference; null outside `object`.
AtkObject* answer_at_point(AtkComponent* object, gint x, gint y, AtkCoordType coordinates) {
    const NodeData& value = data(object);
    for (std::size_t i = value.children.size(); i > 0; --i) {
        AtkObject* child = value.children[i - 1];
        if (contains(ATK_COMPONENT(child), x, y, coordinates)) {
            AtkObject* deepest = at_point(ATK_COMPONENT(child), x, y, coordinates);
            if (deepest) {
                return deepest;
            }
            AtkObject* const referenced = ATK_OBJECT(g_object_ref(child));
            return referenced;
        }
    }
    if (!contains(object, x, y, coordinates)) {
        return nullptr;
    }
    AtkObject* const itself = ATK_OBJECT(g_object_ref(object));
    return itself;
}
AtkObject* at_point(AtkComponent* object, gint x, gint y, AtkCoordType coordinates) {
    return gui_forms::detail::call_failing_fast("linux.atk.at_point", &answer_at_point, object, x, y, coordinates);
}
gboolean answer_focus(AtkComponent* object) {
    const gboolean result = perform(object, SemanticAction::focus);
    return result;
}
gboolean focus(AtkComponent* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.focus", &answer_focus, object);
}
AtkLayer answer_layer(AtkComponent*) {
    return ATK_LAYER_WIDGET;
}
AtkLayer layer(AtkComponent* unnamed_0) {
    return gui_forms::detail::call_failing_fast("linux.atk.layer", &answer_layer, unnamed_0);
}
void component_init(gpointer raw, gpointer) noexcept {
    AtkComponentIface& face = *static_cast<AtkComponentIface*>(raw);
    face.get_extents = extents;
    face.contains = contains;
    face.ref_accessible_at_point = at_point;
    face.grab_focus = focus;
    face.get_layer = layer;
}
// A node without a numeric value reads as 0 with no range; its meaning is
// the text.
void answer_value_and_text(AtkValue* object, gdouble* value, gchar** text) {
    if (value) {
        *value = data(object).node.numeric_value.value_or(0);
    }
    if (text) {
        *text = g_strdup(data(object).node.value.c_str());
    }
}
void value_and_text(AtkValue* object, gdouble* value, gchar** text) {
    gui_forms::detail::call_failing_fast("linux.atk.value_and_text", &answer_value_and_text, object, value, text);
}
AtkRange* answer_range(AtkValue* object) {
    const SemanticNode& node = data(object).node;
    if (node.minimum_value.absent() || node.maximum_value.absent()) {
        return nullptr;
    }
    AtkRange* const result = atk_range_new(*node.minimum_value.value(), *node.maximum_value.value(), nullptr);
    return result;
}
AtkRange* range(AtkValue* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.range", &answer_range, object);
}
// Sends `value` as the node's new value in the classic locale, with every
// significant digit of a double.
void answer_set_value(AtkValue* object, gdouble value) {
    if (!std::isfinite(value) || data(object).node.numeric_value.absent()) {
        return;
    }
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text.precision(17);
    text << value;
    const std::string formatted = text.str();
    static_cast<void>(perform(object, SemanticAction::set_value, formatted));
}
void set_value(AtkValue* object, gdouble value) {
    gui_forms::detail::call_failing_fast("linux.atk.set_value", &answer_set_value, object, value);
}
// A range node's small step; zero when it publishes none.
gdouble answer_increment(AtkValue* object) {
    const gdouble step = data(object).node.small_step.value_or(0.0);
    return step;
}
gdouble increment(AtkValue* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.increment", &answer_increment, object);
}
void value_init(gpointer raw, gpointer) noexcept {
    AtkValueIface& face = *static_cast<AtkValueIface*>(raw);
    face.get_value_and_text = value_and_text;
    face.get_range = range;
    face.set_value = set_value;
    face.get_increment = increment;
}
// Text on the A-T1 core (A-L3). AT-SPI counts characters (Unicode scalar
// values); the core counts UTF-8 bytes on grapheme boundaries. Every offset
// is converted against the published value, which is valid UTF-8, through
// the node's character index (character_starts). Counts are bounded by the
// value's size, never by a NUL (audit P6).

// Fills `starts` with the byte offset of each character of `value`, then the
// value's size. `starts` is cleared first and its capacity reused.
void index_characters(const std::string& value, std::vector<std::size_t>& starts) {
    starts.clear();
    const std::size_t size = value.size();
    for (std::size_t index = 0; index < size; ++index) {
        const bool continuation = (static_cast<unsigned char>(value[index]) & 0xC0U) == 0x80U;
        if (!continuation) {
            starts.push_back(index);
        }
    }
    starts.push_back(size);
}
// The node's character count.
gint character_count(const NodeData& node) {
    const std::size_t count = node.character_starts.size() - 1U;
    return static_cast<gint>(std::min<std::size_t>(count, G_MAXINT));
}
// `byte` clamped to the value's size and back to the start of the character
// it falls in (audit P5). The core publishes offsets on grapheme
// boundaries, but nothing here relies on it, as the Windows provider's
// clamp_offset does not.
std::size_t clamp_byte(const std::string& value, std::size_t byte) {
    std::size_t clamped = std::min(byte, value.size());
    while (clamped > 0U && clamped < value.size() &&
           (static_cast<unsigned char>(value[clamped]) & 0xC0U) == 0x80U) {
        --clamped;
    }
    return clamped;
}
// The character offset of byte offset `byte` in `value`, clamped first;
// linear, for the texts announce_text compares.
gint character_offset(const std::string& value, std::size_t byte) {
    const std::size_t clamped = clamp_byte(value, byte);
    const glong offset = g_utf8_strlen(value.c_str(), static_cast<gssize>(clamped));
    return static_cast<gint>(offset);
}
// The character offset of byte offset `byte` in the node's value, clamped
// first; a binary search of the character index.
gint character_offset(const NodeData& node, std::size_t byte) {
    const std::size_t clamped = clamp_byte(node.node.value, byte);
    const std::vector<std::size_t>& starts = node.character_starts;
    const std::vector<std::size_t>::const_iterator at = std::lower_bound(starts.begin(), starts.end(), clamped);
    const std::ptrdiff_t offset = at - starts.begin();
    return static_cast<gint>(offset);
}
// The byte offset of character offset `offset` in the node's value, or none
// when it lies outside 0..character count.
std::optional<std::size_t> byte_offset(const NodeData& node, gint offset) {
    if (offset < 0 || offset > character_count(node)) {
        return std::nullopt;
    }
    const std::size_t byte = node.character_starts[static_cast<std::size_t>(offset)];
    return byte;
}
// Characters first..last of the node's value (0 <= first <= last <=
// character count), newly allocated with g_strndup.
gchar* character_substring(const NodeData& node, gint first, gint last) {
    const std::size_t low = node.character_starts[static_cast<std::size_t>(first)];
    const std::size_t high = node.character_starts[static_cast<std::size_t>(last)];
    gchar* copy = g_strndup(node.node.value.c_str() + low, high - low);
    return copy;
}
// Characters start..end, clamped to the value; a negative end means the
// end of the text.
gchar* answer_text(AtkText* object, gint start, gint end) {
    const NodeData& node = data(object);
    const gint count = character_count(node);
    start = std::clamp(start, 0, count);
    end = end < 0 ? count : std::clamp(end, start, count);
    gchar* const result = character_substring(node, start, end);
    return result;
}
gchar* text(AtkText* object, gint start, gint end) {
    return gui_forms::detail::call_failing_fast("linux.atk.text", &answer_text, object, start, end);
}
gint answer_text_count(AtkText* object) {
    const gint count = character_count(data(object));
    return count;
}
gint text_count(AtkText* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.text_count", &answer_text_count, object);
}
gunichar answer_character(AtkText* object, gint offset) {
    const NodeData& node = data(object);
    if (offset < 0 || offset >= character_count(node)) {
        return 0;
    }
    const std::size_t byte = node.character_starts[static_cast<std::size_t>(offset)];
    const gunichar result = g_utf8_get_char(node.node.value.c_str() + byte);
    return result;
}
gunichar character(AtkText* object, gint offset) {
    return gui_forms::detail::call_failing_fast("linux.atk.character", &answer_character, object, offset);
}
// The published caret, or 0 without a published selection.
gint answer_caret_offset(AtkText* object) {
    const NodeData& node = data(object);
    if (!node.live || node.node.text_selection.absent()) {
        return 0;
    }
    const std::size_t caret = (*node.node.text_selection.value()).caret.value();
    const gint result = character_offset(node, caret);
    return result;
}
gint caret_offset(AtkText* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.caret_offset", &answer_caret_offset, object);
}
// One selection while the anchor and the caret differ, else none.
gint answer_selection_count(AtkText* object) {
    const NodeData& node = data(object);
    if (!node.live || node.node.text_selection.absent()) {
        return 0;
    }
    const SemanticTextSelection selection = *node.node.text_selection.value();
    const gint count = selection.anchor == selection.caret ? 0 : 1;
    return count;
}
gint selection_count(AtkText* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.selection_count", &answer_selection_count, object);
}
gchar* answer_selection_text(AtkText* object, gint number, gint* start, gint* end) {
    if (start) {
        *start = 0;
    }
    if (end) {
        *end = 0;
    }
    if (number != 0 || selection_count(object) == 0) {
        return nullptr;
    }
    const NodeData& node = data(object);
    const SemanticTextSelection selection = *node.node.text_selection.value();
    const std::size_t low = std::min(selection.anchor.value(), selection.caret.value());
    const std::size_t high = std::max(selection.anchor.value(), selection.caret.value());
    const gint first = character_offset(node, low);
    const gint last = character_offset(node, high);
    if (start) {
        *start = first;
    }
    if (end) {
        *end = last;
    }
    gchar* const result = character_substring(node, first, last);
    return result;
}
gchar* selection_text(AtkText* object, gint number, gint* start, gint* end) {
    return gui_forms::detail::call_failing_fast("linux.atk.selection_text", &answer_selection_text, object, number,
                                                start, end);
}
// Defined after LinuxAccessibility::Impl: these reach the window.
gboolean set_caret(AtkText* object, gint offset);
gboolean add_selection(AtkText* object, gint start, gint end);
gboolean remove_selection(AtkText* object, gint number);
gboolean set_selection(AtkText* object, gint number, gint start, gint end);
gchar* string_at(AtkText* object, gint offset, AtkTextGranularity granularity, gint* start, gint* end);
void character_extents(AtkText* object, gint offset, gint* x, gint* y, gint* width, gint* height,
                       AtkCoordType coordinates);
gint offset_at_point(AtkText* object, gint x, gint y, AtkCoordType coordinates);
void text_init(gpointer raw, gpointer) noexcept {
    AtkTextIface& face = *static_cast<AtkTextIface*>(raw);
    face.get_text = text;
    face.get_character_count = text_count;
    face.get_character_at_offset = character;
    face.get_caret_offset = caret_offset;
    face.set_caret_offset = set_caret;
    face.get_n_selections = selection_count;
    face.get_selection = selection_text;
    face.add_selection = add_selection;
    face.remove_selection = remove_selection;
    face.set_selection = set_selection;
    face.get_string_at_offset = string_at;
    face.get_character_extents = character_extents;
    face.get_offset_at_point = offset_at_point;
}

// Whether byte `index` of `bytes` continues a character (a UTF-8
// continuation byte) rather than starting one or lying at the end.
bool continues_character(const std::string& bytes, std::size_t index) {
    if (index >= bytes.size()) {
        return false;
    }
    const bool continuation = (static_cast<unsigned char>(bytes[index]) & 0xC0U) == 0x80U;
    return continuation;
}
// The character count of `bytes`, which is valid UTF-8.
gint utf8_character_count(const std::string& bytes) {
    const glong count = g_utf8_strlen(bytes.c_str(), static_cast<gssize>(bytes.size()));
    return static_cast<gint>(count);
}
// Announces a text node's change from `before` to `after` (A-L3): the
// replaced span as text-remove then text-insert (the common prefix and
// suffix, cut at character boundaries, are kept), then text-caret-moved when
// the caret moved and text-selection-changed when the selected span changed.
void announce_text(AtkObject* object, const std::string& before, const stxlib::Optional<SemanticTextSelection>& was,
                   const std::string& after, const stxlib::Optional<SemanticTextSelection>& now) {
    if (before != after) {
        const std::size_t shorter = std::min(before.size(), after.size());
        std::size_t prefix = 0U;
        while (prefix < shorter && before[prefix] == after[prefix]) {
            ++prefix;
        }
        // The prefix ends where a character starts in both texts.
        while (prefix > 0U && (continues_character(before, prefix) || continues_character(after, prefix))) {
            --prefix;
        }
        // The suffix does not overlap the prefix in the shorter text.
        std::size_t suffix = 0U;
        while (suffix < shorter - prefix &&
               before[before.size() - 1U - suffix] == after[after.size() - 1U - suffix]) {
            ++suffix;
        }
        // The suffix starts where a character starts; its bytes are the same
        // in both texts.
        while (suffix > 0U && continues_character(after, after.size() - suffix)) {
            --suffix;
        }
        const gint position = character_offset(after, prefix);
        const std::string removed = before.substr(prefix, before.size() - suffix - prefix);
        const std::string inserted = after.substr(prefix, after.size() - suffix - prefix);
        if (!removed.empty()) {
            const gint length = utf8_character_count(removed);
            g_signal_emit_by_name(object, "text-remove", position, length, removed.c_str());
        }
        if (!inserted.empty()) {
            const gint length = utf8_character_count(inserted);
            g_signal_emit_by_name(object, "text-insert", position, length, inserted.c_str());
        }
    }
    const SemanticTextSelection* const was_selection = was.value();
    const SemanticTextSelection* const now_selection = now.value();
    if (now_selection != nullptr) {
        const gint caret = character_offset(after, (*now_selection).caret.value());
        const gint previous = was_selection != nullptr ? character_offset(before, (*was_selection).caret.value()) : -1;
        if (caret != previous) {
            g_signal_emit_by_name(object, "text-caret-moved", caret);
        }
    }
    const bool selected_before = was_selection != nullptr && (*was_selection).anchor != (*was_selection).caret;
    const bool selected_now = now_selection != nullptr && (*now_selection).anchor != (*now_selection).caret;
    if ((selected_before || selected_now) && was != now) {
        g_signal_emit_by_name(object, "text-selection-changed");
    }
}
void answer_set_contents(AtkEditableText* object, const gchar* value) {
    if (!value || !g_utf8_validate(value, -1, nullptr)) {
        return;
    }
    static_cast<void>(perform(object, SemanticAction::set_value, value));
}
void set_contents(AtkEditableText* object, const gchar* value) {
    gui_forms::detail::call_failing_fast("linux.atk.set_contents", &answer_set_contents, object, value);
}
void editable_init(gpointer raw, gpointer) noexcept {
    AtkEditableTextIface& face = *static_cast<AtkEditableTextIface*>(raw);
    face.set_text_contents = set_contents;
}
// Selection (AtkSelection) over a container's chosen items: its children,
// and in a tree the items nested below items. A nested container is not
// walked; its own Selection answers for it.
bool selection_container(SemanticRole role) noexcept {
    const SemanticRole acting = semantic_role_fallback(role);
    const bool container = acting == SemanticRole::list || acting == SemanticRole::tab_group ||
                           acting == SemanticRole::tree || acting == SemanticRole::table ||
                           acting == SemanticRole::tree_grid;
    return container;
}
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth (80 levels); about 64 bytes of
// stack per level.
void collect_selected(AtkObject* at, std::vector<AtkObject*>& selected) {
    for (AtkObject* child : data(at).children) {
        const NodeData& value = data(child);
        if (!value.live) {
            continue;
        }
        if (has_semantic_state(value.node.states, SemanticState::selected)) {
            selected.push_back(child);
        }
        if (!selection_container(value.node.role)) {
            collect_selected(child, selected);
        }
    }
}
gint answer_selection_count(AtkSelection* object) {
    std::vector<AtkObject*> selected;
    collect_selected(ATK_OBJECT(object), selected);
    const gint count = static_cast<gint>(selected.size());
    return count;
}
gint selection_count(AtkSelection* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.selection_count",
                                                static_cast<gint (*)(AtkSelection*)>(&answer_selection_count), object);
}
AtkObject* answer_ref_selection(AtkSelection* object, gint index) {
    std::vector<AtkObject*> selected;
    collect_selected(ATK_OBJECT(object), selected);
    if (index < 0 || static_cast<std::size_t>(index) >= selected.size()) {
        return nullptr;
    }
    AtkObject* const chosen = selected[static_cast<std::size_t>(index)];
    g_object_ref(chosen);
    return chosen;
}
AtkObject* ref_selection(AtkSelection* object, gint index) {
    return gui_forms::detail::call_failing_fast("linux.atk.ref_selection", &answer_ref_selection, object, index);
}
gboolean answer_is_child_selected(AtkSelection* object, gint index) {
    const std::vector<AtkObject*>& children = data(object).children;
    if (index < 0 || static_cast<std::size_t>(index) >= children.size()) {
        return FALSE;
    }
    const NodeData& child = data(children[static_cast<std::size_t>(index)]);
    const bool selected = child.live && has_semantic_state(child.node.states, SemanticState::selected);
    return selected ? TRUE : FALSE;
}
gboolean is_child_selected(AtkSelection* object, gint index) {
    return gui_forms::detail::call_failing_fast("linux.atk.is_child_selected", &answer_is_child_selected, object,
                                                index);
}
// Selects child `index` through its select action; a child without one
// refuses.
gboolean answer_add_selection(AtkSelection* object, gint index) {
    const std::vector<AtkObject*>& children = data(object).children;
    if (index < 0 || static_cast<std::size_t>(index) >= children.size()) {
        return FALSE;
    }
    AtkObject* const child = children[static_cast<std::size_t>(index)];
    const gboolean done = perform(child, SemanticAction::select);
    return done;
}
gboolean add_selection(AtkSelection* object, gint index) {
    return gui_forms::detail::call_failing_fast("linux.atk.add_selection", &answer_add_selection, object, index);
}
// The semantic model has no deselect action: removing, clearing and
// selecting all are refused.
gboolean refuse_selection_change(AtkSelection*, gint) noexcept {
    return FALSE;
}
gboolean refuse_selection_reset(AtkSelection*) noexcept {
    return FALSE;
}
void selection_init(gpointer raw, gpointer) noexcept {
    AtkSelectionIface& face = *static_cast<AtkSelectionIface*>(raw);
    face.add_selection = add_selection;
    face.clear_selection = refuse_selection_reset;
    face.ref_selection = ref_selection;
    face.get_selection_count = selection_count;
    face.is_child_selected = is_child_selected;
    face.remove_selection = refuse_selection_change;
    face.select_all_selection = refuse_selection_reset;
}

// Table (AtkTable) and TableCell (AtkTableCell) from the nodes' row and
// column indexes, which count from one; ATK's count from zero. Cells and
// headers are found below the table, not inside a nested table.
enum class TablePart : std::uint8_t { cell_at, column_header, row_header };
bool table_part_matches(const SemanticNode& node, TablePart part, std::size_t row, std::size_t column) {
    const bool cell_like = node.role == SemanticRole::cell || node.role == SemanticRole::column_header ||
                           node.role == SemanticRole::row_header;
    if (!cell_like) {
        return false;
    }
    const bool row_matches = node.row_index.present() && *node.row_index.value() == row;
    const bool column_matches = node.column_index.present() && *node.column_index.value() == column;
    switch (part) {
    case TablePart::cell_at: return row_matches && column_matches;
    case TablePart::column_header: return node.role == SemanticRole::column_header && column_matches;
    case TablePart::row_header: return node.role == SemanticRole::row_header && row_matches;
    }
    return false;
}
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth (80 levels); about 64 bytes of
// stack per level.
void find_table_parts(AtkObject* at, TablePart part, std::size_t row, std::size_t column,
                      std::vector<AtkObject*>& found) {
    for (AtkObject* child : data(at).children) {
        const NodeData& value = data(child);
        if (!value.live) {
            continue;
        }
        if (table_part_matches(value.node, part, row, column)) {
            found.push_back(child);
            continue;
        }
        const SemanticRole acting = semantic_role_fallback(value.node.role);
        if (acting != SemanticRole::table && acting != SemanticRole::tree_grid) {
            find_table_parts(child, part, row, column, found);
        }
    }
}
AtkObject* first_table_part(AtkObject* table, TablePart part, std::size_t row, std::size_t column) {
    std::vector<AtkObject*> found;
    find_table_parts(table, part, row, column, found);
    AtkObject* const first = found.empty() ? nullptr : found.front();
    return first;
}
AtkObject* answer_table_ref_at(AtkTable* object, gint row, gint column) {
    if (row < 0 || column < 0) {
        return nullptr;
    }
    AtkObject* const cell = first_table_part(ATK_OBJECT(object), TablePart::cell_at,
                                             static_cast<std::size_t>(row) + 1U, static_cast<std::size_t>(column) + 1U);
    if (cell != nullptr) {
        g_object_ref(cell);
    }
    return cell;
}
AtkObject* table_ref_at(AtkTable* object, gint row, gint column) {
    return gui_forms::detail::call_failing_fast("linux.atk.table_ref_at", &answer_table_ref_at, object, row, column);
}
gint answer_table_rows(AtkTable* object) {
    const gint rows = static_cast<gint>(data(object).node.row_count.value_or(0U));
    return rows;
}
gint table_rows(AtkTable* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.table_rows", &answer_table_rows, object);
}
gint answer_table_columns(AtkTable* object) {
    const gint columns = static_cast<gint>(data(object).node.column_count.value_or(0U));
    return columns;
}
gint table_columns(AtkTable* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.table_columns", &answer_table_columns, object);
}
// Borrowed, as ATK's get_column_header and get_row_header return.
AtkObject* answer_table_column_header(AtkTable* object, gint column) {
    if (column < 0) {
        return nullptr;
    }
    AtkObject* const header = first_table_part(ATK_OBJECT(object), TablePart::column_header, 0U,
                                               static_cast<std::size_t>(column) + 1U);
    return header;
}
AtkObject* table_column_header(AtkTable* object, gint column) {
    return gui_forms::detail::call_failing_fast("linux.atk.table_column_header", &answer_table_column_header, object,
                                                column);
}
AtkObject* answer_table_row_header(AtkTable* object, gint row) {
    if (row < 0) {
        return nullptr;
    }
    AtkObject* const header =
        first_table_part(ATK_OBJECT(object), TablePart::row_header, static_cast<std::size_t>(row) + 1U, 0U);
    return header;
}
AtkObject* table_row_header(AtkTable* object, gint row) {
    return gui_forms::detail::call_failing_fast("linux.atk.table_row_header", &answer_table_row_header, object, row);
}
void table_init(gpointer raw, gpointer) noexcept {
    AtkTableIface& face = *static_cast<AtkTableIface*>(raw);
    face.ref_at = table_ref_at;
    face.get_n_rows = table_rows;
    face.get_n_columns = table_columns;
    face.get_column_header = table_column_header;
    face.get_row_header = table_row_header;
}
// The table a cell lies in: its nearest table or tree grid ancestor.
AtkObject* cell_table(AtkObject* cell) {
    AtkObject* at = data(cell).parent;
    while (at != nullptr && !data(at).application && !data(at).frame) {
        const SemanticRole acting = semantic_role_fallback(data(at).node.role);
        if (acting == SemanticRole::table || acting == SemanticRole::tree_grid) {
            return at;
        }
        at = data(at).parent;
    }
    return nullptr;
}
gboolean answer_cell_position(AtkTableCell* object, gint* row, gint* column) {
    const SemanticNode& node = data(object).node;
    if (node.row_index.absent() || node.column_index.absent() || *node.row_index.value() == 0U ||
        *node.column_index.value() == 0U) {
        return FALSE;
    }
    if (row != nullptr) {
        *row = static_cast<gint>(*node.row_index.value() - 1U);
    }
    if (column != nullptr) {
        *column = static_cast<gint>(*node.column_index.value() - 1U);
    }
    return TRUE;
}
gboolean cell_position(AtkTableCell* object, gint* row, gint* column) {
    return gui_forms::detail::call_failing_fast("linux.atk.cell_position", &answer_cell_position, object, row, column);
}
gint cell_span(AtkTableCell*) noexcept {
    return 1;
}
AtkObject* answer_cell_table(AtkTableCell* object) {
    AtkObject* const table = cell_table(ATK_OBJECT(object));
    if (table != nullptr) {
        g_object_ref(table);
    }
    return table;
}
AtkObject* cell_table_ref(AtkTableCell* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.cell_table", &answer_cell_table, object);
}
// The cell's header cells, each referenced (the array frees them).
GPtrArray* cell_headers(AtkTableCell* object, TablePart part) {
    GPtrArray* const result = g_ptr_array_new_with_free_func(g_object_unref);
    AtkObject* const table = cell_table(ATK_OBJECT(object));
    const SemanticNode& node = data(object).node;
    if (table == nullptr || node.role != SemanticRole::cell) {
        return result;
    }
    std::vector<AtkObject*> found;
    find_table_parts(table, part, node.row_index.value_or(0U), node.column_index.value_or(0U), found);
    for (AtkObject* header : found) {
        g_ptr_array_add(result, g_object_ref(header));
    }
    return result;
}
GPtrArray* answer_cell_column_headers(AtkTableCell* object) {
    GPtrArray* const headers = cell_headers(object, TablePart::column_header);
    return headers;
}
GPtrArray* cell_column_headers(AtkTableCell* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.cell_column_headers", &answer_cell_column_headers, object);
}
GPtrArray* answer_cell_row_headers(AtkTableCell* object) {
    GPtrArray* const headers = cell_headers(object, TablePart::row_header);
    return headers;
}
GPtrArray* cell_row_headers(AtkTableCell* object) {
    return gui_forms::detail::call_failing_fast("linux.atk.cell_row_headers", &answer_cell_row_headers, object);
}
void table_cell_init(gpointer raw, gpointer) noexcept {
    AtkTableCellIface& face = *static_cast<AtkTableCellIface*>(raw);
    face.get_column_span = cell_span;
    face.get_row_span = cell_span;
    face.get_position = cell_position;
    face.get_table = cell_table_ref;
    face.get_column_header_cells = cell_column_headers;
    face.get_row_header_cells = cell_row_headers;
}

// The object type implementing the interfaces `flags` names (always
// Component), registered the first time it is asked for. Types are never
// unregistered; the map holds one entry per flag combination used.
GType object_type(unsigned flags) {
    // Never destroyed (rule 1: process termination releases none of our state).
    static std::map<unsigned, GType>* const types = new std::map<unsigned, GType>();
    const std::map<unsigned, GType>::const_iterator found = (*types).find(flags);
    if (found != (*types).end()) {
        return (*found).second;
    }
    const std::string name = "GUIFormsAccessible" + std::to_string(flags);
    const GType type = g_type_register_static_simple(ATK_TYPE_OBJECT, name.c_str(), sizeof(AtkObjectClass),
                                                     class_init, sizeof(NativeAccessible), instance_init,
                                                     static_cast<GTypeFlags>(0));
    // Each GInterfaceInfo names its init function directly, where the
    // native boundary check (tools/check_native_boundaries.py) finds it.
    const GInterfaceInfo component_info{component_init, nullptr, nullptr};
    g_type_add_interface_static(type, ATK_TYPE_COMPONENT, &component_info);
    if (flags & action_interface) {
        const GInterfaceInfo action_info{action_init, nullptr, nullptr};
        g_type_add_interface_static(type, ATK_TYPE_ACTION, &action_info);
    }
    if (flags & value_interface) {
        const GInterfaceInfo value_info{value_init, nullptr, nullptr};
        g_type_add_interface_static(type, ATK_TYPE_VALUE, &value_info);
    }
    if (flags & text_interface) {
        const GInterfaceInfo text_info{text_init, nullptr, nullptr};
        g_type_add_interface_static(type, ATK_TYPE_TEXT, &text_info);
        const GInterfaceInfo editable_info{editable_init, nullptr, nullptr};
        g_type_add_interface_static(type, ATK_TYPE_EDITABLE_TEXT, &editable_info);
    }
    if (flags & selection_interface) {
        const GInterfaceInfo selection_info{selection_init, nullptr, nullptr};
        g_type_add_interface_static(type, ATK_TYPE_SELECTION, &selection_info);
    }
    if (flags & table_interface) {
        const GInterfaceInfo table_info{table_init, nullptr, nullptr};
        g_type_add_interface_static(type, ATK_TYPE_TABLE, &table_info);
    }
    if (flags & table_cell_interface) {
        const GInterfaceInfo table_cell_info{table_cell_init, nullptr, nullptr};
        g_type_add_interface_static(type, ATK_TYPE_TABLE_CELL, &table_cell_info);
    }
    (*types).emplace(flags, type);
    return type;
}
// A new object of the type for `flags`; the caller owns its one reference.
AtkObject* make_object(unsigned flags) {
    const GType type = object_type(flags);
    AtkObject* const object = ATK_OBJECT(g_object_new(type, nullptr));
    return object;
}
// Announces a parent's changed children: children-changed::remove for each
// former child that is gone, at its former index, then children-changed::add
// for each new child, at its index. Both lists hold objects that are still
// referenced.
void announce_children(AtkObject* parent, const std::vector<AtkObject*>& previous,
                       const std::vector<AtkObject*>& current) {
    for (std::size_t index = 0; index < previous.size(); ++index) {
        const bool gone = std::find(current.begin(), current.end(), previous[index]) == current.end();
        if (!gone) {
            continue;
        }
        const guint position = static_cast<guint>(index);
        g_signal_emit_by_name(parent, "children-changed::remove", position, previous[index], nullptr);
    }
    for (std::size_t index = 0; index < current.size(); ++index) {
        const bool added = std::find(previous.begin(), previous.end(), current[index]) == previous.end();
        if (!added) {
            continue;
        }
        const guint position = static_cast<guint>(index);
        g_signal_emit_by_name(parent, "children-changed::add", position, current[index], nullptr);
    }
}
} // namespace

struct LinuxAccessibility::Impl : public LibraryAllocated {
    Display* display = nullptr;
    ::Window native{};
    // The window observed, not owned: null once it is destroyed (or after
    // detach), and then nothing reads it. attached says whether detach has
    // work left, whatever became of the window.
    WindowRef model;
    bool attached = false;
    // The window's device scale (LinuxAccessibility::set_scale): node bounds
    // and text boxes are logical, AT-SPI extents are X pixels.
    double scale = 1.0;
    AtkObject* frame = nullptr;
    // Owns one reference to each published object.
    std::map<NodeKey, AtkObject*> objects;
    // Objects leaving the tree during one update. They stay referenced until
    // every parent has announced its changed children, then are marked
    // defunct and released.
    std::vector<AtkObject*> retired;
    std::uint64_t generation = 0;
    bool published = false;
    // Reused by every text query (A-L3); filled and read within one query.
    SemanticTextLayout text_layout;

    // Marks `object` dead: it answers as defunct and no longer reaches the
    // model. The caller still holds its reference.
    static void retire_data(NodeData& node) {
        node.live = false;
        node.owner = nullptr;
        node.children.clear();
        node.parent = nullptr;
    }
    // Publishes `node` as child `index` of `parent`. `owner_control` is the
    // runtime identity of the nearest control at or above `parent`, which
    // owns `node` when `node` is a virtual child.
    // The node's children are moved out of it before its own fields are
    // kept (audit N100: an object keeps no copy of its subtree), so the
    // snapshot is consumed.
    // Recurses once per semantic level: at most the control nesting limit
    // (64) plus maximum_virtual_semantic_depth (16) levels, both enforced
    // before a snapshot is published (semantic_types.hpp).
    void sync(SemanticNode& node, AtkObject* parent, int index, std::uint64_t owner_control) {
        std::vector<SemanticNode> child_nodes = std::move(node.children);
        node.children.clear();
        const bool virtual_child = is_virtual_semantic_runtime_id(node.runtime_id);
        NodeKey key;
        key.control = virtual_child ? owner_control : node.runtime_id;
        if (virtual_child) {
            key.virtual_child = node.stable_id;
        }
        const unsigned flags = interface_flags(node);
        std::map<NodeKey, AtkObject*>::iterator found = objects.find(key);
        if (found != objects.end() && data((*found).second).flags != flags) {
            // A changed set of interfaces needs an object of another type.
            AtkObject* stale = (*found).second;
            retire_data(data(stale));
            retired.push_back(stale);
            objects.erase(found);
            found = objects.end();
        }
        const bool created = found == objects.end();
        AtkObject* object = created ? make_object(flags) : (*found).second;
        if (created) {
            objects.emplace(key, object);
            atk_object_set_accessible_id(object, node.stable_id.c_str());
        }
        NodeData& value = data(object);
        // The published node before this update, for the announcements below.
        const StateBits old_states = created ? StateBits{0} : state_bits(value.node);
        const std::string old_value = value.node.value;
        const stxlib::Optional<double> old_numeric = value.node.numeric_value;
        const std::string old_name = value.node.name;
        const SemanticNode* const before = created ? nullptr : &value.node;
        const bool announce = semantic_announcement_due(before, node);
        const stxlib::Optional<SemanticTextSelection> old_selection = value.node.text_selection;
        std::vector<AtkObject*> previous = std::move(value.children);
        value.children.clear();
        value.flags = flags;
        value.owner = this;
        value.key = key;
        value.node = node;
        value.live = true;
        if (created || old_value != node.value) {
            index_characters(value.node.value, value.character_starts);
        }
        order_actions(node.actions, value.actions);
        value.keybinding.clear();
        if (!node.access_key.empty()) {
            gchar* lowered = g_utf8_strdown(node.access_key.c_str(), -1);
            value.keybinding = std::string("<Alt>") + lowered + ";;";
            g_free(lowered);
        }
        value.parent = parent;
        value.index = index;
        data(parent).children.push_back(object);
        if (!created && old_name != node.name) {
            g_object_notify(G_OBJECT(object), "accessible-name");
        }
        // The rule every host shares (semantic_announcement_due): a known
        // live region announces a new name, a new one (a toast) only when it
        // announces on appearance.
        if (announce) {
            announce_live_region(object, node);
        }
        // A numeric change alone (a slider, a spin button, a meter) is a
        // value change too, with AtkValue's value-changed signal.
        const bool numeric_changed = !created && old_numeric != node.numeric_value;
        if (!created && (old_value != node.value || numeric_changed)) {
            g_object_notify(G_OBJECT(object), "accessible-value");
        }
        if (numeric_changed && (flags & value_interface) != 0U && node.numeric_value.present()) {
            g_signal_emit_by_name(object, "value-changed", *node.numeric_value.value(), node.value.c_str());
        }
        const StateBits new_states = state_bits(value.node);
        if (!created && old_states != new_states) {
            for (int state = 0; state < static_cast<int>(ATK_STATE_LAST_DEFINED); ++state) {
                const AtkStateType type = static_cast<AtkStateType>(state);
                const bool was = (old_states & state_bit(type)) != 0U;
                const bool is = (new_states & state_bit(type)) != 0U;
                if (was != is) {
                    atk_object_notify_state_change(object, type, is);
                }
            }
        }
        if (!created && (flags & text_interface) != 0U) {
            announce_text(object, old_value, old_selection, node.value, node.text_selection);
        }
        const std::uint64_t child_owner = key.control;
        for (std::size_t i = 0; i < child_nodes.size(); ++i) {
            sync(child_nodes[i], object, static_cast<int>(i), child_owner);
        }
        announce_children(object, previous, value.children);
    }
    void update() {
        Window* const window = model.get();
        if (window == nullptr) {
            return;
        }
        if ((*window).semantic_generation() == generation && published) {
            return;
        }
        // Not const: sync moves each node's children out of it.
        SemanticSnapshot snapshot = (*window).semantic_snapshot();
        if (generation == snapshot.generation && published) {
            return;
        }
        generation = snapshot.generation;
        published = true;
        for (const std::pair<const NodeKey, AtkObject*>& entry : objects) {
            data(entry.second).live = false;
        }
        NodeData& frame_data = data(frame);
        std::vector<AtkObject*> previous = std::move(frame_data.children);
        frame_data.children.clear();
        // The frame covers the content rectangle: the client less a declared
        // outer band, which hits nothing (owner, 2026-11-08). Logical units,
        // taken to X pixels when a client asks for extents (pixel_scale).
        frame_data.node.bounds = (*window).content_rect();
        frame_data.node.states = SemanticState::enabled | SemanticState::visible;
        for (std::size_t i = 0; i < snapshot.roots.size(); ++i) {
            sync(snapshot.roots[i], frame, static_cast<int>(i), 0U);
        }
        announce_children(frame, previous, frame_data.children);
        std::map<NodeKey, AtkObject*>::iterator i = objects.begin();
        while (i != objects.end()) {
            AtkObject* object = (*i).second;
            if (data(object).live) {
                ++i;
                continue;
            }
            retire_data(data(object));
            retired.push_back(object);
            i = objects.erase(i);
        }
        release_retired();
    }
    // Announces each retired object as defunct and drops this owner's
    // reference; a client still holding one gets errors from the bridge
    // once the last reference is gone.
    void release_retired() {
        std::vector<AtkObject*> leaving = std::move(retired);
        retired.clear();
        for (AtkObject* object : leaving) {
            atk_object_notify_state_change(object, ATK_STATE_DEFUNCT, true);
            g_object_unref(object);
        }
    }
};

namespace {
// The live object whose node has the stable identity `value` names as its
// panel, or none.
AtkObject* object_with_stable_id(const NodeData& value, const std::string& stable_id) {
    if (value.owner == nullptr || stable_id.empty()) {
        return nullptr;
    }
    for (const std::pair<const NodeKey, AtkObject*>& entry : (*value.owner).objects) {
        const NodeData& candidate = data(entry.second);
        if (candidate.live && candidate.node.stable_id == stable_id) {
            return entry.second;
        }
    }
    return nullptr;
}
AtkObject* panel_object(const NodeData& value) {
    AtkObject* const panel = object_with_stable_id(value, value.node.controlled_panel);
    return panel;
}
// Performs a client's action. The published tree is first brought up to the
// model's generation, so an object whose control was disposed or replaced
// since the last update is refused; a live object then names its control by
// runtime identity (and its virtual child by stable identity), which the
// window refuses if that control is gone. Holds a reference to `object`
// throughout, since the update may retire it.
gboolean perform(gpointer object, SemanticAction action, const std::string& value) {
    AtkObject* const accessible = ATK_OBJECT(object);
    NodeData& node = data(accessible);
    if (!node.live || node.owner == nullptr || (*node.owner).model.get() == nullptr) {
        return false;
    }
    LinuxAccessibility::Impl& owner = *node.owner;
    g_object_ref(accessible);
    gboolean result = false;
    owner.update();
    // Read again: the update may have run a nested loop.
    Window* const window = owner.model.get();
    if (node.live && node.owner != nullptr && window != nullptr) {
        if (action == SemanticAction::focus) {
            // A hidden or iconified window refuses the focus with BadMatch,
            // which Xlib's default handler turns into exit(1): absorbed
            // here, and the focus is then simply not given (A-gf-host-01-F1).
            const linux_detail::ForeignWindowScope focus_errors(owner.display, owner.native,
                                                                linux_detail::ForeignWindowErrors::input_focus);
            XSetInputFocus(owner.display, owner.native, RevertToParent, CurrentTime);
        }
        // Copied: the action may run a nested main loop whose update
        // replaces this node's data.
        const std::string virtual_child = node.key.virtual_child;
        const std::string stable_id = node.node.stable_id;
        const RuntimeId control{node.key.control};
        if (control.value == 0U) {
            // A virtual child at the top of the tree has no exposed
            // control above it; the window finds its publisher by stable
            // identity.
            result = (*window).perform_semantic_action(stable_id, action, value);
        } else {
            result = (*window).perform_semantic_action(control, virtual_child, action, value);
        }
    }
    g_object_unref(accessible);
    return result;
}
// The scale from `node`'s logical units to X pixels: its window's, or 1
// for an object with no window.
double pixel_scale(const NodeData& node) {
    if (!node.owner) {
        return 1.0;
    }
    const double scale = (*node.owner).scale;
    return scale;
}
// Where window client coordinates (the coordinates of node bounds and text
// layout boxes, at pixel_scale) put their origin in `coordinates`, in X
// pixels: the window's place on the screen, the client origin itself, or
// minus the place of `node`'s parent.
// A screen coordinate or extent for ATK: device clamped to the X
// protocol's 16-bit range, NaN as 0. Semantic bounds are not bounded, and
// converting a double outside int's range is undefined (A-gf-host-01-F9).
int atk_coordinate(double device) noexcept {
    if (std::isnan(device)) {
        return 0;
    }
    if (device < -32768.0) {
        return -32768;
    }
    if (device > 32767.0) {
        return 32767;
    }
    const int coordinate = static_cast<int>(device);
    return coordinate;
}

void coordinate_origin(const NodeData& node, AtkCoordType coordinates, int& left, int& top) {
    left = 0;
    top = 0;
    if (node.owner && coordinates == ATK_XY_SCREEN) {
        const LinuxAccessibility::Impl& owner = *node.owner;
        const ::Window root = DefaultRootWindow(owner.display);
        ::Window child{};
        XTranslateCoordinates(owner.display, owner.native, root, 0, 0, &left, &top, &child);
    } else if (node.parent && coordinates == ATK_XY_PARENT) {
        const double scale = pixel_scale(node);
        const Rect parent = data(node.parent).node.bounds;
        left = -atk_coordinate(parent.x * scale);
        top = -atk_coordinate(parent.y * scale);
    }
}
void answer_extents(AtkComponent* object, gint* x, gint* y, gint* width, gint* height, AtkCoordType coordinates) {
    const NodeData& node = data(object);
    int left = 0;
    int top = 0;
    coordinate_origin(node, coordinates, left, top);
    const double scale = pixel_scale(node);
    const Rect bounds = node.node.bounds;
    if (x) {
        *x = left + atk_coordinate(bounds.x * scale);
    }
    if (y) {
        *y = top + atk_coordinate(bounds.y * scale);
    }
    if (width) {
        *width = node.live ? atk_coordinate(bounds.width * scale) : 0;
    }
    if (height) {
        *height = node.live ? atk_coordinate(bounds.height * scale) : 0;
    }
}
void extents(AtkComponent* object, gint* x, gint* y, gint* width, gint* height, AtkCoordType coordinates) {
    gui_forms::detail::call_failing_fast("linux.atk.extents", &answer_extents, object, x, y, width, height,
                                         coordinates);
}

// -- editable text through the window (A-L3) ---------------------------------
// Each function holds a reference to its object throughout, since bringing
// the published tree up to date may retire it. Each ATK entry goes through
// the fail-fast boundary: no exception crosses into the AT-SPI bridge.

// Whether every offset of `layout` lies within a value of `size` bytes: the
// layout comes from the control, the value from the published snapshot.
bool layout_fits(const SemanticTextLayout& layout, std::size_t size) {
    for (const SemanticTextLine& line : layout.lines) {
        if (line.range.end.value() > size) {
            return false;
        }
    }
    for (const SemanticTextGrapheme& grapheme : layout.graphemes) {
        if (grapheme.range.end.value() > size) {
            return false;
        }
    }
    for (const Utf8Offset start : layout.word_starts) {
        if (start.value() > size) {
            return false;
        }
    }
    return true;
}
// Brings the published tree up to the window's generation, then fills the
// owner's text layout for `accessible`. False when the object is defunct,
// the window answers anything but done, or the layout does not fit the
// published value.
bool fetch_text_layout(AtkObject* accessible) {
    NodeData& node = data(accessible);
    if (!node.live || node.owner == nullptr || (*node.owner).model.get() == nullptr) {
        return false;
    }
    LinuxAccessibility::Impl& owner = *node.owner;
    owner.update();
    Window* const window = owner.model.get();
    if (!node.live || node.owner == nullptr || window == nullptr) {
        return false;
    }
    const RuntimeId control{node.key.control};
    const SemanticTextResult result = (*window).semantic_text_layout(control, owner.text_layout);
    if (result != SemanticTextResult::done) {
        return false;
    }
    const bool fits = layout_fits(owner.text_layout, node.node.value.size());
    return fits;
}
// Moves the selection to characters anchor..caret through the window, then
// publishes it, which announces the caret move and the selection change.
gboolean select_text(AtkText* object, gint anchor, gint caret) {
    AtkObject* const accessible = ATK_OBJECT(object);
    g_object_ref(accessible);
    gboolean result = FALSE;
    NodeData& node = data(accessible);
    if (node.live && node.owner != nullptr && (*node.owner).model.get() != nullptr) {
        LinuxAccessibility::Impl& owner = *node.owner;
        owner.update();
        const std::optional<std::size_t> anchor_byte = byte_offset(node, anchor);
        const std::optional<std::size_t> caret_byte = byte_offset(node, caret);
        Window* const window = owner.model.get();
        if (node.live && node.owner != nullptr && window != nullptr && anchor_byte && caret_byte) {
            const RuntimeId control{node.key.control};
            const SemanticTextSelection selection{.anchor = Utf8Offset(*anchor_byte),
                                                  .caret = Utf8Offset(*caret_byte)};
            const SemanticTextResult moved = (*window).set_semantic_text_selection(control, selection);
            result = moved == SemanticTextResult::done ? TRUE : FALSE;
            owner.update();
        }
    }
    g_object_unref(accessible);
    return result;
}
gboolean answer_set_caret(AtkText* object, gint offset) {
    const gboolean result = select_text(object, offset, offset);
    return result;
}
gboolean set_caret(AtkText* object, gint offset) {
    return gui_forms::detail::call_failing_fast("linux.atk.set_caret", &answer_set_caret, object, offset);
}
// A second selection is not supported; the one selection is added only
// while there is none.
gboolean answer_add_selection(AtkText* object, gint start, gint end) {
    if (selection_count(object) != 0) {
        return FALSE;
    }
    const gboolean result = select_text(object, start, end);
    return result;
}
gboolean add_selection(AtkText* object, gint start, gint end) {
    return gui_forms::detail::call_failing_fast("linux.atk.add_selection",
                                                static_cast<gboolean (*)(AtkText*, gint, gint)>(&answer_add_selection),
                                                object, start, end);
}
// Removing the selection leaves the caret where it was.
gboolean answer_remove_selection(AtkText* object, gint number) {
    if (number != 0 || selection_count(object) == 0) {
        return FALSE;
    }
    const gint caret = caret_offset(object);
    const gboolean result = select_text(object, caret, caret);
    return result;
}
gboolean remove_selection(AtkText* object, gint number) {
    return gui_forms::detail::call_failing_fast("linux.atk.remove_selection", &answer_remove_selection, object,
                                                number);
}
gboolean answer_set_selection(AtkText* object, gint number, gint start, gint end) {
    if (number != 0) {
        return FALSE;
    }
    const gboolean result = select_text(object, start, end);
    return result;
}
gboolean set_selection(AtkText* object, gint number, gint start, gint end) {
    return gui_forms::detail::call_failing_fast("linux.atk.set_selection", &answer_set_selection, object, number,
                                                start, end);
}
// The span of `granularity` around byte `byte` of `value`, from the owner's
// layout: a grapheme, a word (between consecutive word starts), a visual
// line (with the break that ends it; the last line also holds the end of
// the text), or a paragraph (a logical line with its break). False for a
// sentence (unsupported, A-T2), for a granularity ATK adds later, and at the
// end of the text for a grapheme or a word.
bool granularity_span(const SemanticTextLayout& layout, const std::string& value, std::size_t byte,
                      AtkTextGranularity granularity, std::size_t& low, std::size_t& high) {
    switch (granularity) {
    case ATK_TEXT_GRANULARITY_CHAR:
        for (const SemanticTextGrapheme& grapheme : layout.graphemes) {
            if (grapheme.range.start.value() <= byte && byte < grapheme.range.end.value()) {
                low = grapheme.range.start.value();
                high = grapheme.range.end.value();
                return true;
            }
        }
        return false;
    case ATK_TEXT_GRANULARITY_WORD:
        for (std::size_t index = 0U; index + 1U < layout.word_starts.size(); ++index) {
            const std::size_t start = layout.word_starts[index].value();
            const std::size_t next = layout.word_starts[index + 1U].value();
            if (start <= byte && byte < next) {
                low = start;
                high = next;
                return true;
            }
        }
        return false;
    case ATK_TEXT_GRANULARITY_LINE:
        for (std::size_t index = 0U; index < layout.lines.size(); ++index) {
            const std::size_t start = layout.lines[index].range.start.value();
            const bool last = index + 1U == layout.lines.size();
            const std::size_t next = last ? value.size() : layout.lines[index + 1U].range.start.value();
            if (start <= byte && (byte < next || (last && byte == next))) {
                low = start;
                high = next;
                return true;
            }
        }
        return false;
    case ATK_TEXT_GRANULARITY_PARAGRAPH: {
        const std::size_t before = byte == 0U ? std::string::npos : value.rfind('\n', byte - 1U);
        low = before == std::string::npos ? 0U : before + 1U;
        const std::size_t after = value.find('\n', byte);
        high = after == std::string::npos ? value.size() : after + 1U;
        return true;
    }
    case ATK_TEXT_GRANULARITY_SENTENCE:
    default:
        // Sentences are unsupported (A-T2); a granularity ATK adds later has
        // no span either.
        return false;
    }
}
// The span's text, newly allocated; an empty string with offsets -1 when
// there is no span (as for a sentence).
gchar* answer_string_at(AtkText* object, gint offset, AtkTextGranularity granularity, gint* start, gint* end) {
    if (start) {
        *start = -1;
    }
    if (end) {
        *end = -1;
    }
    AtkObject* const accessible = ATK_OBJECT(object);
    g_object_ref(accessible);
    gchar* result = nullptr;
    if (fetch_text_layout(accessible)) {
        const NodeData& node = data(accessible);
        const SemanticTextLayout& layout = (*node.owner).text_layout;
        const std::string& value = node.node.value;
        const std::optional<std::size_t> byte = byte_offset(node, offset);
        std::size_t low = 0U;
        std::size_t high = 0U;
        const bool spanned = byte && granularity_span(layout, value, *byte, granularity, low, high);
        if (spanned) {
            const gint first = character_offset(node, low);
            const gint last = character_offset(node, high);
            if (start) {
                *start = first;
            }
            if (end) {
                *end = last;
            }
            result = character_substring(node, first, last);
        }
    }
    g_object_unref(accessible);
    if (result == nullptr) {
        result = g_strdup("");
    }
    return result;
}
gchar* string_at(AtkText* object, gint offset, AtkTextGranularity granularity, gint* start, gint* end) {
    return gui_forms::detail::call_failing_fast("linux.atk.string_at", &answer_string_at, object, offset,
                                                granularity, start, end);
}
// A character's box: the box of the grapheme it belongs to. All four are -1
// at the end of the text or when the layout cannot be read.
void answer_character_extents(AtkText* object, gint offset, gint* x, gint* y, gint* width, gint* height,
                              AtkCoordType coordinates) {
    if (x) {
        *x = -1;
    }
    if (y) {
        *y = -1;
    }
    if (width) {
        *width = -1;
    }
    if (height) {
        *height = -1;
    }
    AtkObject* const accessible = ATK_OBJECT(object);
    g_object_ref(accessible);
    if (fetch_text_layout(accessible)) {
        const NodeData& node = data(accessible);
        const SemanticTextLayout& layout = (*node.owner).text_layout;
        const std::optional<std::size_t> byte = byte_offset(node, offset);
        std::size_t low = 0U;
        std::size_t high = 0U;
        const bool spanned =
            byte && granularity_span(layout, node.node.value, *byte, ATK_TEXT_GRANULARITY_CHAR, low, high);
        if (spanned) {
            for (const SemanticTextGrapheme& grapheme : layout.graphemes) {
                if (grapheme.range.start.value() != low) {
                    continue;
                }
                int left = 0;
                int top = 0;
                coordinate_origin(node, coordinates, left, top);
                const double scale = pixel_scale(node);
                const Rect box = grapheme.bounds;
                if (x) {
                    *x = left + atk_coordinate(std::round(box.x * scale));
                }
                if (y) {
                    *y = top + atk_coordinate(std::round(box.y * scale));
                }
                if (width) {
                    *width = atk_coordinate(std::round(box.width * scale));
                }
                if (height) {
                    *height = atk_coordinate(std::round(box.height * scale));
                }
                break;
            }
        }
    }
    g_object_unref(accessible);
}
void character_extents(AtkText* object, gint offset, gint* x, gint* y, gint* width, gint* height,
                       AtkCoordType coordinates) {
    gui_forms::detail::call_failing_fast("linux.atk.character_extents", &answer_character_extents, object, offset,
                                         x, y, width, height, coordinates);
}
// The first character of the grapheme whose box holds the point, or -1.
gint answer_offset_at_point(AtkText* object, gint x, gint y, AtkCoordType coordinates) {
    AtkObject* const accessible = ATK_OBJECT(object);
    g_object_ref(accessible);
    gint result = -1;
    if (fetch_text_layout(accessible)) {
        const NodeData& node = data(accessible);
        int left = 0;
        int top = 0;
        coordinate_origin(node, coordinates, left, top);
        // X pixels back to logical units.
        const double scale = pixel_scale(node);
        const double client_x = static_cast<double>(x - left) / scale;
        const double client_y = static_cast<double>(y - top) / scale;
        for (const SemanticTextGrapheme& grapheme : (*node.owner).text_layout.graphemes) {
            const Rect box = grapheme.bounds;
            const bool within_x = client_x >= box.x && client_x < box.x + box.width;
            const bool within_y = client_y >= box.y && client_y < box.y + box.height;
            if (within_x && within_y) {
                result = character_offset(node, grapheme.range.start.value());
                break;
            }
        }
    }
    g_object_unref(accessible);
    return result;
}
gint offset_at_point(AtkText* object, gint x, gint y, AtkCoordType coordinates) {
    return gui_forms::detail::call_failing_fast("linux.atk.offset_at_point", &answer_offset_at_point, object, x, y,
                                                coordinates);
}
void publish_on_query(AtkObject* object) {
    NodeData& value = data(object);
    if (!value.frame || value.owner == nullptr) {
        return;
    }
    LinuxAccessibility::Impl& owner = *value.owner;
    if (owner.model.get() == nullptr || owner.published) {
        return;
    }
    owner.update();
}
} // namespace

LinuxAccessibility::LinuxAccessibility(Display* display, ::Window native, Window& model, const std::string& title)
    : impl_(std::make_unique<Impl>()) {
    Impl& impl = *impl_;
    impl.display = display;
    impl.native = native;
    impl.model = model.window_ref();
    impl.attached = true;
    if (!application_root) {
        // The first window starts the process-wide bridge and its root.
        application_root = make_object(0);
        NodeData& root = data(application_root);
        root.application = true;
        root.node.name = title;
        AtkUtilClass* util = ATK_UTIL_CLASS(g_type_class_ref(ATK_TYPE_UTIL));
        (*util).get_root = root_object;
        (*util).get_toolkit_name = toolkit_name;
        (*util).get_toolkit_version = toolkit_version;
        g_type_class_unref(util);
        static_cast<void>(atk_bridge_adaptor_init(nullptr, nullptr));
        bus_status_start();
    }
    // A frame's index among the root's children is an AT-SPI int. Checked
    // before anything is counted or made; a root made just above has no
    // children, so a failure here never leaves a new root behind. The root's
    // NodeData lives in its object, so `frames` stays valid below.
    std::vector<AtkObject*>& frames = data(application_root).children;
    if (frames.size() >= static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::length_error("LinuxAccessibility: the application root has too many windows");
    }
    ++bridge_count;
    impl.frame = make_object(0);
    NodeData& frame = data(impl.frame);
    frame.frame = true;
    frame.owner = impl_.get();
    frame.parent = application_root;
    frame.index = static_cast<int>(frames.size());
    frame.node.name = title;
    frames.push_back(impl.frame);
    g_signal_emit_by_name(application_root, "children-changed::add", frame.index, impl.frame, nullptr);
    // No snapshot yet: the first client query publishes the tree.
}
// detach can fail (it keeps retired objects, and calls AT-SPI and GLib):
// behind the fail-fast gate, so nothing escapes the destructor; a failure
// there is a defect, reported and stopped (there is no caller to deliver it to).
LinuxAccessibility::~LinuxAccessibility() {
    gui_forms::detail::call_failing_fast("linux.atk.destroy", &LinuxAccessibility::detach, *this);
}
void LinuxAccessibility::set_scale(double scale) {
    if (!std::isfinite(scale) || scale <= 0.0) {
        return;
    }
    (*impl_).scale = scale;
}
void LinuxAccessibility::set_title(const std::string& title) {
    if ((*impl_).model.get() == nullptr || !(*impl_).frame) {
        return;
    }
    NodeData& frame = data((*impl_).frame);
    if (frame.node.name == title) {
        return;
    }
    frame.node.name = title;
    g_object_notify(G_OBJECT((*impl_).frame), "accessible-name");
}
void LinuxAccessibility::detach() {
    Impl& impl = *impl_;
    if (!impl.attached) {
        return;
    }
    impl.attached = false;
    impl.model.reset();
    for (const std::pair<const NodeKey, AtkObject*>& entry : impl.objects) {
        Impl::retire_data(data(entry.second));
        impl.retired.push_back(entry.second);
    }
    impl.objects.clear();
    impl.release_retired();
    NodeData& frame = data(impl.frame);
    frame.live = false;
    frame.owner = nullptr;
    frame.children.clear();
    std::vector<AtkObject*>& frames = data(application_root).children;
    const std::vector<AtkObject*>::iterator kept_end = std::remove(frames.begin(), frames.end(), impl.frame);
    frames.erase(kept_end, frames.end());
    g_signal_emit_by_name(application_root, "children-changed::remove", frame.index, impl.frame, nullptr);
    for (std::size_t i = 0; i < frames.size(); ++i) {
        data(frames[i]).index = static_cast<int>(i);
    }
    frame.parent = nullptr;
    g_object_unref(impl.frame);
    impl.frame = nullptr;
    --bridge_count;
    if (bridge_count == 0) {
        // The last window stops the process-wide bridge and its root.
        bus_status_stop();
        atk_bridge_adaptor_cleanup();
        g_object_unref(application_root);
        application_root = nullptr;
    }
}
void LinuxAccessibility::update() {
    // Nothing is published, so nothing announced, until a client has asked;
    // nothing is kept current while the bus says no client listens.
    if (!(*impl_).published || !bus_status_listening()) {
        return;
    }
    (*impl_).update();
}
void accessibility_dispatch() {
    for (int i = 0; i < 16 && g_main_context_pending(nullptr); ++i) {
        g_main_context_iteration(nullptr, false);
    }
}
// One iteration of the default main context that also wakes on the display
// connection and the host's wake descriptor: prepare, query its descriptors
// (twice: once for the count), poll all of them for at most `milliseconds`
// (negative: the context's own timeout) or not at all when a source is
// ready, then check and dispatch.
void accessibility_wait(int display_fd, int wake_fd, int milliseconds) {
    GMainContext* context = g_main_context_default();
    if (!g_main_context_acquire(context)) {
        return;
    }
    gint priority = 0;
    gint timeout = -1;
    const gboolean ready = g_main_context_prepare(context, &priority);
    int count = g_main_context_query(context, priority, &timeout, nullptr, 0);
    // The descriptor capacity stays the int it was counted as, so passing it
    // back to GLib (query and check) narrows nothing.
    const int capacity = std::max(0, count);
    std::vector<GPollFD> native(static_cast<std::size_t>(capacity));
    count = g_main_context_query(context, priority, &timeout, native.data(), capacity);
    if (count > capacity) {
        g_main_context_release(context);
        return;
    }
    // The display and wake descriptors first, then the context's, in order.
    std::vector<pollfd> descriptors{{display_fd, POLLIN, 0}, {wake_fd, POLLIN, 0}};
    for (const GPollFD& descriptor : native) {
        const pollfd entry{descriptor.fd, static_cast<short>(descriptor.events), 0};
        descriptors.push_back(entry);
    }
    int wait = timeout;
    if (milliseconds >= 0 && timeout < 0) {
        wait = milliseconds;
    }
    if (milliseconds >= 0 && timeout >= 0) {
        wait = std::min(milliseconds, timeout);
    }
    if (ready) {
        wait = 0;
    }
    static_cast<void>(poll(descriptors.data(), descriptors.size(), wait));
    for (std::size_t i = 0; i < native.size(); ++i) {
        native[i].revents = descriptors[i + 2].revents;
    }
    const gboolean dispatch = g_main_context_check(context, priority, native.data(), capacity);
    if (dispatch) {
        g_main_context_dispatch(context);
    }
    g_main_context_release(context);
}
} // namespace gui_forms::host::linux_detail
