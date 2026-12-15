# GUI.Forms touch and control size

GUI.Forms tells the kind of each press apart and hit-tests the two kinds
differently. A click from a mouse, trackpad or pen goes only to what is
drawn. A touch can reach a target through padding the target owns, and
the grown-size law decides between neighbours. This page states the
rules, the numbers the code uses, and what they mean when a theme or a
custom control sets a part's size.

All sizes are in layout units (u) at text scale 1.

## Pointer kinds

Every `PointerEvent` carries a `pointer_id`. `pointer_source(pointer_id)`
returns `PointerSource::mouse`, `PointerSource::touch` or
`PointerSource::pen`. The host sets it from the platform's own report:

| Host | Touch and pen come from |
|---|---|
| Windows | `WM_POINTER*` with `PT_TOUCH` and `PT_PEN`; mouse messages Windows promotes from touch are dropped |
| Linux (X11) | XInput 2.2 touch events (`XI_TouchBegin`, `XI_TouchUpdate`, `XI_TouchEnd`) |
| macOS | HID touch screens and pens read through IOKit (Digitizers Touch Screen or Pen collections) |

A trackpad is not a touch screen on any host. Its presses are mouse
presses, and its pinch, rotate and two-finger scroll arrive as gestures and
precise wheels. A finger on a touch screen is a touch on every host,
including an external HID touch screen on macOS. [Mouse events](mouse-events.md)
describes how the contacts map to presses.

`owned_band_applies(PointerSource)` is the one switch that decides which
kinds get the owned padding. It answers true for touch only, so a pen is
hit-tested like a mouse.

## The click rule

A mouse, trackpad or pen press goes to the topmost target that paints the
point. A point that nothing paints reaches nothing. The only exception is a
part whose author declared a `hit-expand` reach, which also takes clicks
within that reach. Owned padding is never read for a click.

GUI.Forms Control hit testing works like WinForms' `GetChildAtPoint` over
bounds, refined by `hit_test_local` for shaped controls, in the same way as
WPF's geometry hit testing. Touch targeting is the one addition.

## Owned padding

Every touch target owns padding around its visible box. The padding is
never drawn:

    padding = max(4, (24 − size) / 2), per axis

`owned_hit_padding(Rect)` is the only function that computes it. A part
that is 24 u or larger on an axis owns 4 u on that axis. A smaller part
owns enough padding to reach 24 u: a 14 × 14 close button owns 5 u on each
side, and a 12 u expander owns 6 u. A part with an authored reach owns
whichever is larger, its reach or this padding.

![A lone 14 × 14 part. Its padding, a phantom line 5 u out on every side, makes a 24 × 24 square; the whole square is shaded at full share and edged in solid sapphire, because no other part competes.](diagrams/touch-lone-part.svg)

In the control tree, a control is a touch target when
`Control::takes_touch_press()` answers true. The base answer is
`focusable`, and a type that takes presses without focus overrides it.
Containers and labels that take no presses own no padding. A composite
control's parts, GUI.Forms PageStrip's tabs and buttons, and GUI.Forms
RibbonGallery's buttons and viewport are targets inside their control.

## The grown-size law

A touch is a reported point. The candidates for it are the targets whose
visible box or owned padding covers that point, edges included. Each
candidate pulls with

    A = (24 / g)²,   g = min(w + 2·dx, h + 2·dy)

where w × h is the visible box, and dx, dy are the point's distance
outside that box on each axis (0 inside). g is the part's size grown out to
the point. The candidate with the largest A wins, which is the one with the
smallest g. The code compares g in fixed point (1/1024 u) and takes no
square root. A tie goes to the part whose visible box is nearer the point
(the smaller dx² + dy², 0 inside), then to the smaller visible box, then
to the topmost target. `touch_scorer` names the law (`grown_size_pull`) and
`select_touch_target` applies it.

Where paddings overlap, or a padding covers another part's box, the
overlap is shared padding, and the law decides it. A smaller part
therefore wins against a larger one, and a part under 24 u keeps winning
until its grown size would reach 24 u, which is exactly its owned padding.
`weigh_touch` also returns the winner's share, A / ΣA over the candidates,
for diagnostics. No behaviour depends on the share.

