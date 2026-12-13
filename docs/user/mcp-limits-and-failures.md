# GUI.Forms MCP limits and failures

A GUI.Forms program refuses what it cannot do with a named code, a message and a hint
saying what to do next; it never answers a refusal with silence or a guess. Every limit
below is a fixed number in the library. A UI Automation client meets failures as COM
`HRESULT`s (`UIA_E_ELEMENTNOTAVAILABLE`, `UIA_E_ELEMENTNOTENABLED`); a GUI.Forms tool
failure is an MCP tool result the model reads. Connecting is in
[Talk to a running program](talk-to-a-program.md); the tools are in
[GUI.Forms MCP tools](mcp-tools.md).

## How a failure arrives

- **A tool failure** is a tool result marked `isError`. Its first text item is a JSON
  object, `{"error": "<code>", "message": "...", "hint": "..."}`; a failed batch adds its
  steps as a second item. On the console and in the command folder it reads
  `error: <code>: <message>`, then `hint: ...`, and the folder's end line is `. error`.
- **A protocol failure** is a JSON-RPC error and the stream goes on: `-32600` for a
  message longer than the limit, `-32602` for bad parameters or an unknown tool name,
  `-32603` when too many requests are in flight. A socket connection the program cannot
  serve (it is closing, or stops while it waits for a first window) answers its
  `initialize` with `-32001` and the reason; the console answers `refused: <reason>`.
- **Arguments** are checked against the tool's schema before it runs: an unknown member
  is refused (`act takes no speed; its arguments: ...`), not ignored.

## Error codes

| Code | Meaning | What the hint says |
|---|---|---|
| `not_found` | No node, command, window or user step by that ID | The closest IDs by name |
| `stale_identity` | The control is gone | Take a new snapshot |
| `ambiguous` | The ID names more than one node | The parents to name with `within` |
| `disabled` | The node or command is disabled | The command's availability reason |
| `not_visible` | The node is not visible | `act scroll_into_view`, or open its parent |
| `unsupported_action` | Not among the node's actions, or the window refused it | The node's actions |
| `dialog_open` | A dialog the program did not make drivable is open | Read it and ask the user, or close it as Cancel if the model opened it |
| `needs_user` | A step needs the user, or the session ended with `disconnect` | Wait with `until user_step` |
| `user_took_control` | The user took control back, or pressed during the model's gesture | Take a snapshot |
| `declined` | The user refused control or destructive acts, or the question could not be shown | Reads still work |
| `protected` | A password field's value or selection | Type into it with `keyboard` if told to fill it |
| `timeout` | A wait ran out, the user did not answer, or the UI thread did not reach the act | What was still busy |
| `not_in_this_build` | A control this build does not have | |
| `invalid_arguments` | The arguments do not fit the schema or each other | The tool's arguments |
| `unknown_tool` | No such tool, or a program tool withdrawn | List the tools |
| `window_gone` | No window by that name, or it closed during the call | The open windows |
| `cancelled` | The client canceled the call, or the program is shutting down | |
| `busy` | 16 calls are running | Try again |
| `internal` | An exception reached the tool boundary | |
| `expectation_failed` | A batch's `expect` step saw another state or value | The steps not run |

## Limits

