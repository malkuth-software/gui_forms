A list of a very large number of owner-drawn rows of varying height.

The view keeps no row records. It keeps the row count and each row's height
in a height-indexed order-statistic tree, and asks the application to
measure, draw and describe the rows it shows, through the three targets of
`VirtualRowsCallbacks`. Every row starts at the estimated height, so a
million rows cost no measuring at startup; a row is measured once, when it
first comes near the viewport. While rows above the viewport are measured,
edited, inserted or erased, the row at the top keeps its place on screen.
It is a GUI.Forms control; Windows Forms has no equivalent.

Parameters
----------
stable_id
    Identity of the view, unique within its window. Its scroll bar is a
    child control named ``<stable_id>.vertical-scroll-bar``; its rows are
    published to accessibility as ``<stable_id>.row-<n>``, followed by a live
    region named ``<stable_id>.announcements``.

Properties
----------
row_callbacks
    The measure, paint and describe targets. Each is a `Delegate`: an
    object and a member function the application binds; the view does not
    own it, so a target must outlive the view or be replaced first. A target
    that changes the view's rows, callbacks or scroll is refused with
    `std::logic_error`.
row_count
    The number of rows, from 0 to `maximum_rows` (1,000,000,000).
    `reset_rows`, `insert_rows` and `erase_rows` change it.
estimated_row_height
    The height rows take until measured. Changing it forgets every measured
    height.
scroll_offset
    The viewport's top in content coordinates, in logical units.
content_height
    Every row's height, measured or estimated.
follow_tail
    Whether a view at the end of its content stays at the end as rows are
    appended. Off by default. Scrolling away from the end stops following
    until the view returns to the end.
following_tail
    Whether the view is following now: follow_tail is on and the viewport is
    at the end.
announces_appends
    Whether rows appended at the end are announced through the live region.
    On by default.
announcement
    The live region's current text, such as "6 new rows, 106 in all".
measured_row_budget
    The most rows kept measured, or none (the default) for no bound. Past
    it, measured rows far from the first visible row return to the
    estimate after each settle; the viewport's band is always kept.
selection_mode
    ``ListSelectionMode::one`` (the default) or ``multiple_extended``, with
    ListBox's conventions: Shift extends from the anchor, Ctrl toggles, a
    press drags a range, Ctrl+Space toggles the current row.
selected_ranges
    The selected rows as sorted, disjoint ranges.
selected_row_count
    How many rows are selected.
columns
    The columns, in display order; none by default, and then the view shows
    no header strip. `set_columns` replaces them and clears the sort. It
    throws `std::invalid_argument`, changing nothing, for more than
    `maximum_columns` (256) columns, an empty or repeated ID, header text
    that is not valid UTF-8, or a width or minimum that is not finite, is
    negative, or a width below its minimum; and `std::logic_error` while a
    target runs.
sort_column
    The column whose header shows the sort indicator, or none. `set_sort`
    sets it with `sort_direction`; the view never sorts the rows, which are
    the application's.
sort_direction : default ``VirtualRowsSort::none``
    The indicator's direction: an arrow up for ``ascending``, down for
    ``descending``, none for ``none``.
parts
    The view's parts and where they lie, in local coordinates after layout:
    ``region`` and ``well``, the client area (the well filled with
    ``back_color`` when set); ``vertical_scroll_bar``, absent while the bar
    is hidden; ``focus``, the client area, drawn while the view is focused
    with the focus cue; and ``column_headers``, the header strip, absent
    without columns.
states
    The view's anatomy states, as fields: `normal`, `enabled`, `disabled`,
    `focused` and `focus_visible`.
first_visible_row
    The first row meeting the viewport; with `end_visible_row`, the rows
    shown are [first, end), as the last settle left them. The range is
    empty without rows or before the first layout.
statistics
    Work counters: rows measured, painted and described, scroll copies and
    repaints, the height index's runs, nodes, depth, bytes and measured
    rows, the rows the budget forgot, and the partial repaints of
    invalidate_rows.

Events
------
selection_changed
    Raised after the selected row changes, by the user or the program, or
    when the selected row is erased. It carries the previous and current
    rows.
row_activated
    Raised on a double click, Enter or Space on the selected row, and on the
    accessibility press of a row.
