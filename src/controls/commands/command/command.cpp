#include "../../../core/collections/array.hpp"
#include "gui_forms/commands/command/command.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "gui_forms/text.hpp"
#include "gui_forms/window.hpp"
#include "../command_directory/command_directory.hpp"

#include <array>
#include <stdexcept>
#include <utility>

namespace gui_forms {

Command::Command() = default;

Command::Command(std::string stable_id, std::string text)
    : stable_id_(std::move(stable_id)) {
    if (stable_id_.empty() || !validate_utf8(stable_id_).valid() ||
        !validate_utf8(text).valid()) {
        throw std::invalid_argument("Command identity and text must be valid UTF-8");
    }
    state_.text = text;
    declaration_.text = std::move(text);
    // Offered to a model as a tool while it lives (command_directory.hpp).
    detail::note_command(*this);
}

Command::~Command() {
    detail::forget_command(*this);
}

void Command::on_dispose() noexcept {
    state_changed_.disconnect_all();
    invoked_.disconnect_all();
}

void Command::publish_state() {
    ++state_.generation;
    gui_forms::detail::call_out_last(state_changed_, state_);
}

void Command::set_text(std::string text) {
    if (!validate_utf8(text).valid()) {
        throw std::invalid_argument("Command text must be valid UTF-8");
    }
    if (state_.text == text) {
        return;
    }
    state_.text = std::move(text);
    publish_state();
}

namespace {

void require_command_text(std::string_view value, const char* field) {
    if (!validate_utf8(value).valid()) {
        throw std::invalid_argument(std::string("Command ") + field +
                                    " must be valid UTF-8");
    }
}

} // namespace

void Command::set_description(std::string value) {
    require_command_text(value, "description");
    if (state_.description == value) {
        return;
    }
    state_.description = std::move(value);
    publish_state();
}

void Command::set_icon_id(std::string value) {
    require_command_text(value, "icon ID");
    if (state_.icon_id == value) {
        return;
    }
    state_.icon_id = std::move(value);
    publish_state();
}

void Command::set_shortcut(std::string value) {
    require_command_text(value, "shortcut");
    if (state_.shortcut == value) {
        return;
    }
    state_.shortcut = std::move(value);
    publish_state();
}

void Command::set_mnemonic(std::string value) {
    require_command_text(value, "mnemonic");
    if (state_.mnemonic == value) {
        return;
    }
    state_.mnemonic = std::move(value);
    publish_state();
}

void Command::set_availability_reason(std::string value) {
    require_command_text(value, "availability reason");
    if (state_.availability_reason == value) {
        return;
    }
    state_.availability_reason = std::move(value);
    publish_state();
}

void Command::set_enabled(bool enabled) {
    if (state_.enabled == enabled) {
        return;
    }
    state_.enabled = enabled;
    publish_state();
}

void Command::set_visible(bool visible) {
    if (state_.visible == visible) {
        return;
    }
    state_.visible = visible;
    publish_state();
}

void Command::set_checked(bool checked) {
    if (state_.checkable && state_.checked == checked) {
        return;
    }
    state_.checkable = true;
    state_.checked = checked;
    publish_state();
}

void Command::clear_checked() {
    if (!state_.checkable) {
        return;
    }
    state_.checkable = false;
    state_.checked = false;
    publish_state();
}

namespace {
// A shortcut routes its command through the window it is registered with;
// the registration ends with the window or the command, whichever goes
// first, so both references stay valid while it can run.
struct InvokeShortcut final {
    Command& command;
    Window& window;
    bool operator()() const {
        const bool invoked = command.execute_routed(window, "shortcut");
        return invoked;
    }
};
} // namespace

AcceleratorToken Command::bind_shortcut(Window& window, KeyGesture gesture) {
    AcceleratorToken token = window.register_accelerator(
        *this, gesture, InvokeShortcut{*this, window});
    return token;
}

void Command::set_default_action(bool is_default) {
    if (state_.default_action == is_default) {
        return;
    }
    state_.default_action = is_default;
    publish_state();
}

void Command::set_declared_text(std::string text) {
    set_text(text);
    if (declaration_.text != text) {
        declaration_.text = std::move(text);
        detail::note_command_declared();
    }
}

void Command::set_declared_description(std::string description) {
    set_description(description);
    if (declaration_.description != description) {
        declaration_.description = std::move(description);
        detail::note_command_declared();
    }
}

void Command::set_declared_shortcut(std::string shortcut) {
    set_shortcut(shortcut);
    if (declaration_.shortcut != shortcut) {
        declaration_.shortcut = std::move(shortcut);
        detail::note_command_declared();
    }
}

void Command::set_declared_destructive(bool destructive) {
    set_destructive(destructive);
    if (declaration_.destructive != destructive) {
        declaration_.destructive = destructive;
        detail::note_command_declared();
    }
}

void Command::set_destructive(bool destructive) {
    if (state_.destructive == destructive) {
        return;
    }
    state_.destructive = destructive;
    publish_state();
}

bool Command::execute(std::string_view source_id) {
    if (!is_alive() || !state_.enabled || !validate_utf8(source_id).valid()) {
        return false;
    }
    CommandInvocation invocation{to_public(stable_id_), std::string(source_id),
                                 next_sequence_++};
    gui_forms::detail::call_out_last(invoked_, invocation);
    return true;
}

bool Command::execute_routed(SurfaceRoot& window, std::string_view source_id) {
    if (!is_alive() || !state_.enabled || !validate_utf8(source_id).valid()) {
        return false;
    }
    const CommandInvocation invocation{to_public(stable_id_), std::string(source_id), next_sequence_++};
    const CommandRouteResult routed = window.route_command(invocation);
    if (routed.outcome == CommandRouteOutcome::refused) {
        return false;
    }
    if (routed.outcome == CommandRouteOutcome::handled) {
        return true;
    }
    gui_forms::detail::call_out_last(invoked_, invocation);
    return true;
}

namespace {

// The events Command adds to those of Component, in declaration order.
constexpr stx::Array<InteractionDeclaration, 2> command_interactions{{
    {.name = "state_changed", .payload = "CommandState", .mutable_payload = false},
    {.name = "invoked", .payload = "CommandInvocation", .mutable_payload = false},
}};

} // namespace

void Command::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Component::append_interactions(interactions);
    interactions.insert(interactions.end(), command_interactions.begin(), command_interactions.end());
}

} // namespace gui_forms
