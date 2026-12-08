Editable text a consumer lays out and renders itself, edited by GUI.Forms.

The content editing mode: the consumer shapes and draws the text with its
own engine and fonts, and GUI.Forms keeps the editing logic. The editor
holds the text and edits it through the same engine as `TextBox`: the caret
and selection, the editing keys and input methods, undo and redo, the
clipboard, and the publication of the text, selection, caret and text layout
to assistive technology. The consumer hands back the positions of its lines,
clusters and, where they do not stand at cluster edges, its carets
(`ContentTextLayout`), and publishes the pixels through the
`ContentFrameSink` that `open_frames` returns, from any thread.

It is an integrity boundary, not a security boundary. Every layout is
validated against the text before use and every frame before a byte is
read; a refusal changes nothing. Text the consumer cannot lay out is still
edited, undone and published by GUI.Forms.

Parameters
----------
stable_id
    Identity of the editor, unique within its window. Logs, automation and
    semantic actions address it by this ID.
initial_text
    The starting text (UTF-8), with no undo history and the caret at the
    end.

Properties
----------
text
    A copy of the text (UTF-8). The setter `set_text(text)` replaces it
    without undo history, putting the caret at the end, and throws
    `std::invalid_argument` for text that is not valid UTF-8.
text_revision
    Grows with every change of the text; a layout names the revision it was
    made for.
read_only
    Whether the text refuses edits (`set_read_only`).
multiline
    Whether Enter inserts a line break and Up, Down, Home and End move by the
    layout's lines (`set_multiline`); false by default.
accepts_tab
    Whether Tab inserts a tab character in a multiline editor
    (`set_accepts_tab`), as Windows Forms' `AcceptsTab`; false by default,
    which leaves Tab to focus navigation. A single-line editor always passes
    Tab on, and so does any editor while an input method composes or while
    Ctrl or Command is held.
draws_selection
    Whether the editor draws the selection highlight and the caret over the
    consumer's frame (`set_draws_selection`); true by default. A consumer that
    draws them itself reads `caret_rectangle` and `selection_rectangles`.
layout_current
    Whether the adopted layout is for the current revision.
live_surface
    The `LiveSurface` the frames go into; null before `open_frames`.
caret_rectangle
    The caret's bar in local coordinates, from the current layout; none
    without one.
selection_rectangles
    The selection's boxes in local coordinates, one for each part of a
    cluster it covers.
selection_quads
    The selection's boxes as `ContentQuad` corners mapped by the layout's
    transform: exact for turned or sheared text, where
    `selection_rectangles` gives only each quad's bounds. Without a
    transform each quad's corners are its rectangle's. Empty without a
    current layout.
composition_rectangles
    The boxes of `composition_range`, the input method's unfinished text,
    in local coordinates by the current layout, one per cluster part, for a
    consumer that underlines it. Empty without a composition or a layout.
composition_quads
    The same boxes as `composition_rectangles`, as quads mapped by the
    layout's transform.
can_redo
    Whether redo would change the text.
parts
    The geometry of the published parts, as fields: `scrollable`, the
    `ScrollableControl` parts (its `focus` covers the client area); then
    `content`, the consumer's frame, present once `open_frames` has made a
    surface; `caret`, the bar while it shows (focused, in the blink's on
    phase, with an empty selection and a current layout); and `selection`,
    the union of the highlight's boxes, drawn in the selected and focused
    states.
states
    The published anatomy states, as fields: `normal`, `enabled`,
    `disabled`, `focused`, `focus_visible`, and `read_only` while the editor
    refuses edits.

Events
------
layout_requested
    Raised with the new revision when the text changed or the region's size
    did: lay out `text()` and call `submit_layout`.
text_changed
    Raised with the new text after every change.
selection_changed
    Raised with the new selection.

Methods
-------
submit_layout
    `submit_layout(layout)` validates a layout and adopts it, returning
    `ContentLayoutResult::accepted`, or why it was refused (a stale revision,
    too many entries, a range or boundary that does not fit the text, a
    cluster that does not cover its line, a box that is not finite, caret
    stops out of order).
open_frames
    `open_frames(opaque)` opens the channel the consumer publishes the
    editor's frames through, revoking any earlier one.
position_at
    `position_at(point)` returns the text offset nearest a local point by the
    current layout (the end of the text without one).
redo
    Redoes the last undone edit; returns whether the text changed.
delete_selection
    Removes a nonempty selection as one undo step, through the read-only
    state, the edit filter and the limits, as `TextBox` does. Raises
    `text_changed` and `layout_requested`, but not `user_edit`, which
    reports only the user's input. Returns false, changing nothing, when the
    editor is read-only, the filter refuses the edit or the selection is
    empty.
content_text_editor_property_entries
    The property table: `Panel`'s entries, then `draws_selection` and
    `multiline`, so a `.form` or a composite's `.control` document sets them
    (``<content-text-editor multiline="false" draws-selection="false"/>``).
    Neither raises a change event and neither is bindable.

See Also
--------
ContentSurface : A region whose frames a consumer renders, without editing.
TextBox : The editor whose engine this one shares, with GUI.Forms' own layout.

Notes
-----
The protocol runs on the UI thread. Each change of the text raises
`layout_requested`; the consumer lays out the text and submits the layout for
that revision, then publishes a frame. Until a current layout arrives, keys
that move by grapheme or word, editing, undo and the clipboard work as ever;
the caret and selection are not drawn, Up and Down do nothing, the pointer
places the caret at the end, and the published text layout holds the
graphemes with empty boxes. A layout made for an earlier text is never
applied to a later one.

Lines and clusters are in text order. Each line with text must be covered by
its clusters from its start to its end, without gaps; a line break belongs
to no line. A caret inside a cluster of several graphemes (a ligature)
divides it by its bytes unless a caret stop names that offset.

Examples
--------
Supply a one-line layout with a fixed advance:

.. code-block:: cpp

   std::shared_ptr<gf::ContentTextEditor> editor =
       gf::make_control<gf::ContentTextEditor>(gf::StableId("notes"), "hi");
   gf::ContentTextLayout layout;
   layout.text_revision = (*editor).text_revision();
   layout.lines.push_back({.range = {gf::Utf8Offset(0U), gf::Utf8Offset(2U)}, .bounds = {0.0, 0.0, 20.0, 16.0}});
   layout.clusters.push_back({.range = {gf::Utf8Offset(0U), gf::Utf8Offset(1U)}, .line = 0U, .bounds = {0.0, 0.0, 10.0, 16.0}});
   layout.clusters.push_back({.range = {gf::Utf8Offset(1U), gf::Utf8Offset(2U)}, .line = 0U, .bounds = {10.0, 0.0, 10.0, 16.0}});
   const gf::ContentLayoutResult result = (*editor).submit_layout(layout);
   if (result != gf::ContentLayoutResult::accepted) return;   // refused: the editor keeps no layout
