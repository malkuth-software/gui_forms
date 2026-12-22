# Add a program's own MCP tools

A GUI.Forms program extends what a model can do with tools and `inspect` sections of its
own, served beside the built-in ones, and states its policy with marks: which dialogs a
model may drive, which acts are destructive, which commands it hides. Registration is
process-wide, may happen before `Application::run`, and changes the tool list a connected
client sees (MCP's `tools/list_changed`). A Windows Forms application that wants an
assistant to call its functions writes a separate server; a GUI.Forms program registers a
handler. How a client calls the tools is in
[Talk to a running program](talk-to-a-program.md).

## Commands are tools already

Every live `Command` with a stable ID is a tool named `command_<id>`, its ID's characters
outside letters, digits, `_` and `-` (the `.` included) written as `_`: a command
`file.save` is `command_file_save`. Its title is the command's text and its description
reads `The program's command "<text>": <description> (<shortcut>)`. Calling it is an act:
it runs the command routed through the window, as its menu item would, and replies with
what changed. `act` with `invoke_command` on the command's stable ID does the same. A
disabled command is refused with its availability reason. Commands sharing a stable ID (a
menu's Save and the toolbar's) are one tool.

## Register a tool

A tool is a `ModelToolSpec` and a named handler: a function taking its context, the call
and the reply it fills.

```cpp
#include <gui_forms/automation/tools/model_tools.hpp>

#include <string>

namespace automation = gui_forms::automation;

struct Counter final {
    int value{};
};

void count_up(void* context, const automation::ModelToolCall& call, automation::ModelToolReply& reply) {
    static_cast<void>(call);
    Counter& counter = *static_cast<Counter*>(context);
    ++counter.value;
    const std::string text = "count " + std::to_string(counter.value);
    static_cast<void>(reply.text(text.data(), text.size()));
}

bool register_counter_tool(Counter& counter) {
    automation::ModelToolSpec spec{};
    spec.name = "counter_up";
    spec.title = "Count up";
    spec.description = "Adds one to the counter and replies with its value.";
    spec.input_schema = "{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false}";
    spec.access = automation::ModelToolAccess::acting;
    spec.settles = true;
    const automation::ModelToolRegistration added = automation::register_model_tool(spec, &count_up, &counter);
    return added == automation::ModelToolRegistration::added;
}
```

| Field | Rule |
|---|---|
| `name` | 1 to 64 bytes of ASCII letters, digits, `_` and `-`, starting with a letter; no `.`. Not a built-in tool's name and not starting `command_` |
| `title` | A short title for a client's list; may be null |
| `description` | What the tool does, for the model; at most 4096 bytes. It is also the tool's `help` |
| `input_schema` | One JSON Schema object of at most 16384 bytes; null or empty takes any object. An argument it does not name is refused before the handler runs |
| `access` | `read_only` (MCP's `readOnlyHint`; needs no control) or `acting` (takes control first) |
| `destructive` | Every call changes something the user cannot take back: the first destructive act of the session asks the user |
| `thread` | `ui` (the default) runs on the UI thread of the program's first window; `any` runs on the transport's thread and must not touch controls. An acting tool must be `ui` |
| `settles` | An acting UI tool that settles runs as an act: posted, waited on until the window settles (100 ms once it has replied) and answered with what changed after its own text |

`register_model_tool` answers `added`, `invalid_name`, `duplicate`, `full` (256 tools are
registered), or `invalid_spec` (no handler, a description too long, a schema that is not
one object, text that is not UTF-8, or an acting tool off the UI thread).

## The call and the reply

- `ModelToolCall` lends the arguments (one JSON object, UTF-8, not NUL-terminated), the
  client's and model's names as the client states them (not verified), and the `Window`
  the call names (its `window` argument, else the active one; null for a thread `any`
  tool).
- `ModelToolReply::text` appends UTF-8 text (4 MiB in all); `structured` sets one JSON
  object as MCP's `structuredContent`, with the text beside it; `image` adds a PNG or
  other `image/` type up to 16 MiB; `fail` fails the call with a `ModelToolError` code, a
  message and a hint ([GUI.Forms MCP limits and failures](mcp-limits-and-failures.md)). A
  reply left empty succeeds with no text.
- A `std::exception` the handler throws becomes an `internal` failure naming the tool.
- The handler answers for what its reply holds: no password field's text, nothing the
  program would not show the user.
- An acting tool is refused with `dialog_open` while a dialog the program did not make
  drivable is open, as `act` is.
- `unregister_model_tool` stops new calls, sets `ModelToolReply::cancelled` on running
  ones and waits for those on other threads, so the context may go once it returns. A
  handler never waits for the thread that withdraws its tool.

## Inspect sections

`register_model_inspect_section(name, description, handler, context)` adds a section to
`inspect`'s `what` (at most 64). The handler runs on the UI thread with a
`ModelInspectRequest` (the window, and the node and control a `target` named) and appends
UTF-8 text to a `ModelInspectText`; `inspect` cuts a section at 64 KiB. Section names may
also hold `.`.

## Marks

Marks live in {src}`include/gui_forms/automation/marks/automation_marks.hpp`. They are
kept whether or not the build serves MCP, so a program states its policy once. By default
every act is non-destructive, every dialog refuses a model, every command is offered, no
step needs the user and the clipboard is unreadable.

| Call | Effect |
|---|---|
| `set_model_drivable(window, true)` | A model may act in this dialog window while it is open |
| `set_window_destructive(window, true)` | Every act in the window is destructive |
| `set_action_destructive(id, action, true)` | That action on that node is destructive; a command uses `Command::set_destructive` |
| `set_command_hidden_from_model(id, true)` | The command is no tool, and `invoke_command` answers `not_found` |
| `require_user_step(id, what)`, `complete_user_step(id)` | Acts on the node answer `needs_user` with `what`, and the window shows the step, until the program completes it; `wait` with `until user_step` waits for it |
| `set_opens_dialog(id, true, nullptr)` | The node's press opens a dialog (`press=opens_dialog`), which a model answers with `dialogs` and `dialog_answer`; a name ending in `...` counts without the mark. The third argument is retired: a program keeps no tools of its own for its dialogs |
| `add_model_file_root(folder)` | A folder a model's paths in the program's file dialogs may lie in, besides each dialog's own folder; absolute, at most 64 |
| `set_clipboard_readable_by_model(true)` | `inspect`'s `clipboard` section reads the clipboard's text |
| `set_mcp_identity(identity)` | The MCP identity in place of `app.<vendor>.<product>`: 3 to 128 bytes of lowercase letters, digits, `.`, `-` and `_`, with at least one `.` |
| `set_model_app_note(note)` | A paragraph a model reads first, in the server's instructions and as `gui://app/note`; set before the first window opens; at most 4096 bytes |
| `set_model_pending_state(key, what, how)`, `clear_model_pending_state(key)` | Every reply ends `pending: <what> (<how>)` until cleared |
| `report_model_effect(text)` | The running act's reply carries `effect: <text>` |
| `take_mcp_arguments(argc, argv)` | Removes the `--mcp...` launch arguments from `argv` before the program's own parser reads it |

The window marks and the effects run on the UI thread; the stable-ID marks take any
thread.

## C ABI and C\#

The C ABI's `GF_TABLE_AUTOMATION` table holds the same registry: `register_tool` with a
`gf_automation_tool` record (`GF_AUTOMATION_TOOL_DESTRUCTIVE`, `_ANY_THREAD` and `_SETTLES`
flags, a `call` callback and an optional `release`), the `reply_text`,
`reply_structured`, `reply_image`, `reply_fail` and `reply_cancelled` slots,
`register_inspect_section` with `inspect_append`, and the marks for dialogs, destructive
acts, hidden commands, user steps, the clipboard and the identity. In C#,
`GuiForms.Interop.ModelTools.register` and `register_inspect_section` wrap the tool and
section slots; an exception out of either is raised through `ModelTools.failed`, and
the model is told only that the tool failed
([GUI.Forms client exceptions](client-exceptions.md)).

## Where it lives

- {src}`include/gui_forms/automation/tools/model_tools.hpp`
- {src}`include/gui_forms/automation/marks/automation_marks.hpp`
- {src}`include/gui_forms/c/gf_abi.h` (`GF_TABLE_AUTOMATION`)
- {src}`bindings/csharp/GuiForms.Interop/ModelTools.cs`

## See also

- [GUI.Forms MCP tools](mcp-tools.md)
- [Read a program's state over MCP](mcp-reading-state.md)
- [GUI.Forms AI mode](ai-mode.md)
