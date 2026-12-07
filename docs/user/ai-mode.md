(ai-mode)=
# GUI.Forms AI mode

Every GUI.Forms program launched with `--mcp-shared` or `--mcp-fcfs` serves the Model
Context Protocol. A window shows when a model is connected and when it holds control
(AI mode), holds back the user's input while the model acts, and hands the program's
questions to the model. Windows Forms has no counterpart: UI Automation clients drive a
window without the window knowing. The doors, the connections and the control model
(who holds control, the countdown, release and take-back) are in
[Talk to a running program](talk-to-a-program.md).

## While a model holds control

Each window shows AI mode:

- gray barber-pole stripes over the window's control surfaces (buttons, fields, lists,
  toolbars; not content such as a canvas, an image or a document), still, so they ask for
  no frames, and none in high contrast;
- an X cursor over the window;
- no tooltips: one showing closes, and none opens until control returns; the model reads
  their text in `snapshot` and `inspect`;
- the user's input held back: a click or key aimed at the window's content shows "Do you
  want to take back control of this program?" with "<model> has not yet released the
  application." Taking back ends control and interrupts the model's call; Keep Waiting
  leaves the model in control. Activating the window (Alt-Tab, Cmd-Tab, the title bar,
  the Dock) and modifier keys offer nothing;
- a "thinking..." button with a turning spinner in the window's upper right. A click
  opens the console, a terminal-style record of every MCP call and reply in Portsmouth
  Mono over a slightly transparent dark panel (the instruction orange, values green), and
  another click closes it. The console is hidden by default, and a press on it offers
  take-back. The button and the console are popup windows of their own: they are never in
  a capture, and a new line repaints nothing of the program.

The take-back and countdown dialogs stay usable over any modal dialog
(`ApplicationWindow::outside_modality`).

## While a model is connected

In or out of control, each window shows:

- a 5 px accent band on the window's border, with a glint running round it while the
  model reads or acts (with reduced motion, a tint change instead);
- the model's name in its title, "is connected" or "is in control";
- on Windows 11, the system border in the accent, restored on disconnect.

Captures leave these signs out unless the capture asks for them (`include_sign`). None of
it costs anything while no model is connected.

## Questions during a model's call

While the model's call runs, a question the program raises (save changes, a file or
color dialog) belongs to the model: it is never shown, the call's reply carries it with
its choices, and the program stays as it was. `on_unsaved` (`save` or `discard`) answers
a save question; without it the question is canceled. Saving first, then closing, needs
no question. After the user takes control back, questions are shown as usual. How a
model ends its session, soft or hard, is in
[Talk to a running program: disconnect](talk-to-a-program.md#disconnect).

## Appearance review and diagnostics

- A debug or test build also takes `--mcp-appearance-review`, which serves MCP with none
  of the signs above, so the windows look as they do to a user without a model, for
  reviewing the interface from captures. A release build refuses it, says so on standard
  error and serves no MCP.
- `inspect`'s diagnostics sections serve in a debug build: `versions`; `frame`, the frame
  meter and the last frame's route; and `parts`, a control's painted parts and the rule
  each field came from. A release build serves them after `--mcp-diagnostics` or
  `GUI_FORMS_MCP_DIAGNOSTICS=1`, and otherwise answers that they are off. They only read:
  inspecting a window repaints nothing.

All of this holds for a program run by `Application::run` and for one that calls its
host's single-window entry (`host::run_macos`, `run_windows`, `run_linux`) directly; that
window joins as `main`.

## A program's own tools

The built-in tools and their arguments are listed in [MCP tools](mcp-tools.md),
generated from a built program. A program declares its own model tools and inspect
sections beside the built-in ones with `register_model_tool` and
`register_model_inspect_section`
({src}`include/gui_forms/automation/tools/model_tools.hpp`; in C, `GF_TABLE_AUTOMATION`;
in C#, `GuiForms.Interop.ModelTools`).

## See also

- [Talk to a running program](talk-to-a-program.md)
- [MCP tools](mcp-tools.md)
- [GUI.Forms native hosts](native-hosts.md)
