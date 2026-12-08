The built-in in-memory data provider: rows of values against a schema, each row with a stable ID, an editable flag and optional error texts.

A `BindingTable` is the provider a `BindingSource` starts with, and the one
to use when a program holds its data in memory. It keeps all cells in one
row-major vector (one field name per table, not per row) and reports its
own changes to the source through the link the source gives it, so bound
controls follow them. It plays the part of a Windows Forms `DataTable`
behind a `BindingSource`, without `DataRow` objects: a row is addressed by
index or found by its stable ID.

Parameters
----------
schema
    The columns (`BindingSchema`), empty by default; columns can be added
    later with `add_column` and `find_or_add_column`.

Properties
----------
table_schema
    The table's columns.
count
    The number of rows.

Methods
-------
append
    Adds a row at the end and returns its index. Same checks as `insert`.
insert
    Adds a row at index `row` and returns it; the rows after it move down.
    The row's stable ID must follow the `StableId` segment rule and be
    unique in the table, it may hold at most one value per column (missing
    values are null), and each value must be one its column admits.
    Otherwise it throws `std::invalid_argument` (`std::out_of_range` for an
    index past the end) and changes nothing.
clear
    Removes every row and every error text, keeps the columns, and reports
    a reset to the source.
value
    The cell at `row` and `column`. Throws `std::out_of_range` past the
    rows or columns.
stable_id
    The row's stable ID. Throws `std::out_of_range` past the rows.
editable
    Whether the row may be edited through bound controls. Throws
    `std::out_of_range` past the rows.
set_editable
    Sets whether the row may be edited and reports the row as changed.
error
    The error text of a cell, or of the whole row with `binding_whole_row`;
    empty when there is none. Counterpart of `DataRow.GetColumnError` and
    `DataRow.RowError`.

See Also
--------
BindingSource : Binds controls to a provider, with currency, sorting and filtering.
BindingProvider : The interface a data provider implements.
BindingSchema : A provider's columns.

Notes
-----
Threads: use the table on its source's UI thread.

Reporting: the table's own mutators (`append`, `insert`, `remove`, `move`,
`assign`, `set_value`, `set_editable`, `set_error`) report through the link.
The provider functions the source calls (`write_cell`, `insert_row`,
`remove_rows`) do not, because the source applies those itself; they refuse
a bad row instead of throwing.

Cost: inserting or removing in the middle moves the rows after it (rows
times columns). Error texts are kept by stable ID, so they follow their row
when rows move, and are searched linearly.
