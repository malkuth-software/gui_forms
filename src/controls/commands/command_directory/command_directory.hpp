#pragma once

// Every live Command of the process, so the automation core can offer a
// program's commands to a model as tools (notes:planning/studies/
// MCP_AUTOMATION_STUDY.md, section 7.2: "Programs' commands are also listed
// as tools automatically"). A command notes itself when it is made with an
// identity and forgets itself when it is destroyed; nothing else owns or
// keeps it.
//
// Thread: commands belong to their UI thread, but a program may make them
// on several, so the list is guarded by one mutex. fill_live_commands hands
// out borrowed pointers for the current call on the UI thread that owns the
// commands: a command destroyed later is not reached through them, since
// the caller reads them before any callback runs.

#include <cstdint>
#include <vector>

namespace gui_forms {
class Command;
}

namespace gui_forms::detail {

void note_command(Command& command);
void forget_command(const Command& command) noexcept;
// Replaces `commands` with the live commands, oldest first, leaving out the
// ones a guest's automation scope holds (set_command_scoped): those are the
// guest's tools, never the module's (guest automation, G1).
void fill_live_commands(std::vector<Command*>& commands);
// The serial `command` was noted with, never reused in the process; 0 for
// a command not noted.
[[nodiscard]] std::uint64_t command_serial(const Command& command) noexcept;
// Marks `command` as held by a guest's automation scope, or not; the
// generation moves when the mark changes. False for a command not noted.
bool set_command_scoped(const Command& command, bool scoped) noexcept;
// Whether `command` is still the live command noted with `serial` (a scope
// holds its commands by pointer and serial, and reaches one only after
// this check, on the commands' UI thread).
[[nodiscard]] bool command_live(const Command* command, std::uint64_t serial) noexcept;
// Changes whenever a command is noted or forgotten, or a live command's
// declaration changes (note_command_declared): what a model's tool for it
// and the MCP skill's commands.md are made from.
[[nodiscard]] std::uint64_t command_directory_generation() noexcept;
// Records that a command's declaration changed (Command's set_declared_
// setters). Never for the live state: a live retitle moves nothing.
void note_command_declared() noexcept;

} // namespace gui_forms::detail