![A 14 × 14 close button inside a 100 × 24 tab. The close button wins a 24 × 24 square, 5 u past its box on every side and inside the tab's box. Beyond that square the tab wins.](diagrams/touch-close-in-tab.svg)

![Two 16 × 24 parts 6 u apart. Each owns 4 u of padding, so the paddings overlap by 2 u in the gap. The nearer part has the smaller grown width, and the two parts meet at the midline.](diagrams/touch-equal-neighbours.svg)

![A 12 × 12 part 8 u from a 16 × 16 part. The 12 u part owns 6 u and wins all of it, past the gap's midline. The 16 u part wins only the last 2 u of the gap.](diagrams/touch-small-beside-larger.svg)

## Direct hits

A point that only one candidate covers goes to that candidate. Inside a
box, that is a direct hit. A point inside a larger part's box that also
lies within a smaller part's padding is not a direct hit: the law decides
it, and the smaller part wins. In the control tree, a touch on a control
that is not a touch target, such as a container or a sheet drawn over
other content, reaches a padded target only when that target is inside
the control. A padding never reaches under an unrelated control drawn
across it.

## The reported point only

The selection reads the point and the laid-out geometry, and nothing
else. GUI.Forms reads no contact size, shape or orientation, even where
the platform reports one. Windows' own touch targeting
(`WM_TOUCHHITTESTING`, `EvaluateProximityToRect`) scores targets against
the contact rectangle, and its results vary with each panel's and driver's
reports. The point is the one input every host delivers in the same form,
so the same touch picks the same target on Windows, macOS and X11, and a
test can reproduce any selection from coordinates alone. The point is
never moved. The chosen control receives the press at the reported
position and captures the gesture.

## Scaling

Padding and the law are in layout units, so they scale with the window's
pixel density together with the controls. Most strip and collection
controls multiply their constants by `effective_text_scale()`. Scroll bars,
splitters and the focus ring do not. A control drawn larger needs a
smaller share of padding, and gets one, because the padding shrinks to 4 u
once the part reaches 24 u. The window's touch index measures in window
units, so under a content frame that contains or covers the window's
design space, the 24 u of the law are window units.

The touch geometry is computed when layout runs, never per event. A
composite control fills its part regions in `ensure_geometry`. GUI.Forms
PageStrip and GUI.Forms RibbonGallery lay theirs out with their layout. The
window rebuilds its touch index only when the layout, the tree or the
semantics have changed, and only when a touch arrives. A press scores only
the targets whose padded box holds it.

## The 2.5.8 checks

The window guidelines (`audit_window_guidelines`) run two target checks
next to each other:

| Check | Applies to | Passes when |
|---|---|---|
| `target_size` | clicks, on what is drawn (`click_target_meets_minimum`) | the box is 24 × 24 or larger, or a 24 u circle on its centre crosses no other target's box and no other small target's circle (WCAG 2.2, 2.5.8) |
| `touch_target_size` | touch, on the region the law assigns (`hit_target_meets_minimum`) | the assigned region through the part's centre lines is 24 × 24 or larger, or a 24 u circle on its centre reaches no region assigned to another target |

A part can fail `target_size` and pass `touch_target_size`: a lone 16 u
icon is one example. Neither check counts a part against a part it holds
or a part that holds it.

## Designing control sizes

### What a theme can size

A theme sets part metrics (`height`, `min-width`, `min-height`,
`padding-inline`, `gap`, margins) only where a control reads them:

- GUI.Forms ListView `cell` and GUI.Forms TreeListView `row`: `min-height`;
- GUI.Forms Ribbon: the `tab-rail` and `command-plane` heights, the `tab`
  padding, gap, margins and minimum width, the `application-button`
  padding, margins and minimum width, and the `group-divider` minimum
  width.

Every other part size is fixed in code. A theme still sets borders,
corner radii, shadows, fonts, the focus ring's width and offset, and
`scroll-arrows: none`, which removes the scroll bar arrows. Fonts change
every size that follows the line height (`line_h` below).

### Parts under 24

A part under 24 u on an axis owns the padding that brings it to 24 u on
that axis, and the law lets it keep that padding against any larger
neighbour. A small part alone, or one beside larger parts, therefore
passes the touch check with no change in its drawn size: the TreeView
expander, the PageStrip and TokenBox close buttons, and the Ribbon dialog
launcher all pass. A small part fails only against a neighbour that is
just as small and just as close.

### Equal neighbours

Padding cannot enlarge parts of equal size that touch. Equal neighbours
meet at the midline: each keeps its own box plus half of any gap, and
neither reaches into the other's box. Where the shorter axis sets g for
both (two 24 × 21 tool buttons side by side), their pulls are equal over
the shared padding, and the tie goes to the nearer box, so the line
between them is still the midline. Stacked rows, spin-button halves,
scroll arrows and calendar cells therefore gain no touch extent toward
their neighbours. Each one passes only through a size change (24 u on the touching
axis) or a gap (enough that a 24 u circle on each centre stays inside
that part's own region).

### Dimensions

The touch extent is the region the law assigns through the part's centre
lines, with the neighbours each control draws. `line_h` is the control
font's line height.

| Part | Visible size | Owned padding (x / y) | Touch extent | `touch_target_size` |
|---|---|---|---|---|
| Button | w × max(24, line_h + 12) | 4 / 4 | (w + 8) × (h + 8) | pass |
| CheckBox, RadioButton (whole control) | w × 24 | 4 / 4 | (w + 8) × 32 | pass |
| ToggleSwitch (whole control) | w × 24 | 4 / 4 | (w + 8) × 32 | pass |
| TextBox, ComboBox field | w × (line_h + 8) | 4 / max(4, (16 − line_h) / 2) | (w + 8) × (line_h + 16) for line_h ≥ 8 | pass |
| NumericUpDown spin half | 18 × 11, touching | 4 / 6.5 | 26 × 17.5 | fail |
| TrackBar (whole control) | w × 28 | 4 / 4 | (w + 8) × 36 | pass |
| Scroll bar arrow, at the window edge | 16 × 16, touching the track | 4 / 4 | 20 × 16 | fail |
| Scroll bar thumb | 16 × at least 18, touching the track | 4 / 4 | 20 × h | fail |
| ListView row | w × max(18, line_h + 6), touching | 4 / 4 | (w + 8) × row | pass when the row is 24 or more (`min-height: 24` in a theme) |
| TreeView expander | 12 × 12 | 6 / 6 | 24 × 24 | pass |
| PageStrip close | 14 × 14 | 5 / 5 | 24 × 24 | pass |
| PageStrip back, forward, list | 16 × 24, touching | 4 / 4 | 16 to 20 × 32 | fail |
| ToolStrip icon button, first in the strip | 24 × (max(25, line_h + 10) − 4), touching | 4 / 4 | 28 × 29 at line_h ≤ 15 | pass |
| ToolStrip overflow | 12 × the item height | 6 / 4 | 22.5 × 29 at line_h ≤ 15 | fail |
| Ribbon small button | 70 × 22, stacked | 4 / 4 | 78 × 22 to 26 | fail in the middle row |
| Ribbon dialog launcher | 13 × 13 | 5.5 / 5.5 | 24 × 24 | pass |
| RibbonGallery up, down, more | 16 × 22, stacked | 4 / 4 | 24 × 26 (up, more), 24 × 22 (down) | pass, fail in the middle |
| Caption button (DockSite, MDI), middle | 16 × 16, 1 apart | 4 / 4 | 17 × 24 | fail |
| TokenBox close | 14 × 14 | 5 / 5 | 24 × 24 | pass |
| Rating item | 20 × 20, 4 apart | 4 / 4 | 24 × 28 | pass |
| MonthCalendar day | 30 × 22, touching | 4 / 4 | 30 × 22 | fail |
| SplitContainer seam | 3 × h | 10.5 / 4 | 24 × (h + 8) | pass |
| DateTimePicker check | 14 × 14 | 5 / 5 | 24 × 24 | pass |

The failing rows are parts with an equal or larger neighbour touching
them or within 8 u. Fixing each one takes a
gap or a size change in the control, which a theme cannot make except
for ListView and TreeListView rows and the Ribbon.
