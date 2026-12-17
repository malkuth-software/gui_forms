#pragma once

// GUI.Forms A661 display: a translated form's controls addressed by ARINC
// 661 address, in process. The application sets parameters by address;
// crew actions on the controls come back as ARINC 661 widget events with
// their payloads. There is no UA-CDS message protocol: both ends are in the
// same program, on the UI thread.
//
//     // window: the translated form loaded (load_form_document_window, the
//     // form compiler's class, or a mockup); table: the translation's.
//     std::unique_ptr<gui_forms::a661::Display> display =
//         std::make_unique<gui_forms::a661::Display>(*(*window).root(), table);
//     (*display).set_event_sink(&on_widget_event, &application_state);
//     (*display).set_parameter(address, "LabelString", gui_forms::a661::ParameterValue::text("ARM"));
//
// Origin: a change the application makes through set_parameter raises no
// event (ARINC 661's CDS does not echo a UA's own write); only crew input,
// or program code that changes a control directly, raises one. A control's
// change notification is synchronous with its write, so the write's scope
// covers every notification it causes. suppressed_echoes() counts them.
//
// Retained: the display subscribes once, when it is made, to the
// interactions its table names; nothing is looked up per event. It borrows
// the controls (weak references): a control removed from the tree later
// refuses its parameters (stale_widget) and raises nothing.
//
// Reentrancy: the sink may call set_parameter (an application answering an
// event); it must not destroy the display that called it.
//
// Edit sessions: an edit box (A661_EDIT_BOX_TEXT on a TextBox,
// A661_EDIT_BOX_NUMERIC on a NumericUpDown's field) is edited in a session
// the display keeps over the control's text field, as a CDS keeps one:
// - A661_EVT_EDITBOX_OPENED when the field takes focus (the session opens
//   and keeps the text, or the value, it opened with);
// - Enter validates: A661_EVT_STRING_CHANGE with the text when it differs
//   from the opening one, or when the widget's ReportAllChanges is
//   A661_TRUE; otherwise A661_EVT_STRING_CONFIRMED with the text;
// - Escape, or the field losing focus before a validation, aborts: the
//   opening text (or value) is restored without an event and
//   A661_EVT_STRING_CHANGE_ABORTED carries it;
// - a change outside a session (a spin button, program code writing the
//   control) is validated at once: A661_EVT_STRING_CHANGE.
// Keystrokes inside a session raise nothing. The display sets the text
// box's accepts_enter and accepts_escape, so Enter and Escape reach the
// session and not the window's accept and cancel buttons.
//
// MCP: while a display lives, the program serves the model tools
// a661_address (a widget, or a layer's widgets, by application, layer and
// widget ID), a661_set_parameter (set_parameter from a model) and
// a661_events (recent_events) and the inspect section `a661`, over every
// display whose root is in the named window (docs/user/a661-definition-files.md).
// They are registered by the first display made and stay registered.

#include "gui_forms/a661/translation/translation.hpp"
#include "gui_forms/component/component/component.hpp"

#include <stxlib/optional.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace gui_forms {
class Control;
class TextBox;
struct PreviewKeyDownEventArgs;
} // namespace gui_forms

namespace gui_forms::a661 {

// A value an application sets: a flag, an integer, a number or a text.
class ParameterValue final {
public:
    [[nodiscard]] static ParameterValue flag(bool value);
    [[nodiscard]] static ParameterValue integer(std::int64_t value);
    [[nodiscard]] static ParameterValue number(double value);
    [[nodiscard]] static ParameterValue text(std::string value);

    // Each null unless the value is of that kind. Borrow from this value.
    [[nodiscard]] const bool* as_flag() const& noexcept;
    const bool* as_flag() const&& = delete;
    [[nodiscard]] const std::int64_t* as_integer() const& noexcept;
    const std::int64_t* as_integer() const&& = delete;
    [[nodiscard]] const double* as_number() const& noexcept;
    const double* as_number() const&& = delete;
    [[nodiscard]] const std::string* as_text() const& noexcept;
    const std::string* as_text() const&& = delete;

private:
    explicit ParameterValue(std::variant<bool, std::int64_t, double, std::string> state) noexcept;

