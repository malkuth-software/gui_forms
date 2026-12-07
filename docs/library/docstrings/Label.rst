Read-only text that names, describes or reports something.

A label displays text on one line, or wrapped at words to its width, in the
theme's typography for its `text_style_role`. It never takes focus, and
pointer input passes through it to the control underneath. A mnemonic in the
text moves focus to the next control in tab order, so a label such as
`"&Name:"` placed before a `TextBox` gives the field an Alt+N shortcut. Use a
`LinkLabel` for text the user clicks, and a read-only `TextBox` for text the
user should be able to select and copy.

Parameters
----------
stable_id
    Identity of the control, unique within its window. Logs, automation and
    semantic actions address the control by this ID.
initial_text
    Text to display. `&` marks the next character as the mnemonic; write
    `&&` for a literal ampersand. A `\n` starts a new line.

Properties
----------
text : default ``""``
    The text, including any `&` mnemonic marker. Setting a different value
    raises `text_changed`.
font : default empty
    The label's own font. While empty, the label uses the theme's font for
    `text_style_role`; `resolved_font` reports the font in use. It is scaled
    by the window's text scale. An invalid specification throws
    `std::invalid_argument`; writing `std::nullopt` returns to the theme's
    font.
text_style_role : default ``TextStyleRole::body``
    Which theme font the label uses when no font is set: body, control,
    caption, heading, title or monospace.
resolved_font
    The font in use: `font` when set, or else the theme's font for
    `text_style_role`, before the window's text scale.
foreground
    The text color in use: `Control`'s `fore_color` cell when set, or else
    the theme's text color. Writing `std::nullopt` to `fore_color` returns
    to the theme's color.
alignment : default ``HorizontalAlignment::start``
    Horizontal position of each line: start (left; right in right to left), center or end.
vertical_alignment : default ``VerticalAlignment::center``
    Vertical position of the block of lines within the label.
text_wrapping : default ``TextWrapping::no_wrap``
    `TextWrapping::word` wraps lines at spaces to fit the label's width, and
    collapses runs of spaces to one. A word wider than the label, and text
    without spaces such as Chinese or Japanese, breaks between characters.
    Explicit line breaks are kept either way.
line_spacing : default ``1.25``
    Line height as a multiple of the font size, between 0.75 and 3.0; other
    values throw `std::invalid_argument`.
text_case_transform : default ``TextCaseTransform::none``
    Draws ASCII letters in upper or lower case without changing `text`.
maximum_lines : default ``0``
    Largest number of lines to measure and draw; zero keeps every line. The
    accessible name still holds the whole text. Values above 4096 throw
    `std::out_of_range`.
use_mnemonic : default ``true``
    Whether `&` in `text` marks a mnemonic. When false the ampersand is drawn
    and Alt shortcuts are ignored.
parts
    The geometry of the published parts, as fields: `region`, the client
    area, and `label`, the block the laid-out lines fill. The label's states
    are `Control`'s.

Events
------
text_changed
    Raised after `text` changes. It carries the new text.

Methods
-------
label_property_entries
    The property table of `Label`: `Control`'s entries with `fore_color`
    replaced by the resolved color (neither bindable nor nullable; a write
    or reset goes to `Control`'s cell), then its own six: `text`, `font`,
    `alignment`, `vertical_alignment`, `text_wrapping` and
    `maximum_lines`. A derived label joins its table after it.
display_text
    The text as drawn: `text` without the mnemonic marker while
    `use_mnemonic` is set, then upper- or lowercased in ASCII by
    `text_case_transform`. A derived label overrides it to show other text.
paint_label_text
    Paints the given text as the label does: laid out in the arranged
    bounds by `alignment`, `vertical_alignment`, `text_wrapping` and
    `maximum_lines`, in `resolved_font`, each line a piece of the ``label``
    part drawn in `fore_color` when set, else the theme's label color.
sizes_unrequested_extents_from_content
    Returns true: a requested width or height of 0 takes the text's
    extent, the wrapped lines at the arranged width with word wrap and one
    line otherwise.
on_text_changed
    Called after a changed write of `text`, as Windows Forms'
    `OnTextChanged`. The base raises `text_changed`; an override calls the
    base.
on_font_changed
    Called after a changed write of `font`, as Windows Forms'
    `OnFontChanged`. The base does nothing.
on_alignment_changed
    Called after a changed write of `alignment`, as Windows Forms'
    `OnTextAlignChanged`. The base does nothing.

See Also
--------
LinkLabel : Text that the user clicks.
TextBox : Editable, selectable text.
GroupBox : A captioned frame around related controls.

Notes
-----
Alt with the label's mnemonic letter moves focus to the next control after
the label, in tab order, that is a tab stop; the label itself is never
focused. If no such control follows the label, focus stays where it is.

When the label has both a requested width and a requested height, it keeps
that size even with `auto_size`, and unless `auto_size` is on a text change
only repaints it without laying out its container again. This makes
fixed-size labels cheap for values that change often, such as a transfer
rate. A dimension left at zero is measured from the text, and then a text
change also updates layout.

The control publishes the accessibility role `static_text`. Its name is the
accessible name, or else the text without the mnemonic marker and without
`text_case_transform`. The character after the mnemonic marker is its access
key. A label with an empty name is not exposed.

Examples
--------
Give a text field a caption and an Alt shortcut:

.. code-block:: cpp

   std::shared_ptr<gf::Panel> form = gf::make_control<gf::Panel>(gf::StableId("form"));
   std::shared_ptr<gf::Label> caption =
       gf::make_control<gf::Label>(gf::StableId("form.name.caption"), "&Name:");
   std::shared_ptr<gf::TextBox> name =
       gf::make_control<gf::TextBox>(gf::StableId("form.name"));
   (*caption).set_requested_bounds({8.0, 8.0, 60.0, 24.0});
   (*name).set_requested_bounds({72.0, 8.0, 160.0, 24.0});
   (*name).accessible_name = "Name";
   (*form).add_child(caption);
   (*form).add_child(name);
   gf::Window window(form, gf::Size{240.0, 40.0});
   window.dispatch_key(gf::KeyEvent{gf::KeyAction::down, gf::PhysicalKey::n,
                                    gf::Modifier::alt});   // the text box now has focus

A wrapped description limited to two lines, in the theme's caption font:

.. code-block:: cpp

   std::shared_ptr<gf::Label> note = gf::make_control<gf::Label>(
       gf::StableId("export.note"),
       "Exported files keep their names; existing files are never overwritten.");
   (*note).text_style_role = gf::TextStyleRole::caption;
   (*note).text_wrapping = gf::TextWrapping::word;
   (*note).maximum_lines = 2U;
   (*note).set_requested_bounds({0.0, 0.0, 180.0, 0.0});   // fixed width, measured height
