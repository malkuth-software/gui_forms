The child program's end of GUI.Forms hosted content: it receives frame slots and input from the parent window and publishes frames back.

A GUI.Forms application can show a separate program inside a
`ContentSurface` (`ContentSurface::start_hosted_content`). That program
links the small client library `gui_forms_hosted_client` (macOS, Linux,
Windows), which holds the protocol and nothing of the interface, and calls
`HostedClient::connect`. It then loops: `pump` handles the parent's
messages, `acquire_slot` gives a shared-memory slot to draw into, `publish`
sends it, and `take_input` reads the keys, text, pointer and focus changes
the parent forwarded. The boundary protects the application, not the
system: a program that crashes ends its own process, one that hangs leaves
the interface responsive with its last frame marked stale, and everything it
sends is validated before use. Windows Forms has no counterpart; embedding
another process's window there takes `SetParent` and shares its input and
crash domain.

Properties
----------
slot_count
    The number of frame slots in the shared region: 2, so the program draws
    one while the parent copies the other.
slot_bytes
    The size of each slot in bytes (32 MiB by default, a 4096 by 2048
    frame).
stop_requested
    Whether the parent has asked the program to stop. The program should
    release everything and exit; the parent ends the process after its
    grace.
connected
    Whether the channel to the parent is open.

Methods
-------
heartbeat
    Tells the parent the program is alive but has nothing new to show. The
    surface's watchdog counts frames and heartbeats; a program that sends
    neither within its timeout is shown as stale. Returns false when the
    channel is closed.
publish_semantics
    Sends the content's accessibility name, text and description
    (`ContentSemantics`), which the surface publishes for assistive
    technology. Returns false when the channel is closed.

See Also
--------
ContentSurface : The control that shows content and starts hosted programs.
HostedClientInput : One input event the parent forwarded.

Notes
-----
One thread uses a client. The channel runs on an I/O loop of the client's
own: a send waits only while the parent is slow to read, and the parent
ends that wait by reading, closing the channel or ending the program. The
destructor flushes what was sent before it closes.

Frames are premultiplied BGRA rows in a slot the parent has released,
described by a `HostedFrameRecord` (slot, size, opacity, row bytes,
damage). A program that writes a slot it was not given back only tears its
own picture. The client is declared in
`gui_forms/content/hosted/hosted_client.hpp`, which the umbrella header
does not include.
