The order of a virtual DataGridView's rows, held as stable row IDs in one of two modes.

A `DataGridView` with virtual rows keeps one `DataGridViewRowOrder`: the
IDs of the application's rows in presentation order, so that the
selection, the current cell and an edit stay on their rows while rows are
inserted, removed, moved and sorted. Windows Forms' virtual mode keeps only
a row count, and a row index there is the only identity. In edit mode the
order holds every ID in chunks with a Fenwick tree of their sizes and an
ID-to-chunk index, so each reported change costs in proportion to the
change. In window mode it holds only the IDs of one window of positions and
asks a `DataGridViewRowWindowSource` for the rest. The grid chooses the mode
by its `row_order_policy` and `row_order_thresholds`; a program reads the
grid's order through `row_order_mode` and `row_order_statistics` and
seldom makes one itself. It has no renderer and runs on one UI thread.

Properties
----------
mode : default ``DataGridViewRowOrderMode::edit``
    The mode the order is in: ``edit`` (every ID held) or ``window`` (one
    window of IDs held, the rest asked of the source).
count
    The number of rows: the IDs held in edit mode; in window mode the
    source's `row_count`, read when the order is made or switched and again
    after each reported change.
statistics
    The order's work counters since it was made
    (`DataGridViewRowOrderStatistics`): rows reported inserted, removed or
    moved; ID-index entries written and IDs shifted within chunks (edit
    mode); chunk-table rebuilds, each costing the number of chunks; whole
    builds, each costing the number of rows; and in window mode the
    ``row_ids`` calls, the IDs they asked for and the ``row_position``
    calls; and mode switches.
window_first
    Window mode: the first position held. 0 in edit mode and before the
    first window.
window_end
    Window mode: one past the last position held, so the window is
    [`window_first`, `window_end`). Equal to `window_first` while no window
    is held, which includes edit mode.

Methods
-------
reset
    Edit mode with this order, built whole: O(rows). Throws
    `std::invalid_argument`, changing nothing, for a repeated ID or one that
    breaks the `StableId` segment rule (an empty ID included).
reset_to_window
    Window mode over a source, with no window held yet; `count` is the
    source's row count. Throws `std::invalid_argument` for a null source.
switch_to_edit
    Switches from window mode to edit mode by asking the source for every
    ID in one `row_ids` call, then building the index. Returns false,
    changing nothing, when the source gives a repeated or invalid ID; true
    when the order is in edit mode afterwards (already, or now).
switch_to_window
    Switches to window mode over a source and releases the held IDs. Throws
    `std::invalid_argument` for a null source.
clear
    Empties the order: no IDs, no source, edit mode. The counters stay.
id_at
    The ID at a position, as a copy; empty (no row's ID) for a position at
    or past `count`. In window mode a position outside the window is asked
    of the source, one ID at a time.
position_of
    The position of an ID now, or none. Edit mode: an index lookup and a
    search of one chunk, O(log chunks + `chunk_capacity`). Window mode: the
    window's index, else one ``row_position`` call to the source; a
    position at or past `count` counts as none.
held_position
    Window mode: the position an ID has in the window, or had in the window
    held before the last reported change, without asking the source; none
    otherwise. Edit mode: `position_of`.
held_id_at
    The ID at a position when the order holds it without asking the source
    (always in edit mode, inside the window in window mode), or none.
contains
    Edit mode: whether an ID is in the order. Window mode: false.
prepare_window
    Window mode: makes the window hold the positions [first, end), widened
    by ``margin`` rows on each side and cut to the rows, fetching it from the
    source in one `row_ids` call only when it is not already held. Edit
    mode: does nothing.
insert
    Reports IDs the application inserted: they now stand at [position,
    position + ids.size()), and position is at most `count`. Edit mode costs
    O(`chunk_capacity` + log chunks) per row, plus O(chunks) when a chunk
    splits, and throws `std::invalid_argument` for an ID that is repeated,
    invalid or already in the order and `std::out_of_range` for a position
    past the end, changing nothing. Window mode trusts the source: it drops
    the window and reads the source's count again.
remove
    Reports IDs the application removed. Edit mode costs as `insert` does,
    plus O(chunks) when a chunk merges or empties, and throws
    `std::invalid_argument`, changing nothing, unless each ID is in the
    order once. Window mode drops the window and reads the count again.
move
    Reports a row the application moved: its ID now stands at the position,
    which is below `count`. Edit mode removes and inserts it and throws
    `std::invalid_argument` for an ID not in the order and
    `std::out_of_range` for a position at or past the end, changing
    nothing. Window mode drops the window and reads the count again.

See Also
--------
DataGridView : The grid whose virtual rows this order holds.
DataGridViewRowWindowSource : The application's side of window mode.
DataGridViewRowOrderStatistics : The counters `statistics` returns.

Notes
-----
Edit mode builds chunks of `chunk_capacity` (256) IDs. A chunk splits in
half when it grows past twice that (512), and one that shrinks below a
quarter (64) merges into a neighbor when both fit in one chunk; an emptied
chunk goes. Each split, merge or removal rebuilds the chunk table in
O(chunks), at most once per `chunk_capacity` changes to one chunk. Finding
a position's ID costs O(log chunks) through the Fenwick tree.

Window mode never validates what the program reports: the source is the
authority, and every reported change discards the window, so the next
`prepare_window` fetches a fresh one. The window held before the change is
kept for `held_position`, so the grid can find where the selection and the
current cell were.

IDs follow the `StableId` segment rule because a row's ID is its semantic
stable ID, and a cell's is the row's ID, ``.`` and its column's name.

Examples
--------
Hold an order, report a change, and look a row up:

.. code-block:: cpp

   gf::DataGridViewRowOrder order;
   std::vector<gf::DataGridViewRowId> rows{{"a"}, {"b"}, {"c"}};
   order.reset(rows);
   std::vector<gf::DataGridViewRowId> inserted{{"x"}};
   order.insert(1U, inserted);     // a, x, b, c
   order.move("c", 0U);            // c, a, x, b
   // order.position_of("x") is now 2, and order.statistics().reported_changes 2
