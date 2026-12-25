(the-window-manager)=
# GUI.Forms' window manager

GUI.Forms has its own window manager for hosts that offer one surface and no window
manager of their own: the browser host ([Running in a browser](running-in-a-browser.md)),
the framebuffer host ([Running on a framebuffer](running-on-a-framebuffer.md)) and the
Haiku host. Each host runs the manager over its own surface. A program is the same
GUI.Forms program a desktop host runs. Where Windows Forms leaves frames,
stacking and the screen to the system's window manager and DWM, here GUI.Forms draws the
frames, keeps the stacking and composes every window into the host's surface on the CPU.

## What a host supplies

{src}`src/host/surface/manager/surface_host.hpp` is the whole contract:
- one surface, premultiplied BGRA8, that the manager writes (`acquire_surface`). The
  pixels keep what the manager wrote while the size holds. A host may refuse a surface;
  the manager then composes nothing and tries again on the next turn;
- `present(rects, moves)`: show the surface last acquired, first its moves in order, then
  the damaged device rectangles. A move (`SurfaceMove`) is a source rectangle and an
  offset: pixels the manager already moved in the surface for a window's scroll copy. A
  host that keeps what it shows moves that the same way; a host that cannot copies each
  move's destination as one more rectangle;
- an input queue of portable records ({src}`src/host/surface/input/surface_input.hpp`);
- `presentation_policy()`: whether host scroll is on, so that compose produces moves;
- small services: a title, a cursor (or none: the manager then draws one), pointer
  capture, clipboard writes, the text-input caret, full screen, addresses (`open_url`),
  and its own file, folder and color dialogs if it has them.

`present` answers with one of four outcomes (`SurfacePresentResult`):

| Outcome | Meaning | What the manager does |
|---|---|---|
| `presented` | the host has the pixels | clears the damage and acknowledges the drawn windows' receipts in the same turn |
| `pending` | the host reads the surface later | writes no pixel of the surface and draws no window before a `presented` record; acknowledges at that record |
| `inactive` | another surface holds the screen | keeps the damage; an activation record composes everything again |
| `failed` | nothing was shown | keeps the damage, adds back the areas moved in place, and composes again on a later turn |

The manager does the rest.

## The turn

Each turn of `Runtime::step`:
1. waits for the earliest window wake, first-show ceiling, touch hold or capsule frame,
   or for a record; it does not wait while it has compose work and the surface can take
   a frame;
2. runs the queued show, hide, close and full-screen requests, then handles the host's
   records one at a time, so that a nested loop (a modal window, a dialog) begun under
   one record continues with the records behind it, in order;
3. collects every window: posted work, what is due, the title strip, the live frames,
   the damage and the scroll copies;
4. draws each window that is shown and has damage, while the surface can take a frame;
5. composes the damage into the surface and presents it, with host scroll's moves;
6. acknowledges each drawn window's receipt when present returned `presented`, or when
   the compose handed the host nothing; after `pending`, the turn that handles the
   `presented` record acknowledges it.

Display frames are asked of the host as [the window loop](the-window-loop.md) says for
the display tick.

## One frame in flight

The surface can take a frame when no present is pending and the surface is on screen
(`Runtime::surface_free`). Only then does a window draw, as a native host draws in its
window system's paint callback (`WM_PAINT`, `drawRect:`) and not at every change. The
windows' wakes are armed whether or not a present is pending: a timer fires between
draws, and its damage, the window's scroll copies and its live frames' areas wait for the
next draw. The turn that takes the host's `presented` record draws once over all of it
and composes in the same turn.

A draw's paint receipt is held, and acknowledged once the host has taken the surface the
draw is composed into. A `failed` or `inactive` present keeps the held receipt, and a
later draw supersedes it. Activation 0 (the surface given up, a lost browser context)
drops the held receipts and waits for no present. A receipt the window refuses, because the surface changed after the
draw, gives what it painted back to the window's damage.