    std::variant<bool, std::int64_t, double, std::string> state_;
};

// What an event carries (PayloadKind).
class EventPayload final {
public:
    [[nodiscard]] static EventPayload none();
    [[nodiscard]] static EventPayload state(bool selected);
    [[nodiscard]] static EventPayload entry(std::uint32_t entry);
    [[nodiscard]] static EventPayload value(double value);
    [[nodiscard]] static EventPayload text(std::string text);

    [[nodiscard]] PayloadKind kind() const noexcept;
    // Each null unless the payload is of that kind. Borrow from this payload.
    [[nodiscard]] const bool* selected() const& noexcept;
    const bool* selected() const&& = delete;
    [[nodiscard]] const std::uint32_t* entry() const& noexcept;
    const std::uint32_t* entry() const&& = delete;
    [[nodiscard]] const double* number() const& noexcept;
    const double* number() const&& = delete;
    [[nodiscard]] const std::string* string() const& noexcept;
    const std::string* string() const&& = delete;

private:
    struct Empty final {};
    struct Selected final {
        bool selected{};
    };
    struct Entry final {
        std::uint32_t entry{};
    };
    using State = std::variant<Empty, Selected, Entry, double, std::string>;
    explicit EventPayload(State state) noexcept;

    State state_;
};

// One widget event: the widget's address, the event and its payload.
// Borrowed by the sink for its call.
struct WidgetEvent final {
    Address address{};
    EventId event{EventId::selection};
    EventPayload payload{EventPayload::none()};
};

// Called on the UI thread for each crew event; `event` is borrowed for the
// call. A named target with its context (house style section 5).
using EventSink = void (*)(void* context, const WidgetEvent& event);

enum class ParameterOutcome : std::uint8_t {
    applied,
    // No attached widget has the address.
    unknown_address,
    // The widget carries no parameter of that name (AddressEntry::parameters).
    unknown_parameter,
    // The value is not of the parameter's kind, or the control refused it.
    value_refused,
    // The control has left the tree since the display was made.
    stale_widget,
};

[[nodiscard]] std::string_view parameter_outcome_name(ParameterOutcome outcome) noexcept;

class Display final : public Component {
public:
    // Attaches to the controls under `root` (root included) whose stable IDs
    // `table` names, and subscribes to the interactions their entries route.
    // Borrows `root` for the call and keeps weak references to the
    // controls; copies what it needs of `table`. UI thread.
    Display(Control& root, const AddressTable& table);
    ~Display() override;
    Display(const Display&) = delete;
    Display& operator=(const Display&) = delete;
    Display(Display&&) = delete;
    Display& operator=(Display&&) = delete;

    // Calls `sink` with `context` for each crew event; a null sink stops
    // it. `context` must outlive the display or the next call.
    void set_event_sink(EventSink sink, void* context) noexcept;

    // Sets the parameter named `parameter` of the widget at `address`, as an
    // application's set-parameter command does. Raises no event. On any
    // outcome but applied, nothing changed.
    [[nodiscard]] ParameterOutcome set_parameter(const Address& address, std::string_view parameter,
                                                 const ParameterValue& value);

    // The table's entries found under the root, and those not found.
    [[nodiscard]] std::size_t attached_count() const noexcept { return widgets_.size(); }
    [[nodiscard]] std::size_t missing_count() const noexcept { return missing_; }
    // Event routes subscribed, and routes the control cannot raise (an
    // empty interaction, or one its type lacks).
    [[nodiscard]] std::size_t observed_route_count() const noexcept { return routes_.size(); }
    [[nodiscard]] std::size_t unobserved_route_count() const noexcept { return unobserved_routes_; }
    // Notifications caused by set_parameter, not raised as events.
    [[nodiscard]] std::uint64_t suppressed_echoes() const noexcept { return suppressed_echoes_; }

