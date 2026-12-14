// The in-process display (display.hpp). Made once over a loaded tree: the
// tree is walked with an explicit stack, each control whose stable ID the
// table names is attached, and each of its event routes is subscribed to
// the interaction it names. A crew event reaches deliver() through one of
// three targets (no payload, a list's selection, an edit box's committed
// text); a property change reads its payload from the property. Writes
// through set_parameter are counted while they run, and what they cause is
// not delivered.

#include "gui_forms/a661/display/display.hpp"

#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/controls/button_base.hpp"
#include "gui_forms/controls/list_control.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/event/event/event.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms::a661 {

namespace {

constexpr std::string_view changed_suffix = "_changed";

// Orders table entries by stable ID, for lookup during the walk.
struct EntryIdOrder final {
    [[nodiscard]] bool operator()(const AddressEntry* left, const AddressEntry* right) const noexcept {
        return (*left).stable_id < (*right).stable_id;
    }
};

struct EntryIdBelow final {
    [[nodiscard]] bool operator()(const AddressEntry* entry, const std::string_view id) const noexcept {
        return std::string_view((*entry).stable_id) < id;
    }
};

// One control of the walk and the next of its children to visit. keep
// holds a child while it is on the stack; the root is the caller's.
struct Visit final {
    Control* control{};
    Control::Ptr keep{};
    std::size_t next_child{};
};

// Whether `number` has no fractional part.
[[nodiscard]] bool is_integral(const double number) noexcept {
    double whole = 0.0;
    const double fraction = std::modf(number, &whole);
    const bool integral = fraction == 0.0;
    return integral;
}

// A number as the property's current kind takes it: an integral property
// takes only an integral number in its range.
[[nodiscard]] std::optional<BindingValue> number_as(const BindingValue& current, const double number) {
    if (std::holds_alternative<std::int64_t>(current)) {
        const bool integral = is_integral(number);
        const bool in_range = number >= -9.2e18 && number <= 9.2e18;
        if (!integral || !in_range) {
            return std::nullopt;
        }
        return BindingValue(static_cast<std::int64_t>(number));
    }
    if (std::holds_alternative<std::uint64_t>(current)) {
        const bool integral = is_integral(number);
        const bool in_range = number >= 0.0 && number <= 1.8e19;
        if (!integral || !in_range) {
            return std::nullopt;
        }
        return BindingValue(static_cast<std::uint64_t>(number));
    }
    return BindingValue(number);
}

// A property's value as a number, for a value payload.
[[nodiscard]] double number_of(const std::optional<BindingValue>& value) noexcept {
    if (!value.has_value()) {
        return 0.0;
    }
    const BindingValue& held = *value;
    const double* const number = std::get_if<double>(&held);
    if (number != nullptr) {
        return *number;
    }
    const std::int64_t* const signed_number = std::get_if<std::int64_t>(&held);
    if (signed_number != nullptr) {
        return static_cast<double>(*signed_number);
    }
    const std::uint64_t* const unsigned_number = std::get_if<std::uint64_t>(&held);
    if (unsigned_number != nullptr) {
        return static_cast<double>(*unsigned_number);
    }
    return 0.0;
}

} // namespace

// ---- values ------------------------------------------------------------------

ParameterValue::ParameterValue(std::variant<bool, std::int64_t, double, std::string> state) noexcept
    : state_(std::move(state)) {}

ParameterValue ParameterValue::flag(const bool value) {
    ParameterValue result(std::variant<bool, std::int64_t, double, std::string>(std::in_place_type<bool>, value));
    return result;
}

ParameterValue ParameterValue::integer(const std::int64_t value) {
    ParameterValue result(
        std::variant<bool, std::int64_t, double, std::string>(std::in_place_type<std::int64_t>, value));
    return result;
}

ParameterValue ParameterValue::number(const double value) {
    ParameterValue result(std::variant<bool, std::int64_t, double, std::string>(std::in_place_type<double>, value));
    return result;
}

ParameterValue ParameterValue::text(std::string value) {
    ParameterValue result(
        std::variant<bool, std::int64_t, double, std::string>(std::in_place_type<std::string>, std::move(value)));
    return result;
}

const bool* ParameterValue::as_flag() const& noexcept {
    const bool* const value = std::get_if<bool>(&state_);
    return value;
}

