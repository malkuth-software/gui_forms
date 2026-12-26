A text selection for a control that lays out and paints its own text.

A control that places text itself, piece by piece, owns a
`LaidTextSelection` as a member and gives it the control's laid text
through a `SelectableText` it implements over its own pieces. The selection
holds offsets into that laid text (every piece's text in reading order,
counted in bytes), turns presses, drags and keys into selections, joins the
selected pieces into copied text, and paints each piece's selected part
through the theme's selection family. `HelpBook` selects its page body with
it. (`TextSelection` is another type: a text box's anchor and caret.)

Properties
----------
anchor
    Where the selection started, as an offset into the laid text.
caret
    Where the selection ends, the end a drag moves.
range
    The selection as a `LaidTextRange`, ``low`` to ``high``; empty when
    they are equal.
has_selection
    Whether any text is selected.
size
    The laid text's size in bytes, as the last `index` found it.
selecting
    Whether a press is selecting, until its release.
press_deferred
    Whether a press the owner took (`defer_press`) may still become a
    selection.

Methods
-------
index
    Reads the laid text's piece lengths. Call it after each layout. The
    selection keeps its offsets, clamped to the new text.
reset
    Forgets the selection, as a new page does: nothing selected, the caret
    at the start, no drag. It does not notify.
piece_start
    Where a piece starts in the laid text.
piece_at
    The piece holding an offset.
offset_at
    The offset nearest a point: in the piece under it, else in the nearest
    piece, first by line, then along it.
set
    Selects from an anchor to a caret, clamped to the text.
select_all
    Selects the whole laid text.
clear
    Collapses the selection at its caret.
select_word_at
    Selects the word about an offset: a run of ASCII letters, digits and
    ``_``, or of non-ASCII characters, within one piece. On any other
    character it selects that character.
select_line_at
    Selects every piece of the offset's group on its baseline.
selected_text
    The selected text, joined by the copy rules below; empty when nothing is
    selected.
copy
    Writes the selected text to the host's clipboard through the host
    services the owner gives (its window's). False when nothing is
    selected, there are no host services (no window, or a window without a
    host), or the host refused.
paint_piece
    Paints a piece's selected part under its text, at the piece's box on the
    painter, in the owner's theme (the selection family, part
    ``text_selection``). Nothing when no part of the piece is selected. The
    owner calls it for each piece it paints, before the piece's text.
press
    Takes a primary press the owner does not take for itself. A triple click
    selects the line and a double click the word; Shift extends from the
    anchor, and any other press collapses the selection there. The last two
    select as the pointer drags, with the pointer captured to the owner.
defer_press
    Records a primary press the owner takes for itself, such as one on a
    link. A drag of `default_drag_threshold` on either axis from it starts a
    selection there.
drag
    The pointer moved: while selecting, extends the selection; after a
    deferred press, starts selecting once the pointer is past the threshold.
    True in either case, and the owner then drops its own press.
release
    The primary button was released: true when it ended a selecting drag.
key_down
    Ctrl+A (or Cmd+A) selects all and Ctrl+C (or Cmd+C) copies; true,
    with the key handled, for either.

See Also
--------
HelpBook : A help page whose body selects with this piece.

Notes
-----
The owner's `SelectableText` answers five questions from its current
layout: how many pieces there are, each piece's text, each piece's
`SelectablePiece` (its box and baseline in the owner's selection space, its
group, the group's `SelectableGroupKind` and its table cell), the painted
width of a span of a piece's text, and what to repaint when the selection
changed. The selection keeps no copy of the text. Points the owner forwards
are in the same space as the pieces' boxes: content coordinates for a
scrolling control, or window coordinates for a selection that spans several
controls.

Copying joins pieces by their groups: a tab for each cell passed in a table
row; a line break between lines of code and between table rows; a space
where prose wrapped; a blank line between any other two groups. Spaces
before a break are dropped.

A selection change only repaints. The selection never lays out: a press, a
drag or a key costs a repaint of the pieces whose selection changed, and
the hit test and the paint read the owner's laid pieces. The selection
belongs to its owner's UI thread.
