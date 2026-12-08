(surfaces)=
# GUI.Forms surfaces

"Surface" names several things in GUI.Forms. This page lists each, says
which family it belongs to, and links to the one page that documents it.
Windows Forms has one answer to every case here, a window handle; GUI.Forms
has none on controls, and no control is a native window.

## Two families

- **A separate stack.** A `SurfaceRoot`: one control tree with its own
  marks, settle, layout, paint and dispatcher. A `Window` is one. Input goes
  down into it; pixels come up out of it.
- **A buffered route to the screen.** A `LiveSurface`: a pool of pixel
  buffers between one producer thread and one window. No tree, no input, no
  callbacks.

A sub-surface is a member of the first family that delivers through the
second. A content surface is a boundary around foreign pixels that also
delivers through the second.

## Every form, and its home

| Form | What it is | Runs on | Home |
|---|---|---|---|
| `SurfaceRoot` | a control tree with its own marks, layout, paint and dispatcher | its root's thread | this page |
| `Window` | a top-level window's surface root, run by an application | the window's UI thread | [The application and its windows](application-and-windows.md) |
| `SubSurfaceHost`, `SubSurface` | a control whose region is drawn by a control tree on a thread of its own | its own thread | [GUI.Forms sub-surfaces](sub-surfaces.md) |
| `LiveSurface` | a buffer pool a producer writes and a window shows; pacing | the producer's thread | [GUI.Forms live surfaces and pacing](live-surfaces.md) |
| `ContentSurface`, hosted content, `ContentTextEditor` | a region whose pixels come from a program's own engine, in process or in its own process | a thread or a process | [Content surfaces](content-surfaces.md) |
| Overlay | a control subtree attached as a separate root of its owner's window, in the window's own pixels | the owner's thread | [Overlays, Popups and Splash](overlays-popups-and-splash.md) |
| Popup window | an owned, undecorated native window that asks for a decision | the owner's thread | [Overlays, Popups and Splash](overlays-popups-and-splash.md) |
| Splash window | an owned native window that takes no input: tooltips, the splashscreen | the owner's thread; tooltips are painted ahead on the run's Splash baker | [Overlays, Popups and Splash](overlays-popups-and-splash.md) |

Not surfaces, though the word is used for them: the window's **raster**
(the CPU pixel buffer a window paints into), the host's **presentation
buffer**, and `SurfaceMaterial`, the material of a themed part.

## SurfaceRoot

A `SurfaceRoot` holds one control tree and everything that tree needs to
reach pixels: its segment of marks and frame bits
([GUI.Forms marks and frame bits](marks-and-frame-bits.md)), layout, the
kept draw order and plan, its dispatcher and its overlays. Three things are
surface roots:

- a `Window`;
- a `SubSurface`, on a sub-surface's own thread;
- the small `Window` model a Popup or Splash window holds for its content,
  which shares its owner's theme, resources and keyboard keys.