const std::int64_t* ParameterValue::as_integer() const& noexcept {
    const std::int64_t* const value = std::get_if<std::int64_t>(&state_);
    return value;
}

const double* ParameterValue::as_number() const& noexcept {
    const double* const value = std::get_if<double>(&state_);
    return value;
}

const std::string* ParameterValue::as_text() const& noexcept {
    const std::string* const value = std::get_if<std::string>(&state_);
    return value;
}

EventPayload::EventPayload(State state) noexcept : state_(std::move(state)) {}

EventPayload EventPayload::none() {
    EventPayload result(State(std::in_place_type<Empty>));
    return result;
}

EventPayload EventPayload::state(const bool selected) {
    Selected held{};
    held.selected = selected;
    EventPayload result(State(std::in_place_type<Selected>, held));
    return result;
}

EventPayload EventPayload::entry(const std::uint32_t entry) {
    Entry held{};
    held.entry = entry;
    EventPayload result(State(std::in_place_type<Entry>, held));
    return result;
}

EventPayload EventPayload::value(const double value) {
    EventPayload result(State(std::in_place_type<double>, value));
    return result;
}

EventPayload EventPayload::text(std::string text) {
    EventPayload result(State(std::in_place_type<std::string>, std::move(text)));
    return result;
}

PayloadKind EventPayload::kind() const noexcept {
    switch (state_.index()) {
    case 1U:
        return PayloadKind::state;
    case 2U:
        return PayloadKind::entry;
    case 3U:
        return PayloadKind::value;
    case 4U:
        return PayloadKind::text;
    default:
        break;
    }
    return PayloadKind::none;
}

const bool* EventPayload::selected() const& noexcept {
    const Selected* const held = std::get_if<Selected>(&state_);
    return held == nullptr ? nullptr : &(*held).selected;
}

const std::uint32_t* EventPayload::entry() const& noexcept {
    const Entry* const held = std::get_if<Entry>(&state_);
    return held == nullptr ? nullptr : &(*held).entry;
}

const double* EventPayload::number() const& noexcept {
    const double* const held = std::get_if<double>(&state_);
    return held;
}

const std::string* EventPayload::string() const& noexcept {
    const std::string* const held = std::get_if<std::string>(&state_);
    return held;
}

std::string_view parameter_outcome_name(const ParameterOutcome outcome) noexcept {
    switch (outcome) {
    case ParameterOutcome::applied:
        return "applied";
    case ParameterOutcome::unknown_address:
        return "unknown_address";
    case ParameterOutcome::unknown_parameter:
        return "unknown_parameter";
    case ParameterOutcome::value_refused:
        return "value_refused";
    case ParameterOutcome::stale_widget:
        return "stale_widget";
    }
    return std::string_view{};
}

// ---- the display ---------------------------------------------------------------

void Display::PropertyRouteForwarder::operator()() const {
    (*display).raised(route);
}

Display::ApplicationWriteScope::ApplicationWriteScope(Display& display) noexcept : display_(display) {
    ++display_.application_writes_;
}

Display::ApplicationWriteScope::~ApplicationWriteScope() {
    --display_.application_writes_;
}

Display::Display(Control& root, const AddressTable& table) : first_entry_index_(table.first_entry_index()) {
    // The table's stable IDs, sorted, to match the tree against.
    std::vector<const AddressEntry*> wanted{};
    wanted.reserve(table.entries().size());
    for (const AddressEntry& entry : table.entries()) {
        wanted.push_back(&entry);
    }
    std::sort(wanted.begin(), wanted.end(), EntryIdOrder{});
    std::vector<std::uint8_t> found(wanted.size(), 0U);
    std::vector<Visit> stack{};
    Visit first{};
    first.control = &root;
    stack.push_back(std::move(first));
    bool entered = false;
    while (!stack.empty()) {
        Control& current = *stack.back().control;
        if (!entered) {
            const std::string_view id = current.stable_id().value();
            const std::vector<const AddressEntry*>::const_iterator match =
                std::lower_bound(wanted.cbegin(), wanted.cend(), id, EntryIdBelow{});
            if (!id.empty() && match != wanted.cend() && (**match).stable_id == id) {
                const std::size_t index = static_cast<std::size_t>(match - wanted.cbegin());
                // The first control with the ID is the widget's; the form
                // compiler refuses repeated IDs.
                if (found[index] == 0U) {
                    found[index] = 1U;
                    attach_widget(current, **match);
                }
            }
            entered = true;
        }
        Visit& top = stack.back();
        if (top.next_child >= current.child_count()) {
            stack.pop_back();
            continue;
        }
        Control::Ptr child = current.child_at(top.next_child);
        ++top.next_child;
        if (!child) {
            continue;
        }
        Visit next{};
        next.control = child.get();
        next.keep = std::move(child);
        stack.push_back(std::move(next));
        entered = false;
    }
    for (const std::uint8_t present : found) {
        missing_ += present == 0U ? 1U : 0U;
    }
}

