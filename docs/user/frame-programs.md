# GUI.Forms frame programs

A **frame program** shows other GUI.Forms programs as its documents, each
in a process of its own. The frame owns the windows, the menus, the
theme, the focus and every decision; a document's program owns its
document. A crash, a hang or a leak in one document ends that document,
never the frame or another document. Office's document windows and
Chrome's tabs are the comparison: one window to the user, several
processes underneath.

The headers are {src}`include/gui_forms/controls/hosted_document.hpp` (the
frame's control), {src}`include/gui_forms/content/hosted/hosted_document_state.hpp`
(the document program's side) and
{src}`include/gui_forms/automation/paths/frame_paths.hpp` (the path
grammar). The wire is {src}`include/gui_forms/content/hosted/hosted_program_wire.hpp`.

## What runs where

| | The frame | A document's program |
|---|---|---|
| Windows | its own; a document's windows are layers drawn in the frame | none on screen: its windows are layers sent to the frame |
| Threads | one UI thread for all its windows | one UI thread for its windows; the frame's automation calls run on a worker of its own |
| Theme | chosen by the user | the frame's, by name, followed on change |
| Menus | the frame's, with the active document's merged in | sent as data |
| File, folder and colour dialogs, the clipboard, sounds | shown or done by the frame | asked of the frame (requests) |
| Automation | the only door: MCP, the socket, the command folder | none of its own |
| Unsaved mark, recovery copy | shown, offered | set, written |

A document's program is any GUI.Forms program. Started by a frame, it
runs hosted: `Application::run` renders into the frame's channel
instead of the desktop, without code changes. A program that wants to
tell the frame about its document calls `set_hosted_document_unsaved`,
`note_hosted_document_change` and `set_hosted_recovery_writer`; outside a
frame those calls keep their state and send nothing.

## Opening a document

A `HostedDocument` control is the document: the frame places it (in a
`DockWorkspace` document panel, for example) and starts it.

```cpp
std::shared_ptr<HostedDocument> document = make_control<HostedDocument>(StableId("frame.doc2"));
HostedDocumentOptions options{};
options.executable = editor_path;
options.kind = "editor";
options.recovery_path = recovery_folder + "/doc2";
(*document).start(std::move(options));
```

The name in paths is `options.name`, or the last segment of the stable ID
(`doc2`). Names are single segments, unique among running documents. The
document's name, theme and recovery path are the program's greeting: the
first message on its channel, ahead of its size, so its first window has
them without a wait. The document paints first and shows once its first
frame arrives.

Liveness is the frame's question. When a document has sent nothing for
half the frame's stale interval (`ContentSurface::set_stale_interval`, one
second by default), the frame sends it a ping. The document answers with a
pong once its interface thread has run, so an idle document stays live and
a hung one goes stale. A document has no liveness timer: an idle one wakes
only when its frame pings, and a frame whose watchdog is off (interval
zero) or resting (the window occluded) sends no pings. The interval is the
frame's alone.

## Lifecycle

| Event | The user sees | A model sees |
|---|---|---|
| Open | the document, painted before it shows | the act's reply lists the new document |
| Hang | the document veiled "Not responding", a Terminate button; the frame and other documents responsive | calls to it wait until the model cancels; `documents` shows `stale` |
| Crash | the document veiled "This document stopped" with the signal, NTSTATUS or exit status, and Reopen and Close buttons | calls in flight fail `window_gone`, outcome unknown; `documents` shows `failed` |
| Reopen | the program starts again in the same control, under the same name | the next generation; a call naming an older `generation` fails `stale_identity` |
| Close a document | the program's own save question | `close` naming the document |
| Close the frame | each document's save question in turn (`HostedCloseSequence`); a Cancel keeps the frame open | `close` covers every document |
| The frame crashes | the documents end with it; the next launch offers each recovery copy | the connection ends |

Nothing restarts by itself: a restart hides a crash and can repeat it.
Every outstanding request (a file dialog, a clipboard write) is revoked
when the document loses the focus, stops or crashes, and the program
hears `revoked`.

`HostedDocument::lifecycle_log` keeps the newest 200 lifecycle lines
(starts, states and their causes, close answers, recovery offers).
`options.log_path` names the document's log file: the lifecycle lines and
the program's standard output and error are appended to it, on Windows,
macOS and Linux alike.

## Recovery

GUI.Forms supplies the path, the timing and the offer; the program
decides what the copy holds.

- The frame gives each document a recovery path, kept across the frame's
  runs (`HostedDocumentOptions::recovery_path`).
- While the document is unsaved, GUI.Forms asks the program's writer for
  the copy at the first settle after a change, at most once per
  `hosted_recovery_interval` (two seconds), and once more when the frame
  is lost. The copy is written beside its place and renamed over the last
  one, so a crash mid-write keeps the previous copy.
- Clearing the unsaved mark deletes the copy; so does a close the program
  agreed to.
- A start that finds a copy raises `recovery_offered`. A handler that
  clears `recover` deletes it; otherwise the program reads it with
  `read_hosted_recovery` once its first window is up and calls
  `discard_hosted_recovery` once it has the content back.

On Windows the frame's job object ends its documents with it, so the
last copy is the one written at the last settle; on macOS and Linux the
program sees the channel end and writes a final copy first. This is
Word's AutoRecover shape.

## Addressing a document

A model addresses everything through the frame by dotted path:
`frame.document.window.node`. The frame segment is optional.

| Path | Means |
|---|---|
| `main.ok` | the frame's window `main`, node `ok` |
| `doc2` | document `doc2`'s main window |
| `doc2.find.next` | document `doc2`, its window `find`, node `next` |
| `paint.doc2.find.next` | the same, with the frame's name |

The resolver reads the longest name that matches at a dot: documents and
the frame's windows are looked up together, so a frame window
`doc2.preview` wins over the document `doc2` for `doc2.preview.zoom`. Two
names that match equally are refused as `ambiguous`; nothing is guessed.
A call names one document. The windows, target, dialog and document
members are routed; every other argument goes to the program unchanged.

The frame's `documents` tool lists each document's name, kind, state,
generation, title and unsaved mark. A program's own tools are registered
in the frame once per kind, each with a required `document`.

`dialogs` lists the frame's dialogs and every running document's in one
list, as one program's: a document's dialog has its ID and window as paths
through the document (`doc2.find-box`, `doc2.main`) and names its
`document`. `dialog_answer` with such an ID answers it in the document;
without an ID it answers the newest dialog of the frame's own. A document
that did not answer is named under `unread`.

Routed calls run in one order across the documents, whichever client
sends them: each is sent when the calls routed before it are answered, so
the documents see the frame's order. The order is the effects', not the
blocking's: a `wait` takes its place when it is sent, then parks, and
holds no later call; its resolution is recorded when it comes. Writes keep
one total order across the documents; reads go in order and never queue
behind a parked wait. The frame records each routed call
with the client that sent it (`AutomationCore::routed_record`), which is
how a write in a document is attributed to the client that made it.

## Deep trees

A window publishes virtual children at most
`maximum_virtual_semantic_depth` (16) levels deep, which keeps every
snapshot walk's stack bounded. A program's tree stitched into the frame is
cut there: a node at the last level keeps no children and shows
`truncated=N`, the number of nodes it left out. Nothing is dropped in
silence, and nothing is lost: the document's own snapshot (`snapshot` with
`window` naming the document, `doc2.main`) holds the whole tree, and a
call naming a deeper node by path (`doc2.main.row17.cell3`) goes to the
program, which finds it in its own tree.

## Comparison

| | GUI.Forms frame programs | Windows Forms MDI | Office | Browser tabs |
|---|---|---|---|---|
| A document's crash | ends that document | ends the program | ends the program, AutoRecover on restart | ends the tab |
| Process per document | yes | no | no | yes (site isolation) |
| Theme and menus | the frame's | the frame's | the program's | the browser's |
| Automation | one door, paths into documents | UI Automation per window | COM per document | DevTools per target |
| Recovery | per document, offered on Reopen | none | AutoRecover | session restore |
