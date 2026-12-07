A region whose pixels a consumer renders itself, on its own thread, with its own engine and fonts.

Interface text uses GUI.Forms' bundled families only; content may use any
font, rendered by the consumer into its own surface. A content surface is
that surface: the consumer publishes finished frames through the
`ContentFrameSink` that `open_content` returns, from any thread, and the
window composes the newest finished frame without waiting for the next.

It is an integrity boundary, not a security boundary. Content that stalls,
fails or publishes nonsense cannot stop or corrupt the interface: every frame
is validated before a byte is read, a refused frame leaves the last good one
on screen, and a watchdog marks content that falls silent as stale. It does
not govern what the consumer's own code does in the process.

Parameters
----------
stable_id
    Identity of the surface, unique within its window. Logs, automation and
    semantic actions address it by this ID.

Properties
----------
content_open
    Whether the surface holds a channel: from `open_content`,
    `start_program` or `start_hosted_content` until `close_content`. A
    channel that `terminate` or a finished program revoked still counts, so
    the last good frame stays on screen; its sink refuses everything.
status
    Where the content is in its life (`ContentSurfaceStatus`):
    `disconnected` without content, `waiting` before the first frame, `live`,
    `stale` while the watchdog sees no frame and no heartbeat, `terminating`,
    `ended`, `abandoned` (it did not stop within the bounded wait) and
    `failed`.
stale_interval
    How long content may publish nothing before it is stale; one second by
    default, zero disables the watchdog. Setting it restarts the interval.
content_semantics
    The text published for the surface: its accessible name, the text it
    shows (the node's value) and a description. The setter works on the UI
    thread and throws `std::invalid_argument` for text that is not valid
    UTF-8 or is longer than the limit; the consumer's threads publish it
    through the sink.
live_surface
    The `LiveSurface` the frames go into; null without content.
statistics
    The channel's counters: frames published, refused and dropped,
    heartbeats, stale transitions and recoveries, semantic publications and
    refusals, and the last refusal.
request
    The device size and scale the surface shows at, as the content sees it
    through `ContentFrameSink::request`.
termination_grace
    The bounded wait of a termination, close, replacement or departure from
    the window: 250 milliseconds by default, at most 10 seconds.
failure
    What a program the surface ran threw, while the status is `failed`.
program_running
    Whether a program the surface started has not yet been reaped.
parts
    The geometry of the published parts, as fields, in local coordinates:
    `region`; `content`, the composed frame, present while there is a
    `live_surface`; `veil`, over the whole region, and `caption`, the status
    caption inset 8 units from the top left corner and one and a half lines
    high, both present only while the status is `stale`, `abandoned` or
    `failed` (the caption also needs nonempty text); and `focus`.
states
    The published anatomy states, as fields: `normal`, `enabled`,
    `disabled`, `focused`, `focus_visible`, and `interrupted` while the veil
    is drawn.

Events
------
status_changed
    Raised on the UI thread with the new status.

Methods
-------
open_content
    `open_content(opaque)` opens a new channel and returns its sink, revoking
    any earlier one. The status becomes `waiting`.
close_content
    Revokes the channel and clears the region, stopping a running program
    first with the bounded wait.
start_program
    `start_program(program, opaque)` opens a channel and runs a
    `ContentProgram` on a thread of its own (`ContentWorker`).
terminate
    Asks the content to stop through its sink's stop token and returns at
    once. A program that has not finished when the termination grace passes
    is abandoned at the next check: its channel is revoked and its thread
    detached. Content on the consumer's own threads is revoked at once.
check_watchdog
    `check_watchdog(now)` runs one watchdog check, as the surface's own timer
    does.
set_status_caption
    `set_status_caption(status, caption)` sets the text the veil shows for a
    status. An empty caption hides the text; the veil is still drawn. A
    status outside the enumeration throws `std::invalid_argument`.
status_caption
    The text the veil shows for a status. The defaults are "Not responding"
    for `stale`, "Stopped" for `abandoned` and "Failed" for `failed`; every
    other status has an empty caption and no veil.

See Also
--------
LiveSurface : The newest-frame exchange the frames go through.
SubSurfaceHost : A retained GUI.Forms tree on its own thread.

Notes
-----
A frame is refused, and the surface keeps showing what it showed, when an
axis is zero or above 16384, the pixels exceed 256 MiB, a row is shorter than
four bytes a pixel, the span holds less than the frame describes (every
product is checked for overflow first), the format is unknown or the damage
lies outside the frame. `ContentFrameSink::publish` returns the reason.

Window close and application shutdown never join a hung content thread:
the surface leaving its window, or being destroyed, stops a running program
with the bounded wait and then abandons it. An abandoned thread keeps
running until its code returns or the process exits, holding only the
program and the channel; content that cannot be trusted to stop belongs in a
hosted process.

Content that publishes only when something changes calls `heartbeat()` from
its loop so the watchdog knows it is alive. The surface also publishes the
busy state while content is stale.

Examples
--------
Publish one frame from a consumer thread:

.. code-block:: cpp

   std::shared_ptr<gf::ContentSurface> surface =
       gf::make_control<gf::ContentSurface>(gf::StableId("scene"));
   gf::ContentFrameSink sink = (*surface).open_content(true);
   std::vector<std::byte> pixels(64U * 32U * 4U, std::byte{255});
   gf::ContentFrame frame;
   frame.width = 64U;
   frame.height = 32U;
   frame.row_bytes = 64U * 4U;
   frame.opaque = true;
   frame.pixels = std::span<const std::byte>(pixels.data(), pixels.size());
   const gf::ContentPublishResult result = sink.publish(frame);
   if (result != gf::ContentPublishResult::published) return;   // refused or dropped: the last frame stays