Display::~Display() = default;

void Display::attach_widget(Control& control, const AddressEntry& entry) {
    const std::uint32_t widget = static_cast<std::uint32_t>(widgets_.size());
    AttachedWidget attached{};
    attached.address = entry.address;
    attached.control = control.weak_from_this();
    attached.parameters = entry.parameters;
    widgets_.push_back(std::move(attached));
    for (const EventRoute& event : entry.events) {
        if (event.interaction.empty()) {
            ++unobserved_routes_;
            continue;
        }
        AttachedRoute route{};
        route.widget = widget;
        route.event = event.event;
        route.payload = event.payload;
        if (event.interaction.ends_with(changed_suffix) && event.interaction != "selected_index_changed") {
            route.property = event.interaction.substr(0U, event.interaction.size() - changed_suffix.size());
        }
        const std::uint32_t index = static_cast<std::uint32_t>(routes_.size());
        routes_.push_back(std::move(route));
        if (!observe(control, event.interaction, index)) {
            routes_.pop_back();
            ++unobserved_routes_;
        }
    }
}

bool Display::observe(Control& control, const std::string& interaction, const std::uint32_t route) {
    // A button's selection is its clicked: raised by a pointer, the
    // keyboard, its access key and perform_click alike.
    if (interaction == "clicked") {
        ButtonBase* const button = dynamic_cast<ButtonBase*>(&control);
        if (button == nullptr) {
            return false;
        }
        on((*button).clicked(), *this, &Display::raised, route);
        return true;
    }
    if (interaction == "click") {
        on(control.click(), *this, &Display::raised, route);
        return true;
    }
    if (interaction == "selected_index_changed") {
        ListControl* const list = dynamic_cast<ListControl*>(&control);
        if (list == nullptr) {
            return false;
        }
        on((*list).selected_index_changed(), *this, &Display::list_selection, route);
        return true;
    }
    if (interaction == "committed") {
        TextBox* const box = dynamic_cast<TextBox*>(&control);
        if (box == nullptr) {
            return false;
        }
        // An ARINC 661 edit box is an edit session: Enter confirms it.
        (*box).accepts_enter = true;
        on((*box).committed(), *this, &Display::committed, route);
        return true;
    }
    const std::string& property = routes_[route].property;
    if (property.empty() || !control.property_descriptor(property)) {
        return false;
    }
    PropertyRouteForwarder forwarder{};
    forwarder.display = this;
    forwarder.route = route;
    SubscriptionToken token = control.subscribe_property_changed(property, *this, forwarder);
    if (!token.connected()) {
        return false;
    }
    own_subscription(std::move(token));
    return true;
}

const Display::AttachedWidget* Display::find_widget(const Address& address) const noexcept {
    for (const AttachedWidget& widget : widgets_) {
        if (widget.address == address) {
            return &widget;
        }
    }
    return nullptr;
}

void Display::set_event_sink(const EventSink sink, void* const context) noexcept {
    sink_ = sink;
    sink_context_ = sink == nullptr ? nullptr : context;
}

