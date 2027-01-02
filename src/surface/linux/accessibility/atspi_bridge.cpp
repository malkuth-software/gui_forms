// GUI.Forms' own AT-SPI bridge (GUI_FORMS_LINUX_ACCESSIBILITY=atspi): the
// window's SemanticNode tree published on the accessibility bus through
// STXlib's D-Bus client (stxlib::dbus), with no ATK, GLib or GObject. It
// answers the AT-SPI 2 interfaces a client reads (Accessible, Application,
// Component, Action, Value, Text, EditableText, Selection, Table,
// TableCell, Properties, and the Cache), emits the Event.Object signals a
// screen reader follows, and registers the application with the registry
// (Socket.Embed). What each node publishes is decided in
// src/host/linux/accessibility/atspi_mapping.hpp, one function per aspect.
//
// The published tree follows linux_accessibility.cpp (the ATK bridge):
// objects keyed by control runtime identity and virtual stable identity,
// published on the first client query, kept current at each host step while
// a client listens, and retired as defunct when their node leaves.
//
// Threading: every handler runs on the UI thread, from the process's bus
// loop, which the host serves where it waits (linux_event_wait.cpp). A
// client's request that changes the window (an action, a value, a text
// selection, focus) is answered at once and run after the bus dispatch
// returns (accessibility_run_deferred), so an action that opens a modal
// loop never runs inside the bus's own dispatch.
#include "../../../core/failure/fail_fast.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/detail/environment.hpp"
#include "linux_accessibility.hpp"
#include "../services/linux_desktop_bus.hpp"
#include "../services/x11_foreign_window.hpp"
#include "../../../host/linux/accessibility/atspi_mapping.hpp"
#include "gui_forms/controls/text_box.hpp"

#include <stxlib/dbus_connection.hpp>
#include <stxlib/numeric_text.hpp>
#include <stxlib/text.hpp>

#include <X11/Xatom.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::host::linux_detail {
namespace {

using stxlib::Byte;
using stxlib::TextView;
using stxlib::Vector;
using stxlib::View;
namespace dbus = stxlib::dbus;

constexpr TextView root_path = "/org/a11y/atspi/accessible/root";
constexpr TextView null_path = "/org/a11y/atspi/null";
constexpr TextView cache_path = "/org/a11y/atspi/cache";
constexpr TextView registry_name = "org.a11y.atspi.Registry";
constexpr TextView registry_path = "/org/a11y/atspi/registry";
constexpr TextView accessible_interface = "org.a11y.atspi.Accessible";
constexpr TextView application_interface = "org.a11y.atspi.Application";
constexpr TextView component_interface = "org.a11y.atspi.Component";
constexpr TextView action_interface_name = "org.a11y.atspi.Action";
constexpr TextView value_interface_name = "org.a11y.atspi.Value";
constexpr TextView text_interface_name = "org.a11y.atspi.Text";
constexpr TextView editable_interface_name = "org.a11y.atspi.EditableText";
constexpr TextView selection_interface_name = "org.a11y.atspi.Selection";
constexpr TextView table_interface_name = "org.a11y.atspi.Table";
constexpr TextView table_cell_interface_name = "org.a11y.atspi.TableCell";
constexpr TextView cache_interface = "org.a11y.atspi.Cache";
constexpr TextView socket_interface = "org.a11y.atspi.Socket";
constexpr TextView registry_interface = "org.a11y.atspi.Registry";
constexpr TextView event_object_interface = "org.a11y.atspi.Event.Object";
constexpr TextView event_window_interface = "org.a11y.atspi.Event.Window";
constexpr TextView event_focus_interface = "org.a11y.atspi.Event.Focus";
constexpr TextView introspectable_interface = "org.freedesktop.DBus.Introspectable";
constexpr TextView device_controller_path = "/org/a11y/atspi/registry/deviceeventcontroller";
constexpr TextView device_controller_interface = "org.a11y.atspi.DeviceEventController";
constexpr TextView properties_interface = "org.freedesktop.DBus.Properties";
constexpr TextView cache_item_signature = "((so)(so)(so)iiassusau)";
constexpr char object_path_prefix[] = "/org/a11y/atspi/accessible/";

// The text of `text` for the wire: itself when it is well-formed UTF-8
// (every SemanticNode text is), else empty. Borrowed from `text`.
TextView text_of(const std::string& text) noexcept {
    const stxlib::OperationResult<TextView> valid = stxlib::validate_utf8(text.data(), text.size());
    if (valid.failed()) {
        return TextView{};
    }
    return *valid.value();
}
TextView text_of(const std::string&& text) = delete;

// A NUL-terminated text of our own (the signature table's), for the wire.
TextView text_of_table(const char* text) noexcept {
    const stxlib::OperationResult<TextView> valid = stxlib::validate_utf8(text, std::strlen(text));
    if (valid.failed()) {
        return TextView{};
    }
    return *valid.value();
}

// lifetimebound: none, the result borrows what the view borrows, not the view
std::string_view view_of(TextView text) noexcept {
    return std::string_view(text.data(), text.count());
}

std::string copy_of(TextView text) {
    std::string copy(text.data(), text.count());
    return copy;
}

// A published object's identity, as the ATK bridge keys it: the runtime
// identity of the control that publishes it and, for a virtual child, the
// child's stable identity.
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

struct Object final : public gui_forms::LibraryAllocated {
    LinuxAccessibility::Impl* owner{nullptr};
    // Issued once per object, never reused: its path's last segment.
    std::uint64_t id{};
    std::string path;
    SemanticNode node;
    NodeKey key;
    std::vector<atspi::Action> actions;
    Object* parent{nullptr};
    std::vector<Object*> children;
    int index{0};
    bool application{false};
    bool frame{false};
    // A frame only: its X window has the keyboard focus.
    bool active{false};
    bool live{true};
    unsigned flags{0U};
    // The byte offset of each character of node.value, then its size.
    std::vector<std::size_t> character_starts{0U};
};

// A client request run after the bus dispatch: an action with its value, or
// a text selection (anchor and caret in characters).
struct Deferred final {
    std::uint64_t object{};
    bool text_selection{false};
    SemanticAction action{SemanticAction::press};
    std::string value;
    int anchor{0};
    int caret{0};
};

// The process's side of AT-SPI: the application root, every published
// object by ID, the registration with the registry, and the requests to run.
// Made by the first window's bridge and ended by the last; UI thread only.
struct Application final {
    LinuxDesktopBus* bus{nullptr};
    Display* display{nullptr};
    Object root;
    std::map<std::uint64_t, Object*> objects;
    std::vector<LinuxAccessibility::Impl*> bridges;
    // Objects no longer published, freed when no handler is running.
    std::vector<std::unique_ptr<Object>> graveyard;
    std::deque<Deferred> deferred;
    std::uint64_t issued{0};
    int depth{0};
    std::string unique_name;
    bool opening{false};
    bool ready{false};
    std::string parent_name;
    std::string parent_path;
    stxlib::u32 address_call{0U};
    stxlib::u32 embed_call{0U};
    stxlib::u32 events_call{0U};
    // The registry's listeners changed while a GetRegisteredEvents was in
    // flight: its answer may predate the change, so it is asked again when
    // that answer comes.
    bool events_stale{false};
    stxlib::u32 registered_watch{0U};
    stxlib::u32 deregistered_watch{0U};
    // Whether a client registered for events: unknown (assumed so) until
    // the registry answers.
    bool listeners_known{false};
    bool listeners{true};
    // The last window went while a request ran: the application ends when
    // the run returns, unless a new window takes it over first.
    bool closing{false};
};

// The process-wide bridge while a window has one (UI thread). Atomic so the
// pointer itself is safe to share; what it points to is the UI thread's.
std::atomic<Application*> application{nullptr};

// A depth count for the handlers and the deferred run, restored on every
// exit: the graveyard is emptied only at depth zero.
class DepthScope final {
public:
    explicit DepthScope(int& depth) noexcept : depth_(depth) { ++depth_; }
    ~DepthScope() { --depth_; }
    DepthScope(const DepthScope&) = delete;
    DepthScope& operator=(const DepthScope&) = delete;
    DepthScope(DepthScope&&) = delete;
    DepthScope& operator=(DepthScope&&) = delete;

private:
    int& depth_;
};

bool listening() noexcept {
    if (application == nullptr || !(*application).ready) {
        return false;
    }
    const bool any = !(*application).listeners_known || (*application).listeners;
    return any;
}

void free_graveyard() noexcept {
    if (application == nullptr || (*application).depth != 0) {
        return;
    }
    (*application).graveyard.clear();
}

dbus::Bus& accessibility_bus() noexcept {
    return (*(*application).bus).accessibility();
}

// -- references and values ----------------------------------------------------

void write_reference(dbus::Writer& out, const Object* object) {
    out.begin_struct();
    out.string(text_of((*application).unique_name));
    if (object == nullptr) {
        out.object_path(null_path);
    } else {
        out.object_path(text_of((*object).path));
    }
    out.end_struct();
}

// The application root's parent: the registry's root, once embedded.
void write_root_parent(dbus::Writer& out) {
    out.begin_struct();
    if ((*application).parent_path.empty()) {
        out.string(text_of((*application).unique_name));
        out.object_path(null_path);
    } else {
        out.string(text_of((*application).parent_name));
        out.object_path(text_of((*application).parent_path));
    }
    out.end_struct();
}

void write_parent(dbus::Writer& out, const Object& object) {
    if (object.application) {
        write_root_parent(out);
        return;
    }
    write_reference(out, object.parent);
}

std::uint32_t role_of(const Object& object) noexcept {
    if (object.application) {
        return atspi::role::application;
    }
    if (object.frame) {
        return atspi::role::frame;
    }
    const std::uint32_t role = atspi::atspi_role(object.node);
    return role;
}

atspi::StateSet states_of(const Object& object) noexcept {
    atspi::StateSet states{};
    if (!object.live) {
        states.add(atspi::State::defunct);
        return states;
    }
    if (object.application) {
        return states;
    }
    states = atspi::atspi_states(object.node);
    if (object.frame && object.active) {
        states.add(atspi::State::active);
    }
    return states;
}

void write_states(dbus::Writer& out, const Object& object) {
    const atspi::StateSet states = states_of(object);
    out.begin_array("u");
    out.uint32(states.words[0]);
    out.uint32(states.words[1]);
    out.end_array();
}

unsigned flags_of(const Object& object) noexcept {
    if (object.application || object.frame || !object.live) {
        return 0U;
    }
    return object.flags;
}

// The AT-SPI interfaces `object` implements, in GetInterfaces' order.
void interface_names(const Object& object, std::vector<TextView>& names) {
    names.clear();
    names.push_back(accessible_interface);
    if (object.application) {
        names.push_back(application_interface);
        return;
    }
    names.push_back(component_interface);
    const unsigned flags = flags_of(object);
    if ((flags & atspi::action_interface) != 0U) {
        names.push_back(action_interface_name);
    }
    if ((flags & atspi::value_interface) != 0U) {
        names.push_back(value_interface_name);
    }
    if ((flags & atspi::text_interface) != 0U) {
        names.push_back(text_interface_name);
        names.push_back(editable_interface_name);
    }
    if ((flags & atspi::selection_interface) != 0U) {
        names.push_back(selection_interface_name);
    }
    if ((flags & atspi::table_interface) != 0U) {
        names.push_back(table_interface_name);
    }
    if ((flags & atspi::table_cell_interface) != 0U) {
        names.push_back(table_cell_interface_name);
    }
}

void write_interfaces(dbus::Writer& out, const Object& object) {
    std::vector<TextView> names;
    interface_names(object, names);
    out.begin_array("s");
    for (const TextView name : names) {
        out.string(name);
    }
    out.end_array();
}

std::string description_of(const Object& object) {
    if (object.application || object.frame || !object.live) {
        return {};
    }
    std::string description = atspi::atspi_description(object.node);
    return description;
}

// The environment's locale for the root ("en_GB" from "en_GB.UTF-8"), or
// empty.
std::string environment_locale() {
    const gui_forms::detail::LiveVariable names[] = {gui_forms::detail::LiveVariable::locale_all,
                                                     gui_forms::detail::LiveVariable::locale_messages,
                                                     gui_forms::detail::LiveVariable::lang};
    for (const gui_forms::detail::LiveVariable name : names) {
        const gui_forms::detail::LiveValue value(name);
        if (value.view().empty()) {
            continue;
        }
        std::string locale(value.view());
        const std::size_t dot = locale.find_first_of(".@");
        if (dot != std::string::npos) {
            locale.resize(dot);
        }
        return locale;
    }
    return {};
}

// The node's locale, else its nearest ancestor's, else the environment's.
std::string locale_of(const Object& object) {
    const Object* at = &object;
    while (at != nullptr && !(*at).application) {
        if (!(*at).frame) {
            std::string own = atspi::atspi_locale((*at).node);
            if (!own.empty()) {
                return own;
            }
        }
        at = (*at).parent;
    }
    std::string locale = environment_locale();
    return locale;
}

void write_cache_item(dbus::Writer& out, const Object& object) {
    out.begin_struct();
    write_reference(out, &object);
    write_reference(out, &(*application).root);
    if (object.application) {
        write_root_parent(out);
    } else {
        write_reference(out, object.parent);
    }
    out.int32(object.index);
    out.int32(static_cast<stxlib::i32>(std::min<std::size_t>(object.children.size(), 0x7fffffffU)));
    write_interfaces(out, object);
    out.string(text_of(object.node.name));
    out.uint32(role_of(object));
    const std::string description = description_of(object);
    out.string(text_of(description));
    write_states(out, object);
    out.end_struct();
}

// -- events -------------------------------------------------------------------

// The value an event carries in its variant.
struct EventValue final {
    char type{'i'};
    stxlib::i32 number{0};
    std::string text;
    const Object* reference{nullptr};
};

// Emits `interface`'s event `member` (siiva{sv}) from `object`, while a
// client listens.
void emit_event_of(TextView interface, const Object& object, TextView member, TextView detail, stxlib::i32 first,
                   stxlib::i32 second, const EventValue& value) {
    if (!listening()) {
        return;
    }
    Vector<Byte> body{};
    dbus::Writer out(body);
    out.string(detail);
    out.int32(first);
    out.int32(second);
    if (value.type == 's') {
        out.begin_variant("s");
        out.string(text_of(value.text));
        out.end_variant();
    } else if (value.type == 'r') {
        out.begin_variant("(so)");
        write_reference(out, value.reference);
        out.end_variant();
    } else {
        out.begin_variant("i");
        out.int32(value.number);
        out.end_variant();
    }
    out.begin_array("{sv}");
    out.end_array();
    if (!out.complete()) {
        return;
    }
    // not a call-out: a D-Bus signal sent on the accessibility bus; no handler of ours runs
    static_cast<void>(accessibility_bus().emit(text_of(object.path), interface, member, TextView{},
                                               out.signature_written(), body.view()));
}

// An Event.Object event.
void emit_event(const Object& object, TextView member, TextView detail, stxlib::i32 first, stxlib::i32 second,
                const EventValue& value) {
    emit_event_of(event_object_interface, object, member, detail, first, second, value);
}

// Event.Window `member` (Activate, Deactivate, Create, Destroy) from a
// frame, carrying its title, as toolkits send it.
void emit_window_event(const Object& frame, TextView member) {
    EventValue title{};
    title.type = 's';
    title.text = frame.node.name;
    emit_event_of(event_window_interface, frame, member, "", 0, 0, title);
}

// Event.Focus Focus from the object that took focus; screen readers that
// follow focus read it beside the focused state change.
void emit_focus(const Object& object) {
    emit_event_of(event_focus_interface, object, "Focus", "", 0, 0, EventValue{});
}

void emit_state(const Object& object, std::uint32_t state, bool on) {
    const char* const name = atspi::state_name(state);
    if (name == nullptr) {
        return;
    }
    const std::string detail(name);
    emit_event(object, "StateChanged", text_of(detail), on ? 1 : 0, 0, EventValue{});
}

void emit_property(const Object& object, TextView property, const std::string& text) {
    EventValue value{};
    value.type = 's';
    value.text = text;
    emit_event(object, "PropertyChange", property, 0, 0, value);
}

void emit_cache_add(const Object& object) {
    if (!listening()) {
        return;
    }
    Vector<Byte> body{};
    dbus::Writer out(body);
    write_cache_item(out, object);
    if (!out.complete()) {
        return;
    }
    // not a call-out: a D-Bus signal sent on the accessibility bus; no handler of ours runs
    static_cast<void>(accessibility_bus().emit(cache_path, cache_interface, "AddAccessible", TextView{},
                                               out.signature_written(), body.view()));
}

void emit_cache_remove(const Object& object) {
    if (!listening()) {
        return;
    }
    Vector<Byte> body{};
    dbus::Writer out(body);
    write_reference(out, &object);
    if (!out.complete()) {
        return;
    }
    // not a call-out: a D-Bus signal sent on the accessibility bus; no handler of ours runs
    static_cast<void>(accessibility_bus().emit(cache_path, cache_interface, "RemoveAccessible", TextView{},
                                               out.signature_written(), body.view()));
}

// children-changed for a parent's changed children: removals at their
// former index, then additions at their index.
void announce_children(const Object& parent, const std::vector<Object*>& previous,
                       const std::vector<Object*>& current) {
    for (std::size_t index = 0; index < previous.size(); ++index) {
        const bool gone = std::find(current.begin(), current.end(), previous[index]) == current.end();
        if (!gone) {
            continue;
        }
        EventValue child{};
        child.type = 'r';
        child.reference = previous[index];
        emit_event(parent, "ChildrenChanged", "remove", static_cast<stxlib::i32>(index), 0, child);
    }
    for (std::size_t index = 0; index < current.size(); ++index) {
        const bool added = std::find(previous.begin(), previous.end(), current[index]) == previous.end();
        if (!added) {
            continue;
        }
        EventValue child{};
        child.type = 'r';
        child.reference = current[index];
        emit_event(parent, "ChildrenChanged", "add", static_cast<stxlib::i32>(index), 0, child);
    }
}

// -- text ---------------------------------------------------------------------

void index_characters(const std::string& value, std::vector<std::size_t>& starts) {
    starts.clear();
    for (std::size_t index = 0; index < value.size(); ++index) {
        const bool continuation = (static_cast<unsigned char>(value[index]) & 0xC0U) == 0x80U;
        if (!continuation) {
            starts.push_back(index);
        }
    }
    starts.push_back(value.size());
}

int character_count(const Object& object) noexcept {
    const std::size_t count = object.character_starts.size() - 1U;
    return static_cast<int>(std::min<std::size_t>(count, 0x7fffffffU));
}

std::size_t clamp_byte(const std::string& value, std::size_t byte) noexcept {
    std::size_t clamped = std::min(byte, value.size());
    while (clamped > 0U && clamped < value.size() &&
           (static_cast<unsigned char>(value[clamped]) & 0xC0U) == 0x80U) {
        --clamped;
    }
    return clamped;
}

// Characters before byte `byte` of `value`, clamped first; linear.
int character_offset(const std::string& value, std::size_t byte) noexcept {
    const std::size_t clamped = clamp_byte(value, byte);
    int count = 0;
    for (std::size_t index = 0; index < clamped; ++index) {
        if ((static_cast<unsigned char>(value[index]) & 0xC0U) != 0x80U) {
            ++count;
        }
    }
    return count;
}

int character_offset(const Object& object, std::size_t byte) noexcept {
    const std::size_t clamped = clamp_byte(object.node.value, byte);
    const std::vector<std::size_t>& starts = object.character_starts;
    const std::vector<std::size_t>::const_iterator at = std::lower_bound(starts.begin(), starts.end(), clamped);
    return static_cast<int>(at - starts.begin());
}

std::optional<std::size_t> byte_offset(const Object& object, int offset) noexcept {
    if (offset < 0 || offset > character_count(object)) {
        return std::nullopt;
    }
    return object.character_starts[static_cast<std::size_t>(offset)];
}

std::string character_substring(const Object& object, int first, int last) {
    const std::size_t low = object.character_starts[static_cast<std::size_t>(first)];
    const std::size_t high = object.character_starts[static_cast<std::size_t>(last)];
    std::string text = object.node.value.substr(low, high - low);
    return text;
}

// The code point at byte `byte` of `value` (well-formed UTF-8), or 0.
stxlib::i32 code_point_at(const std::string& value, std::size_t byte) noexcept {
    if (byte >= value.size()) {
        return 0;
    }
    const unsigned char lead = static_cast<unsigned char>(value[byte]);
    std::size_t length = 1U;
    std::uint32_t point = lead;
    if (lead >= 0xF0U) {
        length = 4U;
        point = lead & 0x07U;
    } else if (lead >= 0xE0U) {
        length = 3U;
        point = lead & 0x0FU;
    } else if (lead >= 0xC0U) {
        length = 2U;
        point = lead & 0x1FU;
    }
    if (byte + length > value.size()) {
        return 0;
    }
    for (std::size_t index = 1U; index < length; ++index) {
        // index: byte + length <= value.size(), checked above.
        point = (point << 6U) | (static_cast<unsigned char>(value[byte + index]) & 0x3FU);
    }
    return static_cast<stxlib::i32>(point);
}

std::size_t utf8_character_count(const std::string& bytes) noexcept {
    std::size_t count = 0U;
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        if ((static_cast<unsigned char>(bytes[index]) & 0xC0U) != 0x80U) {
            ++count;
        }
    }
    return count;
}

