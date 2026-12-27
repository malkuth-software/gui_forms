A virtual Windows paint target for code that draws through GDI, whose frames a GUI.Forms control shows as a live surface.

Code ported from Windows Forms often paints with GDI into a window's device
context, as an owner-drawn control's `OnPaint` does with
`Graphics.GetHdc`. A `WindowsCompatibilityPaintEndpoint` gives such code a
target without an `HWND`: a memory device context over a 32-bit DIB, and a
compatibility handle that the compatibility shim understands as a window but
that is never a real window handle. What is drawn there is copied, with
alpha forced to 255, into an opaque `LiveSurface` that the bound control
presents. The C ABI exposes it as `GF_TABLE_WINDOWS_PAINT_ENDPOINT`, bound
to a custom control, which then shows the endpoint's frames instead of
calling its paint callback. It exists only in the Windows host.

Properties
----------
compatibility_handle
    The endpoint's virtual window handle: a tagged value that no window of
    the system recognizes as an `HWND`. 0 once released.
device_context
    The memory device context (`HDC` value) over the endpoint's pixels, for
    GDI calls. 0 once released.
live_surface
    The opaque live surface the endpoint publishes into, with display
    pacing (the newest frame wins). Null once released.
snapshot
    The endpoint's state as one line of text for diagnostics: live or
    retired, content and published revisions, publish requests, commits,
    coalesced requests and drops, the size epoch and size, and the counts
    of abandoned writes and mismatched write ends.

Methods
-------
acquire
    Makes an endpoint of `width` by `height` pixels (each at least 1) on the
    calling thread, which becomes its owner thread. Returns null when the
    live surface, the bitmap or a free compatibility handle cannot be made.
publish_device_context
    Publishes what was drawn into `device_context` now, on the calling
    thread. False when the device context is not this endpoint's or the
    surface refused the frame.
begin_device_context_write
    Starts one synchronous GDI write into `device_context`, holding off
    resizing, release and publication until `end_device_context_write` on
    the same thread. False for another device context or a released
    endpoint. A write begun again on the same thread without its end is
    counted as abandoned and taken over.
end_device_context_write
    Ends the write begun on this thread and, with `publish`, asks for the
    frame to be published. False when this thread began no write or the
    device context does not match; the write still ends.
configure
    Resizes the pixels (each side at least 1). The token and the handle
    stay. On the owner thread only; a refusal on either the bitmap or the
    surface changes nothing.
submit_bgra32_premultiplied
    Copies premultiplied BGRA pixels of exactly the endpoint's size,
    `row_bytes` apart (at least four times the width), into both the
    bitmap and the surface, and publishes them as a frame. False for a
    different size or rows that do not fit.
touch
    Marks the pixels changed and asks the shared publisher thread to
    publish them. Requests made while one is pending are coalesced into
    it. `explicit_boundary` ends the frame now rather than at the
    endpoint's next quiet point.
drain_now
    Publishes what the endpoint holds now, on the owner thread, taking any
    pending request.
release
    Ends the endpoint: the handle stops working, the publisher no longer
    reaches it, and the bitmap, device context and surface are freed.
    Released inside a write on the same thread, the write is closed as
    abandoned first. The destructor releases too.

See Also
--------
LiveSurface : A surface whose frames a producer publishes and a window presents.
ContentSurface : The control that shows content a program renders itself.

Notes
-----
Threads: `acquire`, `configure` and `drain_now` belong to the owner thread.
`touch`, `snapshot`, `submit_bgra32_premultiplied` and the device-context
members may run on any thread; a write ends on the thread that began it.
Publication from `touch` happens on one publisher thread shared by every
endpoint of the process, which stops with the last endpoint.

Every published pixel is opaque, so the presenter copies frames instead of
blending them; GDI does not keep the alpha byte.