    // The table the display was made over (its own copy).
    [[nodiscard]] const AddressTable& table() const& noexcept { return table_; }
    const AddressTable& table() const&& = delete;
    // The control at `address` while it is in the tree; null for an
    // address the display did not attach, or a control since removed.
    [[nodiscard]] std::shared_ptr<Control> control_at(const Address& address) const;
    // The root the display was made over, while it lives.
    [[nodiscard]] std::shared_ptr<Control> root() const;
    // The newest crew events raised, oldest first, at most
    // recent_event_capacity, whether or not a sink is set. Borrows from
    // this display until its next event.
    [[nodiscard]] std::span<const WidgetEvent> recent_events() const& noexcept;
    std::span<const WidgetEvent> recent_events() const&& = delete;
    static constexpr std::size_t recent_event_capacity = 64U;

private:
    struct AttachedWidget final {
        Address address{};
        std::weak_ptr<Control> control{};
        std::vector<ParameterRoute> parameters{};
    };
    struct AttachedRoute final {
        std::uint32_t widget{};
        EventId event{EventId::selection};
        PayloadKind payload{PayloadKind::none};
        // The property the payload reads, for a property-change route.
        std::string property{};
    };
    // A property change's subscription target: the change has no payload.
    struct PropertyRouteForwarder final {
        Display* display{};
        std::uint32_t route{};

        void operator()() const;
    };
    // A text property's change during an edit session (no payload).
    struct EditChangeForwarder final {
        Display* display{};
        std::uint32_t session{};

        void operator()() const;
    };
    // An edit box's session (Edit sessions, above). The routes index
    // routes_; no_route for an event the table does not route.
    static constexpr std::uint32_t no_route = 0xFFFFFFFFU;
    struct EditSession final {
        std::uint32_t widget{};
        std::weak_ptr<TextBox> field{};
        // Whether the control is a numeric box: its value, not its text, is
        // restored on an abort and compared on a validation.
        bool numeric{};
        bool report_all_changes{};
        bool open{};
        std::string opening_text{};
        double opening_value{};
        std::uint32_t opened{no_route};
        std::uint32_t changed{no_route};
        std::uint32_t confirmed{no_route};
        std::uint32_t aborted{no_route};
    };
    // Counts set_parameter's writes in progress, on every exit.
    class ApplicationWriteScope final {
    public:
        explicit ApplicationWriteScope(Display& display) noexcept;
        ~ApplicationWriteScope();
        ApplicationWriteScope(const ApplicationWriteScope&) = delete;
        ApplicationWriteScope& operator=(const ApplicationWriteScope&) = delete;
        ApplicationWriteScope(ApplicationWriteScope&&) = delete;
        ApplicationWriteScope& operator=(ApplicationWriteScope&&) = delete;

    private:
        Display& display_;
    };

    void attach_widget(Control& control, const AddressEntry& entry);
    // Subscribes the route at `route` to `interaction` of `control`;
    // whether the control raises it.
    [[nodiscard]] bool observe(Control& control, const std::string& interaction, std::uint32_t route);
    // Joins the route at `route` to `control`'s edit session, made at its
    // first edit_ route; whether the control has a text field.
    [[nodiscard]] bool observe_edit(Control& control, const AddressEntry& entry, const std::string& interaction,
                                    std::uint32_t route);
    [[nodiscard]] const AttachedWidget* find_widget(const Address& address) const noexcept;

    // The subscription targets.
    void raised(std::uint32_t route);
    void list_selection(std::uint32_t route, stxlib::Optional<std::size_t> index);
    void top_index(std::uint32_t route, std::size_t top);
    void edit_focus(std::uint32_t session, bool focused);
    void edit_key(std::uint32_t session, PreviewKeyDownEventArgs& key);
    void edit_text_changed(std::uint32_t session);
    void edit_value(std::uint32_t session, double value);
    // The session's validation (Enter) and abort (Escape, focus loss).
    void validate(EditSession& session);
    void abort(EditSession& session);
    // The field's text, or empty when the field is gone.
    [[nodiscard]] static std::string field_text(const EditSession& session);
    // A numeric box's value; zero when it is gone.
    [[nodiscard]] double numeric_value(const EditSession& session) const;
    void deliver_route(std::uint32_t route, EventPayload payload);
    void deliver(const AttachedRoute& route, EventPayload payload);

    AddressTable table_{};
    std::weak_ptr<Control> root_{};
    // In tree order; routes index it.
    std::vector<AttachedWidget> widgets_{};
    std::vector<AttachedRoute> routes_{};
    std::vector<EditSession> sessions_{};
    // The newest events, oldest first (recent_events).
    std::vector<WidgetEvent> recent_{};
    std::uint32_t first_entry_index_{1U};
    std::size_t missing_{};
    std::size_t unobserved_routes_{};
    std::uint32_t application_writes_{};
    std::uint64_t suppressed_echoes_{};
    EventSink sink_{};
    void* sink_context_{};
};

} // namespace gui_forms::a661
