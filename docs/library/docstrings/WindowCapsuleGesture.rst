The window capsule's gesture model: pointer and key input in, one command and the capsule's look out.

`WindowCapsuleGesture` holds every rule of the capsule (the clicks, the
three-click close, the minimize drag, the live move and its snap, the
keyboard path, the animated arming) as plain values, so it runs without a
window or a host. An interactive `WindowCapsule` runs one on its own input.
A window manager that draws title bars runs one in surface coordinates for
all its windows, keyed by `HostWindowId`, carries out each
`WindowCapsuleOutcome`'s command, and gives each capsule its look with
`window_capsule_look`. Windows Forms has no counterpart: its title bar
buttons belong to the operating system.

Every input returns a `WindowCapsuleOutcome`: at most one
`WindowCapsuleCommand` with the window it concerns, the press origin, the
pointer point, a nudge offset and a snap; `handled` when the input was the
capsule's; and `redraw` when its look changed. All calls are `noexcept` and
run on one thread, the UI thread or the window manager's.

Properties
----------
measures
    The gesture's `WindowCapsuleMeasures`, in logical units and
    milliseconds: `slop` (4), the movement within which a press is still a
    click; `minimize_distance` (40); `snap_edge` (16) and `snap_release`
    (48); `animation_milliseconds` (160); and `nudge` (16). `set_measures`
    replaces them; a value that is not finite or is negative falls back to
    its default.
window
    The window whose capsule any press, hover, keyboard focus or animation
    concerns; an invalid ID while none does. Input for another window
    resets the gesture first.
keyboard
    Whether the capsule has the keyboard: from `focus` until Escape with
    nothing armed, a key the capsule does not use, a press, or `forget`.
arm
    How far the close gesture has gone (`WindowCapsuleArm`): `idle`, `left`
    or `right` while one half is armed, `close` while the capsule is the X.
intent
    The close intention as shown, animated toward its target: 0 idle, 0.5
    with one half armed (the other half lit green), 1 for the X (red).
minimize_offset
    The left half's downward drag as shown, from 0 to `minimize_distance`.
    After the release it springs back to 0 as `advance` runs.
snap
    Where the move under way would put the window if released now
    (`WindowCapsuleSnap`): `left_half` within `snap_edge` of the surface's
    left edge, `right_half` within it of the right edge, else `none`. An
    armed snap holds until the pointer is `snap_release` beyond the edge
    zone.
moving
    Whether a press on the right half has passed the slop and is moving the
    window.
pressing
    Whether a press is under way, in any mode: before the slop, minimizing,
    moving, or abandoned after a drag in another direction.
hovered
    The section under the pointer (`WindowCapsuleSection`), or `none`.
pressed
    The section the current press began on, or `none`.
focused_section
    The section with the keyboard's focus ring: the left half after
    `focus`, then as Left and Right move it. `none` without the keyboard.
animating
    Whether `intent` or `minimize_offset` has not reached its target, so
    the caller should keep calling `advance`.
title_shown
    Whether the window's title is shown: the pointer rests on the help
    section, no press is under way and the capsule is not the X.

Methods
-------
press
    `press(window, section, point, clicks)` starts a primary press on a
    section of `window`'s capsule, with the press's click count. The
    pointer takes over from the keyboard. A double click on the left half
    returns `toggle_maximize` at once and disarms, unless the capsule is the
    X. A press on `none`, with an invalid window or a point that is not
    finite, is ignored.
drag
    `drag(point, extent)` reports each move while the press lasts, with the
    surface's size, or an empty size where there are no snap targets (a
    capsule in a program's own content). Within the slop nothing happens.
    Past it, the left half dragged more downward than sideways starts the
    minimize drag; dragged another way, or a press on the help section or on
    the X, the press is abandoned and gives no click. The right half returns
    `begin_move` with the origin, the point and the snap, then `move` for
    each later drag.
release
    `release(section)` ends the press, with the section under the pointer
    (`none` off the capsule). Released on the pressed section, or anywhere
    on the X, it is a click: on the help section `open_help`; on one half it
    arms that half, or completes the X when the other half is armed; on the
    X `close`. A minimize drag of at least `minimize_distance` returns
    `minimize`. A move returns `finish_move` with its snap. Each command
    disarms.
cancel
    Ends the press when the pointer is lost. A move returns `cancel_move`,
    leaving the window where it is, floating; any other press ends without
    a command.
hover
    `hover(window, section)` reports the section under the pointer, or
    `none` off every capsule. A press keeps its capsule until the release.
    Leaving the capsule disarms it unless the keyboard holds it.
focus
    `focus(window)` gives `window`'s capsule the keyboard, with the focus
    ring on the left half.
key
    `key(physical_key, modifiers)` handles one key press while the capsule
    has the keyboard and no press is under way. Left and Right move the
    focus ring; Enter or Space click the focused section (arming one half
    moves the ring to the other, so Enter three times closes); Up returns
    `toggle_maximize`, Down `minimize`; Shift with Left, Right or Down
    returns `tile` to the left half, the right half or floating; Ctrl with an
    arrow returns `nudge` by `nudge` units; F1 returns `open_help`; Escape
    disarms, or with nothing armed gives up the keyboard. Any other key
    gives up the keyboard, disarms and returns `handled` false, so the key
    goes on to the window.
forget
    `forget(window)` is called when `window` closed, was minimized or lost
    the keyboard to another window: if the gesture concerns it, every
    gesture, hover and arming is dropped. Returns whether the look changed.
advance
    `advance(milliseconds, reduced_motion)` moves `intent` and
    `minimize_offset` toward their targets, each value's whole range taking
    `animation_milliseconds`. With reduced motion, a zero duration or a time
    that is not finite they take their targets at once. Returns whether the
    look changed.

See Also
--------
WindowCapsule : The control that draws the capsule and runs this model on its own input.
ApplicationWindowHandle : What a program uses to carry out the commands on its window.

Notes
-----
Closing takes three clicks: one half, then the other, then the X. Leaving
the capsule, Escape, `forget`, or any command other than a nudge disarms
it. The model never
moves a window; the caller carries out each command. A window manager
passes the surface's extent to `drag`, so `snap` is filled; a capsule in a
program's content passes an empty size, and the program chooses any snap
itself.

`window_capsule_look(gesture, window)` returns the `WindowCapsuleLook` for a
window: the gesture's state while it concerns that window, else the resting
look. `window_capsule_help_text()` is the capsule's own help.

Examples
--------
Drag a capsule's right half to the left edge of a 1280 by 800 surface and
release it there:

.. code-block:: cpp

   gf::WindowCapsuleGesture gesture;
   const gf::HostWindowId window{7U};
   gf::WindowCapsuleOutcome outcome =
       gesture.press(window, gf::WindowCapsuleSection::right, gf::Point{300.0, 10.0}, 1U);
   outcome = gesture.drag(gf::Point{8.0, 12.0}, gf::Size{1280.0, 800.0});
   // outcome.command is begin_move; outcome.snap is left_half
   outcome = gesture.release(gf::WindowCapsuleSection::none);
   if (outcome.command != gf::WindowCapsuleCommand::finish_move) return;
   // outcome.snap is left_half: the window takes the surface's left half
