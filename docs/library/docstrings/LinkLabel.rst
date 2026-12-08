Underlined text that the user clicks like a hyperlink.

A link label shows its caption in the theme's link color with an underline.
Clicking it, pressing Space or Enter while it has focus, or pressing its
mnemonic marks it visited, which changes it to the visited-link color, and
then raises `clicked`; the application does the navigation, such as showing a
help page or opening details. The whole caption is one link. Use a `Label`
for text that does nothing, and a `Button` for an action that should look
like a command.

Parameters
----------
stable_id
    Identity of the control, unique within its window. Logs, automation and
    semantic actions address the control by this ID.
text
    Caption. `&` marks the next character as the mnemonic, so `"&Details"`
    responds to Alt+D; write `&&` for a literal ampersand.

Properties
----------
visited : default ``false``
    Whether the link draws in the visited color. Activation sets it to true;
    set it back to false yourself if the target can become new again. It
    raises no event.
parts
    The geometry of the published parts, as fields: `region`; `label`, the
    text's line box on the baseline, inset 2 units from the left; `underline`,
    the 1-unit stroke 1.5 units below the baseline, as wide as the text;
    and `focus`, the whole control.
states
    The published anatomy states, as fields: `ButtonBase`'s, plus `visited`
    while `visited` is set.

See Also
--------
Label : Static text without interaction.
Button : A push button for commands.
ButtonBase : Input, mnemonics and command binding shared with buttons.

Notes
-----
When the user activates the link, `visited` becomes true first and `clicked`
is raised afterwards, so a handler already sees the visited state.

The link is drawn as one line of text at the left, vertically centered, with
an underline as wide as the text, in the text color of the theme's `link`
recipe family, or of `visited_link` once visited, for the control's state:
the built-in theme gives every enabled state its compatibility style's
`link` or `visited_link` color (hover does not change it) and the disabled
state its `disabled_text`. A style set with `set_style` keeps its own
`link`, `visited_link` and `disabled_text` outside high contrast. The
``underline`` part is drawn by the ``glyph`` role with the ``underline``
mark, in the text's color. A link draws no plate. It does not draw the inherited
`image`, and ignores `text_alignment` and multi-line captions. A focus
rectangle is drawn around it when it has keyboard focus.

Input is that of `ButtonBase`: the link takes focus when clicked, and is
activated by a click, by Space or Enter on release, by Alt with its mnemonic,
and by `perform_click`.

The control publishes the accessibility role `link`, with the value
`visited` or `unvisited`. Its name is the accessible name, or else the caption
without the mnemonic marker.

Examples
--------
Show details when the link is clicked:

.. code-block:: cpp

   struct Report final : gf::Component {
       std::shared_ptr<gf::LinkLabel> details =
           gf::make_control<gf::LinkLabel>(gf::StableId("report.details"), "Show &details");
       bool showing = false;

       Report() { gf::on((*details).clicked(), *this, &Report::on_details); }
       void on_details() { showing = true; }
   };

   void example() {
       Report report;
       (*report.details).perform_click();   // report.showing and visited.read() are now true
   }
