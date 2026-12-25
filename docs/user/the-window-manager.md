(the-window-manager)=
# GUI.Forms' window manager

GUI.Forms has its own window manager for hosts that offer one surface and
no window manager of their own. It runs the browser host
([Running in a browser](running-in-a-browser.md)), the framebuffer host
([Running on a framebuffer](running-on-a-framebuffer.md)) and the Haiku host,
each through `run_surface_application(host, windows, options)`. A program
is the same GUI.Forms program a desktop host runs.

## What a host supplies

`src/host/surface/manager/surface_host.hpp` is the whole contract:
- one surface, premultiplied BGRA8, that the manager writes;
- a present call for its damaged device rectangles and, with host scroll
  on, the surface's moves, which a host that keeps what it shows applies
  first;
- an input queue of portable records (`src/host/surface/input/surface_input.hpp`);
- small services: a title, a cursor (or none: the manager then draws one),
  pointer capture, clipboard writes, the text-input caret, full screen, and
  its own file, folder and colour dialogs if it has them.

`run_surface_application` does the rest.

## The turn

Each turn of `Runtime::step` has a native host's shape:
1. it waits for the earliest window wake, touch hold, capsule frame or
   first-show ceiling, or a record, and handles the host's records;
2. it collects every window: posted work, what is due, the damage, the
   scroll copies and the live frames;
3. it draws the windows that have damage, but only while the surface can
   take a frame: no present is pending and the surface is on screen;
4. it composes the damage into the surface and presents it;
5. it acknowledges each drawn window's receipt once the host has taken
   the surface: when present returns `presented` (framebuffer, Haiku), or
   at the host's presented record (the browser).

A surface takes one frame at a time, and a window paints once for each
frame its surface takes. While a frame is in flight, a window's due work
still runs and its damage waits for the next draw.

## What the manager does

- **Layers** (`src/host/surface/desk/surface_desk.hpp`). Every window of
  the run is a layer:
  - the primary window fills the surface, unless the host asks for it to
    have a frame (`SurfaceHostStart::primary_framed`, which the
    framebuffer host sets);
  - owned, tool and floating windows have a frame;
  - popups, menus and tooltips are placed as the program puts them.
- **Frames.** A title bar with the window controls, an edge, and invisible
  resize grips on the edges and corners. Windows move by dragging the
  title bar; a double click on it maximises or restores.
- **States.** Normal, minimised, maximised, and tiled to the surface's left
  or right half. A minimised window, and the windows it owns, leave the
  drawing; it shows as a tab along the bottom edge, and a click on the tab
  restores it.
- **Focus and stacking.** The active window, raising with owned windows,
  and modal blocking of every window a modal one does not own.
- **The frame theme** (`SurfaceFrameTheme`):
  - the title bar's thickness;
  - an edge or none;
  - where the invisible grips sit, outside and inside the frame;
  - the window controls' width and end;
  - the colours.

  A window may also have no title bar at all, when its program draws its
  window controls into its own content.
- **Compositing** (`src/host/surface/compose/surface_compose.hpp`). Each
  window paints into its own CPU raster. The manager composes on the CPU,
  back to front:
  - each frame's edge;
  - the title strip (a small GUI.Forms window, `FrameChrome`);
  - the client raster;
  - the tabs;
  - the drawn cursor.
- **Only damage is composed:**
  - a window's painted rectangles;
  - the old and new frames of a moved, resized, restacked or restyled layer;
  - the cursor's old and new places;
  - with host scroll on, the surface's pixels moved for a window whose layer
    is opaque and uncovered over the scroll ([presentation](presentation.md)),
    handed to the host as moves.

  Nothing is composed while nothing changed. Display frames are asked of
  the host as [the window loop](the-window-loop.md) says for the display
  tick.

## The window capsule

The window capsule is the default window controls; the classic boxes stay
available through the theme (`SurfaceFrameTheme::window_controls`). It is
one control in three sections, worked by gestures
(`gui_forms/controls/window_capsule.hpp`):
- **Left half.** A double click maximises or restores. Dragged down far
  enough, it minimises.
- **Question mark.** A click opens the help; hovering it shows the window's
  title. The help is a call point (`SurfaceCapsuleHelpTarget`); without a
  target, the capsule's own help shows in a message box.
- **Right half.** A drag moves the window live. Released at the left or
  right edge, the window takes that half of the surface; released in the
  middle, it floats. A tinted preview shows the half while armed.
- **Close.** Three clicks: one half, then the other (the capsule becomes
  one X, turning from green to red), then the X.

Every action has a keyboard path: Alt+Space, then the arrows, Enter and
Escape. The colours and the spring-back animate; with reduced motion they
change at once.

`WindowCapsule` is a public, registered control with its own anatomy and
theme parts. The manager shows one, not interactive, in each title strip
and runs the gesture (`WindowCapsuleGesture`) in surface coordinates. A
program without a title bar puts an interactive one in a corner of its own
content and carries out its `requested` commands on its window.

## Where it lives

- {src}`src/host/surface/manager/surface_manager.cpp`: the turn
  (`Runtime::step`), the windows (`NativeWindow`) and compositing.
- {src}`src/host/surface/manager/surface_host.hpp`: the host contract.
- {src}`src/host/surface/desk/surface_desk.hpp`: layers, states, focus and
  stacking.
- {src}`src/host/surface/compose/surface_compose.hpp`: the compose kernel.
- Tests: `tests/surface_desk_tests.cpp` (the desk, the input queue and
  rules, the compose kernel, device rectangles and cursor sprites),
  `tests/surface_window_manager_tests.cpp` (the whole manager on a test
  host) and `tests/window_capsule_tests.cpp` (the capsule's gestures,
  headless), in gui_forms_tests.

## See also

- [GUI.Forms host capabilities](hosts-and-capabilities.md)
- [GUI.Forms native hosts](native-hosts.md)
