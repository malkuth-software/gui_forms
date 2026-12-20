#pragma once

// The help book's model tools (help plan section 3, owner rulings
// 2026-12-21): `helpbook_open`, `helpbook_show` and `helpbook_search`,
// built-in tools of every GUI.Forms program with a HelpBookSystem, listed
// in the gui-forms-interface skill (never per program). The first
// HelpBookSystem made registers them over itself and its destruction
// withdraws them; a later system finds them taken and leaves them.
//
// - helpbook_open {id, anchor?, presentation?}: opens the help for the
//   user at that page, in the language in force (act: visible, not
//   destructive).
// - helpbook_show {id}: Show me, for the user: reveals the control and
//   rings it; invokes nothing. The reply says whether it was found and
//   where.
// - helpbook_search {query, scope?, group?, cursor?, limit?}: the search
//   people get (HelpIndex::search over the section in force), as rows
//   (help_reply_text). Read only.
//
// Every reply is rows (`ok helpbook_show`, `error no control tool-99`);
// none is skill content.

#include "../tools/automation_tools.hpp"

#include <cstddef>
#include <string_view>

namespace gui_forms {
class HelpBookSystem;
}

namespace gui_forms::automation {

// The three tools' names, for the skills (model_help_tool).
inline constexpr std::string_view helpbook_tool_prefix = "helpbook_";

// Whether `name` is one of the help book's built-in tools.
[[nodiscard]] bool model_help_tool(std::string_view name) noexcept;

// Registers the three tools over `system`. A name already registered is
// left as it is. Returns how many were added. UI thread.
std::size_t register_model_help_tools(ToolRegistry& tools, HelpBookSystem& system);
// Withdraws the tools registered over `system` (none over another). UI
// thread; waits for calls running on other threads (ToolRegistry::remove).
void withdraw_model_help_tools(ToolRegistry& tools, const HelpBookSystem& system);
// The system the tools serve, or null: the skills' task files come from
// its built-in section. UI thread.
[[nodiscard]] HelpBookSystem* model_help_system(const ToolRegistry& tools);

} // namespace gui_forms::automation
