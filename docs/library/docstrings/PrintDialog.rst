Printing for every program: a program's sheets go to the host's print
facility, Windows Forms' `PrintDialog` and `PageSetupDialog` in one.

The sheets come from a `HostPrintSource`, which renders each one when the
facility asks for it, so a long job never holds every sheet's pixels. On
macOS (`NSPrintOperation`) and Windows (the common print dialog, then GDI)
the facility asks for the printer, copies and paper in its own dialog
(``HostCapability::print_dialog``), and `print` returns once the job is
handed over. On Linux and FreeBSD the facility is ``lp``. There the dialog
asks those questions in GUI.Forms' print settings panel, an owned in-window
overlay with the paper size and margins (A4, Letter, Swap orientation), the
printer ``lpstat`` names, and copies. The job is printed as PostScript when
the panel is accepted. The host services keep the answers for the next
job. A program shows Print only where `available` says the host prints. The
control is absent elsewhere, never dead.

Parameters
----------
stable_id
    Identity of the component; the panel's stable IDs are made under it.

Properties
----------
labels
    What the print settings panel says (`PrintDialogLabels`), in the
    program's language; English by default.
is_open
    Whether the print settings panel is open.
settings_panel
    The open panel, for automation and tests; null while closed.

Events
------
closed
    Raised once for each `print` or `page_setup` that returned true, with a
    `PrintDialogResult`: accepted, cancelled (the host's dialog, the panel,
    Escape, or the owner's window going away), or failed with the host's
    status.

Methods
-------
available
    Whether an owner's window prints (its host services report
    ``HostCapability::printing``).
print
    Prints a source's sheets of a given size, as a job with a given title.
    Returns false, doing nothing, when the window does not print, the dialog
    is open, or the source is null. Throws `std::logic_error` for a disposed
    dialog.
page_setup
    The host's page setup where it has one, else the panel without the
    printer and copies.
close
    Closes an open panel as Cancel does.

See Also
--------
HostServices : ``print_sheets``, ``show_page_setup`` and ``list_printers``.
HelpBookViewer : Prints its page through this dialog.

Notes
-----
UI thread of the owner's window. Disposing or destroying an open dialog
closes its panel without raising `closed`.
