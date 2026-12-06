#pragma once

// MCP diagnostics: four inspect sections that say why a window looks and
// costs what it does, registered with the automation's tool registry:
// - `versions`: GUI.Forms' version, the stx commit it builds with (STXlib
//   is pinned by it), the build (debug or release) and the window's
//   renderer;
// - `frame`: the window's frame meter (the invalidation overlay card's
//   figures, whether or not the overlay shows), the last frame's route
//   (the planned frame or the recorded transaction) and its draw counts,
//   what the frame's engines did, and the part raster cache;
// - `parts`: a target control's painted parts: each part's states, family
//   and role, what drew it (a primitive, at the cascade level that chose
//   it, or the built-in recipe and why), its assembled material's fill and
//   border, and where each authored field came from (the rule's file and
//   line, its selector, its level and layer);
// - `themes`: the last theme change's report (theme_change_report.hpp):
//   the windows on other threads asked and answered, and each refusal with
//   its message and findings.
// The image is the capture tool's PNG (a target captures one control).
//
// A section only reads: it neither paints, invalidates nor schedules, so
// inspecting a window leaves its frames as they were.
//
// Gating: the sections are always listed, so the tool list is the same in
// every build. A debug build serves them; a release build answers that
// diagnostics are off unless the launch opted in (--mcp-diagnostics or
// GUI_FORMS_MCP_DIAGNOSTICS=1, AutomationSettings::diagnostics).

#include "../tools/automation_tools.hpp"

#include <cstddef>

namespace gui_forms::automation {

// Whether this build serves the diagnostics without an opt-in (a debug
// build of the library).
[[nodiscard]] bool automation_diagnostics_built_in() noexcept;

// The launch's opt-in, for the process (the registry is the process's):
// set by each AutomationCore from AutomationSettings::diagnostics.
void set_automation_diagnostics_opted_in(bool opted_in) noexcept;

// Whether the sections serve now: built in, or opted in.
[[nodiscard]] bool automation_diagnostics_served() noexcept;

// Adds `versions`, `frame`, `themes` and `parts`, which read
// automation_diagnostics_served at each call. A section already registered
// under one of the names is left as it is. Returns how many were added.
std::size_t register_diagnostic_sections(ToolRegistry& tools);

} // namespace gui_forms::automation