bool continues_character(const std::string& bytes, std::size_t index) noexcept {
    if (index >= bytes.size()) {
        return false;
    }
    const bool continuation = (static_cast<unsigned char>(bytes[index]) & 0xC0U) == 0x80U;
    return continuation;
}

// A text node's change, as the ATK bridge announces it: the replaced span as
// delete then insert, then the caret move and the selection change.
void announce_text(const Object& object, const std::string& before,
                   const stxlib::Optional<SemanticTextSelection>& was, const std::string& after,
                   const stxlib::Optional<SemanticTextSelection>& now) {
    if (before != after) {
        const std::size_t shorter = std::min(before.size(), after.size());
        std::size_t prefix = 0U;
        while (prefix < shorter && before[prefix] == after[prefix]) {
            ++prefix;
        }
        while (prefix > 0U && (continues_character(before, prefix) || continues_character(after, prefix))) {
            --prefix;
        }
        std::size_t suffix = 0U;
        // index: suffix < shorter - prefix, so both texts hold the compared byte.
        while (suffix < shorter - prefix && before[before.size() - 1U - suffix] == after[after.size() - 1U - suffix]) {
            ++suffix;
        }
        while (suffix > 0U && continues_character(after, after.size() - suffix)) {
            --suffix;
        }
        const stxlib::i32 position = character_offset(after, prefix);
        EventValue removed{};
        removed.type = 's';
        removed.text = before.substr(prefix, before.size() - suffix - prefix);
        EventValue inserted{};
        inserted.type = 's';
        inserted.text = after.substr(prefix, after.size() - suffix - prefix);
        if (!removed.text.empty()) {
            const stxlib::i32 length = static_cast<stxlib::i32>(utf8_character_count(removed.text));
            emit_event(object, "TextChanged", "delete", position, length, removed);
        }
        if (!inserted.text.empty()) {
            const stxlib::i32 length = static_cast<stxlib::i32>(utf8_character_count(inserted.text));
            emit_event(object, "TextChanged", "insert", position, length, inserted);
        }
    }
    const SemanticTextSelection* const was_selection = was.value();
    const SemanticTextSelection* const now_selection = now.value();
    if (now_selection != nullptr) {
        const int caret = character_offset(after, (*now_selection).caret.value());
        const int previous = was_selection != nullptr ? character_offset(before, (*was_selection).caret.value()) : -1;
        if (caret != previous) {
            emit_event(object, "TextCaretMoved", "", caret, 0, EventValue{});
        }
    }
    const bool selected_before = was_selection != nullptr && (*was_selection).anchor != (*was_selection).caret;
    const bool selected_now = now_selection != nullptr && (*now_selection).anchor != (*now_selection).caret;
    if ((selected_before || selected_now) && was != now) {
        emit_event(object, "TextSelectionChanged", "", 0, 0, EventValue{});
    }
}

// A live region's announcement (semantic_announcement_due): its name, with
// AT-SPI's politeness (1 polite, 2 assertive).
void announce_live_region(const Object& object) {
    EventValue name{};
    name.type = 's';
    name.text = object.node.name;
    const stxlib::i32 politeness = object.node.assertive ? 2 : 1;
    emit_event(object, "Announcement", "", politeness, 0, name);
}

} // namespace

// -- the window's published tree ------------------------------------------------

