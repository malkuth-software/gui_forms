# STXlib I/O loop

STXlib's I/O loop, `stxlib::io::Loop` in
[`stxlib/io.hpp`](https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/include/stxlib/io.hpp),
moves bytes over pipes and sockets with all of its memory allocated by
`Loop::create`: a fixed table of streams, one receive window per stream and
a fixed set of send lanes per stream. A slow peer fills that memory and then
slows down; it never makes the program allocate. GUI.Forms runs its MCP
attach endpoint and its hosted-content channels on this loop. Windows Forms
has no counterpart. The nearest .NET type is `System.IO.Pipelines`, whose
`PipeOptions` pause and resume the writer at byte thresholds; Qt's
`QAbstractSocket` buffers without limit unless `setReadBufferSize` sets one.

Its latency against blocking pipes, and why it matters for reliability, is in
[Reliability by design](reliability.md#io-that-never-makes-the-program-allocate).

## Limits fixed at creation

`LoopLimits` sets the loop's memory once. The total is streams × (window +
lanes × lane size), plus small records; nothing is allocated later.

| Field | Default | Range `create` accepts |
|---|---:|---|
| `streams` | 64 | 1 to 4,096 (`maximum_streams`) |
| `listeners` | 4 | 0 to 64 (`maximum_listeners`) |
| `lanes` | 8 | 1 to 16 (`maximum_lanes`) |
| `lane_bytes` | 8 KiB | 64 B to 16 MiB |
| `receive_window_bytes` | 64 KiB | 256 B to 1 GiB |

A value out of range fails `create` with `invalid_argument`; sizes that
overflow fail with `limit_exceeded`. On Emscripten `create` returns
`unsupported`: the browser host takes its input from page events and has no
loop.

## Threads

