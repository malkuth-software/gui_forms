A ribbon drop-down color picker: a split button over a palette overlay.

A color picker is a small split button. Its face shows
an icon over a bar of the current color and applies that color again; its
arrow opens a palette overlay below it holding Automatic, a grid of palette
colors ten to a row, and the recent colors. Bound to a `ColorCommand` the
picker shows and commits the command's value; without one it keeps its own.
A `Ribbon` hosts it as `RibbonCommandKind::color_picker` on one row.
Windows Forms has no counterpart; the control follows the font and
highlight color buttons of the Microsoft Office ribbon.

Parameters
----------
stable_id
    Identity of the picker. Its palette's content is named
    ``<stable_id>.palette``.

Properties
----------
command
    The `ColorCommand` it shows and commits to, or null.
value
    The color shown, or none for Automatic: the command's, or the picker's
    own. `set_value` sets it as the program does.
palette : default the ten standard colors
    The palette colors. `set_palette` throws `std::invalid_argument` for an
    empty palette, a repeated color, or more than
    `RibbonColorPicker::maximum_palette` (60).
image
    The face's icon, over the color bar.
text : default ``"Colour"``
    The picker's accessible name, with an optional mnemonic.
natural_size
    The size the picker measures at the current text scale (34 by 22 units
    at text scale 1).
palette_open
    Whether the palette is open.
palette_overlay
    The palette's content control, null before the first opening.
realized_entries
    The open palette's entries, their parts and states, in the palette's
    local coordinates.
parts
    The picker's own parts, in local coordinates after layout: ``region``;
    ``face``, the left part that applies the color again, and ``arrow``,
    the rest, with ``arrow_glyph`` centered in it (each with hot, pressed or
    disabled, and ``arrow`` open while the palette shows); ``icon``, the
    `image` over the bar, absent without one; ``color_bar``, the well under
    the icon; ``color_sample``, the fill inside the well carrying the value
    as its content color, absent for Automatic; and ``focus``.

Events
------
value_changed
    Raised after the value shown changes, by the user or the program.
palette_open_changed
    Raised when the palette opens or closes.

Methods
-------
open_palette
    Opens the palette below the picker; false while disabled, already open or
    not attached to a window. Opened by keyboard, the keyboard starts on the
    current color.
close_palette
    Closes the palette.

See Also
--------
ColorCommand : The value command it commits to.
Ribbon : The ribbon that hosts it.

Notes
-----
A click on the face (or Enter, Space or the press action) applies the
current color again. The arrow, Down, F4 or the show-menu action opens the
palette. In the palette the arrows move through the entries (Up and Down to
the nearest entry of the row above or below), Home and End go to the ends,
Enter, Space or a click commits and closes, and Escape or a click away
closes without a choice; focus returns to the picker.

The picker publishes ``region``, ``face``, ``icon``, ``color_bar`` (a well),
``color_sample`` (a fill inside it carrying the value as its content color,
absent for Automatic), ``arrow``, ``arrow_glyph`` and ``focus``, and declares
the ``palette_entry`` item system (``entry_face``, ``entry_well``,
``entry_sample`` (a fill carrying the entry's color; none for Automatic),
``entry_label``, ``entry_focus``; hot, selected, focus_visible) whose
entries the open palette shows. To accessibility it is a `split_button` whose value
is the color (``"#C00000"``, or ``"Automatic"``); the palette's entries are
positioned buttons, the current one selected.

Every part paints by role. The color samples are fills with a content
color: drawn exactly as given, also in high contrast, where their wells keep
them outlined, and while the picker is disabled, when the wells, edges and
labels show the state.

The palette has no theme color shades and no "More colors" entry, and an
entry under the pointer is not previewed in the document.

Examples
--------
A text color picker:

.. code-block:: cpp

   std::shared_ptr<gf::ColorCommand> command =
       std::make_shared<gf::ColorCommand>(std::make_shared<gf::Command>("doc.color", "Font color"));
   std::shared_ptr<gf::RibbonColorPicker> picker =
       gf::make_control<gf::RibbonColorPicker>(gf::StableId("doc.color-picker"));
   (*picker).text = "Font &color";
   (*picker).command = command;