struct LinuxAccessibility::Impl {
    Display* display = nullptr;
    ::Window native{};
    WindowRef model;
    bool attached = false;
    double scale = 1.0;
    std::unique_ptr<Object> frame;
    std::map<NodeKey, std::unique_ptr<Object>> objects;
    std::vector<std::unique_ptr<Object>> retired;
    std::uint64_t generation = 0;
    bool published = false;
    // The focused node withholds its content (a password box), as its last
    // sync read it: its keys reach no key listener with what they type.
    bool focus_protected = false;
    SemanticTextLayout text_layout;

    static void retire_data(Object& object) {
        object.live = false;
        object.owner = nullptr;
        object.children.clear();
        object.parent = nullptr;
    }

    std::unique_ptr<Object> make_object() {
        std::unique_ptr<Object> object = std::make_unique<Object>();
        (*application).issued = (*application).issued + 1U;
        (*object).id = (*application).issued;
        (*object).path = std::string(object_path_prefix) + std::to_string((*object).id);
        (*application).objects.emplace((*object).id, object.get());
        return object;
    }

    void retire(std::unique_ptr<Object> object) {
        (*application).objects.erase((*object).id);
        retire_data(*object);
        retired.push_back(std::move(object));
    }

    // Publishes `node` as child `index` of `parent`; as the ATK bridge's
    // sync, it consumes the node's children. Recurses once per semantic
    // level: at most 64 + maximum_virtual_semantic_depth levels.
    void sync(SemanticNode& node, Object& parent, int index, std::uint64_t owner_control) {
        std::vector<SemanticNode> child_nodes = std::move(node.children);
        node.children.clear();
        const bool virtual_child = is_virtual_semantic_runtime_id(node.runtime_id);
        NodeKey key;
        key.control = virtual_child ? owner_control : node.runtime_id;
        if (virtual_child) {
            key.virtual_child = node.stable_id;
        }
        const unsigned flags = atspi::atspi_interfaces(node);
        std::map<NodeKey, std::unique_ptr<Object>>::iterator found = objects.find(key);
        if (found != objects.end() && (*(*found).second).flags != flags) {
            // Another set of interfaces is another object for a client's
            // cache.
            retire(std::move((*found).second));
            objects.erase(found);
            found = objects.end();
        }
        const bool created = found == objects.end();
        if (created) {
            found = objects.emplace(key, make_object()).first;
        }
        Object& value = *(*found).second;
        const atspi::StateSet old_states = created ? atspi::StateSet{} : atspi::atspi_states(value.node);
        const std::string old_value = value.node.value;
        const stxlib::Optional<double> old_numeric = value.node.numeric_value;
        const std::string old_name = value.node.name;
        const std::string old_description = created ? std::string{} : atspi::atspi_description(value.node);
        const SemanticNode* const before = created ? nullptr : &value.node;
        const bool announce = semantic_announcement_due(before, node);
        const stxlib::Optional<SemanticTextSelection> old_selection = value.node.text_selection;
        std::vector<Object*> previous = std::move(value.children);
        value.children.clear();
        value.flags = flags;
        value.owner = this;
        value.key = key;
        value.node = node;
        value.live = true;
        if (created || old_value != node.value) {
            index_characters(value.node.value, value.character_starts);
        }
        atspi::atspi_actions(value.node, value.actions);
        value.parent = &parent;
        value.index = index;
        parent.children.push_back(&value);
        if (created) {
            emit_cache_add(value);
        }
        if (!created && old_name != node.name) {
            emit_property(value, "accessible-name", node.name);
        }
        if (!created) {
            const std::string description = atspi::atspi_description(node);
            if (description != old_description) {
                emit_property(value, "accessible-description", description);
            }
        }
        if (announce) {
            announce_live_region(value);
        }
        const bool numeric_changed = !created && old_numeric != node.numeric_value;
        if (!created && (old_value != node.value || numeric_changed)) {
            emit_property(value, "accessible-value", node.value);
        }
        const atspi::StateSet new_states = atspi::atspi_states(value.node);
        const bool focused_now = new_states.has(atspi::State::focused);
        if (focused_now) {
            focus_protected = has_semantic_state(value.node.states, SemanticState::protected_content);
        }
        if (created && focused_now) {
            emit_state(value, static_cast<std::uint32_t>(atspi::State::focused), true);
        }
        if (!created && !(old_states == new_states)) {
            for (std::uint32_t state = 0; state < atspi::state_count; ++state) {
                const atspi::State type = static_cast<atspi::State>(state);
                const bool was = old_states.has(type);
                const bool is = new_states.has(type);
                if (was != is) {
                    emit_state(value, state, is);
                }
            }
        }
        // After the focused state change, as toolkits order them.
        if (focused_now && (created || !old_states.has(atspi::State::focused))) {
            emit_focus(value);
        }
        if (!created && (flags & atspi::text_interface) != 0U) {
            announce_text(value, old_value, old_selection, node.value, node.text_selection);
        }
        const std::uint64_t child_owner = key.control;
        for (std::size_t i = 0; i < child_nodes.size(); ++i) {
            sync(child_nodes[i], value, static_cast<int>(i), child_owner);
        }
        announce_children(value, previous, value.children);
    }

    void update() {
        Window* const window = model.get();
        if (window == nullptr || frame == nullptr) {
            return;
        }
        if ((*window).semantic_generation() == generation && published) {
            return;
        }
        SemanticSnapshot snapshot = (*window).semantic_snapshot();
        if (generation == snapshot.generation && published) {
            return;
        }
        generation = snapshot.generation;
        published = true;
        for (std::map<NodeKey, std::unique_ptr<Object>>::iterator i = objects.begin(); i != objects.end(); ++i) {
            (*(*i).second).live = false;
        }
        Object& frame_object = *frame;
        std::vector<Object*> previous = std::move(frame_object.children);
        frame_object.children.clear();
        frame_object.node.bounds = (*window).content_rect();
        frame_object.node.states = SemanticState::enabled | SemanticState::visible;
        for (std::size_t i = 0; i < snapshot.roots.size(); ++i) {
            sync(snapshot.roots[i], frame_object, static_cast<int>(i), 0U);
        }
        announce_children(frame_object, previous, frame_object.children);
        std::map<NodeKey, std::unique_ptr<Object>>::iterator i = objects.begin();
        while (i != objects.end()) {
            if ((*(*i).second).live) {
                ++i;
                continue;
            }
            retire(std::move((*i).second));
            i = objects.erase(i);
        }
        release_retired();
    }

    // Announces each retired object as defunct and gone from the cache,
    // then hands it to the graveyard, freed once no handler runs.
    void release_retired() {
        std::vector<std::unique_ptr<Object>> leaving = std::move(retired);
        retired.clear();
        for (std::size_t i = 0; i < leaving.size(); ++i) {
            emit_state(*leaving[i], static_cast<std::uint32_t>(atspi::State::defunct), true);
            emit_cache_remove(*leaving[i]);
            (*application).graveyard.push_back(std::move(leaving[i]));
        }
    }
};

