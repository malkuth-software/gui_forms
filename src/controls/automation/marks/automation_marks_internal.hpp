#pragma once

// The automation core's reading of the program's marks
// (gui_forms/automation/marks/automation_marks.hpp) beyond the public
// queries: the text a pending user step shows. UI thread.

#include "gui_forms/semantics/types/semantic_types.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::automation::detail {

// The text of the pending user step on `stable_id`, into `what`; false,
// leaving it, when none is pending.
[[nodiscard]] bool pending_user_step(std::string_view stable_id, std::string& what);
[[nodiscard]] bool action_destructive_mark(std::string_view stable_id, SemanticAction action);
[[nodiscard]] bool command_hidden_mark(std::string_view stable_id);
// Whether `stable_id` is marked as opening a dialog; its dialog-free tool,
// or empty, into `tool`.
// Whether `stable_id` was ever required as a user step (done or not).
[[nodiscard]] bool user_step_known(std::string_view stable_id);
// The launch arguments take_mcp_arguments removed from argv, in order (the
// launch reader adds them to the process's own arguments).
[[nodiscard]] std::vector<std::string> taken_mcp_arguments();
// An act begins collecting the program's effects (report_model_effect),
// dropping any left over.
void begin_model_effects();
// The effects collected since begin_model_effects, in order; collecting
// stops.
void take_model_effects(std::vector<std::string>& effects);
// Appends a line "pending: <what> (<how to settle>)" for each pending
// state the program declared (set_model_pending_state).
void append_pending_states(std::string& text);
// The program's note (set_model_app_note), copied.
[[nodiscard]] std::string app_note_copy();
// Whether `stable_id` is marked as opening a dialog (set_opens_dialog).
[[nodiscard]] bool opens_dialog_mark(std::string_view stable_id);
// Counts every change of the marks a program's MCP skill derives from:
// the note, the dialog, hidden-command and user-step marks. Any thread.
[[nodiscard]] std::uint64_t model_marks_generation();

} // namespace gui_forms::automation::detail
