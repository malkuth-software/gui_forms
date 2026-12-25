(presentation-shim)=
# GUI.Forms presentation shim

The GUI.Forms presentation shim (`PresentationShim`) is the one contract through which a
host puts a frame on the screen. A host gives it the complete raster, the damage and the
scrolls of each frame; the shim decides what to write, where, and on which path, and
records every step in a trace that has one order on every host. This page is the contract
a host backend implements. What a program sees is in
[GUI.Forms presentation](presentation.md).

## The two paths

A host implements one or both of two interfaces:

- `PresentationCopyPath`: `copy(source, rects)` copies rectangles of the frame to the
  window; `scroll(plan)` moves pixels the window already shows, where `scrolls()` says it
  can.
- `PresentationDirectPath`: `acquire(extent)` grants a CPU-writable buffer or refuses;
  `present(damage)` hands the written buffer to the window system with what changed on
  screen; `release()` gives every buffer back and stops showing them.

The macOS, Linux X11 and Windows hosts implement the copy path only. GUI.Forms' own window
manager implements the direct path over its host's surface, and is the reference: its
traces define the behavior a platform's trace is compared against. The window manager has
no copy path: a surface it cannot acquire composes nothing, and the frame's damage waits
for a later turn ([GUI.Forms' window manager](the-window-manager.md#one-frame-in-flight)).

## A frame

For each frame the host passes a `PresentFrame`: the raster, the damage, and the scrolls
that moved the raster's pixels. The shim then:

1. acquires a direct buffer, when the direct path is usable;
2. scrolls: moves the pixels already presented, where it can;
3. writes the damage into the buffer;
4. presents with the damage that changed on screen, whatever the buffer's age;
5. releases the buffers when it falls back, so that the copy path's pixels show.

A direct buffer reports its age: 1 when it holds the frame presented last, n when it was
presented n presents ago, 0 when its contents are unknown. `PresentDamageHistory` keeps the
damage of the last 4 frames, and the shim writes exactly what the buffer is missing: the
frame's damage for age 1, that plus the damage of the frames since for an older buffer,
and the whole frame for age 0 or an age older than the history.

Without a usable direct path, the shim scrolls, copies the damage on the copy path and
reports.

## Refusal, loss and the fallback

A direct path may refuse a buffer (`DirectRefusal`) or lose its buffers, at a present or
between frames (`notify_lost`). On a host with a copy path, the frame is presented on it at
once, with the same pixels. After the direct path has shown anything, the copy path writes
the whole frame, so nothing the direct path showed survives. GUI.Forms' window manager,
which has no copy path, composes the frame on a later turn instead; the table below is the
rule for a host with both paths.

| Refusal or event | This frame | Later frames |
|---|---|---|
| `unsupported` (a remote display, an unwritable visual, no facility) | copy | copy for the window's life |
| `extent` (the size is declined) | copy | copy until the size changes, then direct again |
| `resources`, `busy` | copy | copy for 120 frames, then direct again |
| lost (at a present, while acquiring, or between frames) | copy, whole frame | copy for 120 frames, then direct again; after 3 losses in a row, copy for the window's life |
| a failed direct present | copy, whole frame | copy for 120 frames, then direct again |

While the window system still reads a present (`pending`, ended by `notify_released`), the
shim writes nothing and the host keeps its damage. An `inactive` or `failed` outcome also
leaves the damage with the host, which presents it again.

## Host scroll

A scroll's arithmetic is `plan_present_scroll`: the area clipped to the buffer, the source
and destination of the moved pixels, and at most two exposed bands, a full-width band on
the side the rows left and, beside it, one on the side the columns left. The destination
and the bands partition the area. An offset as large as the area moves nothing and exposes
all of it.

Pixels are moved only while the window shows exactly the frame before:

- on the copy path, after a presented copy on the same path, until the host reports that
  the window's contents were lost (`notify_copy_contents_lost`, an expose without backing
  store);
- on the direct path, inside a buffer of age 1. In an older buffer the scroll's area is
  written from the frame instead, which costs what a copy costs, and the window system is
  told the whole area changed.

Otherwise the scroll is refused, and its area joins the damage.

## Trace order

`PresentTrace` records every step in a fixed ring of 256 records, off until enabled. Every
path's trace follows one order per frame:

```text
frame       := [resume] [direct | refused] [copy] [between]
direct      := acquire scroll-step* damage present
               [lost [release] fallback copy]   after a lost outcome
               [fallback copy]                  may follow a failed one
refused     := refuse [release] [fallback copy]
copy        := scroll-step* damage present
scroll-step := scroll | scroll_refused
between     := lost | release | released_by_host
```

`check_present_trace` checks a trace against this order. `present_traces_equivalent`
compares two traces of one scenario: the same steps, outcomes and refusals. Buffer ages and
rectangle counts may differ, because platforms keep different numbers of buffers and merge
damage differently.

## One execution context

A shim, its paths and its trace belong to the thread that paints the window, the host's UI
thread, and every call is made there. The window system's loss and release notices arrive
in the host's event loop and are forwarded from there. Nothing in the shim is synchronized,
because nothing in it is shared. The frame is borrowed for one call; a direct buffer is
borrowed from acquire to present.

## Rules for a direct path

- **A direct path writes CPU pixels.** It writes into a buffer it is given and never
  obtains or presents a buffer through a graphics API.
- **A direct path never waits for a buffer.** "No buffer ready" is a `busy` refusal for
  that frame, never a block on the UI thread. Where the host has a copy path, the frame is
  presented on it at once with the same pixels, and the shim's pause follows; the window
  manager, which has none, composes the frame on a later turn.
- **A direct path claims only the contents it knows.** A buffer's age is what the path can
  prove of its contents. An age older than the history kept counts as unknown, and age 0
  writes the whole frame from the raster.

## What a host backend provides

- a copy path: its present, taking device rectangles of the frame and reporting
  `presented`, `inactive` or `failed`, and, if the window system can move its own pixels,
  `scroll`;
- a direct path only where it is verified on the platform: buffers presented by the window
  system, each writable by the CPU between acquire and present, with an age it can prove; a
  refusal named by kind; a loss detected at present or reported between frames; and a
  `release` that makes the copy path's pixels visible again;
- the capability bits for what it implements, and no others.

The Windows backend's copy path is its DIB present. With `GUI_FORMS_PRESENT=scroll` it
presents every frame through the shim and reports `host_scroll`, moving pixels with
`ScrollWindowEx` and repainting only the exposed band. It reports no `direct_buffers`.
Without host scroll it presents without the shim.

## Where it lives

- {src}`src/core/host/presentation/presentation_shim.hpp`: `PresentationShim`, the two path
  interfaces, the retry constants.
- {src}`src/core/host/presentation/presentation_geometry.hpp`: `PresentDamageHistory` and
  the scroll plan.
- {src}`src/core/host/presentation/presentation_trace.hpp`: `PresentTrace`,
  `DirectRefusal` and the trace checks.
- {src}`src/host/surface/`: GUI.Forms' own window manager, the reference.

## See also

- [GUI.Forms presentation](presentation.md)
- [GUI.Forms host capabilities](hosts-and-capabilities.md)
