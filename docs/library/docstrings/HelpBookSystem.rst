A program's help: it holds the help text of the program's language files,
compiles the help book from it and the program's windows, and shows it on
F1, in What's This mode, on window cards and from the ribbon.

The system holds the program's language-file catalog (`LocaleCatalog`: the
built-in locale file, the help fields the attached windows' controls hold in
code, a translation and the user's overrides) and its help view
(`HelpCatalog`). It compiles the help book section from that view, the
attached windows' structure and the declared help topics, and presents it:

- F1 shows the focused control's page, walking up to the window's page and
  then home when the control has none;
- Shift+F1 enters What's This mode: the pointer becomes the help cursor,
  the next click shows the clicked control's help in a paper popup, and
  Escape leaves the mode;
- a window card shows a control's help line and "More..." to its page;
- the ribbon's help button and a `RibbonToolTip`'s F1, and a
  `HelpProvider`'s requests, routed by the program, show help too.

Pages show in an embedded viewer when one is set (`set_viewer`), else in a
`HelpBookWindow` owned by the first attached window that has a handle: the
window is the library's default, and a program opts into a docked book by
offering its viewer (`offer_docked_viewer`), after which the viewers' Dock
and Window buttons swap presentation, carrying history over. Show me
(`show_control`) finds a control or a ribbon item in the attached windows,
reveals the tab it is on, rings it and announces it, never invoking it. The
help tools a model calls (``helpbook_open``, ``helpbook_show``,
``helpbook_search``) reach the first system made. The
system never opens a browser, a file or a network resource: external links
are raised to the program, and so is printing, which the viewer does itself
through the host's print facility (`PrintDialog`) when no handler does. Windows Forms' counterpart is the
`Help` class with `HelpProvider` and a compiled HTML Help file; GUI.Forms
builds its help book from the program's own text instead.

Parameters
----------
options
    The `HelpBookSystemOptions`: the prefix of every stable ID the system
    makes, the built-in language's tag, the help window's title and size,
    the home page, the viewer's and the book's labels, the "More..." text,
    the images, the compile options and the popup's width.

Properties
----------
locale
    The language files' text: every field the loaded files give, and the
    program's own values as of the last compile.
options
    The options the system was made with.
popup_open
    Whether a paper popup is open.
popup_book
    The popup's `HelpBook`.
help_mode_active
    Whether What's This mode is on.
active_viewer
    The viewer pages show in: the embedded one, or the help window's.
snapshot
    The system's counters (`HelpBookSystemSnapshot`): compiles, rejections,
    requests, pages shown, popups, help-mode entries, external links,
    controls shown, attached windows, and whether a popup or help mode is
    on.
presentation
    Where help shows (`HelpViewerPresentation`): the docked viewer or the
    help window. `set_presentation` moves it, with the shown viewer's
    history.
built_in_section
    The section compiled in the built-in language only, with every compile:
    what the help tools and the skill's task files read.
built_in_generation
    Counts changes of the built-in text's digest; a translation leaves it.

Events
------
external_link
    Raised when an external link is followed; the program decides what to
    do with it.
print_requested
    Raised when printing is asked for, with a `HelpPrintRequest`; a handler
    that prints sets ``handled``, else the viewer prints the page.
presentation_changed
    Raised when help moves between the window and the docked viewer; the
    program shows or hides its help panel.
docked_close_requested
    Raised by the docked book's close box; the program hides its help panel.
docked_shown
    Raised when a page goes to the docked book; the program shows its help
    panel if it is hidden.

Methods
-------
catalog
    The help view of `locale`. Every load and the way back replace it from
    `locale`, so a direct edit lasts only until the next one.
load_built_in
    Reads the built-in locale file, which must be for the options' built-in
    language, into the built-in layer. A refused file changes nothing;
    rejected fields are left out and listed in the result.
load_translation
    Reads a translation's locale file, for another language than the
    built-in one, as the translation layer; it replaces the previous
    translation, and the user's overrides for another language go. A
    refused file changes nothing; rejected fields are left out and listed
    in the result. An accepted file replaces `catalog` from `locale`.
load_user_overrides
    Reads the user's own locale file for the language in force, which wins
    over the translation and the built-in text field by field. A file for
    another language is refused and changes nothing.
    `clear_user_overrides` drops them.
use_built_in_language
    Shows help in the built-in language only, whatever the translation and
    the user's file say: the way back the viewer's built-in-language link
    turns on.
