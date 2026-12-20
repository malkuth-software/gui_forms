#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/allocation/library_memory/library_containers.hpp"
#include "gui_forms/commands/types/command_types.hpp"
#include "gui_forms/component/component/component.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/text/localizable/localizable_property.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace gui_forms {

class Window;
class SurfaceRoot;
struct KeyGesture;
class AcceleratorToken;

// Shared authority for menu, shortcut, context, semantic, and test surfaces.
class GUI_FORMS_API Command final : public Component {
public:
    Command();
    Command(std::string stable_id, std::string text);
    // Leaves the process's command directory, through which a model reaches
    // commands with an identity (MCP automation study, section 7.2).
    ~Command() override;
    Command(const Command&) = delete;
    Command& operator=(const Command&) = delete;
    void clear_checked();
    [[nodiscard]] AcceleratorToken bind_shortcut(Window& window, KeyGesture gesture);

    [[nodiscard]] std::string_view stable_id() const& noexcept {
        return stable_id_;
    }
    std::string_view stable_id() const&& = delete;
    [[nodiscard]] const CommandState& state() const noexcept { return state_; }
    // The declaration (CommandDeclaration): the constructor's text, then
    // what the set_declared_ setters give. Each set_declared_ setter also
    // sets the live state. Text and description have live setters too
    // (set_text, set_description: an "Undo Draw" label), which change the
    // live state only. The shortcut and the destructive mark are
    // declaration only: state().shortcut and state().destructive always
    // equal the declaration's.
    [[nodiscard]] const CommandDeclaration& declaration() const noexcept { return declaration_; }
    void set_declared_text(GUI_FORMS_LOCALIZABLE(text) std::string text);
    void set_declared_description(std::string description);
    void set_declared_shortcut(std::string shortcut);
    void set_declared_destructive(bool destructive);
    void set_text(GUI_FORMS_LOCALIZABLE(text) std::string text);
    void set_description(std::string description);
    void set_icon_id(std::string icon_id);
    void set_mnemonic(std::string mnemonic);
    void set_availability_reason(std::string reason);
    void set_enabled(bool enabled);
    void set_visible(bool visible);
    void set_checked(bool checked);
    void set_default_action(bool is_default);
    bool execute(std::string_view source_id = {});
    // Runs the command through the command routing chain of `window` (a
    // Window or a sub-surface; see gui_forms/commands/command_route): the
    // first command target with a handler for this command's stable_id runs
    // it; when none has one,
    // `invoked` is raised exactly as execute() raises it. Each call takes
    // the next invocation sequence, as execute() does. Returns false,
    // running nothing, when the command is disposed or disabled, `source_id`
    // is not valid UTF-8, or the window refused the routing (nested too
    // deeply); true otherwise. Menus, the ribbon, tool strips and shortcuts
    // call this.
    bool execute_routed(SurfaceRoot& window, std::string_view source_id = {});

    [[nodiscard]] Event<const CommandState&>& state_changed() noexcept {
        return state_changed_;
    }
    [[nodiscard]] Event<const CommandInvocation&>& invoked() noexcept {
        return invoked_;
    }

protected:
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;

private:
    void publish_state();
    void on_dispose() noexcept override;

    LibraryString stable_id_;
    CommandState state_;
    CommandDeclaration declaration_;
    std::uint64_t next_sequence_{1U};
    Event<const CommandState&> state_changed_;
    Event<const CommandInvocation&> invoked_;
};

} // namespace gui_forms