The manager's presentation shim has no copy path: the surface is its direct path only.
The shim's rule that a busy direct path presents on the copy path at once
([GUI.Forms presentation shim](presentation-shim.md#rules-for-a-direct-path)) does not
apply. A refused surface composes nothing, and the damage and the scroll copies' clips
wait for the next turn. On the browser, damage made while a present is pending reaches the
page one round trip later, at the turn of the `presented` record.

## The first show

When a window is shown, the manager damages it whole and arms its `FirstFrameShowGate`
at 300 ms. The manager composes the window's layer from the turn its raster holds the
first frame; until then it composes what lies beneath the layer. The window is shown (it takes the focus and activation, unless it is a popup
that does not take focus) at the acknowledgement of the present that carried that frame.
- When the ceiling passes first, the whole window is damaged for that turn's draw; the
  frame shows at its acknowledgement, logged as `gui-forms-host=first-frame-slow` with
  `host:surface`.
- When that turn yields no frame (the paint failed, or the surface could not take one),
  the layer is shown with its backdrop and the window with it, logged as
  `gui-forms-host=first-frame-failed`.
- A first frame whose present is dropped stays owed: the window is shown at the next
  acknowledgement.

The ceiling is fixed at 300 ms: `SurfaceHostOptions` carries none, and the manager does
not read `ApplicationWindowOptions::first_frame_show_ceiling`. The other hosts' first show
is in [GUI.Forms presentation](presentation.md).

## The hosts

| Host | Present | Moves | Host scroll |
|---|---|---|---|
| Browser | fills the present record; the page shows it on its next animation frame; returns `pending` | applied by the page to what it shows | always on |
| Framebuffer | STXlib's surface present of the rectangles, clipped to the surface, or their bounds past its room; returns `presented`, `inactive` (a virtual terminal switch) or `failed` | none: each move's destination is copied as one more rectangle, so host scroll saves the window's paint but not the copy | `GUI_FORMS_PRESENT` |
| Haiku | the first present shows the `BWindow`; later ones draw each rectangle from the bitmap (`DrawBitmapAsync`); returns `presented`, or `failed` when the window does not lock | `BView::CopyBits` for each move, before the rectangles | `GUI_FORMS_PRESENT` |

The framebuffer host gives the primary window a frame (`SurfaceHostStart::primary_framed`),
as nothing surrounds its surface. In the browser the primary window fills the canvas.

## What the manager does

- **Layers** ({src}`src/host/surface/desk/surface_desk.hpp`). Every window of the run is
  a layer:
  - the primary window fills the surface, unless the host asks for it to have a frame;
  - owned, tool and floating windows have a frame;
  - popups, menus and tooltips are placed as the program puts them.
- **Frames.** A title bar with the window controls, an edge, and invisible resize grips
  on the edges and corners. Windows move by dragging the title bar; a double click on it
  maximizes or restores.
- **States.** Normal, minimized, maximized, and tiled to the surface's left or right
  half. A minimized window, and the windows it owns, leave the drawing; it shows as a tab
  along the bottom edge, and a click on the tab restores it.
- **Focus and stacking.** The active window, raising with owned windows, and modal
  blocking of every window a modal one does not own.
- **The frame theme** (`SurfaceFrameTheme`): the title bar's thickness, an edge or none,
  where the invisible grips sit outside and inside the frame, the window controls' width
  and end, and the colors. A window may also have no title bar at all, when its program
  draws its window controls into its own content.
- **Compositing** ({src}`src/host/surface/compose/surface_compose.hpp`). Each window
  paints into its own CPU raster. The manager composes on the CPU, back to front: each
  frame's edge, the title strip (a small GUI.Forms window, `FrameChrome`), the client
  raster, the tabs and the drawn cursor.
- **Only damage is composed:**
  - a window's painted rectangles;
  - a layer's frame before and after a move, resize, restack or restyle;
  - the cursor's place before and after it moves;
  - with host scroll on, the exposed bands of a window's scroll copies. A copy moves the
    surface's pixels, and becomes a move for the host, only when the window's layer is
    opaque and holds the copy, the copy lies inside the surface, and no later layer and
    no other damage crosses it. Once one copy of a window cannot move, its later copies
    are composed as damage too.

  Nothing is composed while nothing changed.

## The window capsule

The window capsule is the default window controls; the classic boxes stay available
through the theme (`SurfaceFrameTheme::window_controls`). It is one control in three
sections, worked by gestures (`gui_forms/controls/window_capsule.hpp`):
- **Left half.** A double click maximizes or restores. Dragged down far enough, it
  minimizes.
- **Question mark.** A click opens the help; hovering it shows the window's title. The
  help is a call point (`SurfaceCapsuleHelpTarget`); without a target, the capsule's own
  help shows in a message box.
- **Right half.** A drag moves the window live. Released at the left or right edge, the
  window takes that half of the surface; released in the middle, it floats. A tinted
  preview shows the half while armed.
- **Close.** Three clicks: one half, then the other (the capsule becomes one X, turning
  from green to red), then the X.

Every action has a keyboard path: Alt+Space, then the arrows, Enter and Escape. The
colors and the spring-back animate; with reduced motion they change at once.

`WindowCapsule` is a public, registered control with its own anatomy and theme parts.
The manager shows one, not interactive, in each title strip and runs the gesture
(`WindowCapsuleGesture`) in surface coordinates. A program without a title bar puts an
interactive one in a corner of its own content and carries out its `requested` commands
on its window.

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms' window manager |
|---|---|---|
| Frames and title bars | drawn by the system (non-client area, `WM_NCPAINT`) | drawn by the manager (`FrameChrome`, `SurfaceFrameTheme`) |
| Repaint after damage | `Invalidate`, then `WM_PAINT` | damage, then a draw in a turn where `Runtime::surface_free` holds |
| Combine the windows on screen | DWM | the manager's CPU compose into the host's surface |
| Scroll without repainting | `ScrollWindowEx` | a scroll copy, moved in the surface and passed to the host as a move |

## Where it lives

- {src}`src/host/surface/manager/surface_manager.cpp`: the turn (`Runtime::step`), the
  windows (`NativeWindow`), compositing and the presented and activation records.
- {src}`src/host/surface/manager/surface_host.hpp`: the host contract.
- {src}`src/host/surface/desk/surface_desk.hpp`: layers, states, focus and stacking.
- {src}`src/host/surface/compose/surface_compose.hpp`: the compose kernel and
  `SurfaceMove`.
- The hosts: {src}`src/surface/web/application/web_host.cpp`,
  {src}`src/host/framebuffer/framebuffer_host.cpp` and
  {src}`src/host/haiku/haiku_host.cpp`.
- Tests: `tests/surface_desk_tests.cpp` (layers, states, focus and stacking, the input
  queue and rules, the compose kernel, device rectangles and cursor sprites),
  `tests/surface_window_manager_tests.cpp` (the whole manager on a test host) and
  `tests/window_capsule_tests.cpp` (the capsule's gestures, headless), in
  gui_forms_tests.

## See also

- [GUI.Forms window loop](the-window-loop.md)
- [GUI.Forms presentation shim](presentation-shim.md)
- [GUI.Forms host capabilities](hosts-and-capabilities.md)
- [GUI.Forms native hosts](native-hosts.md)