scrolled
    Raised once the view is settled after a scroll, a change of the rows or
    a layout moved the offset or the first visible row. It carries the
    first visible row, the offset and whether the view follows the tail.
header_clicked
    Raised when the user clicks a sortable column's header (a primary press
    and a release without moving `column_drag_threshold`, 4 units), or by
    its accessibility press. It carries the column's position and the
    modifiers held. The view does not sort: the handler reorders the rows
    and calls `set_sort`.
column_resized
    Raised with the column's position after its width changes: at the
    release of a divider drag, or by `set_column_width`.
column_moved
    Raised after a column moves to another position, by a header drag or
    `move_column`. It carries the positions before and after.
cell_content_paint
    Raised during paint for each painted cell of an owner-drawn column
    (``draw_mode`` ``owner_draw``), after the row's paint target and before
    its focus cue, with the painter clipped to the cell. The
    `ItemContentPaint` carries the row as ``index``, the column's position,
    the cell as ``content``, and the row's foreground and the view's font.
    Handlers run under the same guard as the row targets: changing the
    view's rows, callbacks or scroll throws `std::logic_error`.

Methods
-------
reset_rows
    Replaces every row with estimated rows, scrolls to the top and clears
    the selection.
insert_rows
    Inserts estimated rows; the selection and the anchor follow their rows.
erase_rows
    Erases rows; a selected row among them is unselected.
refresh_rows
    Forgets the measured heights of rows whose content changed.
invalidate_rows
    Rows whose content changed, keeping their count: measures again those
    near the viewport at once, keeping the anchor, and repaints them (only
    their rectangles when none in view changed height).
row_selected
    Whether a row is selected.
select_range
    Selects the rows between an anchor and a current row (extended mode).
clear_selection
    Unselects every row.
scroll_to_offset
    Scrolls to an offset, measuring the rows the new viewport shows.
scroll_to_row
    Scrolls a row into view at the start, center or end of the viewport, or
    by the least scroll that shows it.
end_visible_row
    One past the last row meeting the viewport, partly shown rows included.
set_column_width
    Sets a column's width and raises `column_resized` when it changed.
    Throws `std::out_of_range` for a column past the end and
    `std::invalid_argument` for a width that is not finite or below the
    column's minimum, changing nothing.
move_column
    Moves the column at one position to another, the others keeping their
    order, and raises `column_moved` when it moved; the sort column follows
    its column. Throws `std::out_of_range` for a position past the end.
set_sort
    Shows the sort indicator on a column in a direction; no column, or
    ``VirtualRowsSort::none``, clears it. Throws `std::out_of_range` for a
    column past the end.
column_cell
    A column's cell in a row: the column's horizontal extent over the row
    rectangle's vertical one (pass `row_bounds`), mirrored right to left. It
    may reach past the viewport. Throws `std::out_of_range` for a column
    past the end.
column_at
    The column whose extent holds a local point's x, or none.
initialize_control_tree
    Creates the vertical scroll bar, which scrolls with the pointer and
    takes no focus. `make_control` calls it; do not call it yourself.

Notes
-----
Only the rows meeting the viewport are painted and described, and only
those within half a viewport of it are measured. A change of the content
width forgets the measured heights, since wrapped rows change height with
it. Scrolling by whole device pixels moves the painted pixels instead of
repainting them when the view's background is opaque: the theme's ground
for the view's surface, or ``back_color``, which overrides it per control.

Columns give the view a header strip, 24 units tall
(`column_header_height`), above the viewport. It lays the columns out
from the reading start, each at its width; columns past the viewport's
width are clipped, since the view has no horizontal scrolling. Each header
shows its text, the sort indicator at its reading end on the sort column,
and a divider. A primary press within 3 units of a resizable column's
divider drags its width, never below its minimum; on a reorderable header,
moving 4 units drags the column to the place under the pointer. The rows
stay the application's to measure and draw; `column_cell` says where each
column's cells lie. The header is not a tab stop. Its headers are semantic
column headers after the rows, named by their text, with the sort state as
their value and a press raising `header_clicked`, and realized items of the
``column_header`` item system (``column_header``, ``column_label``,
``sort_glyph`` and ``column_divider``; hot, pressed, and selected for the
sort column).

Rows appended between two layouts are announced once, at the next layout,
with their count and the new total; screen readers speak the live region
politely when its text changes. Rows inserted before the end and a reset
are not announced.
