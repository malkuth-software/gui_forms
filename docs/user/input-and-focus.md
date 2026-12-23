# GUI.Forms input and focus

Input in GUI.Forms behaves the way a Windows Forms application expects: focus is
explicit, Tab order is authored, mnemonics and accept/cancel buttons work,
pointer capture is synchronous, and every decision the window makes is
counted. All of it is portable; the native host only translates platform
events into `PointerEvent`, `KeyEvent` and text, and the `Window` does the
rest. Tests drive the same entry points with no host attached.

## Entry points

| Call | Carries |
|---|---|
| `Window::dispatch_pointer(PointerEvent)` | pointer ID, position, button, wheel delta, modifiers |
| `Window::dispatch_key(KeyEvent)` | `PhysicalKey`, `Modifier` set, down/up |
| `Window::dispatch_text(...)` | committed UTF-8 text |
| `Window::dispatch_drag(...)` | typed drag payload and position; returns the negotiated effect |
| `Window::perform_semantic_action(stable_id, action, value)` | an accessibility or automation request by stable ID |

Pointer, key, text and semantic dispatch return a boolean. Drag dispatch
returns a `DragDispatchResult` with `handled`, `accepted_effect`, `deferred`
and `capacity_rejected` fields. Events that arrive while a paint
lease is held are queued and delivered after the lease releases; see
[Painting and damage](painting-and-damage.md#input-during-paint).

## Pointer routing

Hit testing walks children front to back (index zero is topmost), skipping
invisible controls, disabled controls and controls marked hit-transparent;
`get_child_at_point` exposes the same lookup with independent skip options.
A control can refine its own shape with `hit_test_local`. A pointer event
travels a route: the preview phase from the root to the hit control
(`on_pointer_preview`), the target phase on the hit control (the raisers
`on_mouse_down`, `on_mouse_move`, `on_mouse_wheel` and `on_mouse_up`), then
the bubble phase back to the root (`on_pointer_bubble`). Setting `handled`
ends the route. `on_mouse_enter` and `on_mouse_leave` follow the window's
hover tracking, not the route. `pressed` state is retained between down and
up.

### Target size and the hit partition

A click hits what is drawn. A mouse, touchpad, trackpad or pen press goes to
the topmost target painting the point, or to a part whose author declared a
`hit-expand`; nothing invisible is clickable. A pen is treated as a click by
one switch, `owned_band_applies`.

A touch is the reported point alone: the host says only that the press is a
touch (`pointer_source` of the event's pointer ID) and where it is; no
platform's contact size, shape or orientation is read. Every touch target
owns a padding around its box, `owned_hit_padding`: max(4, (24 − size) / 2)
per axis, never drawn. The candidates for a touch are the targets whose box
or padding covers the point, and the grown-size law, `touch_scorer`, picks
the one whose size grown out to the point is smallest, so a smaller part
wins shared padding against a larger one. `select_touch_target` applies it
to laid-out geometry. In the control tree a touch target is a control whose
`takes_touch_press` answers true (by default, a focusable one), and
`SurfaceRoot` keeps a touch index laid out with the tree.

`assign_hit_regions` lays out each target's padding, and the region the
selection assigns it, when the targets are laid out; `hit_region_at`
decides a press from them. Composite controls, PageStrip and RibbonGallery
apply it to their parts. A touch target meets the minimum when its assigned
region is 24 × 24, or a 24-unit circle on its centre touches no other
target's region (`hit_target_meets_minimum`); a click target meets WCAG
2.2's 2.5.8 on what is drawn (`click_target_meets_minimum`). The window
guidelines report both (`target_size`, `touch_target_size`).
[Touch and control size](touch-and-control-size.md) gives the law, the
figures and the size of every built-in part.

`Window::capture_pointer(control, pointer_id)` routes every later event for
that pointer to the control until release, regardless of position. Capture is
synchronous; a window holds one captured control/pointer-ID pair at a time.
Capturing another pair replaces it. `pointer_capture_changed` reports changes.
Disabling, hiding, detaching or entering initialization on the captured
control revokes capture and increments `capture_revocations`. On macOS the
host maps capture onto the native implicit drag sequence rather than a global
event tap.

Nonvisual providers observe pointer traffic without subclassing a target
through the tokenized `pointer_observed` event. That is how `ToolTip` knows
when to appear.

Every control also raises the Windows Forms mouse events (`MouseDown`,
`Click`, `MouseClick`, `DoubleClick`, `MouseUp`, `MouseHover` and the rest)
and context-menu requests. The host supplies the click count. See
[Mouse events and context requests](mouse-events.md) for their order, the
click styles and what each host offers.

## Keyboard routing

A key event travels the same three phases on the focused control and its
ancestors: the preview phase from the root (`on_key_preview`), the target
phase on the focused control (`on_key_down` or `on_key_up`), then the bubble
phase (`on_key_bubble`). A key nothing handled then reaches the window's
command layer: accelerator gestures
bound with `Command::bind_shortcut(window, KeyGesture)`, mnemonics, Tab
traversal, and the accept and cancel targets. Editors and open menus get
first refusal, so a text box keeps its arrow keys and a menu keeps Escape.

Mnemonics use the ampersand contract: `&File` names `F`, `&&` displays one
ampersand, and matching preserves Unicode identity with ASCII case folding.
`process_mnemonic` snapshots the eligible controls in stable tab order before
any callback runs, confines the search to the active focus scope, and cycles
duplicate winners after the previous match rather than always choosing the
first. `DialogKeySnapshot` reports attempts, handled commands, candidates,
collisions and completed cycles.

## Key events

Controls and windows raise key events in the Windows Forms shape:

- **On a control:** `preview_key_down`, `key_down`, `key_press` and
  `key_up`.
- **On a window:** `key_down`, `key_press` and `key_up`. These reach the
  window before the focused control, like Windows Forms' KeyPreview
  (always on for a subscriber). A handler that sets `handled` keeps the key
  or its text from the control.
- **`key_state_changed`:** the window's raw press and release of each
  physical key, raised once (no auto-repeats) before anything can consume
  the key. It includes the releases the window makes when it loses
  activation. `Window::is_key_down(physical_key)` says whether a key is
  down.

`KeyEventArgs` carries:
- `key_code`, the Windows Forms `Keys` code;
- `physical_key` and `scan_code`;
- the modifiers;
- `repeat`;
- `released_by_deactivation`;
- `handled` and `suppress_key_press`.

`PreviewKeyDownEventArgs::is_input_key` claims a navigation key for the
control. `KeyPressEventArgs` carries committed text only: input-method
marked text passes untouched, and `suppress_key_press` drops a key's text.

A key travels in this order:
1. `key_state_changed`;
2. key rules;
3. `preview_key_down`;
4. accelerators (ProcessCmdKey);
5. the window's `key_down`;
6. the controls' preview route, the focused control's `key_down` (or
   `key_up`), then the bubble to its ancestors;
7. `key_press` with the committed text, on the window and then the focused
   control, unless a `key_down` handler set `suppress_key_press`;
8. for a key nothing handled: accelerators, then dialog keys and Tab
   traversal (ProcessDialogKey), unless the control claimed the key as an
   input key.

A handler that sets `handled` ends the key's route at its step. Every
handler runs on the UI thread, and a handler may close the window, which
ends the key's route. In the C ABI, `windows.key_state` reads a key's state,
and the key interactions and their payloads are in the schema.

## Overriding the raisers

A derived control can override the raisers, as a Windows Forms control
overrides `OnClick`, `OnMouseDown` or `OnKeyDown`. `Control` declares them
as protected virtual functions:

- **Mouse:** `on_mouse_down`, `on_mouse_up`, `on_mouse_move`,
  `on_mouse_wheel`, `on_mouse_enter`, `on_mouse_hover`, `on_mouse_leave`,
  `on_mouse_capture_changed`, `on_click`, `on_double_click`,
  `on_mouse_click` and `on_mouse_double_click`.
- **Keys:** `on_preview_key_down`, `on_key_down`, `on_key_press` and
  `on_key_up`.
- **Focus:** `on_enter`, `on_got_focus`, `on_lost_focus`, `on_leave`,
  `on_validating` and `on_validated`.
- **Others:** `on_drag_enter`, `on_drag_over`, `on_drag_drop`,
  `on_drag_leave`, `on_layout`, `on_paint_background` and
  `on_change_ui_cues`. These raise no event; they are points to
  override.

The window calls each raiser on the UI thread at a fixed point of the
event's dispatch, whether or not anything subscribes. The base raises the
event to its subscribers. An override places its code before or after the
base call, and an override that does not call the base keeps the event from
its subscribers. `on_mouse_hover` is the one raiser not always called: the
window arms its hover timer only for a control whose `MouseHover` has a
subscriber or a rule.

Stock controls follow two conventions. A control's own pointer handling
runs before the base call, so subscribers see the state it left. A
control's own key handling runs after the base call of `on_key_down`, and
only while `handled` is still clear, so a subscriber that sets `handled`
keeps the key from the control too. A derived control that adds handling
keeps to the same order to behave as the stock controls do.

The mouse raisers run in the order recorded in
{src}`manifests/abi/interaction_order.json`, described in
[Mouse events and context requests](mouse-events.md).

In C ABI 1.3 and later, C and C# callers override raisers through class
tables ({src}`include/gui_forms/c/gf_abi_classes.h`, `GF_TABLE_CLASSES`). A class table holds one segment
of entries per class in the chain. The library calls an entry with the
caller's instance, the object, the event and a base function. The
subscribers run only inside `base`, so an entry that never calls `base`
suppresses them, as in C++. Once the object is disposed no entry is called
again.

## Focus

`Window::request_focus(control)` moves focus if the control is focusable,
effectively visible and enabled, and the current control's validation allows
it. `focused_control()` returns the focused control. Focus is revoked, and
`focus_revocations` incremented, when the focused control is disabled, hidden,
detached, made unfocusable or begins initialization.

Focus successor
: A revocation keeps the control's place in tab order. At the next settle,
  unless focus was given elsewhere meanwhile, `focus_successor_proposed`
  names the control and the proposed successor: the next Tab stop within the
  active focus scope, else the previous one. A handler may set another live,
  focusable control in the same scope as `successor`. Focus then moves there;
  it stays with the window only when the scope has no candidate. Nothing runs
  inside the removal itself. The window's own root withdrawn keeps
  `restore_focus`'s rule.

Tab order
: `tab_index` orders siblings; `tab_stop` removes a control from Tab traversal
  without preventing explicit focus. `get_next_control` returns the
  preceding or following live descendant in nested tab order without wrapping
  or moving focus. Containers participate: `ContainerControl::active_control`
  remembers the focused descendant so returning to a group box restores the
  field you left.

Focus scopes
: `begin_focus_scope(options)` opens a nested scope for an overlay, a menu or a
  modal panel. While the scope is open, traversal and mnemonics are confined
  to its subtree; `end_focus_scope` restores the previously focused control.
  Scopes nest to `maximum_focus_scope_depth` (32) and every open, close,
  restoration and rejection is counted.

Validation
: `causes_validation` defaults to true. Before focus leaves a control,
  `validating` receives a cancelable event; under the container's
  `AutoValidate` policy a cancel keeps focus where it was, and `validated`
  follows only an accepted validation. The window rejects nested focus
  mutation during a validation callback and rechecks both endpoints after
  the callbacks return. `ValidationSnapshot` reports attempt, success, cancel,
  block and reentrancy counts.

Composite fields
: A combo box with an edit field, NumericUpDown, DomainUpDown,
  MaskedTextBox, TokenBox and SearchField give focus to their edit part
  (`Control::focus_target`). Focusing the composite puts the caret in the
  edit, as in Windows Forms. The window's active control is the composite,
  and the composite reports itself focused while its edit holds the caret.
  `focusable` is a schema property.

Focus restore
: A window remembers its focused control when its own root is disabled or
  hidden, and gives focus back when the root is enabled or shown again,
  when the window is reactivated, and when a modal window over it closes.
  A control disabled inside the window still loses focus for good, as in
  Windows Forms.

From C
: `controls.focus` gives a control focus, and refuses with
  `GF_STATUS_INVALID_STATE` when the control cannot take it.
  `controls.focus_state` reads Focused and ContainsFocus.
  `windows.focused_control` reads a window's focused control.

### The focus ring

The window draws the focus ring, not the control. GUI.Forms takes the window's MCP sign
(the outer band's sweep, `WindowBandState::sweeping`) and makes it small: a blue
(#0088FF, macOS 26's system blue) stroke around the active control with two gold glints
that taper both ways, on opposite corners. The blue and the gold are fixed: no theme sets
them and they do not follow the accent colour. The ring sits above every plane and
overlay. It follows the control's `focus`
part, or its client rectangle when the control declares none.

- **Never invalidates.** The ring is computed at the settle from committed layout. The
  macOS, Windows and Linux hosts compose it as they present, after the window's band
  ([composed at present time](window-band.md#composed-at-present-time)), so the window's
  raster never holds it and nothing beneath it is painted for it. A present that touches
  pixels under the ring composes the ring over them in that same present. Focus moves the
  ring in one frame, with nothing animated between. It replaces each control's own outer focus ring,
  whether its recipe is the theme's or one the program set
  (`ButtonBase::set_visual_recipes`). A program that wants another look styles the
  window ring through the theme. Inner cues still draw: a row's `row_focus`, a cell's
  `cell_focus`, a tab's `tab_focus`, an item's `item_focus` and the node canvas's node
  rings show which item inside the control has focus.
- **Clipped only by the window.** The ring belongs to the window and is drawn above all
  controls, so a panel's clip or scroll viewport never cuts it: around a control at a
  clipping panel's edge it lies its outset past that edge. It goes around the part of
  the control you can see, the control's box cut to each ancestor's client rectangle.
  A control a panel clips is ringed around its visible part; a control scrolled wholly
  out of view has no ring.
- **No room in the control.** A control keeps no visual outset for an outer focus ring
  it does not draw, so focus damages nothing outside the control's box.
- **Logical lengths.** The stroke is 3 units wide and lies 2 units outside the part, its
  outer edge 5 units out, scaled with the window; the gap keeps it from reading as the
  control's border. The stroke is a whole number of device pixels, its outer edge on a
  device pixel. The gold glints are as wide as the stroke. Both lengths are `px` lengths
  the theme may set: a floor sheet's `@structure` writes `focus-ring: <width> <offset>`
  (`ThemeGeometryTokens::focus_ring_width` and `focus_ring_offset`, a width above 0 and
  an offset from 0, each up to 16px). No text scale or text class factor reaches them.
- **Soft pulse.** The gold breathes once every two seconds, in 24 steps a second. The
  pulse has a clock of its own, outside the window's schedule: a step presents the gold's
  pieces again from the raster and causes no poll, no damage, no layout and no frame of
  the window. A step that falls due while the window owes a frame waits for it, and that
  frame's present composes the ring. Reduced motion, ambient motion off and an occluded
  window hold the ring still. A host that paints the band into its raster (web, headless,
  framebuffer, a sub-surface) paints the ring there too, still at full gold.
- **Theme.** A theme whose keys take no focus outline (`outline-style: none`) draws no
  ring. Forced high contrast draws the palette's focus colour, solid and still.
- **Shown when** the focus cue is visible (`SurfaceRoot::focus_cue_visible`). Navigation
  shows the cue: a key that moves focus to another control or to another item inside the
  focused one, Tab and F6, and a semantic focus action. Any other key, such as a letter
  typed or a modifier pressed, leaves the cue as it is. A primary pointer press hides it.
- **Only around Tab stops.** A control whose `tab_stop` is false gets no ring, however
  it took focus. Show me (`point_out`) rings any control.
- **Unless the control says no.** `show_focus_ring` says whether the ring marks the
  control. False takes away the ring and nothing else: the control keeps its focus, its
  place in the Tab order, its keys, its focus notifications and states, and what
  accessibility reports. Each type starts with its own value, true for most:

  | Control | `show_focus_ring` until it is written |
  | --- | --- |
  | `RasterCanvas` | false |
  | `RichTextBox`, and `TextBox` and `ContentTextEditor` of several lines | false while the text can be edited, where the caret shows the focus; true while read-only |
  | A composite, such as a `ComboBox` | its edit part's value |
  | Any other | true |

  A value a program writes stands, whatever the type's, and
  `reset_property("show_focus_ring")` gives the type's back.

Window captures (`capture_window`) include the ring as the screen shows it. A control
capture (`capture_control`, `snapshot_control`) is the control's own paint: it has the
control's inner cues but never the window's ring, even within its margin. Test the outer
ring from a window capture.
WPF and WinUI draw the focus visual in an adorner layer too, but they lay it out as an
element per control. Here the window draws one ring, and it costs no layout.

## Activation and dialog keys

The window holds retained accept and cancel targets. Return activates the
accept target and Escape the cancel target when the focused control does not
consume the key; each target sets an exact `DialogResult`. `Button::
perform_click` is the programmatic equivalent and goes through the same
validation and enablement checks as a pointer click, so a test that calls it
proves what a user would see.

Window activation and deactivation arrive from the host as lifecycle events.
A deactivated window keeps its focused control; it stops painting a focus
ring and resumes on reactivation.

## Semantic actions

Every stock control publishes a semantic node (role, name, state, available
actions) into a renderer-free snapshot. `perform_semantic_action` lets an
accessibility bridge, an automation client or a test invoke "press",
"increment", "set value" or "expand" on a control by stable ID. The native
accessibility publication on each platform is built on this same tree; there
is no separate automation-only control model. The Gallery's automation
channel is this call behind a length-limited, versioned command string.

## Drag and drop

The portable drag protocol carries text, file lists and media-typed byte
payloads, negotiated per session with a returned effect. The macOS, Windows
and Linux X11 hosts accept drops from other programs
(`typed_drag_destination`) and start drags to them
(`typed_drag_source`): `HostServices::start_drag` takes a
`HostDragSourceRequest` while a pointer press or move with a button held is
being handled, and `drag_source_ended` reports the effect the destination
took, once per accepted drag. The program removes its own copy only on
`DragEffect::move`. On Windows (`DoDragDrop`) and X11 the drag runs a modal
loop and ends before `start_drag` returns; on macOS it ends later, from the
run loop. A high-integrity build compiles no drag source.

Dragging inside one window (moving a part, a splitter, a slider's value or
a row among rows) is a separate client, `DragTracker`
({src}`include/gui_forms/drag/drag_tracker/drag_tracker.hpp`). A control or an
application constructs one with its owner control and drives it:

1. hand a press to `press(event, start)` from the owner control's pointer handling,
   or start from the keyboard with `begin_keyboard(start)`. The tracker
   takes the pointer capture for the subject, so later pointer events go
   to `pointer(event)`;
2. once the pointer has moved past `DragStart::threshold`, the tracker
   calls `callbacks.plan` with a `DragPlan` to fill. A plan names one kind:
   `placement` (a free position inside bounds, with an axis lock, a grid
   and drop targets), `value` (one number along an axis) or `reorder`
   (the subject among slots);
3. each later move hands the owner control a `DragTrackerFrame` through
   `callbacks.preview`; near a declared viewport's edge the tracker
   auto-scrolls through `callbacks.scroll`;
4. the session ends once, through `callbacks.finished`, with its
   `DragEnd`. The owner control commits when `drag_end_commits(end)` is true and
   restores the model otherwise.

`cancel` ends a session from the model's side, `withdraw_target` removes a
drop target that went away mid-drag, and `statistics()` counts sessions,
plans, previews, commits and restores. The callbacks are `Delegate`s: a
member function and the object it is called on.

## Counters

`MetricsSnapshot` carries `input_events`, `focus_transitions`,
`focus_scopes_opened`, `focus_scopes_closed`, `focus_scope_restorations`,
`focus_scope_rejections`, `maximum_focus_scope_depth`, `activations`,
`focus_revocations`, `capture_revocations` and `press_revocations`. A focus
bug shows in these counts, as a transition count that disagrees with what
the test expected, before it shows on screen.