One thread serves a loop. `LoopThread::start` gives it a dedicated thread;
a headless program can call `Loop::run` or `Loop::serve` on its own thread
instead. Every other call (`claim`, `send`, `publish`, `retire`, `resume`,
`close`, `stop` and the handle calls) is safe from any thread and never
waits. Events run on the serving thread with no lock of the loop held; they
must return normally. The waiter never waits on a producer, a consumer or a
peer, so no thread waits on the thread that has to wake it (rule
[STXC-CONC-W](reliability-stxc.md#threads-waits-and-callbacks)).

## Backends

| Host | Mechanism | Registration | How the loop learns of work |
|---|---|---|---|
| Linux | `epoll`, edge-triggered | once per handle; `EPOLL_CTL_DEL` before `close` | readiness edge |
| macOS, FreeBSD | `kqueue`, `EV_CLEAR` | once per handle | readiness edge |
| Any POSIX host with `STXLIB_IO_POLL` | `poll` | `pollfd` array rebuilt per wait | readiness level |
| Windows | I/O completion port | handle associated once; `FILE_SKIP_COMPLETION_PORT_ON_SUCCESS` | completion packet |

Readiness and completion feed the same scheduler, shown in the figure: an
edge, a packet, a producer's publish and a consumer's retire each set the
stream's bit in a mask word, one word per 64 streams. A pass computes the
set of streams to run from those words and walks it from a rotating cursor,
so no stream is always first.

![Linux readiness, Windows completions and application activity feed the same stream scheduler. A receiver that uses its turn keeps its readable bit for the next pass. A consumer returning storage and a producer publishing data can each start another pass without another socket event. In the receive window the display holds block 1 while block 3 arrives. The send operation gathers X₁ and X₂ from separate lanes before sending Y.](diagrams/hybrid-io.svg)

Edge-triggered `epoll` reports a socket once. A reader that drains to
`EAGAIN` lets a busy socket hold the thread; a reader that stops early loses
the edge. The loop reads at most one window per stream per pass and keeps
the stream's `readable` bit set when it stops short, so the next pass reads
again without another edge and the other streams take their turns.

On Windows, a TCP socket is read with `recv` up to `WSAEWOULDBLOCK`, then a
zero-byte overlapped `WSARecv` serves as the readiness probe: its packet
means data or the end, and no receive buffer is lent to the kernel while
the stream is idle. A named pipe is probed the same way with a zero-byte
`ReadFile`, after `PeekNamedPipe` reports nothing available. A write that
the kernel cannot take at once continues as an overlapped operation, and
its range stays lent to the kernel; the packet returns it.

## Receive window

Each stream's window is a buffer with a consumer end (`head`) and the
loop's end (`tail`). `StreamOptions` fixes the stream's framing and
delivery.

| `Framing` | One message is |
|---|---|
| `newline` (default) | bytes up to `\n`, without it and a trailing `\r` |
| `bytes` | the bytes one read adds |
| `length_prefixed` | a 4-byte little-endian length, then that many bytes |

| `Delivery` | The message's bytes stay valid |
|---|---|
| `in_place` (default) | for the duration of the `message` event |
| `granted` | from delivery to the consumer's `retire(grant)`, called on any thread once per grant, in delivery order |

A message longer than `message_limit` ends the stream with
`StreamEnd::oversized`; with `Oversized::skip` (newline, in place) the line
is dropped and one message with `oversized` set reports it. When the window
is full the stream pauses: the loop issues no read, the kernel buffer
fills and the peer's writes slow. Reads resume once retires free
`resume_room_bytes` (default a quarter of the window). A consumer that
cannot take a message returns `Take::would_block` from the event; the
message stays in the window and is delivered again after `Loop::resume`.

## Send lanes

A producer claims lanes, encodes its message directly into them and
publishes it. One compare-exchange on the stream's gate word checks the
stream's generation, that it is accepting and that enough lanes are free;
a ticket fixes the message's place in the stream. The waiter gathers
published lanes in ticket order into one `writev` or `WSASend`, so a
message split across lanes is sent without being copied into one buffer.

| `SendResult` | Meaning |
|---|---|
| `accepted` | the message is published |
| `would_block` | too few free lanes; nothing claimed, and `writable` follows when lanes free |
| `refused_closed` | the stream is closing, closed or receive-only |
| `refused_stale` | the `StreamId` names no live stream |
| `refused_oversized` | the message needs more lanes than the stream has |

```cpp
#include <stxlib/io.hpp>

#include <cstdint>
#include <string_view>

// Writes one newline-terminated reply straight into the stream's lanes.
stxlib::io::SendResult send_line(stxlib::io::Loop& loop, stxlib::io::StreamId stream, std::string_view text) {
    const std::size_t total = text.size() + 1U;
    stxlib::io::LaneClaim claim = loop.claim(stream, total);
    if (!claim.claimed()) {
        return claim.result(); // would_block: the caller keeps the reply and retries on writable
    }
    std::size_t written = 0U;
    for (std::uint32_t index = 0U; index < claim.segment_count(); ++index) {
        const stxlib::MutableView<stxlib::Byte> lane = claim.segment(index);
        for (std::size_t position = 0U; position < lane.count() && written < total; ++position) {
            lane[position] = written < text.size() ? static_cast<stxlib::Byte>(text[written]) : stxlib::Byte{'\n'};
            ++written;
        }
    }
    return claim.publish(written);
}
```

A claimed ticket holds back later tickets while it is unpublished, so a
producer never waits between `claim` and `publish`. Publishing zero bytes
abandons a claim and keeps the order.

## Closing a stream

`close(stream, CloseMode)` is sticky and reaches the waiter as a mask bit.
`flush` writes the published tickets while the peer takes them, then
closes; `discard` closes at once. The slot then owes debts: lanes still
claimed, grants not retired and, on Windows, operations still lent to the
kernel. `CancelIoEx` cancels them, and a write that had already finished
still delivers its packet. The slot stays reserved while any debt is open;
paying the last one advances its generation and frees it. A packet whose generation does
not match the slot's is counted as stale and never applied, so a late
result cannot reach the connection that reuses the slot.

## Present limits

- Windows has no TCP listening and no platform has TCP `connect`: TCP
  sockets are adopted with `Loop::adopt`. Local endpoints are AF_UNIX on
  POSIX and named pipes on Windows, open to the same user's processes only.
- The loop has no deadlines. Hang detection reads `Loop::progress()` and
  `stream_progress()` from outside the loop.
- Synchronous Windows handles, terminals and files enter through
  `BlockingEdge`, one thread per direction.

## See also

- [Built on STXlib](built-on-stxlib.md)
- [GUI.Forms window loop](the-window-loop.md)
- [MCP in desktop applications](mcp.md)
