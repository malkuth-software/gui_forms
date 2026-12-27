#pragma once

// GUI.Forms automation scope (guest automation, G1; notes: work/embedded/
// PLAN.md, section 8): everything a guest's automation reaches, owned by
// the guest. A guest is a GUI.Forms copy inside another program's window
// (a plug-in's editor in a DAW); several guests of one module may run side
// by side, with the same form, control and command IDs. A core made with
// a scope (AutomationCore's scoped constructor) reads its tools, commands
// and marks here, never the module's, and finds windows only among the
// guest's own roots: no lookup falls back to the active window, the first
// window or another guest.
//
// - Tools: the scope's own registry. The module-wide registry
//   (model_tool_registry) stays the application's.
// - Commands: held by pointer and the serial the command directory noted
//   them with, so a command destroyed and another made at its address is
//   never taken for it. A held command leaves the module's tool list
//   (command_directory.hpp, set_command_scoped).
// - Marks: destructive actions, hidden commands and user-only steps of the
//   guest. The module's marks still apply (a guest's module sets them for
//   every guest it runs); a scope adds its own, never removes one.
// - Operations: what the embedder lets the guest's calls do, narrowed by
//   the guest's policy (G4); the scoped core enforces them in every path a
//   call reaches, a batch's steps included.
//
// Thread: the guest's UI thread, for every member.

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/automation/guests/guest_automation.hpp"
#include "gui_forms/semantics/types/semantic_types.hpp"

#include "../tools/automation_tools.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {
class Command;
} // namespace gui_forms

namespace gui_forms::automation {

// The bounds of a scope's marks and commands: past them a mark or command
// is refused (false), changing nothing.
inline constexpr std::size_t maximum_scope_marks = 1024U;
inline constexpr std::size_t maximum_scope_commands = 1024U;
inline constexpr std::size_t maximum_scope_text_bytes = 4096U;

// The attachment a guest's posted acts were made under (G2): each posted
// act carries the generation it was posted in, and finds the stamp moved
// once the guest's root was detached, so it drops unrun, on the old root
// too. Shared with the posted work, so it outlives the scope. UI thread.
struct AttachmentStamp final {
    std::uint64_t generation{};
};

class AutomationScope final : public LibraryAllocated {
public:
    AutomationScope();
    // Gives its commands back to the module's tool list.
    ~AutomationScope();
    AutomationScope(const AutomationScope&) = delete;
    AutomationScope& operator=(const AutomationScope&) = delete;
    AutomationScope(AutomationScope&&) = delete;
    AutomationScope& operator=(AutomationScope&&) = delete;

    [[nodiscard]] ToolRegistry& tools() noexcept { return tools_; }

    // Holds `command` for the guest; true when held (already or now). False
    // for a command without a stable ID, one the directory never noted, or
    // past maximum_scope_commands.
    bool add_command(Command& command);
    // Gives `command` back to the module; nothing for one not held.
    void remove_command(const Command& command) noexcept;
    // The held commands still alive, oldest first, replacing `commands`.
    // Borrowed for the current call on the guest's UI thread.
    void fill_commands(std::vector<Command*>& commands) const;
    // The serial `command` is held with, or 0 when it is not held.
    [[nodiscard]] std::uint64_t command_serial(const Command& command) const noexcept;

    // The guest's marks. Each is false, changing nothing, for an empty ID,
    // text past maximum_scope_text_bytes or past maximum_scope_marks.
    bool set_action_destructive(std::string_view stable_id, SemanticAction action, bool destructive);
    [[nodiscard]] bool action_destructive(std::string_view stable_id, SemanticAction action) const noexcept;
    bool set_command_hidden(std::string_view stable_id, bool hidden);
    [[nodiscard]] bool command_hidden(std::string_view stable_id) const noexcept;
    bool require_user_step(std::string_view stable_id, std::string_view what);
    void complete_user_step(std::string_view stable_id) noexcept;
    // The pending step's text on `stable_id` into `what`; false, leaving
    // it, when none is pending.
    [[nodiscard]] bool pending_user_step(std::string_view stable_id, std::string& what) const;
    // Whether `stable_id` was ever required as a user step of this guest.
    [[nodiscard]] bool user_step_known(std::string_view stable_id) const noexcept;

    // What the guest's calls may do now (G4): the embedder's operations
    // narrowed by the guest's policy.
    void set_operations(const GuestOperations& operations) noexcept { operations_ = operations; }
    [[nodiscard]] const GuestOperations& operations() const noexcept { return operations_; }

    // The stable ID of the guest's root, which an empty window name means
    // (the guest's own root, never a fallback); empty while none is
    // attached.
    void set_root_id(std::string root_id) noexcept { root_id_ = std::move(root_id); }
    [[nodiscard]] const std::string& root_id() const& noexcept { return root_id_; }
    const std::string& root_id() const&& = delete;

    // The stamp posted acts carry, and its move at a detach: every act
    // posted before it drops unrun.
    [[nodiscard]] const std::shared_ptr<AttachmentStamp>& attachment_stamp() const noexcept { return stamp_; }
    void revoke_posted_acts() noexcept { ++(*stamp_).generation; }

    // Moves when a held command or a mark the tool list depends on (a
    // hidden command) changes.
    [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }

private:
    struct HeldCommand final {
        Command* command{};
        std::uint64_t serial{};
    };
    struct DestructiveMark final {
        std::string stable_id{};
        SemanticAction action{SemanticAction::press};
    };
    struct UserStep final {
        std::string stable_id{};
        std::string what{};
        bool pending{};
    };

    ToolRegistry tools_{};
    std::vector<HeldCommand> commands_{};
    std::vector<DestructiveMark> destructive_{};
    std::vector<std::string> hidden_{};
    std::vector<UserStep> user_steps_{};
    GuestOperations operations_{};
    std::string root_id_{};
    std::uint64_t generation_{1U};
    std::shared_ptr<AttachmentStamp> stamp_{};
};

} // namespace gui_forms::automation
