(mcp)=
# GUI.Forms MCP server

Every GUI.Forms program carries a Model Context Protocol (MCP) server, off until the
program is launched with `--mcp-shared` or `--mcp-fcfs`. A client (an assistant, a test
tool, a shell script) reads the program's control tree, acts on it through the program's
own input path, captures windows drawn afresh, and calls the program's own tools. The
program knows a model is there: it shows the model's presence, asks the user before the
model takes control, holds the user's input while the model acts, and gives the model the
questions it raises. A Windows Forms application has no counterpart; its automation is
UI Automation, which a client drives without the application's knowledge.

## What a client gets

- **The control tree.** `snapshot` outlines the window's semantic tree (the one the
  native accessibility APIs publish) as text: role, name, stable ID, states, value and
  the actions each node takes. `find` searches it, `text` reads a node's whole text.
- **Semantic and raw input.** `act` performs an action on a node (press, select,
  set_value, expand ...) or runs a command; `pointer` and `keyboard` send input through
  the program's own input path, as the user's input travels. Each act waits for the
  window to settle and replies with what changed.
- **Pixels.** `capture` draws a window or a control afresh as a PNG, or answers the
  colors at given points.
- **Program state.** `inspect` reads layout, paint records, counters, the event route and
  the program's own sections.
- **The program's tools.** Each command is a tool (`command_<id>`), and the program may
  register tools of its own ([Add a program's own MCP tools](mcp-program-tools.md)).
- **Safety rules.** Password fields are never read or captured, a dialog a model opens is
  closed as Cancel and never submitted, and destructive acts ask the user once.

The full list is [GUI.Forms MCP tools](mcp-tools.md).

## When to use it

- An assistant works in a program the user has open, with the user watching: launch with
  `--mcp-shared`, and the user allows each take of control.
- An assistant or agent drives a program it started itself: launch with `--mcp-fcfs`,
  in the background if it has only a shell (the command folder needs no client).
- A test drives a program end to end: `--mcp-fcfs` over standard input and output, or
  `--mcp-script <file.jsonl>`, which runs the steps inside the program with `expect`
  guards and exits. gui_forms_tests and the devkit's package smoke drive programs this
  way.
- A tool reads a program's state for a bug report: `snapshot`, `inspect` and `capture`
  are reads and never take control.

## Compared with platform automation

GUI.Forms also publishes its tree through each platform's accessibility API
(UI Automation and MSAA on Windows, NSAccessibility on macOS, ATK and AT-SPI on X11;
[GUI.Forms native hosts](native-hosts.md)), and the UI Automation AutomationId is the
same stable ID MCP names. The tools below work on a GUI.Forms window; MCP differs in
what it adds.

| Need | UI Automation client | Accessibility Inspector, AXUIElement | WinAppDriver | GUI.Forms MCP |
|---|---|---|---|---|
| Reach | Any process of the user, through COM | A process the user granted Accessibility permission | A WebDriver session on `127.0.0.1:4723` | A process of the same user account, on the program's socket or pipes |
| Find a control | `AutomationId`, `Name`, `ControlType` conditions | `AXIdentifier`, role, title | WebDriver locators over UI Automation | Stable ID, role, name, state (`find`) |
| Act | Control patterns (`InvokePattern`, `ValuePattern` ...) | `AXPress` and attribute writes | WebDriver commands, synthesized input | Semantic actions, input through the program's own path, the program's commands and tools |
| Know the result | Events and re-reads | Notifications and re-reads | Re-reads | The act's reply: nodes changed, focus, windows opened and closed, frames presented, idle |
| Pixels | None; a separate screen capture | None; a separate screen capture | A screenshot of the screen | The window drawn afresh, with popups, password fields painted out |
| The application knows | No | No | No | Yes: it shows the model, asks before control, holds the user's input |
| Dialogs and questions | Driven like any window | Driven like any window | Driven like any window | The model's own questions are answered in the reply; a dialog it opens is closed as Cancel |

## Where it runs

- The desktop hosts serve it: macOS, Windows and Linux, from `Application::run` and from
  a host's single-window entry (`host::run_macos`, `run_windows`, `run_linux`). The
  browser host has no endpoint.
- The CMake option `GUI_FORMS_MCP` (on by default) builds it; it needs STXlib's MCP
  server (`stxlib::mcp`). A high-integrity build (`GUI_FORMS_HIGH_INTEGRITY`) leaves it
  out. In a build without it, a program's marks and tool registrations are kept and never
  served, and `mcp_capability_built()` answers false.
- `GUI_FORMS_MCP_TEST_CONTROLS` (on in a Debug build) adds the test-only launch
  `--mcp-appearance-review` ([GUI.Forms AI mode](ai-mode.md)).

## The pages of this group

| Page | Subject |
|---|---|
| [Talk to a running program](talk-to-a-program.md) | Launch flags, the three doors, connecting, control, disconnect, help |
| [GUI.Forms MCP tools](mcp-tools.md) | Every built-in tool and its arguments, generated from a built program |
| [Read a program's state over MCP](mcp-reading-state.md) | The outline, stable IDs, act replies, `inspect`, `capture`, `wait`, `batch` |
| [GUI.Forms AI mode](ai-mode.md) | What the user sees while a model is connected and while it holds control |
| [GUI.Forms MCP limits and failures](mcp-limits-and-failures.md) | Error codes, limits, timeouts, security boundaries |
| [Add a program's own MCP tools](mcp-program-tools.md) | `register_model_tool`, inspect sections, marks, the C ABI and C# |

## Where it lives

- {src}`src/controls/automation/core/automation_core.cpp`: the built-in tools and the act
  machine.
- {src}`src/controls/automation/control/automation_control.hpp`: control and consent.
- {src}`src/runtime/automation/automation_run.cpp`: launch flags, doors and help output.
- {src}`src/runtime/automation/attach_endpoint.hpp`: the socket, the pipes and the
  command folder.
- {src}`src/runtime/automation/mcp_transport.cpp`: the MCP binding over STXlib's server.
- {src}`include/gui_forms/automation/tools/model_tools.hpp` and
  {src}`include/gui_forms/automation/marks/automation_marks.hpp`: the program's API.
- {src}`tools/attach/gui_forms_attach.cpp`: the stdio relay, `gui-forms-attach`.

## See also

- [Talk to a running program](talk-to-a-program.md)
- [GUI.Forms native hosts](native-hosts.md)
- [Tools](../dev/tools.md): `tools/mcp_client.py` and `tools/check_mcp_launch.py`