| Limit | Value |
|---|---|
| Take-of-control countdown (`--mcp-shared`) | 10 s, then Allow |
| Idle return of control (`--mcp-shared`) | 30 s without a call |
| Wait for the user's answer to a take or destructive-act question | the countdown plus 120 s; 120 s |
| An act's wait for idle | 5 s; a program tool or command that replied, 100 ms |
| Idle | no posted callback, no frame wanted, no timer due within 50 ms |
| `wait` timeout | 5 s by default, at most 60 s |
| Outline and `find` | 400 nodes by default, at most 5000 |
| Changes listed in an act's reply | 40 of each kind |
| `text` lines; outline names and values | 200 lines; 200 bytes |
| `inspect` section | 64 KiB |
| `capture` | 16 Mi pixels; scale at most 8; margin at most 64; 1024 points |
| `batch` | 512 steps; 64 MiB of images and 4 MiB of text |
| Calls running at once | 16 |
| `pointer` drag path | 256 points |
| One message on the socket or console line | 1 MiB |
| Command-folder replies waiting for a reader | 16 |
| Socket connections and folder streams | 16 in all |
| `--mcp-script` file | 4 MiB |
| A program tool's reply | 4 MiB of text; 16 MiB per image |
| Program tools; inspect sections | 256; 64 |
| Tool name; description; schema | 64 bytes; 4096 bytes; 16384 bytes |
| Program note; pending state texts; effects | 4096 bytes; 512 bytes each; 16 effects of 512 bytes per act |

## Failure behavior

- **The UI thread is busy.** Every call runs on the program's UI thread. An act whose
  work does not run within 5 seconds fails as `timeout` ("the window did not reach the
  act"); an act that ran but left the window busy replies `still busy after M ms: <why>`.
- **A window closes during a call.** The call replies that the window closed; a
  `disconnect` or `close` that closed the last window replies that the program is ending.
- **The client goes away.** A canceled MCP request stops its call. The end of standard
  input ends the stdio session and returns control to the user; the program stays up.
- **The user takes control back.** The running call or batch stops with
  `user_took_control`; a gesture the user pressed into is canceled and the rest of it
  never reaches the program.
- **A dialog.** A dialog a model's act opened is the model's: `dialogs` reads it as a
  form and `dialog_answer` sets its fields and presses its button in one call, or `act
  close` and `reset` cancel it. A dialog that dialog opens is the model's too. A
  destructive mark or a user step inside it still asks the user. One the program opened by
  itself, or a system dialog, is the user's, and acts fail as `dialog_open` until it
  closes, unless the program marked its window drivable.
- **A host dialog under a call.** A message box the program raises during a call is
  answered for the model (`on_unsaved` save is Yes or OK, discard is No) and reported,
  never shown. Otherwise it and any file, folder or colour dialog become a virtual
  dialog, `host:<n>`: the call replies naming it, the program waits on it, and
  `dialog_answer` answers it. `on_dialog` answers it ahead. Under `--mcp-shared` the user
  sees that the model is answering it and may take control back, which cancels it.
  Under `close` and `disconnect` it is canceled and reported.
- **Paths.** A path a model gives a file dialog must lie in the dialog's own folder, a
  folder the program declared (`add_model_file_root`) or a `--mcp-files` folder, with no
  symbolic link on the way; elsewhere it is `declined`. Replacing an existing file needs
  `overwrite` true and is a destructive act.
- **An exception in a handler.** A `std::exception` from a program tool becomes an
  `internal` failure naming the tool; from an inspect section, a line in its text.

## Security boundaries

- **The user account is the permission.** The socket, the pipes and the folder are
  private to the user (0700 directories, 0600 files, or a DACL granting only the user's
  SID), and each peer's user is read from the kernel (`getpeereid`, `SO_PEERCRED`, the
  pipe client's token); another user's connection is closed unread. A client's name is
  self-reported and never verified.
- **Nothing without a flag.** A program launched without `--mcp-shared` or `--mcp-fcfs`
  serves nothing.
- **The user decides control.** Under `--mcp-shared` the user allows each take; under
  either flag the user can take control back at any time, and destructive acts ask once.
- **Password fields** are never read: no value, no selection, no focus state, no change
  in a reply, painted over in captures.
- **The clipboard** is unreadable unless the program calls
  `set_clipboard_readable_by_model(true)`.
- **Program tools** are the program's responsibility: a handler must not put text in a
  reply that the program would not show the user.

## See also

- [Read a program's state over MCP](mcp-reading-state.md)
- [Add a program's own MCP tools](mcp-program-tools.md)
- [GUI.Forms MCP server](mcp.md)
