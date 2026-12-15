# GUI.Forms mouse events and context requests

A control raises the Windows Forms mouse events under their Windows Forms names:
`MouseDown`, `Click`, `MouseClick`, `DoubleClick`, `MouseDoubleClick`,
`MouseUp`, `MouseMove`, `MouseWheel`, `MouseEnter`, `MouseHover`,
`MouseLeave` and `MouseCaptureChanged`. It also raises
`ContextMenuRequested`. The window raises every one of them on its UI thread
from the pointer events the host sends (`Window::dispatch_pointer`), so a test
drives them with no host attached.

GUI.Forms' core never counts clicks. Every press carries the click count the host
reported, and that count decides between a click and a double-click. The
[per-host table](#what-each-host-offers) lists what each platform reports and
what the Linux host emulates.

## Subscribing

Each event is an accessor on `Control` that returns a typed `Event`.
Subscribe to it as you would to any other event. An owning `Component` keeps
the connection, and disposing that component disconnects it.

| Accessor | Arguments | Windows Forms event |
|---|---|---|
| `mouse_down()` | `const MouseEventArgs&` | `MouseDown` |
| `mouse_up()` | `const MouseEventArgs&` | `MouseUp` |
| `mouse_move()` | `const MouseEventArgs&` | `MouseMove` |
| `mouse_wheel()` | `const MouseEventArgs&` | `MouseWheel` |
| `click()` | none | `Click` |
| `mouse_click()` | `const MouseEventArgs&` | `MouseClick` |
| `double_click()` | none | `DoubleClick` |
| `mouse_double_click()` | `const MouseEventArgs&` | `MouseDoubleClick` |
| `mouse_enter()`, `mouse_hover()`, `mouse_leave()` | none | `MouseEnter`, `MouseHover`, `MouseLeave` |
| `mouse_capture_changed()` | none | `MouseCaptureChanged` |
| `context_menu_requested()` | `ContextMenuRequest&` | none; see [Context requests](#context-requests) |

`MouseEventArgs` holds the same values as Windows Forms' `MouseEventArgs`, with
these fields:

- `button`: the button, or `none` for a move or wheel without one.
- `clicks`: the host's click count for the press. It is 2 for the second
  press of a double-click, and 0 for a move or a wheel. A release carries the
  count of the press it ends.
- `location`: the position in the control's own coordinates.
- `window_position`: the position in the window's coordinates.
- `wheel_delta`: in logical pixels, positive away from the user and to the
  right.
- `modifiers`: the modifier keys held.

A control that has no subscribers stores no event record. The record is made
the first time any of the accessors is called.

Buttons keep their own `clicked()` event. It is raised by the activation that
follows a primary-button `Click`, by `perform_click()`, and by the keyboard.
Subscribe to `clicked()` when you mean "the button was pressed", whatever
caused it. Subscribe to `click()` when you mean the mouse gesture.

## Order

The window raises the events in the order recorded per sequence in
{src}`manifests/abi/interaction_order.json`:
physical events first, then the derived events on the same control, then
the activation. Windows Forms raises `MouseUp` after the clicks. The tables
show what one control sees for each gesture, with a subscriber on every
event.

A single click with the primary button:

| Step | Events |
|---|---|
| press | `MouseDown` (clicks 1) |
| release over the same control | `MouseUp`, `Click`, `MouseClick`, the activation (`on_activate`, a button's `clicked`), `MouseCaptureChanged` |

A double-click on a control with `ControlStyles::standard_double_click`:

| Step | Events |
|---|---|
| first press and release | as a single click |
| second press (clicks 2) | `MouseDown` only |
| second release | `MouseUp`, `DoubleClick`, `MouseDoubleClick`, `MouseCaptureChanged` |

`DoubleClick` arrives on the second release, never on the press, and a
double-click is not an activation. A press whose count is higher than 2 (a
triple click on macOS or Linux) is also a double-click's press.

At `MouseUp` the button is already up and the capture released. A
`MouseUp` handler or `on_mouse_up` override that sets `suppress_click` (C# `OnMouseUp` setting
`e.suppress_click`) cancels the clicks and the activation; `handled` only
ends the route. When a handler disposes the control, opens a modal window,
layer or menu, or the capture is lost before the release, the rest of the
sequence is dropped.

Other gestures:

- **The release lands elsewhere.** A release that is no longer over the
  pressed control raises only `MouseUp` and `MouseCaptureChanged`. This also
  holds for the second press of a double-click. A press that wanders and comes
  back still clicks.
- **The secondary or middle button.** These buttons click as in Windows Forms:
  `MouseDown`, `MouseUp`, `Click`, `MouseClick`. No capture is taken and no
  activation follows.
- **A button.** `ButtonBase` raises `Click` for the primary button only
  (`clicks_primary_button_only`). It clears `standard_double_click`, so a fast
  second click on a button is a second `Click`.

`MouseEnter` comes before the first `MouseMove` over a control, and
`MouseLeave` comes when the pointer moves to another control or out of the
window. `MouseHover` is raised once per entry, after the pointer rests within
the hover rectangle for the hover time. `MouseCaptureChanged` goes to the
control that loses the capture, after its `MouseUp`.

A handler may close and destroy the window, as a dialog's OK button does.
The window then raises nothing more for that gesture.

## Control styles

Two styles decide the click events, as `ControlStyles.StandardClick` and
`StandardDoubleClick` do in Windows Forms. Set them with `set_style` and read them with
`has_style`.

| `standard_click` | `standard_double_click` | Single click | Second press of a double-click |
|---|---|---|---|
| on | on | `Click`, `MouseClick` | `DoubleClick`, `MouseDoubleClick` |
| on | off | `Click`, `MouseClick` | `Click`, `MouseClick` (clicks 2) |
| off | off | none: only `MouseDown` and `MouseUp` | none |

Without `standard_click` there is also no activation. `MouseDown`, `MouseUp`,
the movement events and the capture event do not depend on either style.

## Context requests

A context request asks the control for its context menu. It comes from the
host only (`HostContextRequestEvent`), and a test sends one with
`Window::dispatch_context_request(origin, position)`. It has an `origin`:

- **A pointer request** goes to the control under the position, or to the
  captured control if one exists.
- **A keyboard request** goes to the focused control. It has no pointer
  position. `location` is the control's own origin, so the control picks its
  anchor, such as its selection or its keyboard item.

The window offers the `ContextMenuRequest` to that control first, then to each
of its ancestors in turn. For each control it calls
`on_context_menu_requested` and then the `context_menu_requested()`
subscribers. The first one that sets `handled` stops the request. The call
returns whether any control handled it.

GUI.Forms' core has no key route of its own for context requests. A host whose
platform offers no keyboard request sends none.

## Touch and pen

A touch screen or a pen reaches controls as the same pointer, wheel, gesture
and context events as the mouse, decided by one set of rules every host
feeds ({src}`src/host/touch/touch_contact_rules.hpp`), so a control behaves the
same on every platform. Touch input is tested; touches and gestures are collected
through the surface root that holds the control, like every other input. No
shipped theme sizes its parts for touch.

| What the finger or pen does | What the window receives |
|---|---|
| A tap | The primary button pressed and released at the first point of contact (a click). A second tap within 500 ms and 48 units has a click count of 2 |
| A finger that moves past the slop on an axis its touch-action pans | A precise wheel (pixels, phases began, changed and ended) to the nearest control that scrolls that axis; no press is sent, so a pan that starts on a button never clicks it. Lifted while moving, it carries on as a fling |
| A finger that moves past the slop otherwise | The primary button pressed at the first point of contact, then moves: a drag. After a tap it is a double press (select, then drag) |
| A finger held still for 800 ms | The press-and-hold ring grows around it and completes. Lifted then, a pointer context request at the contact; moved after the ring completed, nothing more until it lifts |
| Two fingers moving together | A two-finger pan: a precise wheel to the control that pans, as for one finger |
| Two fingers spreading or turning, over a control that owns the pinch | A magnify gesture carrying scale, turn and the midpoint's travel in a window that asks for gestures, otherwise Ctrl+wheel lines (one line per 1.1 ratio of spread) |
| A pen's barrel button held as the tip touches | The secondary button, at once |
| A pen hovering | Moves with no button |

The press of a single contact waits until the contact moves, lifts or is
held, so a hold never leaves a pressed button behind, a tap never becomes a
drag and a pan never becomes a click. Each contact is its own pointer:
`pointer_id` has the contact's identity, and `pointer_source(pointer_id)`
tells mouse, touch and pen apart. A third finger, or a second finger after
the first has pressed, is ignored. Touch measures with fingertip distances
whatever the desktop's mouse settings say: a still finger may tremble 12
units (about 3 mm) before it drags or pans, and a double tap may land 48
units (about 13 mm) from the first. The records carry no pressure or
contact size.

### Touch-action

What a finger becomes over a control is declared on the control, as CSS
`touch-action` declares it on an element: `Control::set_touch_action`
with a `TouchAction` flag set. Windows Forms has no counterpart (touch
arrives as promoted mouse messages or `WM_GESTURE`); WPF's
`ManipulationMode` and `ScrollViewer.PanningMode` and WinUI's
`ManipulationModes` are the nearest, but there the handler negotiates per
event. In GUI.Forms nothing is negotiated per event and no handler is
asked: when the first contact goes down the window settles the set once
(`SurfaceRoot::settle_touch_action`), intersecting every declaration from
the control under the contact to the root, as a browser does, and the
touch rules read that result for the rest of the contact. A change to a
control's declaration applies from the next contact.

| `TouchAction` | A finger over the control |
|---|---|
| `automatic` (default) | Inherits what the ancestors allow |
| `none` | Drags as a mouse does; a second finger is ignored, so each contact reaches the control as its own pointer |
| `pan_x`, `pan_y` | A drag on that axis scrolls the nearest ancestor that scrolls it, instead of pressing |
| `pinch_zoom` | Two fingers pinch and turn; under a control that takes gestures, one finger grabs and moves its content |

A pinch belongs to the nearest control on the path that takes gestures
(it overrides `on_gesture` or subscribes to `gesture()`, which sets
`gesture_input`) and declares `pinch_zoom` itself. A control that allows
`pinch_zoom` without taking gestures only lets the pinch through to such an
owner around it. With no owner, two fingers pan. Under an owner, no control
above it pans for the contact: the page around a zoomable canvas stays put.

A control whose answer depends on its state overrides
`Control::touch_declaration(window_position)`, which returns what the
control allows, the axes it scrolls itself, where its scrolling stands, and
the travel to its nearest snap point. The stock controls declare:

| Control | Declaration |
|---|---|
| `TextBox` and the text box family, `DrawingSurface`, `RasterCanvas` | `none`: a finger selects text or draws |
| `NodeCanvas`, `Dial` | `pinch_zoom`: a finger drags nodes or turns the dial; two fingers zoom |
| `TrackBar`, `ScrollBar` | the axis across their orientation and `pinch_zoom`: a finger along the bar moves its value |
| `ValueBar` | `pan_y` and `pinch_zoom`: a finger scrubs sideways |
| `Rating` | `pan_y`: a finger drags along the row |
| `ScrollableControl` and the list, tree and grid families | the axes that can scroll now, as targets of a pan |

### Flings

A pan lifted while moving carries on as momentum. The release velocity is
the travel over the last 100 ms of the pan; below 120 units per second it
is a stop, and it is held to 8,000. The velocity then decays exponentially
with a time constant of 0.325 s (a fling at 2,000 units per second travels
about 650), as `WheelPhase::momentum` wheels to the control the pan latched,
on the window's display-paced frames. Every control that takes a
touchpad's momentum therefore takes a fling unchanged. The fling ends with
`momentum_ended` below 12 units per second, at the content's edge, or when
the target refuses the wheel. A new contact, a press or any other wheel
ends it at once, before that input goes on.

### Scroll snap

`scroll_snap` (`ScrollSnap`: `none`, `proximity`, `mandatory`), as CSS
`scroll-snap-type`, says where a precise scroll comes to rest: a touchpad's
or smooth mouse's pixels as well as a pan and its fling. It is a property of
`ScrollableControl` (so `ListBox` and `TreeView`), `ListView`,
`TreeListView` and `DataGridView`, `none` by default; a list's snap points
are its row boundaries. The decision is made once, at the scroll's rest:
the window asks the controls from the scroll's target to the root for their
travel to a snap point and glides the first that has one, landing in about
150 ms on the same frames. A touchpad's ended waits 50 ms for the momentum
that may follow it. A notched wheel always lands on a row and needs no
snap.

### The press-and-hold ring

A finger or pen tip held still shows a ring around the contact: a 72-unit
square on the window's overlay plane, drawn as a `ProgressRing`'s arc in
the theme's accent, never hit by the pointer and never focused. Nothing is
drawn for the first 15% of the hold, so a tap never flashes a ring. It
grows clockwise over the hold time, and lifting once it is whole is the
context request. Its growth is feedback on the hold, not ambient motion,
so reduced motion keeps it. The mouse never enters the touch rules and
never shows a ring.

Hosts: Windows reads `WM_POINTERDOWN`, `WM_POINTERUPDATE`, `WM_POINTERUP` and
`WM_POINTERCAPTURECHANGED` for touch and pen itself, so Windows does not
promote them to mouse messages, and turns off its own press-and-hold and
flicks for the window. A mouse message Windows still marks as promoted from
touch is dropped. The mouse and a precision touchpad keep their own paths.
The Linux X11 host selects XInput 2.2 touch events (`XI_TouchBegin`,
`XI_TouchUpdate`, `XI_TouchEnd`) on each window where the server and the
build have them, so the server does not turn a touch into pointer events
for the window; elsewhere a touch is the server's pointer emulation. There
is no Wayland host. macOS gives programs no touch screen input, so the
macOS host reads HID touch screens and pens itself through IOKit's HID
manager, without an exclusive claim of the device. GUI.Forms knows no
particular panel: any device whose report descriptor declares a Digitizers
Touch Screen or Pen collection is read by that descriptor, in hybrid or
parallel multi-finger mode, several devices at once. One source serves the
process: it opens once, when the first window that takes mouse input is
shown. Each finger is its own contact, routed to the window it landed on
until it lifts. Where the glass lies on the desktop is learned from the
system's own pointer: the mouse press macOS makes for the first finger is
paired with the report that caused it, and every later pair refreshes the
mapping, so rearranged displays are followed. The first finger waits a few
milliseconds at most for that press, and a press that comes before any
report waits as long for one, so the order of arrival does not matter; a
press no report explains is delivered as the mouse's, as its original
event, so drags and window moves start from it. Only a press on a touch
screen's mapped glass, or any press while a touch screen not yet mapped
has reported in the last second, waits; other presses go through at once. With three pairs not
on a line the mapping is a full affine fit, so a rotated, flipped or
mirrored panel lands right. Those mouse events, and the moves a hovering
pen causes, are consumed as mapping data and never reach the window as
mouse input. A trackpad is not a touch screen: its pinch, rotate,
smart zoom and two-finger scroll (with phases and momentum) arrive as
gestures and precise wheels.

## What each host offers

| | Windows | macOS | Linux (X11) | Headless |
|---|---|---|---|---|
| Click count | 2 from `WM_*BUTTONDBLCLK` (`CS_DBLCLKS`), otherwise 1; a third press counts 1 | `NSEvent.clickCount` (1, 2, 3 and more) | **emulated**: counted by the host from each press's time and position, against `Net/DoubleClickTime` and `Net/DoubleClickDistance` (2 pixels when the desktop offers none) | the count in the `PointerEvent` |
| Double-click time | `GetDoubleClickTime` | `NSEvent.doubleClickInterval` | XSETTINGS `Net/DoubleClickTime`, or the 400 ms default | 500 ms |
| `MouseHover` | the platform's `WM_MOUSEHOVER`, using its hover time and rectangle | the window's timer, 400 ms by default | the window's timer, 400 ms by default | the window's timer |
| Pointer context request | `WM_CONTEXTMENU`, after the right button's release; a touch or pen held still | `menuForEvent:` (the right button's press, or Control-click); a touch held still | **emulated**: the right button's press, reported after the press itself | `dispatch_context_request` |
| Keyboard context request | `WM_CONTEXTMENU` (Shift+F10, the Menu key) | the accessibility show-menu action only (VoiceOver VO+Shift+M) | **emulated**: the Menu key or Shift+F10, when no control handled the key | `dispatch_context_request` |

The X11 protocol has no click count and no context-menu event, so the Linux
host follows the desktop's conventions itself. Because of this, the moment of
a pointer context request differs: Windows sends it after the release, while
macOS and Linux send it on the press. A control that shows its menu from
`ContextMenuRequested`, rather than from `MouseUp`, behaves correctly on all
three. [Host input settings](host-input-settings.md#input-settings)
describes the settings records behind the table.

## The input state

`Window::interaction_snapshot()` returns a copy of the window's input state:

- the held keys and the modifiers;
- the pointer position, and whether the pointer is inside the window;
- which buttons are down;
- the host's last click count;
- the focused, captured, pressed and hovered controls;
- the hover timing.

The state is updated as each event arrives, before any control sees it, so a
handler reads the state as of the event it handles. `hovered_control()` and
`pressed_control()` return the controls themselves.

## Rules and the mouse events

A window's [rules](rules.md) can trigger on these events
(`trigger::mouse_down`, `trigger::click`, `trigger::context_menu_requested`
and the rest), and their conditions read the input state above
(`condition::hovering`, `condition::pressed` and others).

Rules on `MouseDown`, `MouseUp`, `Click`, `MouseClick`, `DoubleClick` and
`MouseDoubleClick` run before the control's own subscribers, whenever the
rules were added. A consuming rule keeps the event from those subscribers. A
consumed `Click` also keeps a button from activating. The other events
(`MouseUp` before a consumed `Click`, for example) are still raised. A
consuming `ContextMenuRequested` rule marks the request handled, so the
request reaches no ancestor.

## Example

{src}`examples/reference/mouse_events.cpp` builds a window with no host. It
subscribes an owning component to a button's mouse events and to a panel's
context request, then drives a click, a double-click and a keyboard context
request. It also adds a consuming rule and shows that the rule withholds the
click.

```cpp
class Journal final : public gf::Component {
public:
    Journal(gf::Button& ok, gf::Panel& surface) {
        gf::on(ok.mouse_down(), *this, &Journal::down);
        gf::on(ok.click(), *this, &Journal::clicked);
        gf::on(ok.mouse_up(), *this, &Journal::up);
        gf::on(surface.double_click(), *this, &Journal::doubled);
        gf::on(surface.context_menu_requested(), *this, &Journal::menu);
    }
    // ...
};
```
