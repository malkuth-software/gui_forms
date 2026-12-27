# GUI.Forms content surfaces

Some of a program's window is not interface. A document page, a map, a
game view or a preview is **content**. Your program renders it with its own
engine and its own fonts, on its own thread. GUI.Forms draws the interface around that content. Its
interface text uses only the fonts bundled with GUI.Forms (see
[Your own HarfBuzz and FreeType](consume-the-sdk.md#your-own-harfbuzz-and-freetype)).
Content brings whatever it needs.

The content boundary is an **integrity boundary, not a security
boundary**. If content stalls, fails or publishes nonsense, it cannot stop
the interface or corrupt it. Content still runs with direct access to your
process. It is not confined, and nothing on this page sandboxes untrusted
code.

The header is {src}`include/gui_forms/content.hpp`.

A content surface is carried by a live surface: its channel makes a
`LiveSurface` and the control registers it for presentation, as a raw
producer's control does. Buffers, pacing and placement are therefore those
of [GUI.Forms live surfaces and pacing](live-surfaces.md); this page covers
what the boundary adds. [GUI.Forms surfaces](surfaces.md#per-kind) sets it
beside a sub-surface, which holds GUI.Forms' own controls instead.

## Publishing frames

A `ContentSurface` is a control with a region whose pixels come from you.
`open_content(opaque)` returns a `ContentFrameSink`. Any thread may hold
the sink, copy it and call it.

- `publish(frame)` hands over one finished frame: premultiplied BGRA rows,
  with the frame's width, height, row stride and an optional damage
  rectangle. The frame is validated before a byte is read: its shape, its
  limits (16384 pixels per axis, 256 MiB), its format, its stride, how far
  the span must reach, and its damage. A refused frame leaves the last good
  frame on screen. The result tells you what happened.
- `request()` and `wait_for_request(seen, timeout)` tell you what to draw:
  the region's device size and the window's scale, with a generation number
  that grows whenever either changes.
- `heartbeat()` tells the surface you are alive while nothing has changed.
- `publish_semantics({name, text, description})` gives the surface the text
  that assistive technology reads. Your pixels carry no text, so supply
  this.

The interface thread never waits for you. It shows the newest finished
frame and moves on. Once the surface revokes the channel (`close_content`,
new content, the surface leaving its window, its destruction), every call
on the sink reports `revoked` and touches nothing the interface reads.

You can also let the surface run your renderer on a thread it owns.
Derive from `ContentProgram`, implement `run(ContentContext&)`, and call
`surface.start_program(std::make_unique<MyRenderer>(), true)`. The
context gives you the sink and a stop token.

## When content freezes

The surface runs a watchdog. If content publishes no frame and sends no
heartbeat for longer than `set_stale_interval` (one second by default), its
status becomes `stale`, and the surface does three things:

- keeps the last good frame under a veil, with a caption;
- publishes the busy state to assistive technology;
- raises `status_changed`, so your window can offer a way out.

The next frame or heartbeat makes the surface `live` again. The watchdog
runs on a timer that rests while the window is hidden. A gap longer than
two periods restarts the interval instead of counting as silence, so a
minimized window does not make healthy content look frozen.

`terminate()` asks the content to stop and returns at once. It never
waits. What happens next depends on who runs the content:

- A program the surface started gets its stop token. If it honors the
  token, its status becomes `ended`, or `failed` if it threw. If it is still
  running when the termination grace passes (`set_termination_grace`,
  250 ms by default), the surface **kills** it: the program runs on a
  ManagedThread ([STXlib ManagedThread](managed-threads.md)), which is
  let go at once and reclaimed at its next safe point (an STXlib wait or
  system call, its heartbeat), and the channel is revoked. The status
  becomes `killed` and the last frame stays, veiled. A program that faults
  ends as `crashed` (its run is abandoned, never reclaimed), and one past
  its budget (`ContentProgram::execution` returning
  `ContentExecution::managed_thread(budget)`) as `killed`.
- GUI.Forms' own programs run on a GUI.Forms thread, which is
  **abandoned** at the grace instead: the channel is revoked and the
  thread is detached; the status becomes `abandoned`.
- Content on your own threads is revoked at once, because the surface
  cannot see your threads end.

Closing the window, destroying the surface and shutting down the
application all follow the same bounded path. They never join a hung
content thread.

A killed program's memory, handles and locks are reclaimed when its run
reaches a safe point; its destructor does not run. An abandoned thread keeps running until its code
returns or the process exits. It keeps alive, by shared ownership, only its program object and
its channel. Content that may hang shares no static state with the rest
of the program; nothing checks this. `abandoned_content_workers()` counts the abandoned
threads that are still running, for a shutdown report.

A renderer that hangs without checking its stop token again leaves the
rest of the window working: its controls keep responding, the surface
turns stale, and terminating it kills the program after the grace while
the program exits normally.

## Raw frame channels

`open_content` (C: `content.open_content`) and `ContentTextEditor::
open_frames` (C: `editor_open_frames`) hand out a sink for frames your own
threads produce. They are raw frame channels, outside the execution
mandate of [STXlib ManagedThread](managed-threads.md): GUI.Forms starts no
thread for them, runs none of your code and never joins a producer. A
producer that freezes stops publishing; the watchdog turns the surface
stale, and `terminate()` revokes the channel at once. Code GUI.Forms must
be able to stop belongs in a program (`start_program`), on a
ManagedThread.

## Editing text you lay out yourself

`ContentTextEditor` is for text your own engine shapes and draws. It is a
text control: GUI.Forms keeps the text and handles the caret, the
selection, the editing keys, input methods, undo and redo, the clipboard
and the accessibility publication, through the same editing engine as
`TextBox`. You supply the layout and the pixels:

1. On `layout_requested(revision)`, lay out `text()`.
2. Call `submit_layout` with a `ContentTextLayout` (lines, clusters and
   optional caret stops) made for that revision.
3. Publish a frame through the sink that `open_frames` returns.

The layout is validated against the text: its ranges must be ordered, lie
on grapheme boundaries and cover each line, and its boxes must be finite.
A layout for an older revision is refused as stale.

While no current layout has arrived, editing works and the caret and
selection are not drawn. The editor draws the selection and caret over
your frame, unless `set_draws_selection(false)` leaves them to you
(`caret_rectangle`, `selection_rectangles`).

## From C and C#

The C ABI's `GF_TABLE_CONTENT` (C ABI 1.4 and later, `gf_content_table` in
`gf_abi.h`) covers all of this: a content surface's channel, termination,
the status and its captions, the statistics and semantic text, content
programs and the content editor. The C# bindings negotiate
it as `Abi.content`.

- **A sink is a handle** (`gf_content_sink`) that any thread may call.
  `open_content`, `editor_open_frames` and, inside a program,
  `program_sink` hand one out; `sink_release` ends it. The channel lives on
  while a handle or the surface holds it.
- **A refusal is a result, not a failed call.** `sink_publish`,
  `sink_publish_semantics` and `editor_submit_layout` return `GF_STATUS_OK`
  with the outcome in `result`, as the C++ functions return theirs.
- **A content program is a callback.** `start_program` takes a
  `gf_content_program` whose `run` is invoked once, on the program's own
  thread. Inside it, `program_sink` gives the program's sink and
  `program_fail` names its failure. The library releases the callback on
  that thread after `run` returns. When `start_program` fails, the caller
  keeps it. The thread is a ManagedThread (since C ABI 1.12):
  `deadline_ms` and `heartbeat_ms` are its budget, the statuses
  `GF_CONTENT_STATUS_KILLED` and `GF_CONTENT_STATUS_CRASHED` its ends, and
  `program_diagnostics` reads what the supervisor saw. A killed program's
  callback is not released.
- **Retired slots.** Slots 3, 14 and 15 are retired: their fields
  (`retired_start_hosted`, `retired_hosted_input`, `retired_hosted_support`)
  take nothing and always return `GF_STATUS_REMOVED`, and the slot numbers
  are never reused.
- **Times are milliseconds,** at most `GF_CONTENT_MAXIMUM_WAIT_MS` (an hour).
  `sink_wait_for_request` blocks its caller, so calling it on the UI
  thread blocks the interface; nothing refuses the call.

The conformance kit's {src}`src/abi/conformance/gf_conformance_content.c` drives every slot.
