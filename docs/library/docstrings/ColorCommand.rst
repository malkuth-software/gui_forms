The value command of a color picker: a shared Command, a color and the recent colors.

A color command is a ribbon value command (owner decision RB-13). It holds a
shared `Command`, whose identity and state it shares, and adds a typed
color, or none for Automatic (the program's default color). Committed
colors become the recent colors, most recent first, which every
`RibbonColorPicker` bound to the command shows.

Parameters
----------
command
    The shared `Command`. A null command throws `std::invalid_argument`.

Properties
----------
command
    The shared `Command`.
stable_id
    The command's stable ID.
state
    The command's state.
value : default none
    The color, or none for Automatic. `set_value` is the program's change:
    it raises `value_changed` when the value differs and invokes nothing.
recent_colors
    Recently committed colors, most recent first, without repeats, at most
    `ColorCommand::maximum_recent_colors` (10).

Events
------
value_changed
    Raised after the value changes, by `set_value` or `commit`.

Methods
-------
commit
    The user's choice: sets the value (raising `value_changed` when it
    differs), moves a color to the front of the recent colors, then
    executes the command with the given source. Returns false, changing
    nothing, while the command is disabled. Automatic is a value but not a
    recent color.
clear_recent_colors
    Forgets the recent colors.

See Also
--------
RibbonColorPicker : The picker that shows and commits it.
FontCommand : The font control's value command.

Notes
-----
Events arrive on the UI thread; on a commit `value_changed` comes first and
then the command's `invoked`. There is no live preview.

Examples
--------
A text color command:

.. code-block:: cpp

   std::shared_ptr<gf::Command> colour = std::make_shared<gf::Command>("doc.colour", "Font colour");
   std::shared_ptr<gf::ColorCommand> command = std::make_shared<gf::ColorCommand>(colour);
   (*command).commit(stxlib::Optional<gf::Color>::of(gf::Color::rgba(192, 0, 0)), "doc.picker");   // dark red, now the first recent color
