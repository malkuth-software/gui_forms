The help viewer: a top bar, the navigation pane (Contents, Index and
Search, as tabs) docked beside the page (a find bar, a `HelpBook` and a
status strip).

The top bar holds Hide and Show, Back, Forward, Home, Print, Find, Show me,
Dock or Window, the way back to the program's built-in language, the
search field and, docked, a close box. The pane and the page are a
`DockSite` over a locked `DockWorkspace`: the pane is held between its
minimum and its largest width and collapses to a side strip when the viewer
is narrow; the page has no tab. The viewer can be placed in any window or
dock panel; `HelpBookWindow` presents it in a window of its own. It shows
one compiled language's help section, never opens a file or a network
resource, and passes external links, popups and Show me links on. Its
search is the section's `HelpIndex`, the engine the help tools use. It
takes the place of the HTML Help viewer that Windows Forms' `Help` class
opens.

Parameters
----------
stable_id
    Identity of the control, unique within its window.

Properties
----------
section
    The `HelpBookSection` shown (shared, read-only). `set_section` fills the
    contents and the index and shows the home page.
labels
    The words the viewer shows (`HelpBookViewerLabels`), translated with the
    program's text; its ``built_in_language`` is the name of the program's
    built-in language, in that language, and empty hides the way back.
    `set_labels` changes them.
presentation
    Whether the viewer is the docked book or the help window's
    (`HelpViewerPresentation`); `set_presentation` changes it.
navigation_visible
    Whether the navigation pane shows; Hide pins it to its strip.
    `set_navigation_visible` changes it.
index_row_count
    The Index tab's rows: one per keyword and subkeyword, in index order.
chooser_records
    The records the chooser offers (stable IDs) when an index row names
    several; empty while it is closed.
search_results
    The Search tab's list: the places of the names as typed, or of the
    last full search's hits, in the order shown, each ``<stable id>`` or
    ``<stable id>#<anchor>``. The places come from the index, so a section
    given an index of its own source opens on its records all the same.
status_text
    The status strip's text: the hovered link's target, else the page.
book
    The viewer's `HelpBook`, the pane that shows the page.
contents_tree
    The Contents tab's `TreeView`, named ``<stable_id>.contents-tree``.
index_field
    The Index tab's `TextBox`, named ``<stable_id>.index-field``: typing in
    it moves the index list to the first matching keyword.
search_field
    The top bar's search `TextBox`, named ``<stable_id>.search-field``:
    typing lists names in the Search tab, Enter opens the results page.
find_field
    The find bar's `TextBox`, named ``<stable_id>.find-field``.
dock_site
    The `DockSite` that holds the pane and the page.
workspace
    The viewer's `DockWorkspace`; its layout is locked to the user.
snapshot
    The viewer's counters (`HelpBookViewerSnapshot`): history size and
    position, navigations, searches, the last search's status and hit
    count.
current_page
    The history entry shown: a stable ID, or ``search:`` and a query.

Events
------
navigated
    Raised when a page is shown, with its history entry.
external_link
    Raised when an external link is followed; the application decides what
    to do with it.
popup_requested
    Raised when a popup link is followed; the help system shows the popup.
show_requested
    Raised by a Show me link, its mark or the Show me button; the help
    system reveals and rings the control the link names, invoking nothing.
print_requested
    Raised when printing is asked for, with a `HelpPrintRequest`: the page
    shown, or the contents book under it. A handler that prints sets
    ``handled``; otherwise the viewer prints the page through `PrintDialog`,
    the host's print facility. Print is shown only where the host prints
    (``HostCapability::printing``).
status_changed
    Raised when the status strip's text changes.
presentation_requested
    Raised when Dock or Window is pressed; the help system swaps
    presentation.
close_requested
    Raised by the docked book's close box.
built_in_language_requested
    Raised when the user chooses the way back to the built-in language; the
    help system switches help to that language and gives the viewer the new
    section.

Methods
-------
initialize_control_tree
    Makes the viewer's panes; `make_control` calls it once, after
    construction.
set_home
    Names the home page by its stable ID; empty takes the contents' first
    page.
show
    Opens a record at an anchor, adding it to history and selecting it in
    the contents; false, changing nothing, for a record the section does not
    hold as a page.
show_address
    Opens an index address, ``<stable id>`` or ``<stable id>#<anchor>``.
show_contents
    Selects the Contents tab.
show_index
    Selects the Index tab with a keyword typed.
show_search
    Types a text in the search field and opens its results page.
select_tab
    Selects a navigation tab.
back
    Shows the page before the current one in history (Alt+Left); false
    when there is none.
forward
    Shows the page after the current one in history (Alt+Right); false when
    there is none.
home
    Shows the home page (Alt+Home) as `show` does, adding it to history;
    false when there is no home page or the section does not hold it.
locate
    Selects the page shown in the contents.
adopt_history
    Takes another viewer's history, its place in it and whether its
    navigation shows, and shows its page: Dock and Window carry history
    over.
set_images
    Sets the PNG resources the pages may show (`HelpBookImage`).
open_index_row
    Opens an index row: its record, or the chooser when it names several;
    false when the row is out of range.
open_chooser_entry
    Shows one of the records the chooser offers, by its position in
    `chooser_records`; false for a position past the end or with no
    section.
open_search_result
    Opens one of the Search tab's rows.
show_find
    Shows the find bar with a text and marks its matches (Ctrl+F).
hide_find
    Hides the find bar (Escape).
show_me
    Raises `show_requested` for the page shown: its own control when it is
    a control's page, else the first control its body shows; false when the
    page names none.
set_status
    Puts the help system's announcement of a Show me in the status strip,
    which is a polite live region while it carries one.

See Also
--------
HelpBook : The page.
HelpBookSystem : A program's help, opened by F1, docked or in its window.
DockSite : The docking surface the viewer is built on.

Notes
-----
History keeps at most `maximum_history` pages; the oldest goes first. Alt+C,
Alt+N and Alt+S select Contents, Index and Search; F6 moves between the
navigation pane and the page; Alt+Left and Alt+Right move in history and
Alt+Home goes home; Ctrl+F finds in the page and Escape closes the find
bar; Ctrl+P prints. Contents and index rows are made once per section; a
page is laid out when it, the width, the fonts or the text metrics change.
