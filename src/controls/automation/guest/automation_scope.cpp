#include "automation_scope.hpp"

#include "../../commands/command_directory/command_directory.hpp"
#include "gui_forms/commands/command/command.hpp"

namespace gui_forms::automation {
namespace {

bool mark_text_valid(std::string_view text) noexcept {
    const bool valid = !text.empty() && text.size() <= maximum_scope_text_bytes;
    return valid;
}

} // namespace

AutomationScope::AutomationScope() : stamp_(gui_forms::detail::make_library_shared<AttachmentStamp>()) {}

AutomationScope::~AutomationScope() {
    for (const HeldCommand& held : commands_) {
        if (gui_forms::detail::command_live(held.command, held.serial)) {
            static_cast<void>(gui_forms::detail::set_command_scoped(*held.command, false));
        }
    }
}

bool AutomationScope::add_command(Command& command) {
    if (command.stable_id().empty()) {
        return false;
    }
    const std::uint64_t serial = gui_forms::detail::command_serial(command);
    if (serial == 0U) {
        return false;
    }
    for (const HeldCommand& held : commands_) {
        if (held.command == &command && held.serial == serial) {
            return true;
        }
    }
    if (commands_.size() >= maximum_scope_commands) {
        return false;
    }
    commands_.push_back(HeldCommand{&command, serial});
    static_cast<void>(gui_forms::detail::set_command_scoped(command, true));
    ++generation_;
    return true;
}

void AutomationScope::remove_command(const Command& command) noexcept {
    for (std::size_t index = 0U; index < commands_.size(); ++index) {
        if (commands_[index].command != &command) {
            continue;
        }
        if (gui_forms::detail::command_live(commands_[index].command, commands_[index].serial)) {
            static_cast<void>(gui_forms::detail::set_command_scoped(command, false));
        }
        commands_.erase(commands_.begin() + static_cast<std::ptrdiff_t>(index));
        ++generation_;
        return;
    }
}

void AutomationScope::fill_commands(std::vector<Command*>& commands) const {
    commands.clear();
    for (const HeldCommand& held : commands_) {
        if (gui_forms::detail::command_live(held.command, held.serial) && !(*held.command).is_disposed()) {
            commands.push_back(held.command);
        }
    }
}

std::uint64_t AutomationScope::command_serial(const Command& command) const noexcept {
    for (const HeldCommand& held : commands_) {
        if (held.command == &command && gui_forms::detail::command_live(held.command, held.serial)) {
            return held.serial;
        }
    }
    return 0U;
}

bool AutomationScope::set_action_destructive(std::string_view stable_id, SemanticAction action, bool destructive) {
    if (!mark_text_valid(stable_id)) {
        return false;
    }
    for (std::size_t index = 0U; index < destructive_.size(); ++index) {
        if (destructive_[index].stable_id != stable_id || destructive_[index].action != action) {
            continue;
        }
        if (!destructive) {
            destructive_.erase(destructive_.begin() + static_cast<std::ptrdiff_t>(index));
        }
        return true;
    }
    if (!destructive) {
        return true;
    }
    if (destructive_.size() >= maximum_scope_marks) {
        return false;
    }
    destructive_.push_back(DestructiveMark{std::string(stable_id), action});
    return true;
}

bool AutomationScope::action_destructive(std::string_view stable_id, SemanticAction action) const noexcept {
    for (const DestructiveMark& mark : destructive_) {
        if (mark.stable_id == stable_id && mark.action == action) {
            return true;
        }
    }
    return false;
}

bool AutomationScope::set_command_hidden(std::string_view stable_id, bool hidden) {
    if (!mark_text_valid(stable_id)) {
        return false;
    }
    for (std::size_t index = 0U; index < hidden_.size(); ++index) {
        if (hidden_[index] != stable_id) {
            continue;
        }
        if (!hidden) {
            hidden_.erase(hidden_.begin() + static_cast<std::ptrdiff_t>(index));
            ++generation_;
        }
        return true;
    }
    if (!hidden) {
        return true;
    }
    if (hidden_.size() >= maximum_scope_marks) {
        return false;
    }
    hidden_.push_back(std::string(stable_id));
    ++generation_;
    return true;
}

bool AutomationScope::command_hidden(std::string_view stable_id) const noexcept {
    for (const std::string& hidden : hidden_) {
        if (hidden == stable_id) {
            return true;
        }
    }
    return false;
}

bool AutomationScope::require_user_step(std::string_view stable_id, std::string_view what) {
    if (!mark_text_valid(stable_id) || !mark_text_valid(what)) {
        return false;
    }
    for (UserStep& step : user_steps_) {
        if (step.stable_id == stable_id) {
            step.what = std::string(what);
            step.pending = true;
            return true;
        }
    }
    if (user_steps_.size() >= maximum_scope_marks) {
        return false;
    }
    user_steps_.push_back(UserStep{std::string(stable_id), std::string(what), true});
    return true;
}

void AutomationScope::complete_user_step(std::string_view stable_id) noexcept {
    for (UserStep& step : user_steps_) {
        if (step.stable_id == stable_id) {
            step.pending = false;
        }
    }
}

bool AutomationScope::pending_user_step(std::string_view stable_id, std::string& what) const {
    for (const UserStep& step : user_steps_) {
        if (step.stable_id == stable_id && step.pending) {
            what = step.what;
            return true;
        }
    }
    return false;
}

bool AutomationScope::user_step_known(std::string_view stable_id) const noexcept {
    for (const UserStep& step : user_steps_) {
        if (step.stable_id == stable_id) {
            return true;
        }
    }
    return false;
}

} // namespace gui_forms::automation
