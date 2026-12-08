The phase of a popup, drop-down or overlay a control shows (closed, opening, open or closing), holding the control's record of it only in the phases that have one.

A control that opens an overlay keeps an `OverlayPresentation<Held>`, where
`Held` is its record of one presentation: the overlay's layer, its content,
its `OverlayLease` and its subscriptions. The record exists only while the
presentation is opening, open or closing, so no combination of a flag and
stale tokens can disagree with the phase. The phases guard against
re-entry: opening runs focus and validation handlers, and closing runs
teardown handlers, and a handler cannot open a second presentation over the
first's remains. `AnchoredPresentation` is the instance the anchored pickers
use (`ColorValueEditor`, `RibbonColorPicker`, `RibbonGallery`). Windows
Forms keeps a drop-down's state in flags such as `DroppedDown` beside the
objects they qualify; this type replaces such flags for a control's own
overlays.

Parameters
----------
other
    The presentation to move from. It is left closed.

Properties
----------
is_closed
    Whether nothing is shown or held.
is_opening
    Whether the record is built and its overlay is in the window while the
    control begins its focus scope. A second open is refused in this phase;
    a close is served.
is_open
    Whether the presentation is complete, its focus scope begun.
is_closing
    Whether the record is being dismantled. A second open or a close is
    refused until it is closed.
is_shown
    Whether the presentation is opening or open: what the controls' own
    shown and open queries report while the focus scope is being begun.
open_state
    The record while open; null in any other phase.
closing_state
    The record while closing; null in any other phase.
shown_state
    The record while opening or open; null otherwise.
held_state
    The record in any phase but closed, including while it is being
    dismantled; null when closed.

Methods
-------
closed
    A closed presentation.
opening
    A presentation in the opening phase, holding `held`.
open
    A presentation in the open phase, holding `held`.
opening_state
    The record while opening; null in any other phase.
open_state
    The mutable record while open; null in any other phase.
closing_state
    The mutable record while closing; null in any other phase.
settle_open
    Moves from opening to open, keeping the record. Returns false and
    changes nothing in any other phase, as when a handler closed the
    presentation meanwhile.
begin_closing
    Moves from opening or open to closing, keeping the record for the
    teardown. Returns false and changes nothing when already closed or
    closing.
finish_closing
    Ends any phase. The record is destroyed, so its overlay tokens close and
    its subscriptions end.

See Also
--------
OverlayLease : The overlay token, revocation subscription and focus scope a presentation holds.
ModalLayer : A window-wide layer that blocks input below it.

Notes
-----
Use it on the window's UI thread only. Each control states which phases its
public queries report as open.
