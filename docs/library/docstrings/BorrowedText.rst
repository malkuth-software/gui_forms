UTF-8 text that a GUI.Forms object lends from its own storage, checked against later changes to that storage in the sanitizer build.

`BorrowedText` is what GUI.Forms returns where it lends text it keeps, such
as a control's text or an event payload's string. In an ordinary build it is
`std::string_view` and this class is not compiled. In the checked build
(CMake option `GUI_FORMS_CHECKED_BORROWS`) it carries a stamp, and every
access checks that the owner is alive, has not replaced the text, and that
the view is used on the thread it was lent on; a stale use ends the process
with a report of where the text was lent and where it last changed. Text
lent for the length of a call or an event ends with that call, so a handler
that keeps it fails at its next use.

Parameters
----------
data
    The first byte of the lent text. Views are made by GUI.Forms' lenders,
    not by programs.
size
    The number of bytes.
stamp
    The lender's record and generation at the time of lending.

Properties
----------
size
    The number of bytes.
empty
    Whether the text is empty.
data
    A pointer to the first byte. The text is not NUL-terminated.
begin
    An iterator to the first byte. Each step checks the stamp.
end
    An iterator past the last byte.
length
    The number of bytes, as `size`.

See Also
--------
BasicBorrowedSpan : The same check for borrowed element views.

Notes
-----
`substr` gives a part with the same stamp; an offset past the end ends the
process (where `std::string_view::substr` throws). The text converts
implicitly to `std::string_view`, checking the stamp once; comparisons with
other text convert both sides the same way. Copy the text into a
`std::string` to keep it past its owner's next change.
