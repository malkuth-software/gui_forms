An offscreen drawing target made by the window's renderer, with its own painter and pixels.

`SurfaceRoot::create_framebuffer` makes one for a logical size and a device
scale. It draws with the same renderer, fonts and drawing semantics as the
window, so offscreen content matches what the window shows. A framebuffer
is used for a sub-surface's content, for cached drawings and for anything a
program draws once and copies many times. Windows Forms draws offscreen with
a `Bitmap` and `Graphics.FromImage`; here the target belongs to the
window's renderer, and a renderer that cannot draw offscreen (the recording
and headless painters) returns null instead.

Methods
-------
begin
    Starts a drawing pass clipped to `damage`, in the framebuffer's
    logical units (the painter draws in logical units and the scale maps
    them to pixels), and makes the images of `images` available to the
    painter. Returns false, drawing nothing, when the images cannot be made
    available. The pixels outside `damage` keep their values, so a caller
    may restore cached pixels and draw only what changed.
end
    Ends the drawing pass. The pixels then hold what was drawn.
painter
    The painter that draws into the framebuffer between `begin` and `end`.
    It stays valid for the framebuffer's life.
pixels
    The pixels as a borrowed mutable span of `row_bytes` times `height`
    bytes, premultiplied sRGB BGRA8 (blue, green, red, alpha in memory
    order) on every host. The view is stamped by the framebuffer, so a use
    after the framebuffer is destroyed is reported by the sanitizer build.
row_bytes
    The bytes from one row to the next, at least four times `width`.
width
    The width in device pixels: the logical width times the scale, rounded
    up.
height
    The height in device pixels: the logical height times the scale,
    rounded up.

See Also
--------
Painter : The drawing commands a framebuffer's painter takes.
SurfaceRoot : Makes framebuffers with `create_framebuffer`.
SubSurface : A surface whose content a framebuffer draws on another thread.

Notes
-----
Threads: the framebuffer is made on the window's UI thread. One thread uses
it at a time: the thread that made it, or one thread it is handed to whole
(a sub-surface's thread), which then alone uses and destroys it.

Size: the Skia renderer refuses (returns null for) a size or scale that is
not finite and positive, and a framebuffer larger than 16,777,216 device
pixels.
