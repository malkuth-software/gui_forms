# Talk to a running program

A GUI.Forms program launched with `--mcp-shared` or `--mcp-fcfs` serves the Model
Context Protocol through three doors at once: MCP on its standard input and output, a
socket that only your user account can reach, and a command folder of named pipes for a
shell with no client at all. The socket speaks MCP itself (newline-delimited JSON-RPC,
MCP's stdio framing); a first line that is not JSON opens a plain-text console on the same
socket. Every door reaches the same program state, under the same control. This page is
also the program's own help: `help mcp` and its sections print it. What MCP gives and how
it compares with UI Automation is in [GUI.Forms MCP server](mcp.md).

## Launch

| Launch | What it does |
|---|---|
| no flag | No MCP: no command folder, no socket, no discovery entry, no MCP thread and no MCP lines on standard error. |
| `--mcp-shared`, or `GUI_FORMS_MCP=shared` | Serves every door. The user keeps control until a model's first act, which shows a 10-second countdown that allows when it ends (see [Control](#control)). |
| `--mcp-fcfs`, or `GUI_FORMS_MCP=fcfs` | Serves every door. First come, first served: the first act takes control at once, with no countdown, and keeps it until it is released or the user takes it back. |
| both flags | `--mcp-shared`. |
| `--mcp-script <file.jsonl>` | Runs a JSON Lines file of tool calls inside the program as one `batch`, prints the reply on standard output (a capture's image goes to `<file>.<n>.png`), then asks every window to close. The script holds control from the start unless `--mcp-shared` is also given. |
| `--mcp` | Prints the top of the MCP help and exits, serving nothing. |
| `--mcp-help [path]` | Prints the help at a dotted path (see [Help](#help)) and exits, serving nothing. |
| `--mcp-socket` | Prints the socket of each running instance of this program and exits (see [Find the socket](#find-the-socket)). |
| `--help` | Prints the GUI.Forms options and how to reach the program, and exits. |

- Each door backs up the others. A door that cannot be made is named in the start-up
  text and the rest carry on. The end of standard input ends only the stdio session
  (control returns to the user), never the program. A
  model that starts the program in the background from its shell, with its input closed
  or at `/dev/null`, drives it through the command folder.
- `GUI_FORMS_MCP_ATTACH=0` in the environment turns the socket and the command folder
  off; MCP on standard input and output stays.
- `--mcp-diagnostics` (or `GUI_FORMS_MCP_DIAGNOSTICS=1`) serves `inspect`'s diagnostics
  sections in a release build; `--mcp-appearance-review` serves MCP without the in-use
  sign in a debug or test build ([GUI.Forms AI mode](ai-mode.md)).
- A model that finds a program without MCP can run it with `--mcp` and tell the user to
  restart it with `--mcp-shared` (the user keeps control) or `--mcp-fcfs`.

## Find the socket

Each program has `<pid>.sock` (on Windows, the named pipe
`\\.\pipe\gui-forms-<SID>-<pid>` instead) and a discovery entry `<pid>.info` in your run
directory:

| Host | Run directory |
|---|---|
| macOS | `~/Library/Caches/gui-forms/run` |
| Linux | `$XDG_RUNTIME_DIR/gui-forms`, else `/tmp/gui-forms-<uid>` |
| Windows | `%LOCALAPPDATA%\gui-forms\run` |

```sh
cat ~/Library/Caches/gui-forms/run/*.info        # macOS
cat "$XDG_RUNTIME_DIR"/gui-forms/*.info           # Linux
```

An entry holds `name:`, `identity:` (the program's MCP identity), `pid:`, `executable:`,
`socket:` (the pipe's name on Windows), `tools:` (how many it serves), `note:` (the first
line of its note for a model), `access:` and `door:` (its command folder's ID). The
program prints `GUI.Forms: MCP socket: <path>` on standard error when it starts.
`program --mcp-socket` prints the socket of each running instance of that program, and
its command folder on standard error; with none running it prints the path a launch would
use and exits with status 1. `gui-forms-attach --list` lists every running program. The
next listing removes the entry of a program that has ended.

## The console

Open the socket and type: one command a line, each answered, every answer ending with
the prompt `gui-forms> `. There is no banner and no login; a connection that sends one
command and closes works as well as one kept open.

```text
help                                   the groups, tools, topics and the program's note
help plan_paint                        a group: its tools, one per line
help plan_paint.draw                   one tool: what it does, its arguments, an example
help tools                             every tool, one per line
help mcp.control                       a section of this page (help mcp is all of it)
tools                                  the tools, one per line
call windows                           a tool with no arguments
call find role=button name=OK          key=value arguments (JSON values stay JSON)
call act {"action":"press","target":"auto.ok"}   or one JSON object
transcript                             the program's console record
quit                                   close this connection
```

A reply is the tool's text as an MCP result carries it; a failure reads
`error: <code>: <message>` with a `hint:` line. An image is named in a line: fetch it over
MCP, or call `capture` with `points=[[x,y],...]` to read pixels as text. A tool's name or
dotted path also works as the command itself (`plan_paint.draw shape=line ...`). An empty
line is answered `error: empty command`.

macOS and Linux:

```sh
nc -U ~/Library/Caches/gui-forms/run/12345.sock
socat - UNIX-CONNECT:"$XDG_RUNTIME_DIR"/gui-forms/12345.sock
```

## The command folder

For an agent with no client at all, whose shell starts afresh for every command, each
program launched with `--mcp-shared` or `--mcp-fcfs` also makes `/tmp/<id>/`, where
`<id>` is 8 hexadecimal digits drawn at start, and prints what a model needs on standard
error (and on standard output, unless MCP owns it):

```text
GUI.Forms: plan-paint is a GUI.Forms program a model drives with MCP or plain commands; its command folder is /tmp/3fa9c21b
GUI.Forms:   mode: --mcp-fcfs: first come, first served: your first act takes control at once (no countdown) and you keep it until you release it; the user gets it back only by asking
GUI.Forms:   send: echo '<command>' > /tmp/3fa9c21b/in; cat /tmp/3fa9c21b/out
GUI.Forms:   chain: '<cmd1> && <cmd2> ; <cmd3>' (&& stops at an error, ; goes on); one reply, ending ". ok" or ". error at N"
GUI.Forms:   help: send help, then help plan_paint.draw (or run plan-paint --mcp-help [path]); release_control hands control back, disconnect mode=soft|hard ends it
```

A door that could not be made adds a line such as
`GUI.Forms:   not available: the socket: <why>; the other doors carry on`.

- `in` and `out` are named pipes (FIFOs, mode 0600) in a folder of mode 0700: the
  folder's permissions are the guard. Each line written to `in` is one console command,
  run in order with every other door's, under the same control. A tool's name or dotted
  path works as the command itself; `call` is optional.
- Each reply goes to `out` and ends with a line of its own: `. ok` or `. error` (a reply
  line that begins with `.` gets another). `cat out` ends after the reply. A reply waits
  for a reader until the program ends, so the write and the read can be separate shells;
  at most 16 replies wait, and past that the oldest is dropped. A reader that stops
  reading holds the replies behind it, and the program's exit discards what no reader
  took.
- One line may chain commands, as a shell does: `a && b` runs `b` only if `a` succeeded,
  `a ; b` always runs it (`&&` and `;` inside quoted values or JSON are not separators).
  The one reply numbers each part (`[1] ...`; a part skipped after a failure says
  `not run`) and ends with `. ok`, or `. error at <n>` for the first that failed. The
  socket console takes chained lines too.
- `#<n> ` before a command (1 to 16 letters, digits, `-` or `_`) is echoed in the end
  line, `. #<n> ok`, so concurrent clients can match replies. Lines longer than the
  pipe's atomic size (`PIPE_BUF`, 512 bytes or more) from two writers may interleave, so
  one agent writes at a time.
- The folder also holds `help`, the whole help tree as text, and `info`: the folder's ID,
  the program's pid, name, identity, executable, control state, socket, send line and
  access line.
- The folder goes when the program ends; one an ended program left behind goes when the
  next listing removes that program's discovery entry.
- On Windows the pipes are `\\.\pipe\<id>\in` and `\\.\pipe\<id>\out`, limited to your
  SID, and `help` and `info` are in `%TEMP%\<id>`:
  `echo <command> > \\.\pipe\<id>\in & type \\.\pipe\<id>\out`.

## MCP

Write MCP's messages, one JSON object a line, on the socket or on the standard input of
a program you started. `initialize` answers with the program's instructions: what every
GUI.Forms program says, the line on who may connect and how control works, the help
pointer, and the program's own note (also the resource `gui://app/note`). The server's
name is the program's MCP identity (`app.<vendor>.<product>` unless the program sets
another). Protocol revisions 2025-03-26, 2025-06-18 and 2025-11-25 open with
`initialize`; 2026-07-28 requests carry their revision in `_meta`.

```sh
S=~/Library/Caches/gui-forms/run/12345.sock
printf '%s\n' \
  '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"me","version":"1"}}}' \
  '{"jsonrpc":"2.0","method":"notifications/initialized"}' \
  '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"windows","arguments":{}}}' \
  | socat -t5 - UNIX-CONNECT:"$S"
```

The reply to id 2 is a tool result whose one text item lists the windows
(`window "<title>" [main] active 1024x768`) and ends with a `control:` line. A failed
call is a tool result marked `isError`, its text a JSON object
`{"error": <code>, "message": ..., "hint": ...}`
([GUI.Forms MCP limits and failures](mcp-limits-and-failures.md)).

Python (macOS, Linux):

```python
import json, socket
s = socket.socket(socket.AF_UNIX); s.connect(PATH); f = s.makefile("rw")
def send(m): f.write(json.dumps(m) + "\n"); f.flush()
send({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18",
      "capabilities": {}, "clientInfo": {"name": "me", "version": "1"}}}); print(f.readline())
send({"jsonrpc": "2.0", "method": "notifications/initialized"})
send({"jsonrpc": "2.0", "id": 2, "method": "tools/call", "params": {"name": "windows", "arguments": {}}})
print(f.readline())
```

Windows, PowerShell (the pipe's name is the entry's `socket:` line; a named pipe client,
no extra modules):

```powershell
$name = (Select-String -Path (Join-Path $env:LOCALAPPDATA 'gui-forms\run\12345.info') -Pattern '^socket: ').Line.Substring(8)
$p = [IO.Pipes.NamedPipeClientStream]::new('.', $name.Substring(9), 'InOut'); $p.Connect(5000)
$w = [IO.StreamWriter]::new($p); $r = [IO.StreamReader]::new($p)
$w.WriteLine('help'); $w.Flush(); while (($l = $r.ReadLine()) -ne $null -and -not $l.StartsWith('gui-forms> ')) { $l }
```

Python on Windows opens the pipe as a file: `open(name, "r+b", buffering=0)`.

## A client that wants a stdio server

A client that starts an MCP server from `.mcp.json` either starts the program itself with
`--mcp-shared` or `--mcp-fcfs` (its standard input and output are a door), or starts the
relay, which connects to a program already running:

```json
{ "mcpServers": { "running-program": {
    "command": "gui-forms-attach", "args": ["--program", "app.vendor.product"] } } }
```

`gui-forms-attach --program` takes an MCP identity or a pid; with none it picks the one
program running. When no program, or more than one, matches, it answers `initialize` with
a JSON-RPC error naming the programs it found and exits with status 1.

## A frame's documents

A frame program's documents are programs of their own, but none opens a
door: no socket, no discovery entry, no command folder. Everything goes
through the frame, under the frame's control, in one call order.
`documents` lists them; a dotted path names one (`doc2.find.next`), and
the frame sends the call to its program and returns the reply, its first
line naming the document. A document's own tools are the frame's tools
with a required `document`. A call naming an older `generation` of a
reopened document fails `stale_identity`. See
[GUI.Forms frame programs](frame-programs.md).

## Connections

- The socket is the only permission: a connection from your own user account is served,
  and nothing asks per connection or per command. The same line opens every help,
  `--help`, `--mcp-socket` and the discovery entry: `access: ...`.
- There are no sessions and no tokens. Control, the console record and anything pending
  are the program's, so a command on a fresh connection acts as if it came on the
  previous one. One command per connection is normal.
- Several connections may be open at once. Their commands run one at a time on the
  program's UI thread, in the order they arrive: one chained sequence.
- When the last connection closes, a question the program raises from then on (its save
  question as the user closes it) is the user's. Control stays as it was.
- The program's console ([GUI.Forms AI mode](ai-mode.md)) shows every connection's
  calls, labeled by the client's name, else `console pid <n>` or `client pid <n>`. It is
  never in a capture.
- Only your user reaches the socket: the run directory is private (mode 0700, or a DACL
  granting only your SID), the socket is mode 0600, and the program checks each peer's
  user with the kernel; another user's connection is closed unread.

## Control

- Reads never need control; acts do. The acts are `act`, `pointer`, `keyboard`, `reset`,
  `close`, `disconnect`, `text` with `select`, every `command_<id>` tool and every
  program tool registered as acting.
- `--mcp-fcfs`: the model's first act takes control at once, with no countdown, and the
  model keeps it until it calls `release_control` or the user takes it back; idle never
  returns it. After a take-back the model's next act takes control again, and its reply
  says the user took it back.
- `--mcp-shared`: the user keeps control until the model's first act, which shows "Allow
  <model> to take control?" with a 10-second countdown that allows when it ends; the user
  can refuse (Don't Allow). The act waits on the answer. The model then holds control,
  whichever connection later commands come on, until it calls `release_control`, 30
  seconds pass without a call, or the user takes it back. After 30 idle seconds the next
  act takes control again without the countdown. After `release_control` or a take-back,
  the next act asks again.
- The reply to the act that took control carries a fresh snapshot of the window.
- While the model holds control (AI mode) the user's input is held: a click or key aimed
  at the window's content offers "Do you want to take back control of this program?".
  Taking back ends control and interrupts the model's running call or batch. What the
  window shows is in [GUI.Forms AI mode](ai-mode.md).
- A destructive act asks a second question once per session: "Allow <model> to edit files
  and perform potentially destructive acts?". The answer holds until the program closes
  or a disconnect ends the session. An act is destructive when the program marks it so
  ([Add a program's own MCP tools](mcp-program-tools.md#marks)). Don't Allow refuses
  every destructive act with `declined`; other acts still run.
- A program tool whose reply is complete (a drawing, a command) returns once its window
  settles or 100 ms pass, never waiting on the window's own timers and frames.

## Disconnect

- `disconnect` acts on the program, not on a connection: it releases control and ends the
  model's session. Mode `soft` (the default) closes the program only when nothing is
  unsaved; otherwise nothing closes and the reply names what to save. Mode `hard` ends
  the session regardless: control returns to the user and the program's own save
  question is shown to the user, or, with `discard_unsaved` true, unsaved changes are
  discarded. Further calls on the same MCP session are refused (`needs_user`); another
  socket connection or a command-folder line starts a fresh session, whose first
  destructive act asks again.
- `disconnect` is an act, so it takes control first as any act does in the launch's mode:
  under `--mcp-fcfs` at once; under `--mcp-shared`, when the model does not hold control,
  with the 10-second countdown, and if the user refuses, the program stays open and the
  reply says so. `release_control` is not an act.
- `close` quits the program: every program window is asked to close, as the user's quit
  does. It is an act like `disconnect`, so a model may connect and call `close`. A save
  question is the model's and never shown: without `on_unsaved` nothing closes and the
  reply names it; `on_unsaved=save` or `discard` answers it. A program's own exit command
  (Plan Paint's `command_file.exit`, say) behaves the same. `close` is about the program,
  `disconnect` about the model's session.
- The end of standard input ends the stdio session only: control returns to the user at
  once and the program stays up, the user's to use and the other doors' to serve. A
  client that crashes or is killed ends its stdio session the same way. A socket
  connection closing is not a disconnect.

## Help

- Help is a dotted tree. `help` lists the top: the tool groups, the tools outside a
  group, and the topics. `help plan_paint` gives a group's tools, one per line;
  `help plan_paint.draw` (or `help plan_paint_draw`) gives one tool's description, its
  arguments with their types, ranges and units, and an example call. `help tools` lists
  every tool; `help mcp` is this page, and `help mcp.launch`, `help mcp.socket`,
  `help mcp.console`, `help mcp.folder`, `help mcp.json`, `help mcp.stdio`,
  `help mcp.connections`, `help mcp.control`, `help mcp.disconnect` and `help mcp.help`
  are its sections (the bare section names work too); `help gui.forms` lists the user
  guide's pages with their addresses. A path it does not know names the nearest.
- `program --mcp-help [path]` prints the same help on standard output and exits, with no
  socket and no client; `program --mcp` prints its top.
- Nothing in it is written for MCP alone: the tools' help is their own documentation (the
  description and schema a program gives `register_model_tool`, a command's text and
  description, the built-in tools' specs), and the topics are this page, compiled into the
  library. A tool with no description says so.