`Window` and `SubSurface` run one GUI.Forms frame sequence, written once
([GUI.Forms painting and damage](painting-and-damage.md#the-frame)). A control never
needs to know which kind of root it lives in. It reaches its root with
`attached_surface_root()`; `attached_window()` is null inside a
sub-surface.

### Requests beyond a control

A control that wants something shown beyond itself asks its root, and the
root decides:

- `SurfaceRoot::request_tool_tip(owner, ToolTipRequest, answer)` carries the
  content as data (text, an optional semantic description, an anchor in the
  root's coordinates, a duration) and returns an ID. Answers
  (`SurfaceRequestOutcome`: shown, declined, closed, revoked or stale) are
  posted to the `SurfaceRequestAnswer` target through the root's
  dispatcher; `withdraw_tool_tip_request` takes the request back. One
  request is current per root; a newer one replaces it. A window's tooltip
  presenter shows it at once, as `show_tool_tip` does; a sub-surface
  forwards it to its parent.
- `SurfaceRoot::raise_alert(owner, AlertRequest, answer)` carries a message,
  a caption, the buttons, an icon and the default button, and returns at
  once. A window shows its alerts one at a time, in the order raised,
  through the host's message dialog; a sub-surface forwards each to its
  parent. The one answer is the chosen button
  (`SurfaceRequestOutcome::choice`), declined when there is no host or the
  host refuses, or revoked when `withdraw_alert` took it back, or its owner
  left the root, before it showed.

## One route for pixels made elsewhere

Every kind of surface whose pixels are made off the window's UI thread
publishes into a `LiveSurface`, and the window presents all of them by one
path:

| Kind | Who draws | Publishes through |
|---|---|---|
| raw producer | application code, on its own thread | a `LiveSurface` it creates |
| `SubSurfaceHost` | a GUI.Forms control tree on its own thread | a live surface its host owns |
| `ContentSurface` | a program's own engine, on a thread | a live surface its channel creates |
| hosted content | a program in its own process | frame slots into that same channel |

The figure below shows the four producers on the left, each writing whole
frames into one `LiveSurface`, and the window on the right reading the
newest frame at its present tick.

![Four producers (a raw producer, a sub-surface, a content surface and hosted content) each write whole frames into a LiveSurface of 2 to 8 buffers; the window's present tick reads the newest frame, places it, copies its rows into the window raster and repaints what is drawn above it; surface services carry size, scale, epoch and forwarded input back to the producers.](diagrams/unified-surface.svg)

So these hold for all four, and are documented once, in
[GUI.Forms live surfaces and pacing](live-surfaces.md): whole frames with a
damage rectangle, premultiplied sRGB BGRA8; inventory pacing by default,
display pacing where the program chooses it; sized in device pixels, so frames are copied and never scaled;
placed only while its control is shown, clipped by its ancestors'
viewports, with what is drawn above it repainted over a new frame in the
same tick; its control is not described again when a frame arrives.

## Per kind

| | raw `LiveSurface` | `SubSurfaceHost` | `ContentSurface` | hosted content |
|---|---|---|---|---|
| content | pixels | GUI.Forms controls | pixels | pixels |
| told what size to draw | by the program | a configuration with a content epoch | `request()` with a generation | size messages through `pump` |
| input | none | everything reaching the host, forwarded in order; unhandled keys return | GUI.Forms first; unhandled physical events forwarded | same, over its channel |
| theme and settings | none | its window's | none: content brings its own look | none |
| accessibility | none | snapshots stitched in as virtual children of the host | `publish_semantics` text | same |
| if it stalls | last frame stays | last frame stays; the window is unaffected | watchdog: `stale`, veil, caption | same; the process can be ended |
| stop | the program stops the producer | stop requested, pending invokes onto the parent revoked, then joined | stop token; abandoned after a grace | stop message, then a forced end |

The rows differ by who is inside. A sub-surface holds GUI.Forms' own
controls, so it gets its window's theme, ordered input and keys back, and
its stop follows GUI.Forms' wait rule: cancel before join, no timeout added
as a safety net. A content surface holds code GUI.Forms does not control,
which may never return, so it alone has a watchdog, a veil and abandonment.

## Choosing

| Need | Use | Thread |
|---|---|---|
| parts of a window move now and then | `AnimationTimer` in a retained control ([Animation and live content](animation-and-live-content.md)) | the window's UI thread |
| a region that changes continuously, built from controls; a heavy grid or editor | `SubSurfaceHost` | its own |
| pixels your code writes itself | `LiveSurface` | the producer's |
| pixels from an engine that may stall or crash | `ContentSurface`, or hosted content | a thread, or its own process |
| something shown beyond a control | overlay, Popup or Splash | the owner's |

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| a busy region that must not freeze a form | a second UI thread with its own top-level window, or a child `HWND` from another thread | a sub-surface: same window, same tree, own thread |
| host a renderer (DirectX, video) | a child `HWND`; nothing draws over it (airspace) | a live surface; controls draw over it, clip it and scroll it |
| isolate a component that may crash or hang | a separate process and a hosted window handle | hosted content: own process, watchdog, forced end |
| a drop-down that leaves the form | a top-level `ToolStripDropDown` window | a Popup window, or an overlay where none can open |
