#pragma once

// How a hosted program's automation answers the frame's routed calls
// (docs/user/frame-programs.md): the hosted host (src/host/hosted) takes
// each automation_call off the channel and runs it on its automation
// thread through the handler the program's automation run installed
// (src/runtime/automation), which drives it on the UI thread as any
// model's call. A program without a run (a build without the automation)
// has no handler: its calls are answered unknown_tool. Private to
// GUI.Forms (src/).

#include "gui_forms/content/hosted/hosted_program_wire.hpp"

namespace gui_forms::detail {

// The tool the frame calls once per kind to learn a program's own tools
// (not built-in, not commands): the reply's structured content is
// {"tools":[{name, title, description, input_schema, acting, destructive,
// settles}]}. Never a program tool's name (those have no '.').
inline constexpr const char* hosted_tool_specs_call = "gui_forms.hosted_tools";

// Runs `call` to its reply, on a thread that may block (never the UI
// thread). `context` is the installer's.
using HostedAutomationHandler = void (*)(void* context, const HostedAutomationCallRecord& call,
                                         HostedAutomationReplyRecord& reply);

// Installs the handler (null: none), never waiting on a call that runs:
// the installer removes it before its context ends and keeps the context
// alive for a call already in flight.
GUI_FORMS_API void install_hosted_automation(HostedAutomationHandler handler, void* context) noexcept;

// Runs `call` through the installed handler, or answers unknown_tool
// without one. Any thread but the UI thread.
GUI_FORMS_API void run_hosted_automation(const HostedAutomationCallRecord& call, HostedAutomationReplyRecord& reply);

} // namespace gui_forms::detail
