The `rows` collection of a DataGridView: its unbound rows, edited in place.

`DataGridView` takes this capability as a base, so a grid's unbound rows are
its ``rows`` member, a collection cell of `DataGridViewRow` records. Read
them with ``(*grid).rows.read()`` (a span) or ``rows[i]``; edit them with
``rows = {...}``, ``rows.insert(i, row)``, ``rows.append(row)`` or
``rows.append(rows)``, ``rows.erase(i, n)``, ``rows.replace(i, row)`` and
``rows.clear()``. Positions are presentation positions of the unbound rows.
Windows Forms' counterpart is `DataGridView.Rows`, a collection of row
objects; here a row is a value with a stable ID, and the grid keeps its
state by that ID. The capability is a standard-layout struct whose only
member is the cell. A program uses ``rows`` and never calls the
capability's own functions: the cell calls `prepare_edit` and `written`,
and the protected functions serve the declaring grid.

Each edit runs in three steps. The cell checks its positions
(`std::out_of_range`) and skips an edit that changes nothing; the grid's
`prepare_edit` hook checks the rows and may refuse by throwing, which
leaves the rows unchanged; then the cell stores the rows and calls the
grid's `written` hook, which cannot fail. `DataGridView` describes what
it checks and what an edit does to the selection and the current cell
under its `rows` property.

Methods
-------
prepare_edit
    Forwards an edit, before anything changes, to the declaring grid's
    ``prepare_edit``: the edit's kind, index and count, and the incoming
    rows, which the grid may complete (it gives an empty stable ID a
    generated one). A throw there refuses the edit. `DataGridView`
    refuses an edit while its rows are not unbound (`std::logic_error`),
    while a sort runs, or for a repeated or invalid ID, invalid UTF-8 or
    more values than columns (`std::invalid_argument`).
written
    Forwards an edit, after the rows are stored, to the declaring grid's
    ``written``, which updates its ID index and row state and marks the
    shown rows the edit reaches for repainting at the next layout.
take_dirty
    Protected. Takes the rows' pending damage for the grid's flush: appends
    the replaced positions below the structural watermark to ``replaced``
    (the caller's storage, not emptied first), clears the record and
    returns the watermark, the lowest position an insertion, erasure or
    assignment touched, or none when no structural edit is pending.
rows_revision
    Protected. How many edits and owner operations the rows have seen. The
    grid compares it across calls into application code to detect that a
    handler edited the rows.
row_elements
    Protected. The rows, writable in place, for the grid's own writes to a
    row's fields (a cell value, a resized cell list). Call
    `mark_row_replaced` or `mark_all_rows` first, so a failed mark leaves the
    rows unchanged. No hook runs.
mark_row_replaced
    Protected. Records a write about to happen to the row at an index. It
    reserves the dirty record and may throw, before the write.
mark_all_rows
    Protected. Records a write to every row, such as a column added to each.
    It ends the views read so far, since every row may change under them.
store_rows
    Protected. Stores a reordering or other whole replacement the grid made
    (a sort), without hooks, and records it as an assignment.

See Also
--------
DataGridView : The grid that takes this capability.
DataGridViewRow : One unbound row: stable ID, values, header text, read-only flag.
CollectionCell : The in-place collection the capability holds.

Examples
--------
Edit a grid's unbound rows in place:

.. code-block:: cpp

   std::shared_ptr<gf::DataGridView> grid =
       gf::make_control<gf::DataGridView>(gf::StableId("orders"));
   (*grid).set_columns({{.name = "item", .header_text = "Item"}});
   (*grid).rows.append({.stable_id = {"o1"}, .cells = {gf::BindingValue{std::string("Lamp")}}});
   (*grid).rows.append({.stable_id = {"o2"}, .cells = {gf::BindingValue{std::string("Desk")}}});
   (*grid).rows.erase(0U, 1U);   // "o2" is now the only row, at position 0
