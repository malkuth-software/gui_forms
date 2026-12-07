A bar docked after a docked control that resizes it by dragging.

A splitter is the Windows Forms `Splitter`, a migration facade over the
dock layout. Dock a control at an edge, dock the splitter at the same edge
after it, and dock the rest to fill: dragging the bar resizes the control.
Code written for GUI.Forms uses `SplitContainer`, which owns both panes and
adds keyboard input, collapse and fixed panes.

The splitter's target is found from the layout, as Windows Forms finds it:
the visible sibling docked at the same edge whose far side touches the
splitter's near side. A left or right splitter sets its target's requested
width; a top or bottom one its height. The resize is live: the layout runs
as the pointer moves. The drag runs on the window's drag engine; Escape,
losing the pointer capture and the window's deactivation cancel it and put
the target back at its extent before the drag.

Parameters
----------
stable_id
    Identity of the splitter, unique within its window. A new splitter is
    docked left and three units across.

Properties
----------
min_size : default 25
    The least extent the target keeps. Throws `std::invalid_argument` for a
    negative or non-finite value.
min_extra : default 25
    The least extent left for the rest of the dock area, the fill. Refused as
    `min_size` is.
split_position
    The target's width or height, or none when the splitter has no target
    (Windows Forms reports -1). Setting it resizes the target within the
    limits; without a target it does nothing.
target
    The control the splitter resizes, or null.
parts
    The geometry of the published parts, as fields, in local coordinates
    after layout: `region` and `face`, both the whole bar.
states
    The published anatomy states, as fields: `normal`, `enabled` and
    `disabled`; `hot` under the pointer and during a drag; and `pressed` and
    `captured` while the user drags the bar.

Events
------
splitter_moving
    The user is dragging the bar. The event carries the pointer in the
    parent's coordinates and the target's proposed extent, which a handler
    may change; the result is clamped to the limits again.
splitter_moved
    The drag ended, with the extent the target took.
drag_started
    The drag engine planned the drag (at the press), with a
    `DragInteraction` holding the extent before the drag.
drag_target_changed
    Never raised by a splitter, whose drag has no candidates; listed with
    the other typed drag interactions.
drag_dropped
    Raised after splitter_moved when a release or Enter commits the drag,
    with the committed extent.
drag_ended
    Raised after every end, last, with its kind (`DragEnd`); an end that
    restores carries no value.

See Also
--------
SplitContainer : Two panes and a splitter in one control.

Notes
-----
The limits are `min_size` and the extent that leaves `min_extra` once the
parent's other children docked along the same axis have their extents. A
splitter docked none or fill, or one without a target, ignores the pointer.

The bar is painted by role as a face plate of the panel family: hot under
the pointer, pressed while dragging. It takes no focus, as in Windows Forms;
the window gives a running drag its keys, so Escape cancels one. The
`begin_keyboard_drag` rule action moves the bar from the keyboard: the
arrows along its axis step by 10 units (Ctrl 100, Shift 1), Enter keeps
the position and Escape restores it. Each step and the end are announced
through the window's live region ("Split position 150, done"). It is published to accessibility as a
separator whose value is the split position, with increment, decrement (10
units) and set-value actions.

Unlike Windows Forms, which draws a preview line and moves the target on
release, the target follows the pointer during the drag.

Examples
--------
A folder pane beside a file pane:

.. code-block:: cpp

   std::shared_ptr<gf::Panel> root = gf::make_control<gf::Panel>(gf::StableId("doc.root"));
   std::shared_ptr<gf::Panel> folders = gf::make_control<gf::Panel>(gf::StableId("doc.folders"));
   (*folders).dock = gf::DockStyle::left;
   (*folders).set_requested_bounds({0.0, 0.0, 160.0, 0.0});
   std::shared_ptr<gf::Splitter> splitter = gf::make_control<gf::Splitter>(gf::StableId("doc.splitter"));
   (*splitter).min_size = 80.0;
   std::shared_ptr<gf::Panel> files = gf::make_control<gf::Panel>(gf::StableId("doc.files"));
   (*files).dock = gf::DockStyle::fill;
   (*root).add_child(folders);    // child order is dock order
   (*root).add_child(splitter);
   (*root).add_child(files);
   gf::Window window(root, {640.0, 400.0});
   window.perform_layout();
   (*splitter).set_split_position(200.0);   // folders is 200 wide
