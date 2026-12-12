# High-bandwidth sockets

High-bandwidth sockets make it practical to distribute computation.
A program can put its renderer, data acquisition, storage, instrumentation
or computational engine in another process, or on another machine, without
the cost of communicating between them dictating the architecture of the
program.

Consider a software-defined radio. The radio samples continuously, a
processor transforms the samples, and a graphical application displays
the spectrum. These have good reasons to run independently. How much
freedom you have to separate them depends substantially on how cheaply
you can move data between them.

There is also an important relationship between bandwidth and latency.
A transport capable of sustaining ten times the application’s ordinary
demand can absorb a burst of activity and return to idle quickly. A
transport operating near saturation accumulates work. Even small,
interactive requests can suffer from that accumulation.

## Readiness and completion

**Linux’s `epoll` reports readiness.** You ask the operating system which
sockets can make progress, then perform the transfers yourself.

**Windows I/O completion ports (IOCP) report completion.** You submit
operations, and the operating system tells you when they have finished.

Both have attractive properties. Readiness gives the application
considerable freedom over memory ownership and scheduling. Completion
lets the operating system carry out outstanding work without the
application repeatedly attending to it.

The difficulty with Linux’s edge-triggered [`epoll`](https://man7.org/linux/man-pages/man7/epoll.7.html)
becomes particularly interesting under sustained traffic. A socket
announces that data has arrived. If you read everything until the call
returns `EAGAIN`, a sufficiently busy socket can monopolize the thread.
If you stop early and go back to sleep, the socket might never announce
the remaining data.

## The STXlib hybrid

STXlib combines readiness and completion in a single I/O loop. The loop
can remember that a socket is ready, leave an operation in progress with
the operating system, and resume work when the application itself makes
room for more data.

The operating system contributes information to a set of bitmasks.
So do the application’s producers and consumers. A producer publishing a
message, a consumer releasing storage, a socket becoming readable and an
outstanding Windows operation completing can all make a stream eligible
for service. Each stream occupies the same bit position in every mask.

The I/O thread evaluates those masks together and serves the resulting
set of streams in rotation. A busy receiver gets approximately one
window’s worth of work per pass. If the thread stops there, it keeps
the stream’s readable bit set. The other streams get their turns, and
the thread already knows whether it has reason to remain awake.

![Linux readiness, Windows completions and application activity feed the same stream scheduler. A receiver that uses its turn keeps its readable bit for the next pass. A consumer returning storage and a producer publishing data can each start another pass without a new socket event. In the receive window the display holds block 1 while block 3 arrives. The send operation gathers X₁ and X₂ from separate lanes before sending Y.](diagrams/hybrid-io.svg)

Follow a continuous stream of radio samples through the receive path.
If the receiver uses its turn while data is still arriving, the loop
can service a tuning command on another socket and come back to the
samples without waiting for another event from Linux. If the display
still holds all the receive storage, the loop pauses that stream.
Releasing the samples can make it runnable again.

On Windows, STXlib uses completion to obtain readiness. When a TCP
socket has no more data to offer, the thread submits a zero-byte
receive. Its completion tells the thread to try the socket again
without having committed a receive buffer to the kernel. The thread
can then read directly into its own window. A write that cannot finish
immediately can continue asynchronously. Windows retains the outstanding
range until the operation completes.

## Who owns the bytes?

Each direction has a producer advancing one end of a window and a
consumer advancing the other. On receive, the I/O thread adds bytes at
the tail. The application can work with a view of those bytes in place
or keep a portion of the window for another thread. Returning that
portion, called a *grant*, lets the head advance.

On send, several application threads can prepare messages concurrently.
Each claims space in a fixed set of buffers called *lanes*, encodes
directly into that space and publishes its message. The I/O thread
gathers the lanes in ticket order and can send several in one system
call. If a whole message will not fit, the producer gets
`SendResult::would_block` and keeps ownership of the message.

In the figure, the two pieces of message X occupy separate lanes.
The thread passes their addresses to `writev` or `WSASend` in sequence,
followed by the address of Y. It can put the bytes in the right order
without first copying them into a contiguous buffer.

A successful Linux write and a completed Windows write advance the
same end of the send window. The rest of the system can be indifferent
to which mechanism accomplished the transfer.

## Closing a connection

Ownership also matters when a connection closes. Linux’s `epoll` has
had vulnerabilities involving [circular registrations](https://ubuntu.com/security/CVE-2012-3375)
and [the lifetime of a file during a poll](https://nvd.nist.gov/vuln/detail/CVE-2024-38580).
STXlib registers each socket once and removes the registration before
closing the descriptor. On Windows, a write may already have finished when the
request to cancel it arrives. Windows still owes the loop a result.
The loop reserves the old connection’s slot until every operation has
reported back. A new connection can then reuse that slot safely.
A late result can never be mistaken for a write on the new connection.

See [STXlib’s send lanes and receive windows](built-on-stxlib.md),
[the window loop](the-window-loop.md), [MCP in desktop applications](mcp.md)
and the [stream interface](https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/include/stxlib/io.hpp).