export_template
    Exports the template translators work from: the declared topics, the
    built-in file and the attached windows' program values, with the
    built-in text as values and, for the translation's language, its
    translations over them; never the user's overrides. An empty language
    exports the built-in one.
resolve_field
    One field of a record as it shows, with the layer it came from.
compile
    Compiles the section and shows it in the viewers. The result keeps the
    rejections; the section holds every record that compiled.
set_section
    Uses a section compiled elsewhere instead of compiling; `section`
    returns the section, compiled first when the catalog changed after the last compile.
attach
    Attaches a window: F1 and Shift+F1 become help keys in it, and its
    structure joins the contents. Its application handle and window ID let
    the help window be owned by it. Detach every attached window before it
    is destroyed.
detach
    Detaches a window: What's This mode in it ends, a popup anchored in it
    closes, and its structure leaves the contents at the next compile.
    Nothing happens for a window that is not attached.
set_viewer
    Shows pages in a given viewer, such as one in a dock panel, instead of
    the help window; null goes back to the window.
offer_docked_viewer
    Offers a viewer in the program's own panel as the docked book: Dock and
    Window then show in the viewers' top bars. Null withdraws it.
show_control
    Show me: finds a control by stable ID in the attached windows, a control
    or a ribbon item, reveals the tab page or ribbon tab it is on, rings it
    with the focus ring until the next input or a few seconds pass, and
    announces it (`HelpShowResult`); it never invokes it.
show_naming_page
    Shows the first page in contents order whose links name a stable ID,
    at the line that does; false when none does.
attach_ribbon_tool_tip
    Answers a `RibbonToolTip`'s F1 with help.
attach_ribbon
    Answers a ribbon's help button with the window card of the ribbon's
    window, beside the ribbon; the ribbon must sit in an attached window.
resolve
    Where help for a control is (`HelpTarget`): the page and the anchor on
    it, or the home page when nothing on the way up had help.
show
    Shows a record at an anchor.
show_help_for
    Shows a control's help: the page `resolve` finds for it, at its anchor.
    False when no page is found or no viewer can be shown.
show_contents
    Opens the viewer (the embedded one, else the help window) on its
    Contents tab, with the tree on the current page and focus in it. False
    when no viewer can be shown, as without application windowing.
show_index
    Opens the viewer on its Index tab with a keyword typed into the index
    field and the list moved to it. False when no viewer can be shown;
    text that is not valid UTF-8 throws `std::invalid_argument`.
show_search
    Opens the viewer on its Search tab with the text typed into the search
    field, and runs the search. False when no viewer can be shown; text
    that is not valid UTF-8 throws `std::invalid_argument`.
show_popup
    Shows the page of a record in a paper popup beside an anchor control.
show_card
    Shows the window card beside an anchor control: its help line and
    "More...", which opens its page; it falls back to the page popup when
    the control has no line.
close_popup
    Closes the paper popup or the window card, whichever is open; nothing
    when neither is.
enter_help_mode
    Enters What's This mode in a window.
cancel_help_mode
    Leaves What's This mode: the help cursor and the mode's layer go and
    the next click reaches its control again. Nothing when the mode is off.
on_help_requested
    Answers a `HelpProvider`'s request with its target's page, unless a
    handler took it, and marks the request handled when a page showed.
    `on_ribbon_button_help` answers the ribbon's help button.
on_ribbon_help
    Answers a `RibbonToolTip`'s F1 or the ribbon's "?": it shows the
    tooltip's help topic, else the item's record, else the help of the
    target control found in an attached window, else the target's record.
on_help_key
    F1 in an attached window: shows the focused control's help, ending
    What's This mode when it is on; true when the key was used.
on_help_mode_key
    Shift+F1 in an attached window: enters What's This mode there, as
    `enter_help_mode` does, and returns its result. With the options'
    ``help_keys`` off, attach registers neither key and the program calls
    these from its own bindings.

See Also
--------
HelpBookViewer : The viewer that shows the pages.
HelpBook : The topic pane.
HelpProvider : Help text and topics for controls.

Notes
-----
The system runs on the UI thread of the attached windows. A
`HelpBookWindow` hides when the user closes it and shows again on the next
open, so its history, tab and pane width carry over; it is destroyed with
its owner window or by its ``close``. Without application windowing, as in a
headless run, it does not open.