ParameterOutcome Display::set_parameter(const Address& address, const std::string_view parameter,
                                        const ParameterValue& value) {
    const AttachedWidget* const widget = find_widget(address);
    if (widget == nullptr) {
        return ParameterOutcome::unknown_address;
    }
    const ParameterRoute* route = nullptr;
    for (const ParameterRoute& candidate : (*widget).parameters) {
        if (candidate.parameter == parameter) {
            route = &candidate;
            break;
        }
    }
    if (route == nullptr) {
        return ParameterOutcome::unknown_parameter;
    }
    const std::shared_ptr<Control> control = (*widget).control.lock();
    if (!control) {
        return ParameterOutcome::stale_widget;
    }
    std::optional<BindingValue> written{};
    switch ((*route).conversion) {
    case ParameterConversion::flag:
    case ParameterConversion::selection_state:
        if (value.as_flag() != nullptr) {
            written = BindingValue(*value.as_flag());
        }
        break;
    case ParameterConversion::text:
        if (value.as_text() != nullptr) {
            written = BindingValue(*value.as_text());
        }
        break;
    case ParameterConversion::number: {
        const std::optional<BindingValue> current = (*control).property_value((*route).property);
        const BindingValue none{};
        const BindingValue& kind = current.has_value() ? *current : none;
        if (value.as_number() != nullptr) {
            written = number_as(kind, *value.as_number());
        } else if (value.as_integer() != nullptr) {
            written = number_as(kind, static_cast<double>(*value.as_integer()));
        }
        break;
    }
    case ParameterConversion::entry_index:
        if (value.as_integer() != nullptr) {
            const std::int64_t entry = *value.as_integer();
            const std::int64_t first = static_cast<std::int64_t>(first_entry_index_);
            written = BindingValue(entry >= first ? entry - first : std::int64_t{-1});
        }
        break;
    default:
        // A conversion outside the enumeration writes nothing: refused below.
        break;
    }
    if (!written.has_value()) {
        return ParameterOutcome::value_refused;
    }
    const ApplicationWriteScope scope(*this);
    try {
        (*control).set_property_value((*route).property, std::move(*written));
    } catch (const std::logic_error&) {
        // The declared refusal edge of set_property_value: an unregistered
        // or read-only property, or a value it does not take
        // (std::invalid_argument and std::logic_error); nothing changed.
        return ParameterOutcome::value_refused;
    }
    return ParameterOutcome::applied;
}

void Display::raised(const std::uint32_t route) {
    const AttachedRoute& attached = routes_[route];
    if (attached.property.empty()) {
        deliver(attached, EventPayload::none());
        return;
    }
    const std::shared_ptr<Control> control = widgets_[attached.widget].control.lock();
    if (!control) {
        return;
    }
    const std::optional<BindingValue> current = (*control).property_value(attached.property);
    switch (attached.payload) {
    case PayloadKind::state: {
        const bool* const checked = current.has_value() ? std::get_if<bool>(&*current) : nullptr;
        deliver(attached, EventPayload::state(checked != nullptr && *checked));
        return;
    }
    case PayloadKind::value:
        deliver(attached, EventPayload::value(number_of(current)));
        return;
    case PayloadKind::text: {
        const std::string* const text = current.has_value() ? std::get_if<std::string>(&*current) : nullptr;
        deliver(attached, EventPayload::text(text == nullptr ? std::string() : *text));
        return;
    }
    case PayloadKind::entry:
    case PayloadKind::none:
    default:
        // Entry events carry no payload here, nor does a kind outside the
        // enumeration.
        break;
    }
    deliver(attached, EventPayload::none());
}

void Display::list_selection(const std::uint32_t route, const stxlib::Optional<std::size_t> index) {
    // No selection is entry first_entry_index - 1 (0 by default).
    std::uint32_t entry = first_entry_index_ == 0U ? 0U : first_entry_index_ - 1U;
    if (index.present()) {
        const std::size_t selected = *index.value();
        const std::size_t largest = std::numeric_limits<std::uint32_t>::max() - first_entry_index_;
        entry = static_cast<std::uint32_t>(std::min(selected, largest)) + first_entry_index_;
    }
    deliver(routes_[route], EventPayload::entry(entry));
}

void Display::committed(const std::uint32_t route, const std::string& text) {
    deliver(routes_[route], EventPayload::text(text));
}

void Display::deliver(const AttachedRoute& route, EventPayload payload) {
    if (application_writes_ != 0U) {
        ++suppressed_echoes_;
        return;
    }
    if (sink_ == nullptr) {
        return;
    }
    WidgetEvent event{};
    event.address = widgets_[route.widget].address;
    event.event = route.event;
    event.payload = std::move(payload);
    sink_(sink_context_, event);
}

} // namespace gui_forms::a661