namespace {

// -- the window, reached from a client's request ----------------------------------

void publish_on_query(Object& object) {
    if (!object.frame || object.owner == nullptr) {
        return;
    }
    LinuxAccessibility::Impl& owner = *object.owner;
    if (owner.model.get() == nullptr || owner.published) {
        return;
    }
    owner.update();
}

double pixel_scale(const Object& object) noexcept {
    if (object.owner == nullptr) {
        return 1.0;
    }
    return (*object.owner).scale;
}

void coordinate_origin(const Object& object, std::uint32_t coordinates, int& left, int& top) {
    left = 0;
    top = 0;
    if (object.owner != nullptr && coordinates == atspi::coordinates_screen) {
        const LinuxAccessibility::Impl& owner = *object.owner;
        const ::Window root = DefaultRootWindow(owner.display);
        ::Window child{};
        // stxc-wait: host-unbounded an Xlib round trip for a screen-coordinate query (Xlib has no deadline)
        XTranslateCoordinates(owner.display, owner.native, root, 0, 0, &left, &top, &child);
    } else if (object.parent != nullptr && coordinates == atspi::coordinates_parent) {
        const double scale = pixel_scale(object);
        const Rect parent = (*object.parent).node.bounds;
        left = -atspi::atspi_coordinate(parent.x * scale);
        top = -atspi::atspi_coordinate(parent.y * scale);
    }
}

struct Extents final {
    int x{0};
    int y{0};
    int width{0};
    int height{0};
};

Extents extents_of(const Object& object, std::uint32_t coordinates) {
    Extents extents{};
    if (object.application) {
        return extents;
    }
    int left = 0;
    int top = 0;
    coordinate_origin(object, coordinates, left, top);
    const double scale = pixel_scale(object);
    const Rect bounds = object.node.bounds;
    extents.x = left + atspi::atspi_coordinate(bounds.x * scale);
    extents.y = top + atspi::atspi_coordinate(bounds.y * scale);
    extents.width = object.live ? atspi::atspi_coordinate(bounds.width * scale) : 0;
    extents.height = object.live ? atspi::atspi_coordinate(bounds.height * scale) : 0;
    return extents;
}

bool contains_point(const Object& object, int x, int y, std::uint32_t coordinates) {
    const Extents box = extents_of(object, coordinates);
    const bool inside = x >= box.x && y >= box.y && x < box.x + box.width && y < box.y + box.height;
    return inside;
}

// The deepest object at the point, last child first; null outside.
// Recurses once per level, as sync does.
const Object* object_at_point(const Object& object, int x, int y, std::uint32_t coordinates) {
    for (std::size_t i = object.children.size(); i > 0U; --i) {
        // index: i runs from children.size() down to 1.
        const Object& child = *object.children[i - 1U];
        if (contains_point(child, x, y, coordinates)) {
            const Object* const deepest = object_at_point(child, x, y, coordinates);
            return deepest != nullptr ? deepest : &child;
        }
    }
    if (!contains_point(object, x, y, coordinates)) {
        return nullptr;
    }
    return &object;
}

bool layout_fits(const SemanticTextLayout& layout, std::size_t size) noexcept {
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

bool fetch_text_layout(Object& object) {
    if (!object.live || object.owner == nullptr || (*object.owner).model.get() == nullptr) {
        return false;
    }
    LinuxAccessibility::Impl& owner = *object.owner;
    owner.update();
    Window* const window = owner.model.get();
    if (!object.live || object.owner == nullptr || window == nullptr) {
        return false;
    }
    const RuntimeId control{object.key.control};
    const SemanticTextResult result = (*window).semantic_text_layout(control, owner.text_layout);
    if (result != SemanticTextResult::done) {
        return false;
    }
    const bool fits = layout_fits(owner.text_layout, object.node.value.size());
    return fits;
}

// The span of `granularity` around byte `byte`, as the ATK bridge finds it.
bool granularity_span(const SemanticTextLayout& layout, const std::string& value, std::size_t byte,
                      std::uint32_t granularity, std::size_t& low, std::size_t& high) {
    if (granularity == atspi::granularity_char) {
        for (const SemanticTextGrapheme& grapheme : layout.graphemes) {
            if (grapheme.range.start.value() <= byte && byte < grapheme.range.end.value()) {
                low = grapheme.range.start.value();
                high = grapheme.range.end.value();
                return true;
            }
        }
        return false;
    }
    if (granularity == atspi::granularity_word) {
        for (std::size_t index = 0U; index + 1U < layout.word_starts.size(); ++index) {
            const std::size_t start = layout.word_starts[index].value();
            // index: index + 1 < word_starts.size(), the loop's test.
            const std::size_t next = layout.word_starts[index + 1U].value();
            if (start <= byte && byte < next) {
                low = start;
                high = next;
                return true;
            }
        }
        return false;
    }
    if (granularity == atspi::granularity_line) {
        for (std::size_t index = 0U; index < layout.lines.size(); ++index) {
            const std::size_t start = layout.lines[index].range.start.value();
            const bool last = index + 1U == layout.lines.size();
            // index: index + 1 < lines.size() when the line is not the last.
            const std::size_t next = last ? value.size() : layout.lines[index + 1U].range.start.value();
            if (start <= byte && (byte < next || (last && byte == next))) {
                low = start;
                high = next;
                return true;
            }
        }
        return false;
    }
    if (granularity == atspi::granularity_paragraph) {
        const std::size_t before = byte == 0U ? std::string::npos : value.rfind('\n', byte - 1U);
        low = before == std::string::npos ? 0U : before + 1U;
        const std::size_t after = value.find('\n', byte);
        high = after == std::string::npos ? value.size() : after + 1U;
        return true;
    }
    // Sentences are unsupported (A-T2), as on every host.
    return false;
}

// A span of text: its characters and offsets; offsets -1 for none.
struct TextSpan final {
    std::string text;
    int start{-1};
    int end{-1};
};

TextSpan string_at(Object& object, int offset, std::uint32_t granularity) {
    TextSpan span{};
    if (!fetch_text_layout(object)) {
        return span;
    }
    const SemanticTextLayout& layout = (*object.owner).text_layout;
    const std::optional<std::size_t> byte = byte_offset(object, offset);
    std::size_t low = 0U;
    std::size_t high = 0U;
    if (byte && granularity_span(layout, object.node.value, *byte, granularity, low, high)) {
        span.start = character_offset(object, low);
        span.end = character_offset(object, high);
        span.text = character_substring(object, span.start, span.end);
    }
    return span;
}

// Whether character `offset` is a place a caret or a selection end may
// take: the text's ends or the start of a grapheme (a caret is never
// between a base and its combining marks), as the ATK bridge refused.
// Without a text layout the character boundary is all that is known.
bool caret_boundary(Object& object, int offset) {
    const std::optional<std::size_t> byte = byte_offset(object, offset);
    if (!byte) {
        return false;
    }
    if (*byte == 0U || *byte == object.node.value.size() || !fetch_text_layout(object)) {
        return true;
    }
    for (const SemanticTextGrapheme& grapheme : (*object.owner).text_layout.graphemes) {
        if (grapheme.range.start.value() == *byte) {
            return true;
        }
    }
    return false;
}

Extents character_extents(Object& object, int offset, std::uint32_t coordinates) {
    Extents box{-1, -1, -1, -1};
    if (!fetch_text_layout(object)) {
        return box;
    }
    const SemanticTextLayout& layout = (*object.owner).text_layout;
    const std::optional<std::size_t> byte = byte_offset(object, offset);
    std::size_t low = 0U;
    std::size_t high = 0U;
    if (!byte || !granularity_span(layout, object.node.value, *byte, atspi::granularity_char, low, high)) {
        return box;
    }
    for (const SemanticTextGrapheme& grapheme : layout.graphemes) {
        if (grapheme.range.start.value() != low) {
            continue;
        }
        int left = 0;
        int top = 0;
        coordinate_origin(object, coordinates, left, top);
        const double scale = pixel_scale(object);
        const Rect bounds = grapheme.bounds;
        box.x = left + atspi::atspi_coordinate(bounds.x * scale);
        box.y = top + atspi::atspi_coordinate(bounds.y * scale);
        box.width = atspi::atspi_coordinate(bounds.width * scale);
        box.height = atspi::atspi_coordinate(bounds.height * scale);
        break;
    }
    return box;
}

int offset_at_point(Object& object, int x, int y, std::uint32_t coordinates) {
    if (!fetch_text_layout(object)) {
        return -1;
    }
    int left = 0;
    int top = 0;
    coordinate_origin(object, coordinates, left, top);
    const double scale = pixel_scale(object);
    const double client_x = static_cast<double>(x - left) / scale;
    const double client_y = static_cast<double>(y - top) / scale;
    for (const SemanticTextGrapheme& grapheme : (*object.owner).text_layout.graphemes) {
        const Rect box = grapheme.bounds;
        const bool within_x = client_x >= box.x && client_x < box.x + box.width;
        const bool within_y = client_y >= box.y && client_y < box.y + box.height;
        if (within_x && within_y) {
            return character_offset(object, grapheme.range.start.value());
        }
    }
    return -1;
}

int caret_offset(const Object& object) noexcept {
    const SemanticTextSelection* const selection = object.node.text_selection.value();
    if (!object.live || selection == nullptr) {
        return 0;
    }
    return character_offset(object, (*selection).caret.value());
}

int text_selection_count(const Object& object) noexcept {
    const SemanticTextSelection* const selection = object.node.text_selection.value();
    if (!object.live || selection == nullptr) {
        return 0;
    }
    return (*selection).anchor == (*selection).caret ? 0 : 1;
}

// -- requests run after the dispatch -------------------------------------------------

void defer_action(const Object& object, SemanticAction action, std::string value) {
    Deferred request{};
    request.object = object.id;
    request.action = action;
    request.value = std::move(value);
    (*application).deferred.push_back(std::move(request));
}

void defer_text_selection(const Object& object, int anchor, int caret) {
    Deferred request{};
    request.object = object.id;
    request.text_selection = true;
    request.anchor = anchor;
    request.caret = caret;
    (*application).deferred.push_back(std::move(request));
}

// Whether a request on `object` can be taken: a live object of a live
// window.
bool reachable(const Object& object) noexcept {
    const bool live = object.live && object.owner != nullptr && (*object.owner).model.get() != nullptr;
    return live;
}

// Performs a client's action, as the ATK bridge's perform: the tree is
// brought up to date first, so a disposed control is refused.
bool perform(Object& object, SemanticAction action, const std::string& value) {
    if (!reachable(object)) {
        return false;
    }
    LinuxAccessibility::Impl& owner = *object.owner;
    owner.update();
    Window* const window = owner.model.get();
    if (!object.live || object.owner == nullptr || window == nullptr) {
        return false;
    }
    if (action == SemanticAction::focus) {
        const ForeignWindowScope focus_errors(owner.display, owner.native, ForeignWindowErrors::input_focus);
        XSetInputFocus(owner.display, owner.native, RevertToParent, CurrentTime);
    }
    const std::string virtual_child = object.key.virtual_child;
    const std::string stable_id = object.node.stable_id;
    const RuntimeId control{object.key.control};
    if (control.value == 0U) {
        return (*window).perform_semantic_action(stable_id, action, value);
    }
    return (*window).perform_semantic_action(control, virtual_child, action, value);
}

bool select_text(Object& object, int anchor, int caret) {
    if (!reachable(object)) {
        return false;
    }
    LinuxAccessibility::Impl& owner = *object.owner;
    owner.update();
    const std::optional<std::size_t> anchor_byte = byte_offset(object, anchor);
    const std::optional<std::size_t> caret_byte = byte_offset(object, caret);
    Window* const window = owner.model.get();
    if (!object.live || object.owner == nullptr || window == nullptr || !anchor_byte || !caret_byte) {
        return false;
    }
    const RuntimeId control{object.key.control};
    const SemanticTextSelection selection{.anchor = Utf8Offset(*anchor_byte), .caret = Utf8Offset(*caret_byte)};
    const SemanticTextResult moved = (*window).set_semantic_text_selection(control, selection);
    owner.update();
    return moved == SemanticTextResult::done;
}

void run_request(const Deferred& request) {
    if (application == nullptr) {
        return;
    }
    const std::map<std::uint64_t, Object*>::iterator found = (*application).objects.find(request.object);
    if (found == (*application).objects.end()) {
        return;
    }
    Object& object = *(*found).second;
    if (request.text_selection) {
        static_cast<void>(select_text(object, request.anchor, request.caret));
        return;
    }
    static_cast<void>(perform(object, request.action, request.value));
}

// -- selection and tables ------------------------------------------------------

bool selection_container(SemanticRole role) noexcept {
    const SemanticRole acting = semantic_role_fallback(role);
    const bool container = acting == SemanticRole::list || acting == SemanticRole::tab_group ||
                           acting == SemanticRole::tree || acting == SemanticRole::table ||
                           acting == SemanticRole::tree_grid;
    return container;
}

void collect_selected(const Object& at, std::vector<const Object*>& selected) {
    for (const Object* child : at.children) {
        if (!(*child).live) {
            continue;
        }
        if (has_semantic_state((*child).node.states, SemanticState::selected)) {
            selected.push_back(child);
        }
        if (!selection_container((*child).node.role)) {
            collect_selected(*child, selected);
        }
    }
}

enum class TablePart : std::uint8_t { cell_at, column_header, row_header };

bool table_part_matches(const SemanticNode& node, TablePart part, std::size_t row, std::size_t column) noexcept {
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

void find_table_parts(const Object& at, TablePart part, std::size_t row, std::size_t column,
                      std::vector<const Object*>& found) {
    for (const Object* child : at.children) {
        if (!(*child).live) {
            continue;
        }
        if (table_part_matches((*child).node, part, row, column)) {
            found.push_back(child);
            continue;
        }
        const SemanticRole acting = semantic_role_fallback((*child).node.role);
        if (acting != SemanticRole::table && acting != SemanticRole::tree_grid) {
            find_table_parts(*child, part, row, column, found);
        }
    }
}

const Object* first_table_part(const Object& table, TablePart part, std::size_t row, std::size_t column) {
    std::vector<const Object*> found;
    find_table_parts(table, part, row, column, found);
    return found.empty() ? nullptr : found.front();
}

const Object* cell_table(const Object& cell) noexcept {
    const Object* at = cell.parent;
    while (at != nullptr && !(*at).application && !(*at).frame) {
        const SemanticRole acting = semantic_role_fallback((*at).node.role);
        if (acting == SemanticRole::table || acting == SemanticRole::tree_grid) {
            return at;
        }
        at = (*at).parent;
    }
    return nullptr;
}

stxlib::i32 count_of(const stxlib::Optional<std::size_t>& count) noexcept {
    const std::size_t value = count.value_or(0U);
    return static_cast<stxlib::i32>(std::min<std::size_t>(value, 0x7fffffffU));
}

// -- answering --------------------------------------------------------------------

enum class Answer : std::uint8_t { answered, unknown_method, invalid_arguments };

bool read_int(dbus::Reader& in, int& value) noexcept {
    stxlib::i32 read = 0;
    if (!in.int32(read)) {
        return false;
    }
    value = read;
    return true;
}

bool read_uint(dbus::Reader& in, std::uint32_t& value) noexcept {
    stxlib::u32 read = 0U;
    if (!in.uint32(read)) {
        return false;
    }
    value = read;
    return true;
}

void write_extents_struct(dbus::Writer& out, const Extents& box) {
    out.begin_struct();
    out.int32(box.x);
    out.int32(box.y);
    out.int32(box.width);
    out.int32(box.height);
    out.end_struct();
}

void write_attributes(dbus::Writer& out, const Object& object) {
    std::vector<std::pair<std::string, std::string>> attributes;
    if (!object.application && !object.frame && object.live) {
        atspi::atspi_attributes(object.node, attributes);
    }
    out.begin_array("{ss}");
    for (std::size_t i = 0; i < attributes.size(); ++i) {
        out.begin_dict_entry();
        out.string(text_of(attributes[i].first));
        out.string(text_of(attributes[i].second));
        out.end_dict_entry();
    }
    out.end_array();
}

// The published object with stable identity `stable_id` in `object`'s
// window, or null.
const Object* object_with_stable_id(const Object& object, const std::string& stable_id) {
    if (object.owner == nullptr || stable_id.empty()) {
        return nullptr;
    }
    const LinuxAccessibility::Impl& owner = *object.owner;
    for (std::map<NodeKey, std::unique_ptr<Object>>::const_iterator i = owner.objects.begin();
         i != owner.objects.end(); ++i) {
        const Object& candidate = *(*i).second;
        if (candidate.live && candidate.node.stable_id == stable_id) {
            return &candidate;
        }
    }
    return nullptr;
}

void write_relations(dbus::Writer& out, const Object& object) {
    std::vector<atspi::Relation> relations;
    if (!object.application && !object.frame && object.live) {
        atspi::atspi_relations(object.node, relations);
    }
    out.begin_array("(ua(so))");
    // Each type once, with every target it names that is published.
    std::vector<std::uint32_t> written;
    for (std::size_t i = 0; i < relations.size(); ++i) {
        const std::uint32_t type = relations[i].type;
        if (std::find(written.begin(), written.end(), type) != written.end()) {
            continue;
        }
        std::vector<const Object*> targets;
        for (std::size_t j = i; j < relations.size(); ++j) {
            if (relations[j].type != type) {
                continue;
            }
            const Object* const target = object_with_stable_id(object, relations[j].target);
            if (target != nullptr) {
                targets.push_back(target);
            }
        }
        written.push_back(type);
        if (targets.empty()) {
            continue;
        }
        out.begin_struct();
        out.uint32(type);
        out.begin_array("(so)");
        for (const Object* target : targets) {
            write_reference(out, target);
        }
        out.end_array();
        out.end_struct();
    }
    out.end_array();
}

Answer answer_accessible(Object& object, TextView member, dbus::Reader& in, dbus::Writer& out) {
    if (member == "GetChildAtIndex") {
        int index = 0;
        if (!read_int(in, index)) {
            return Answer::invalid_arguments;
        }
        publish_on_query(object);
        const bool inside = index >= 0 && static_cast<std::size_t>(index) < object.children.size();
        write_reference(out, inside ? object.children[static_cast<std::size_t>(index)] : nullptr);
        return Answer::answered;
    }
    if (member == "GetChildren") {
        publish_on_query(object);
        out.begin_array("(so)");
        for (const Object* child : object.children) {
            write_reference(out, child);
        }
        out.end_array();
        return Answer::answered;
    }
    if (member == "GetIndexInParent") {
        out.int32(object.application ? -1 : object.index);
        return Answer::answered;
    }
    if (member == "GetRelationSet") {
        write_relations(out, object);
        return Answer::answered;
    }
    if (member == "GetRole") {
        out.uint32(role_of(object));
        return Answer::answered;
    }
    if (member == "GetRoleName" || member == "GetLocalizedRoleName") {
        const std::string name(atspi::atspi_role_name(role_of(object)));
        out.string(text_of(name));
        return Answer::answered;
    }
    if (member == "GetState") {
        write_states(out, object);
        return Answer::answered;
    }
    if (member == "GetAttributes") {
        write_attributes(out, object);
        return Answer::answered;
    }
    if (member == "GetApplication") {
        write_reference(out, &(*application).root);
        return Answer::answered;
    }
    if (member == "GetInterfaces") {
        write_interfaces(out, object);
        return Answer::answered;
    }
    return Answer::unknown_method;
}

Answer answer_application(Object& object, TextView member, dbus::Reader& in, dbus::Writer& out) {
    static_cast<void>(object);
    if (member == "GetLocale") {
        std::uint32_t category = 0U;
        if (!read_uint(in, category)) {
            return Answer::invalid_arguments;
        }
        const std::string locale = environment_locale();
        out.string(text_of(locale));
        return Answer::answered;
    }
    return Answer::unknown_method;
}

Answer answer_component(Object& object, TextView member, dbus::Reader& in, dbus::Writer& out) {
    if (member == "Contains") {
        int x = 0;
        int y = 0;
        std::uint32_t coordinates = 0U;
        if (!read_int(in, x) || !read_int(in, y) || !read_uint(in, coordinates)) {
            return Answer::invalid_arguments;
        }
        out.boolean(contains_point(object, x, y, coordinates));
        return Answer::answered;
    }
    if (member == "GetAccessibleAtPoint") {
        int x = 0;
        int y = 0;
        std::uint32_t coordinates = 0U;
        if (!read_int(in, x) || !read_int(in, y) || !read_uint(in, coordinates)) {
            return Answer::invalid_arguments;
        }
        publish_on_query(object);
        write_reference(out, object_at_point(object, x, y, coordinates));
        return Answer::answered;
    }
    if (member == "GetExtents") {
        std::uint32_t coordinates = 0U;
        if (!read_uint(in, coordinates)) {
            return Answer::invalid_arguments;
        }
        write_extents_struct(out, extents_of(object, coordinates));
        return Answer::answered;
    }
    if (member == "GetPosition") {
        std::uint32_t coordinates = 0U;
        if (!read_uint(in, coordinates)) {
            return Answer::invalid_arguments;
        }
        const Extents box = extents_of(object, coordinates);
        out.int32(box.x);
        out.int32(box.y);
        return Answer::answered;
    }
    if (member == "GetSize") {
        const Extents box = extents_of(object, atspi::coordinates_window);
        out.int32(box.width);
        out.int32(box.height);
        return Answer::answered;
    }
    if (member == "GetLayer") {
        out.uint32(object.frame ? atspi::layer_window : atspi::layer_widget);
        return Answer::answered;
    }
    if (member == "GetMDIZOrder") {
        out.int16(0);
        return Answer::answered;
    }
    if (member == "GetAlpha") {
        out.real(1.0);
        return Answer::answered;
    }
    if (member == "GrabFocus") {
        const bool taken = reachable(object) && !object.frame;
        if (taken) {
            defer_action(object, SemanticAction::focus, {});
        }
        out.boolean(taken);
        return Answer::answered;
    }
    if (member == "ScrollTo" || member == "ScrollToPoint" || member == "SetExtents" || member == "SetPosition" ||
        member == "SetSize") {
        // Moving a node's view by a client is the scroll action
        // (SemanticAction::scroll on the scrolling container); bounds are
        // the layout's own.
        out.boolean(false);
        return Answer::answered;
    }
    return Answer::unknown_method;
}

Answer answer_action(Object& object, TextView member, dbus::Reader& in, dbus::Writer& out) {
    if (member == "GetActions") {
        out.begin_array("(sss)");
        for (const atspi::Action& action : object.actions) {
            out.begin_struct();
            out.string(text_of(action.name));
            out.string(text_of(action.description));
            out.string(text_of(action.keybinding));
            out.end_struct();
        }
        out.end_array();
        return Answer::answered;
    }
    int index = 0;
    if (!read_int(in, index)) {
        return Answer::invalid_arguments;
    }
    const bool inside = index >= 0 && static_cast<std::size_t>(index) < object.actions.size();
    const atspi::Action empty{};
    const atspi::Action& action = inside ? object.actions[static_cast<std::size_t>(index)] : empty;
    if (member == "GetName" || member == "GetLocalizedName") {
        out.string(text_of(action.name));
        return Answer::answered;
    }
    if (member == "GetDescription") {
        out.string(text_of(action.description));
        return Answer::answered;
    }
    if (member == "GetKeyBinding") {
        out.string(text_of(action.keybinding));
        return Answer::answered;
    }
    if (member == "DoAction") {
        const bool taken = inside && reachable(object);
        if (taken) {
            defer_action(object, action.action, action.value);
        }
        out.boolean(taken);
        return Answer::answered;
    }
    return Answer::unknown_method;
}

// A number with every significant digit ("%.17g"), in no locale (STXlib's
// numeric text).
std::string number_text(double value) {
    std::array<char, 48> storage{};
    stxlib::text::RealFormat format{};
    format.notation = stxlib::text::Notation::general;
    format.precision = 17U;
    const stxlib::MutableView<char> output(storage.data(), storage.size());
    const stxlib::text::Formatted formatted = stxlib::text::format_real(output, value, format);
    std::string result{};
    const stxlib::TextView* const written = formatted.text();
    if (written != nullptr) {
        result.assign((*written).data(), (*written).count());
    }
    return result;
}

Answer answer_text(Object& object, TextView member, dbus::Reader& in, dbus::Writer& out) {
    if (member == "GetText") {
        int start = 0;
        int end = 0;
        if (!read_int(in, start) || !read_int(in, end)) {
            return Answer::invalid_arguments;
        }
        const int count = character_count(object);
        start = std::clamp(start, 0, count);
        end = end < 0 ? count : std::clamp(end, start, count);
        const std::string text = character_substring(object, start, end);
        out.string(text_of(text));
        return Answer::answered;
    }
    if (member == "GetStringAtOffset" || member == "GetTextAtOffset") {
        int offset = 0;
        std::uint32_t granularity = 0U;
        if (!read_int(in, offset) || !read_uint(in, granularity)) {
            return Answer::invalid_arguments;
        }
        // GetTextAtOffset's boundary types: character, word start and end,
        // sentence start and end, line start and end.
        if (member == "GetTextAtOffset") {
            const std::uint32_t boundaries[] = {atspi::granularity_char, atspi::granularity_word,
                                                atspi::granularity_word, atspi::granularity_sentence,
                                                atspi::granularity_sentence, atspi::granularity_line,
                                                atspi::granularity_line};
            granularity = granularity < 7U ? boundaries[granularity] : atspi::granularity_sentence;
        }
        const TextSpan span = string_at(object, offset, granularity);
        out.string(text_of(span.text));
        out.int32(span.start);
        out.int32(span.end);
        return Answer::answered;
    }
    if (member == "GetTextBeforeOffset" || member == "GetTextAfterOffset") {
        // Superseded by GetStringAtOffset; no span.
        out.string("");
        out.int32(-1);
        out.int32(-1);
        return Answer::answered;
    }
    if (member == "GetCharacterAtOffset") {
        int offset = 0;
        if (!read_int(in, offset)) {
            return Answer::invalid_arguments;
        }
        const bool inside = offset >= 0 && offset < character_count(object);
        const stxlib::i32 point =
            inside ? code_point_at(object.node.value, object.character_starts[static_cast<std::size_t>(offset)]) : 0;
        out.int32(point);
        return Answer::answered;
    }
    if (member == "SetCaretOffset") {
        int offset = 0;
        if (!read_int(in, offset)) {
            return Answer::invalid_arguments;
        }
        const bool taken = reachable(object) && offset >= 0 && offset <= character_count(object) &&
                           caret_boundary(object, offset);
        if (taken) {
            defer_text_selection(object, offset, offset);
        }
        out.boolean(taken);
        return Answer::answered;
    }
    if (member == "GetNSelections") {
        out.int32(text_selection_count(object));
        return Answer::answered;
    }
    if (member == "GetSelection") {
        int number = 0;
        if (!read_int(in, number)) {
            return Answer::invalid_arguments;
        }
        int first = 0;
        int last = 0;
        if (number == 0 && text_selection_count(object) != 0) {
            const SemanticTextSelection selection = *object.node.text_selection.value();
            first = character_offset(object, std::min(selection.anchor.value(), selection.caret.value()));
            last = character_offset(object, std::max(selection.anchor.value(), selection.caret.value()));
        }
        out.int32(first);
        out.int32(last);
        return Answer::answered;
    }
    if (member == "AddSelection" || member == "SetSelection" || member == "RemoveSelection") {
        int number = 0;
        int start = 0;
        int end = 0;
        bool read = true;
        if (member == "AddSelection") {
            read = read_int(in, start) && read_int(in, end);
        } else if (member == "SetSelection") {
            read = read_int(in, number) && read_int(in, start) && read_int(in, end);
        } else {
            read = read_int(in, number);
        }
        if (!read) {
            return Answer::invalid_arguments;
        }
        bool taken = reachable(object) && number == 0;
        if (member == "AddSelection") {
            // A second selection is not supported.
            taken = taken && text_selection_count(object) == 0;
        }
        if (member == "RemoveSelection") {
            taken = taken && text_selection_count(object) != 0;
            start = caret_offset(object);
            end = start;
        }
        const int count = character_count(object);
        taken = taken && start >= 0 && end >= 0 && start <= count && end <= count && caret_boundary(object, start) &&
                caret_boundary(object, end);
        if (taken) {
            defer_text_selection(object, start, end);
        }
        out.boolean(taken);
        return Answer::answered;
    }
    if (member == "GetCharacterExtents") {
        int offset = 0;
        std::uint32_t coordinates = 0U;
        if (!read_int(in, offset) || !read_uint(in, coordinates)) {
            return Answer::invalid_arguments;
        }
        const Extents box = character_extents(object, offset, coordinates);
        out.int32(box.x);
        out.int32(box.y);
        out.int32(box.width);
        out.int32(box.height);
        return Answer::answered;
    }
    if (member == "GetRangeExtents") {
        int start = 0;
        int end = 0;
        std::uint32_t coordinates = 0U;
        if (!read_int(in, start) || !read_int(in, end) || !read_uint(in, coordinates)) {
            return Answer::invalid_arguments;
        }
        // The union of the range's character boxes.
        Extents box{0, 0, 0, 0};
        bool any = false;
        for (int offset = std::max(start, 0); offset < end && offset < character_count(object); ++offset) {
            const Extents one = character_extents(object, offset, coordinates);
            if (one.width < 0) {
                continue;
            }
            if (!any) {
                box = one;
                any = true;
                continue;
            }
            const int right = std::max(box.x + box.width, one.x + one.width);
            const int bottom = std::max(box.y + box.height, one.y + one.height);
            box.x = std::min(box.x, one.x);
            box.y = std::min(box.y, one.y);
            box.width = right - box.x;
            box.height = bottom - box.y;
        }
        out.int32(box.x);
        out.int32(box.y);
        out.int32(box.width);
        out.int32(box.height);
        return Answer::answered;
    }
    if (member == "GetOffsetAtPoint") {
        int x = 0;
        int y = 0;
        std::uint32_t coordinates = 0U;
        if (!read_int(in, x) || !read_int(in, y) || !read_uint(in, coordinates)) {
            return Answer::invalid_arguments;
        }
        out.int32(offset_at_point(object, x, y, coordinates));
        return Answer::answered;
    }
    if (member == "GetAttributes" || member == "GetAttributeRun") {
        int offset = 0;
        if (!read_int(in, offset)) {
            return Answer::invalid_arguments;
        }
        // No text attributes: one run over the whole text.
        out.begin_array("{ss}");
        out.end_array();
        out.int32(0);
        out.int32(character_count(object));
        return Answer::answered;
    }
    if (member == "GetDefaultAttributes" || member == "GetDefaultAttributeSet") {
        out.begin_array("{ss}");
        out.end_array();
        return Answer::answered;
    }
    if (member == "GetAttributeValue") {
        out.string("");
        return Answer::answered;
    }
    if (member == "GetBoundedRanges") {
        out.begin_array("(iisv)");
        out.end_array();
        return Answer::answered;
    }
    if (member == "ScrollSubstringTo" || member == "ScrollSubstringToPoint") {
        out.boolean(false);
        return Answer::answered;
    }
    return Answer::unknown_method;
}

Answer answer_editable_text(Object& object, TextView member, dbus::Reader& in, dbus::Writer& out) {
    if (member == "SetTextContents") {
        TextView contents{};
        if (!in.string(contents)) {
            return Answer::invalid_arguments;
        }
        const bool taken = reachable(object) && !has_semantic_state(object.node.states, SemanticState::read_only);
        if (taken) {
            defer_action(object, SemanticAction::set_value, copy_of(contents));
        }
        out.boolean(taken);
        return Answer::answered;
    }
    if (member == "CopyText") {
        // No clipboard through the semantic model; CopyText has no reply value.
        return Answer::answered;
    }
    if (member == "InsertText" || member == "DeleteText" || member == "CutText" || member == "PasteText") {
        // The semantic model sets a whole value; partial edits are refused.
        out.boolean(false);
        return Answer::answered;
    }
    return Answer::unknown_method;
}

Answer answer_selection(Object& object, TextView member, dbus::Reader& in, dbus::Writer& out) {
    if (member == "GetSelectedChild") {
        int index = 0;
        if (!read_int(in, index)) {
            return Answer::invalid_arguments;
        }
        std::vector<const Object*> selected;
        collect_selected(object, selected);
        const bool inside = index >= 0 && static_cast<std::size_t>(index) < selected.size();
        write_reference(out, inside ? selected[static_cast<std::size_t>(index)] : nullptr);
        return Answer::answered;
    }
    if (member == "SelectChild" || member == "IsChildSelected") {
        int index = 0;
        if (!read_int(in, index)) {
            return Answer::invalid_arguments;
        }
        const bool inside = index >= 0 && static_cast<std::size_t>(index) < object.children.size();
        const Object* const child = inside ? object.children[static_cast<std::size_t>(index)] : nullptr;
        if (member == "IsChildSelected") {
            out.boolean(child != nullptr && (*child).live &&
                        has_semantic_state((*child).node.states, SemanticState::selected));
            return Answer::answered;
        }
        const bool taken = child != nullptr && reachable(*child);
        if (taken) {
            defer_action(*child, SemanticAction::select, {});
        }
        out.boolean(taken);
        return Answer::answered;
    }
    if (member == "DeselectSelectedChild" || member == "DeselectChild") {
        int index = 0;
        if (!read_int(in, index)) {
            return Answer::invalid_arguments;
        }
        // The semantic model has no deselect action.
        out.boolean(false);
        return Answer::answered;
    }
    if (member == "SelectAll" || member == "ClearSelection") {
        out.boolean(false);
        return Answer::answered;
    }
    return Answer::unknown_method;
}

Answer answer_table(Object& object, TextView member, dbus::Reader& in, dbus::Writer& out) {
    const std::size_t columns = static_cast<std::size_t>(count_of(object.node.column_count));
    if (member == "GetAccessibleAt" || member == "GetIndexAt" || member == "IsSelected" ||
        member == "GetRowExtentAt" || member == "GetColumnExtentAt") {
        int row = 0;
        int column = 0;
        if (!read_int(in, row) || !read_int(in, column)) {
            return Answer::invalid_arguments;
        }
        if (member == "GetRowExtentAt" || member == "GetColumnExtentAt") {
            out.int32(1);
            return Answer::answered;
        }
        if (member == "GetIndexAt") {
            const bool inside = row >= 0 && column >= 0;
            out.int32(inside ? static_cast<stxlib::i32>(static_cast<std::size_t>(row) * columns +
                                                        static_cast<std::size_t>(column))
                             : -1);
            return Answer::answered;
        }
        const Object* const cell =
            row < 0 || column < 0 ? nullptr
                                  : first_table_part(object, TablePart::cell_at, static_cast<std::size_t>(row) + 1U,
                                                     static_cast<std::size_t>(column) + 1U);
        if (member == "IsSelected") {
            out.boolean(cell != nullptr && has_semantic_state((*cell).node.states, SemanticState::selected));
            return Answer::answered;
        }
        write_reference(out, cell);
        return Answer::answered;
    }
    if (member == "GetRowAtIndex" || member == "GetColumnAtIndex") {
        int index = 0;
        if (!read_int(in, index)) {
            return Answer::invalid_arguments;
        }
        int answer = -1;
        if (index >= 0 && columns != 0U) {
            const std::size_t at = static_cast<std::size_t>(index);
            answer = static_cast<int>(member == "GetRowAtIndex" ? at / columns : at % columns);
        }
        out.int32(answer);
        return Answer::answered;
    }
    if (member == "GetRowHeader" || member == "GetColumnHeader") {
        int index = 0;
        if (!read_int(in, index)) {
            return Answer::invalid_arguments;
        }
        const Object* header = nullptr;
        if (index >= 0) {
            const std::size_t at = static_cast<std::size_t>(index) + 1U;
            header = member == "GetRowHeader" ? first_table_part(object, TablePart::row_header, at, 0U)
                                              : first_table_part(object, TablePart::column_header, 0U, at);
        }
        write_reference(out, header);
        return Answer::answered;
    }
    if (member == "GetRowDescription" || member == "GetColumnDescription") {
        int index = 0;
        if (!read_int(in, index)) {
            return Answer::invalid_arguments;
        }
        out.string("");
        return Answer::answered;
    }
    if (member == "GetSelectedRows" || member == "GetSelectedColumns") {
        out.begin_array("i");
        out.end_array();
        return Answer::answered;
    }
    if (member == "IsRowSelected" || member == "IsColumnSelected" || member == "AddRowSelection" ||
        member == "AddColumnSelection" || member == "RemoveRowSelection" || member == "RemoveColumnSelection") {
        int index = 0;
        if (!read_int(in, index)) {
            return Answer::invalid_arguments;
        }
        out.boolean(false);
        return Answer::answered;
    }
    if (member == "GetRowColumnExtentsAtIndex") {
        int index = 0;
        if (!read_int(in, index)) {
            return Answer::invalid_arguments;
        }
        const bool inside = index >= 0 && columns != 0U;
        const std::size_t at = inside ? static_cast<std::size_t>(index) : 0U;
        out.boolean(inside);
        out.int32(inside ? static_cast<stxlib::i32>(at / columns) : -1);
        out.int32(inside ? static_cast<stxlib::i32>(at % columns) : -1);
        out.int32(1);
        out.int32(1);
        out.boolean(false);
        return Answer::answered;
    }
    return Answer::unknown_method;
}

void write_cell_headers(dbus::Writer& out, const Object& cell, TablePart part) {
    out.begin_array("(so)");
    const Object* const table = cell_table(cell);
    if (table != nullptr && cell.node.role == SemanticRole::cell) {
        std::vector<const Object*> found;
        find_table_parts(*table, part, cell.node.row_index.value_or(0U), cell.node.column_index.value_or(0U), found);
        for (const Object* header : found) {
            write_reference(out, header);
        }
    }
    out.end_array();
}

Answer answer_table_cell(Object& object, TextView member, dbus::Reader& in, dbus::Writer& out) {
    static_cast<void>(in);
    if (member == "GetRowHeaderCells") {
        write_cell_headers(out, object, TablePart::row_header);
        return Answer::answered;
    }
    if (member == "GetColumnHeaderCells") {
        write_cell_headers(out, object, TablePart::column_header);
        return Answer::answered;
    }
    if (member == "GetRowColumnSpan") {
        out.int32(static_cast<stxlib::i32>(count_of(object.node.row_index) - 1));
        out.int32(static_cast<stxlib::i32>(count_of(object.node.column_index) - 1));
        out.int32(1);
        out.int32(1);
        return Answer::answered;
    }
    return Answer::unknown_method;
}

// -- properties -------------------------------------------------------------------

// Whether `object` implements `interface` (Properties answers only those).
bool implements(const Object& object, TextView interface) noexcept {
    if (interface == accessible_interface) {
        return true;
    }
    if (interface == application_interface) {
        return object.application;
    }
    if (object.application) {
        return false;
    }
    if (interface == component_interface) {
        return true;
    }
    const unsigned flags = flags_of(object);
    if (interface == action_interface_name) {
        return (flags & atspi::action_interface) != 0U;
    }
    if (interface == value_interface_name) {
        return (flags & atspi::value_interface) != 0U;
    }
    if (interface == text_interface_name || interface == editable_interface_name) {
        return (flags & atspi::text_interface) != 0U;
    }
    if (interface == selection_interface_name) {
        return (flags & atspi::selection_interface) != 0U;
    }
    if (interface == table_interface_name) {
        return (flags & atspi::table_interface) != 0U;
    }
    if (interface == table_cell_interface_name) {
        return (flags & atspi::table_cell_interface) != 0U;
    }
    return false;
}

// The property as a variant; false for a property the interface lacks.
bool write_property(Object& object, TextView interface, TextView name, dbus::Writer& out) {
    const SemanticNode& node = object.node;
    if (interface == accessible_interface) {
        if (name == "Name") {
            out.begin_variant("s");
            out.string(text_of(node.name));
        } else if (name == "Description") {
            const std::string description = description_of(object);
            out.begin_variant("s");
            out.string(text_of(description));
        } else if (name == "Parent") {
            out.begin_variant("(so)");
            write_parent(out, object);
        } else if (name == "ChildCount") {
            publish_on_query(object);
            out.begin_variant("i");
            out.int32(static_cast<stxlib::i32>(std::min<std::size_t>(object.children.size(), 0x7fffffffU)));
        } else if (name == "Locale") {
            const std::string locale = locale_of(object);
            out.begin_variant("s");
            out.string(text_of(locale));
        } else if (name == "AccessibleId") {
            out.begin_variant("s");
            out.string(text_of(node.stable_id));
        } else if (name == "HelpText") {
            out.begin_variant("s");
            out.string(text_of(node.tool_tip));
        } else {
            return false;
        }
        out.end_variant();
        return true;
    }
    if (interface == application_interface) {
        if (name == "ToolkitName") {
            out.begin_variant("s");
            out.string("GUI.Forms");
        } else if (name == "Version" || name == "ToolkitVersion") {
            // The package's major.minor (project(GUIForms VERSION)).
            out.begin_variant("s");
            out.string("0.6");
        } else if (name == "AtspiVersion") {
            out.begin_variant("s");
            out.string("2.1");
        } else if (name == "Id") {
            out.begin_variant("i");
            out.int32(0);
        } else {
            return false;
        }
        out.end_variant();
        return true;
    }
    if (interface == action_interface_name && name == "NActions") {
        out.begin_variant("i");
        out.int32(static_cast<stxlib::i32>(std::min<std::size_t>(object.actions.size(), 0x7fffffffU)));
        out.end_variant();
        return true;
    }
    if (interface == value_interface_name) {
        out.begin_variant(name == "Text" ? TextView("s") : TextView("d"));
        if (name == "MinimumValue") {
            out.real(node.minimum_value.value_or(0.0));
        } else if (name == "MaximumValue") {
            out.real(node.maximum_value.value_or(0.0));
        } else if (name == "MinimumIncrement") {
            out.real(node.small_step.value_or(0.0));
        } else if (name == "CurrentValue") {
            out.real(node.numeric_value.value_or(0.0));
        } else if (name == "Text") {
            out.string(text_of(node.value));
        } else {
            return false;
        }
        out.end_variant();
        return true;
    }
    if (interface == text_interface_name) {
        out.begin_variant("i");
        if (name == "CharacterCount") {
            out.int32(character_count(object));
        } else if (name == "CaretOffset") {
            out.int32(caret_offset(object));
        } else {
            return false;
        }
        out.end_variant();
        return true;
    }
    if (interface == selection_interface_name && name == "NSelectedChildren") {
        std::vector<const Object*> selected;
        collect_selected(object, selected);
        out.begin_variant("i");
        out.int32(static_cast<stxlib::i32>(std::min<std::size_t>(selected.size(), 0x7fffffffU)));
        out.end_variant();
        return true;
    }
    if (interface == table_interface_name) {
        if (name == "Caption" || name == "Summary") {
            out.begin_variant("(so)");
            write_reference(out, nullptr);
        } else {
            out.begin_variant("i");
            if (name == "NRows") {
                out.int32(count_of(node.row_count));
            } else if (name == "NColumns") {
                out.int32(count_of(node.column_count));
            } else if (name == "NSelectedRows" || name == "NSelectedColumns") {
                out.int32(0);
            } else {
                return false;
            }
        }
        out.end_variant();
        return true;
    }
    if (interface == table_cell_interface_name) {
        if (name == "ColumnSpan" || name == "RowSpan") {
            out.begin_variant("i");
            out.int32(1);
        } else if (name == "Position") {
            out.begin_variant("(ii)");
            out.begin_struct();
            out.int32(count_of(node.row_index) - 1);
            out.int32(count_of(node.column_index) - 1);
            out.end_struct();
        } else if (name == "Table") {
            out.begin_variant("(so)");
            write_reference(out, cell_table(object));
        } else {
            return false;
        }
        out.end_variant();
        return true;
    }
    return false;
}

Answer answer_properties(Object& object, TextView member, dbus::Reader& in, dbus::Writer& out) {
    TextView interface{};
    if (!in.string(interface)) {
        return Answer::invalid_arguments;
    }
    if (member == "Get") {
        TextView name{};
        if (!in.string(name) || !implements(object, interface)) {
            return Answer::invalid_arguments;
        }
        if (!write_property(object, interface, name, out)) {
            return Answer::invalid_arguments;
        }
        return Answer::answered;
    }
    if (member == "GetAll") {
        out.begin_array("{sv}");
        if (implements(object, interface)) {
            for (std::size_t index = 0; index < atspi::property_count(); ++index) {
                const atspi::PropertySignature& property = atspi::property_signature(index);
                if (view_of(interface) != property.interface) {
                    continue;
                }
                const TextView name = text_of_table(property.name);
                out.begin_dict_entry();
                out.string(name);
                static_cast<void>(write_property(object, interface, name, out));
                out.end_dict_entry();
            }
        }
        out.end_array();
        return Answer::answered;
    }
    if (member == "Set") {
        TextView name{};
        dbus::Reader value{};
        if (!in.string(name) || !in.enter_variant(value)) {
            return Answer::invalid_arguments;
        }
        // Value.CurrentValue is the one writable property a node has.
        double number = 0.0;
        const bool settable = interface == value_interface_name && name == "CurrentValue" &&
                              implements(object, interface) && value.real(number) && std::isfinite(number) &&
                              object.node.numeric_value.present() && reachable(object);
        if (!settable) {
            return Answer::invalid_arguments;
        }
        defer_action(object, SemanticAction::set_value, number_text(number));
        return Answer::answered;
    }
    return Answer::unknown_method;
}

// -- dispatch -----------------------------------------------------------------------

Object* object_at_path(TextView path) noexcept {
    if (path == root_path) {
        return &(*application).root;
    }
    const std::size_t prefix = sizeof(object_path_prefix) - 1U;
    if (path.count() <= prefix || std::memcmp(path.data(), object_path_prefix, prefix) != 0) {
        return nullptr;
    }
    std::uint64_t id = 0U;
    for (std::size_t index = prefix; index < path.count(); ++index) {
        const char c = path.data()[index];
        if (c < '0' || c > '9' || id > (std::numeric_limits<std::uint64_t>::max() - 9U) / 10U) {
            return nullptr;
        }
        id = id * 10U + static_cast<std::uint64_t>(c - '0');
    }
    const std::map<std::uint64_t, Object*>::iterator found = (*application).objects.find(id);
    if (found == (*application).objects.end()) {
        return nullptr;
    }
    return (*found).second;
}

void collect_cache(const Object& object, std::vector<const Object*>& items) {
    items.push_back(&object);
    for (const Object* child : object.children) {
        collect_cache(*child, items);
    }
}

Answer answer_cache(TextView member, dbus::Writer& out) {
    if (member != "GetItems") {
        return Answer::unknown_method;
    }
    for (std::size_t i = 0; i < (*application).root.children.size(); ++i) {
        publish_on_query(*(*application).root.children[i]);
    }
    std::vector<const Object*> items;
    collect_cache((*application).root, items);
    out.begin_array(cache_item_signature);
    for (const Object* item : items) {
        write_cache_item(out, *item);
    }
    out.end_array();
    return Answer::answered;
}

Answer answer_object(Object& object, TextView interface, TextView member, dbus::Reader& in, dbus::Writer& out) {
    if (interface == properties_interface) {
        return answer_properties(object, member, in, out);
    }
    if (!implements(object, interface)) {
        return Answer::unknown_method;
    }
    if (interface == accessible_interface) {
        return answer_accessible(object, member, in, out);
    }
    if (interface == application_interface) {
        return answer_application(object, member, in, out);
    }
    if (interface == component_interface) {
        return answer_component(object, member, in, out);
    }
    if (interface == action_interface_name) {
        return answer_action(object, member, in, out);
    }
    if (interface == text_interface_name) {
        return answer_text(object, member, in, out);
    }
    if (interface == editable_interface_name) {
        return answer_editable_text(object, member, in, out);
    }
    if (interface == selection_interface_name) {
        return answer_selection(object, member, in, out);
    }
    if (interface == table_interface_name) {
        return answer_table(object, member, in, out);
    }
    if (interface == table_cell_interface_name) {
        return answer_table_cell(object, member, in, out);
    }
    return Answer::unknown_method;
}

// The introspection document of the object at `path` (the cache, or a
// published object).
std::string introspection_of(TextView path, const Object* object) {
    std::vector<std::string> names;
    if (object == nullptr) {
        if (path == cache_path) {
            names.push_back(copy_of(cache_interface));
        }
    } else {
        std::vector<TextView> interfaces;
        interface_names(*object, interfaces);
        for (const TextView name : interfaces) {
            names.push_back(copy_of(name));
        }
    }
    std::string xml = atspi::introspection_xml(names);
    return xml;
}

void answer_call(const dbus::Incoming& call) {
    if (application == nullptr) {
        return;
    }
    const DepthScope depth((*application).depth);
    const dbus::MessageHeader& header = *call.header;
    const dbus::CallReturn reply_to = dbus::CallReturn::of(header);
    dbus::Reader in = call.body();
    Vector<Byte> body{};
    dbus::Writer out(body);
    const bool cache = header.path == cache_path;
    Object* const object = cache ? nullptr : object_at_path(header.path);
    if (!cache && object == nullptr) {
        static_cast<void>(accessibility_bus().reply_error(reply_to, "org.freedesktop.DBus.Error.UnknownObject",
                                                          "No such accessible"));
        return;
    }
    // Every call is checked against the signature table (atspi_mapping.hpp)
    // before it is answered, and every reply after.
    const atspi::MethodSignature* const method =
        atspi::find_served_method(view_of(header.interface), view_of(header.member));
    if (method == nullptr) {
        static_cast<void>(accessibility_bus().reply_error(reply_to, "org.freedesktop.DBus.Error.UnknownMethod",
                                                          "No such method"));
        return;
    }
    if (view_of(header.signature) != (*method).in) {
        static_cast<void>(
            accessibility_bus().reply_error(reply_to, "org.freedesktop.DBus.Error.InvalidArgs", "Wrong signature"));
        return;
    }
    Answer answer = Answer::unknown_method;
    if (header.interface == introspectable_interface) {
        const std::string xml = introspection_of(header.path, object);
        out.string(text_of(xml));
        answer = Answer::answered;
    } else if (cache) {
        answer = header.interface == cache_interface ? answer_cache(header.member, out) : Answer::unknown_method;
    } else {
        answer = answer_object(*object, header.interface, header.member, in, out);
    }
    if (answer == Answer::invalid_arguments) {
        static_cast<void>(
            accessibility_bus().reply_error(reply_to, "org.freedesktop.DBus.Error.InvalidArgs", "Invalid arguments"));
        return;
    }
    if (answer == Answer::unknown_method || !out.complete()) {
        static_cast<void>(accessibility_bus().reply_error(reply_to, "org.freedesktop.DBus.Error.UnknownMethod",
                                                          "No such method"));
        return;
    }
    if (view_of(out.signature_written()) != (*method).out) {
        // A defect: the answer differs from the declared reply.
        static_cast<void>(accessibility_bus().reply_error(reply_to, "org.a11y.atspi.Error.Signature",
                                                          "The reply differs from its declared signature"));
        return;
    }
    static_cast<void>(accessibility_bus().reply(reply_to, out.signature_written(), body.view()));
}

void called(void*, const dbus::Incoming& call) noexcept {
    gui_forms::detail::call_failing_fast("linux.atspi.method", &answer_call, call);
}

// -- registration -------------------------------------------------------------------

void events_read(void*, const dbus::Incoming& reply) noexcept;

void ask_registered_events() noexcept {
    if (application == nullptr) {
        return;
    }
    if ((*application).events_call != 0U) {
        (*application).events_stale = true;
        return;
    }
    (*application).events_stale = false;
    const dbus::CallTarget target{registry_name, registry_path, registry_interface, "GetRegisteredEvents"};
    const stxlib::OperationResult<stxlib::u32> called_events =
        accessibility_bus().call(target, "", View<Byte>{}, dbus::ReplyHandler{nullptr, &events_read}, 0U);
    (*application).events_call = called_events.succeeded() ? *called_events.value() : 0U;
}

void events_read(void*, const dbus::Incoming& reply) noexcept {
    if (application == nullptr) {
        return;
    }
    (*application).events_call = 0U;
    // A change heard while this call was in flight: this answer may be
    // older than it, so the registry is asked again and that answer counts.
    if ((*application).events_stale) {
        ask_registered_events();
        return;
    }
    if ((*reply.header).type != dbus::MessageType::method_return) {
        return;
    }
    dbus::Reader body = reply.body();
    dbus::Reader events{};
    if (!body.enter_array(events)) {
        return;
    }
    bool any = false;
    while (!events.at_end()) {
        if (!events.skip()) {
            return;
        }
        any = true;
    }
    const bool was = listening();
    (*application).listeners_known = true;
    (*application).listeners = any;
    // A client that starts listening sees the tree as it is now: every
    // window publishes again at the next step.
    if (!was && listening()) {
        for (LinuxAccessibility::Impl* bridge : (*application).bridges) {
            (*bridge).generation = 0U;
        }
    }
}

void listeners_changed(void*, const dbus::Incoming&) noexcept {
    ask_registered_events();
}

void embedded(void*, const dbus::Incoming& reply) noexcept {
    if (application == nullptr) {
        return;
    }
    (*application).embed_call = 0U;
    if ((*reply.header).type != dbus::MessageType::method_return) {
        return;
    }
    dbus::Reader body = reply.body();
    dbus::Reader parent{};
    TextView name{};
    TextView path{};
    if (!body.enter_struct(parent) || !parent.string(name) || !parent.object_path(path)) {
        return;
    }
    (*application).parent_name = copy_of(name);
    (*application).parent_path = copy_of(path);
}

void bus_ready(void*, TextView unique_name) noexcept {
    if (application == nullptr) {
        return;
    }
    (*application).unique_name = copy_of(unique_name);
    (*application).ready = true;
    dbus::Bus& bus = accessibility_bus();
    bus.serve_objects(dbus::MethodHandler{nullptr, &called});
    dbus::SignalRule registered{};
    registered.sender = registry_name;
    registered.path = registry_path;
    registered.interface = registry_interface;
    registered.member = "EventListenerRegistered";
    const stxlib::OperationResult<stxlib::u32> watched =
        bus.watch(registered, dbus::SignalHandler{nullptr, &listeners_changed});
    (*application).registered_watch = watched.succeeded() ? *watched.value() : 0U;
    dbus::SignalRule deregistered = registered;
    deregistered.member = "EventListenerDeregistered";
    const stxlib::OperationResult<stxlib::u32> unwatched =
        bus.watch(deregistered, dbus::SignalHandler{nullptr, &listeners_changed});
    (*application).deregistered_watch = unwatched.succeeded() ? *unwatched.value() : 0U;
    // Embed the application root under the registry's.
    Vector<Byte> body{};
    dbus::Writer out(body);
    write_reference(out, &(*application).root);
    if (out.complete()) {
        const dbus::CallTarget target{registry_name, root_path, socket_interface, "Embed"};
        const stxlib::OperationResult<stxlib::u32> embed =
            bus.call(target, out.signature_written(), body.view(), dbus::ReplyHandler{nullptr, &embedded}, 0U);
        (*application).embed_call = embed.succeeded() ? *embed.value() : 0U;
    }
    ask_registered_events();
}

void bus_ended(void*, dbus::ConnectionEnd) noexcept {
    if (application == nullptr) {
        return;
    }
    // The accessibility bus went away: nothing is published until a new
    // first window starts the bridge again.
    (*application).ready = false;
    (*application).embed_call = 0U;
    (*application).events_call = 0U;
    (*application).events_stale = false;
    (*application).registered_watch = 0U;
    (*application).deregistered_watch = 0U;
}

void open_accessibility_bus(TextView address) noexcept {
    if (application == nullptr || (*application).bus == nullptr) {
        return;
    }
    LinuxDesktopBus& bus = *(*application).bus;
    if (bus.accessibility().open_now()) {
        return;
    }
    const dbus::ConnectionEvents events{nullptr, &bus_ready, &bus_ended};
    static_cast<void>(bus.accessibility().open(bus.loop(), address, dbus::ConnectionRole::bus_client, events,
                                               LinuxDesktopBus::send_chunk()));
}

void address_read(void*, const dbus::Incoming& reply) noexcept {
    if (application == nullptr) {
        return;
    }
    (*application).address_call = 0U;
    if ((*reply.header).type != dbus::MessageType::method_return) {
        return;
    }
    dbus::Reader body = reply.body();
    TextView address{};
    if (!body.string(address)) {
        return;
    }
    open_accessibility_bus(address);
}

// The accessibility bus's address on the root window (AT_SPI_BUS), as
// at-spi2-core publishes it for X clients; empty without one.
std::string root_window_address(Display* display) {
    std::string address;
    if (display == nullptr) {
        return address;
    }
    // stxc-wait: host-unbounded an Xlib round trip at the bridge's start (Xlib has no deadline)
    const Atom property = XInternAtom(display, "AT_SPI_BUS", True);
    if (property == None) {
        return address;
    }
    Atom type = None;
    int format = 0;
    unsigned long items = 0UL;
    unsigned long after = 0UL;
    unsigned char* data = nullptr;
    // stxc-wait: host-unbounded an Xlib round trip at the bridge's start (Xlib has no deadline)
    const int read = XGetWindowProperty(display, DefaultRootWindow(display), property, 0, 1024, False, XA_STRING,
                                        &type, &format, &items, &after, &data);
    if (read == Success && data != nullptr && type == XA_STRING && format == 8) {
        address.assign(reinterpret_cast<const char*>(data), static_cast<std::size_t>(items));
    }
    if (data != nullptr) {
        XFree(data);
    }
    return address;
}

// Finds the accessibility bus: AT_SPI_BUS_ADDRESS, then the root window's
// AT_SPI_BUS, then org.a11y.Bus.GetAddress on the session bus (which
// starts the accessibility bus where it is not running, as every toolkit's
// bridge does).
void start_registration() noexcept {
    const std::string_view environment =
        gui_forms::detail::start_value(gui_forms::detail::StartVariable::at_spi_bus_address);
    if (!environment.empty()) {
        const std::string address(environment);
        open_accessibility_bus(text_of(address));
        return;
    }
    const std::string root = root_window_address((*application).display);
    if (!root.empty()) {
        open_accessibility_bus(text_of(root));
        return;
    }
    dbus::Bus& session = (*(*application).bus).session();
    if (!session.open_now()) {
        return;
    }
    const dbus::CallTarget target{"org.a11y.Bus", "/org/a11y/bus", "org.a11y.Bus", "GetAddress"};
    const stxlib::OperationResult<stxlib::u32> asked =
        session.call(target, "", View<Byte>{}, dbus::ReplyHandler{nullptr, &address_read}, 0U);
    (*application).address_call = asked.succeeded() ? *asked.value() : 0U;
}

void stop_registration() noexcept;

// Stops the registration, frees the application and releases the bus.
// Only at depth zero.
void end_application() noexcept {
    Application& app = *application;
    stop_registration();
    const bool held = app.bus != nullptr;
    application = nullptr;
    delete &app;
    if (held) {
        LinuxDesktopBus::release();
    }
}

void stop_registration() noexcept {
    Application& app = *application;
    if (app.bus == nullptr) {
        return;
    }
    if (app.address_call != 0U) {
        (*app.bus).session().forget(app.address_call);
    }
    dbus::Bus& bus = (*app.bus).accessibility();
    if (app.embed_call != 0U) {
        bus.forget(app.embed_call);
    }
    if (app.events_call != 0U) {
        bus.forget(app.events_call);
    }
    if (app.registered_watch != 0U) {
        bus.unwatch(app.registered_watch);
    }
    if (app.deregistered_watch != 0U) {
        bus.unwatch(app.deregistered_watch);
    }
    bus.serve_objects(dbus::MethodHandler{});
    bus.close();
}

} // namespace

// -- the bridge -----------------------------------------------------------------------

void accessibility_run_deferred() {
    if (application == nullptr) {
        return;
    }
    {
        const DepthScope depth((*application).depth);
        std::deque<Deferred> requests = std::move((*application).deferred);
        (*application).deferred.clear();
        for (const Deferred& request : requests) {
            if ((*application).closing) {
                break;
            }
            gui_forms::detail::call_failing_fast("linux.atspi.perform", &run_request, request);
        }
    }
    if ((*application).closing && (*application).bridges.empty()) {
        end_application();
        return;
    }
    free_graveyard();
}

LinuxAccessibility::LinuxAccessibility(Display* display, ::Window native, Window& model, const std::string& title)
    : impl_(std::make_unique<Impl>()) {
    Impl& impl = *impl_;
    impl.display = display;
    impl.native = native;
    impl.model = model.window_ref();
    impl.attached = true;
    if (application == nullptr) {
        // The first window starts the process-wide bridge and its root.
        std::unique_ptr<Application> made = std::make_unique<Application>();
        (*made).display = display;
        (*made).root.application = true;
        (*made).root.path = copy_of(root_path);
        (*made).root.node.name = title;
        (*made).bus = LinuxDesktopBus::acquire();
        application = made.release();
        if ((*application).bus != nullptr) {
            start_registration();
        }
    }
    Application& app = *application;
    app.closing = false;
    if (app.root.children.size() >= static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::length_error("LinuxAccessibility: the application root has too many windows");
    }
    app.bridges.push_back(impl_.get());
    impl.frame = impl.make_object();
    Object& frame = *impl.frame;
    frame.frame = true;
    frame.owner = impl_.get();
    frame.parent = &app.root;
    frame.index = static_cast<int>(app.root.children.size());
    frame.node.name = title;
    frame.node.states = SemanticState::enabled | SemanticState::visible;
    app.root.children.push_back(impl.frame.get());
    emit_cache_add(frame);
    EventValue child{};
    child.type = 'r';
    child.reference = &frame;
    emit_event(app.root, "ChildrenChanged", "add", frame.index, 0, child);
    emit_window_event(frame, "Create");
}

LinuxAccessibility::~LinuxAccessibility() {
    gui_forms::detail::call_failing_fast("linux.atspi.destroy", &LinuxAccessibility::detach, *this);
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
    Object& frame = *(*impl_).frame;
    if (frame.node.name == title) {
        return;
    }
    frame.node.name = title;
    emit_property(frame, "accessible-name", title);
}

void LinuxAccessibility::detach() {
    Impl& impl = *impl_;
    if (!impl.attached) {
        return;
    }
    impl.attached = false;
    impl.model.reset();
    for (std::map<NodeKey, std::unique_ptr<Object>>::iterator i = impl.objects.begin(); i != impl.objects.end();
         ++i) {
        impl.retire(std::move((*i).second));
    }
    impl.objects.clear();
    impl.release_retired();
    Application& app = *application;
    Object& frame = *impl.frame;
    if (frame.active) {
        emit_window_event(frame, "Deactivate");
    }
    emit_window_event(frame, "Destroy");
    std::vector<Object*>& frames = app.root.children;
    frames.erase(std::remove(frames.begin(), frames.end(), &frame), frames.end());
    EventValue child{};
    child.type = 'r';
    child.reference = &frame;
    emit_event(app.root, "ChildrenChanged", "remove", frame.index, 0, child);
    for (std::size_t i = 0; i < frames.size(); ++i) {
        (*frames[i]).index = static_cast<int>(i);
    }
    impl.retire(std::move(impl.frame));
    impl.release_retired();
    app.bridges.erase(std::remove(app.bridges.begin(), app.bridges.end(), impl_.get()), app.bridges.end());
    if (app.bridges.empty()) {
        // The last window stops the process-wide bridge and its root; while
        // a request runs, once it returns (accessibility_run_deferred).
        if (app.depth != 0) {
            app.closing = true;
            return;
        }
        end_application();
        return;
    }
    free_graveyard();
}

void LinuxAccessibility::set_active(bool active) {
    Impl& impl = *impl_;
    if (!impl.attached || !impl.frame || (*impl.frame).active == active) {
        return;
    }
    Object& frame = *impl.frame;
    frame.active = active;
    emit_state(frame, static_cast<std::uint32_t>(atspi::State::active), active);
    emit_window_event(frame, active ? TextView("Activate") : TextView("Deactivate"));
}

namespace {

void key_notified(void*, const dbus::Incoming&) noexcept {
    // The reply says whether a listener consumed the key. The host has
    // already delivered it (the bridge never holds input for a reply), so
    // the answer is read and dropped.
}

} // namespace

void LinuxAccessibility::forward_key(const AccessibleKey& key) {
    if (!(*impl_).attached || !listening()) {
        return;
    }
    // A field that withholds its content withholds its keys too: the
    // Windows (UIA) and macOS bridges send no keystrokes at all, and here a
    // text key's keysym is the character typed, so it goes to no listener,
    // and any other key (Tab, Enter, the arrows) goes without its text. The
    // focused control is read now as well as at the last sync, so a key
    // typed before the sync after a focus move is held back.
    bool withheld = (*impl_).focus_protected;
    if (gui_forms::Window* const window = (*impl_).model.get()) {
        const gui_forms::Control::Ptr focused = (*window).focused_control();
        const gui_forms::TextBox* const box = dynamic_cast<const gui_forms::TextBox*>(focused.get());
        withheld = withheld || (box != nullptr && (*box).password_protected());
    }
    if (withheld && key.is_text) {
        return;
    }
    // DeviceEventController.NotifyListenersSync((uiiiisb)): the event type
    // (0 pressed, 1 released), the keysym, the keycode, the modifier mask,
    // the time, the text and whether it is text. The registry takes the
    // keycode and the mask as 32-bit signed (uiiiisb), or the retired 16-bit
    // (uinnisb) form (at-spi2-core's spi_dbus_demarshal_deviceEvent); it
    // refuses the (uiuuisb) its introspection declares.
    Vector<Byte> body{};
    dbus::Writer out(body);
    out.begin_struct();
    out.uint32(key.pressed ? 0U : 1U);
    out.int32(static_cast<stxlib::i32>(key.keysym));
    out.int32(static_cast<stxlib::i32>(key.keycode));
    out.int32(static_cast<stxlib::i32>(key.modifiers));
    out.int32(static_cast<stxlib::i32>(key.time));
    out.string(withheld ? TextView("") : text_of(key.text));
    out.boolean(key.is_text);
    out.end_struct();
    const atspi::MethodSignature* const declared =
        atspi::find_called_method(view_of(device_controller_interface), "NotifyListenersSync");
    if (!out.complete() || declared == nullptr || view_of(out.signature_written()) != (*declared).in) {
        return;
    }
    const dbus::CallTarget target{registry_name, device_controller_path, device_controller_interface,
                                  "NotifyListenersSync"};
    static_cast<void>(accessibility_bus().call(target, out.signature_written(), body.view(),
                                               dbus::ReplyHandler{nullptr, &key_notified}, 0U));
}

void LinuxAccessibility::update() {
    // Nothing is published until a client has asked, and nothing kept
    // current while no client listens for events.
    if (!(*impl_).published || !listening()) {
        free_graveyard();
        return;
    }
    (*impl_).update();
    free_graveyard();
}

} // namespace gui_forms::host::linux_detail
