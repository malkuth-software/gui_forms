A view of elements that a GUI.Forms object lends from its own storage, checked against later changes to that storage in the sanitizer build.

GUI.Forms returns views of storage it keeps (a control's children, a
collection's items, pixels) as `BorrowedSpan<T>` and `BorrowedMutableSpan<T>`,
the two aliases of this template. A view stays valid only until its owner
changes the storage's structure (an insertion, a removal, a reordering, a
replacement of the whole sequence, a re-attachment) or is destroyed. In an
ordinary build the aliases are `std::span<const T>` and `std::span<T>`, and
this class is not compiled. In the checked build (CMake option
`GUI_FORMS_CHECKED_BORROWS`, set by the sanitizer tree) each view carries a
stamp, and every access checks that its owner is alive and unchanged and
that the view is used on the thread it was lent on; a stale use ends the
process with a report of where the view was lent and where the owner last
changed. .NET collection enumerators throw `InvalidOperationException` when
the collection changes during enumeration; GUI.Forms reports every stale use
of a view in the checked build, and an ordinary build compiles the plain
`std::span`.

Parameters
----------
data
    The first element of the lent storage. Views are made by GUI.Forms'
    lenders, not by programs.
size
    The number of elements.
stamp
    The lender's record and generation at the time of lending.

Properties
----------
size
    The number of elements.
size_bytes
    The number of bytes: `size` times the element's size.
empty
    Whether the view has no elements.
data
    A pointer to the first element.
front
    The first element. An empty view fails the check.
back
    The last element. An empty view fails the check.
begin
    An iterator to the first element. Each step of the iterator checks the
    stamp.
end
    An iterator past the last element.
rbegin
    A reverse iterator to the last element.
rend
    A reverse iterator before the first element.

Methods
-------
first
    A view of the first `count` elements, with the same stamp. A count
    past the size fails the check.
last
    A view of the last `count` elements, with the same stamp. A count past
    the size fails the check.

See Also
--------
BorrowedText : The same check for borrowed UTF-8 text.

Notes
-----
In the checked build every member checks the stamp first. An index or count
outside the view also ends the process, where `std::span` leaves it
undefined.

A view converts implicitly to the plain `std::span`, checking the stamp once
at the conversion; the plain span is not tracked after that. Keep the
borrowed alias (`BorrowedSpan<T>`, `Control::ChildView`) where the check
should continue.

A write to an element in place does not end the views; only a structural
change does. A view is used on the thread it was lent on, except views from
storage shared across threads (live-surface leases, image pixels), whose
lenders skip the thread check.
