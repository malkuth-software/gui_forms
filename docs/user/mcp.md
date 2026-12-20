(mcp)=
# GUI.Forms MCP server

Use the Model Context Protocol (MCP) to inspect a desktop application
and operate controls by stable ID. Start with `snapshot` to see the
semantic tree, then use `find` to locate a control. Reading state
doesn’t require taking control of the application.

Choose a launch mode before sending input.

| Scenario | Launch option | First action |
|---|---|---|
| Work alongside a user | `--mcp-shared` | A countdown gives the user time to decline control. |
| Drive a dedicated instance | `--mcp-fcfs` | The first client to act takes control immediately. |
| Replay a test | `--mcp-script <file.jsonl>` | The program runs the recorded calls as a batch. |

See [Launch](talk-to-a-program.md#launch) for environment variables and
the rules when options overlap.

![An MCP client reads the tree, finds Run, presses it with permission and checks the resulting status.](diagrams/gf-inspect.svg)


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
- **Skills.** The program serves MCP skills (SEP-2640): how to use GUI.Forms, and how to
  use this program, generated from its note, commands, tools and help topics
  ([GUI.Forms MCP skills](mcp-skills.md)). The host decides which ones load.
- **The program's tools.** Each command is a tool (`command_<id>`), and the program may
  register tools of its own ([Add a program's own MCP tools](mcp-program-tools.md)).
- **Safety rules.** Password fields are never read or captured, a dialog a model opens is
  the model's to answer with `dialog_answer` while one the program opened is the user's,
  paths stay inside the dialog's folder and the declared ones, and destructive acts (a
  file replaced included) ask the user once.

The full list is [GUI.Forms MCP tools](mcp-tools.md).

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
| The application knows | No | No | No | Yes. Control follows the selected launch mode. |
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
