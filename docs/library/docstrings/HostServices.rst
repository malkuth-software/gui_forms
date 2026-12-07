The platform services a window's host offers: monitors, cursor, pointer capture, clipboard, dialogs, sound cues, tray icons, notifications and drags.

Each host (Win32, AppKit, X11, the headless host) derives one class from
`HostServices` and implements its protected `_impl` members with native
calls. The public members are the same on every host: the base class checks
the calling thread, the shutdown state, the host's capabilities, UTF-8 text
and size limits before an adapter runs, and validates what the adapter
returns, so every host refuses and accepts the same requests. A program
reaches the services through `SurfaceRoot::host_services` and asks
`supports` before using an optional service.

Windows Forms spreads these services over static classes: `Clipboard`,
`Cursor`, `Screen.AllScreens`, `NotifyIcon`, `SystemSounds`, the common
dialogs and `Control.DoDragDrop`. In GUI.Forms they are members of one object
per host, and each answers with a `HostServiceStatus` instead of throwing.

Parameters
----------
capabilities
    What the host offers (`HostCapabilities`). A high-integrity build removes
    the services it does not compile, whatever the adapter passes.

Properties
----------
cursor_capabilities
    Whether the host can hide and warp the cursor. Empty off the UI thread
    and after `shutdown`.
cursor_interaction_snapshot
    The state of the cursor-hiding lease: empty, active, released or
    revoked, with the cause and the result of restoring the cursor. Off the
    UI thread it reports `CursorError::wrong_thread`.
cursor_hidden
    Whether a lease from `begin_cursor_hidden` is active. False off the UI
    thread.
sound_cue_coalescing_window
    The interval within which a repeated sound cue plays once. The default
    is 50 ms; zero turns coalescing off. Setting it accepts zero to 5
    seconds (`invalid_argument` otherwise), needs the `sound_cues`
    capability and forgets the last cue, so an earlier cue cannot suppress
    the next one.
snapshot
    A copy of the services' state and counters (`HostServicesSnapshot`):
    capabilities, current cursor and capture, clipboard generation, modal
    depth and its maximum, requests made, refused and completed per
    service, sound policy, live tray icons and notifications, and whether
    the services are shut down.

Events
------
modal_changed
    Raised as `show_dialog` enters and leaves its modal loop, with the
    request ID and the modal depth. An observer's `std::exception` fails
    that dialog with `backend_failure`, and the modal state still unwinds;
    any other exception ends the process.

Methods
-------
query_monitors
    The monitors and their geometry (capability `monitor_geometry`). A
    result whose monitors are not a valid set with exactly one primary is
    reported as `backend_failure` with no monitors. Counterpart of
    `Screen.AllScreens`.
begin_cursor_hidden
    Hides the cursor over `window` and returns a `CursorHiddenLease`; the
    cursor comes back when the lease ends or is revoked. Refused when the
    window is not active, a dialog is open, the window belongs to other
    services, its cursor metrics are stale or not finite, the host cannot
    hide the cursor, or another lease is active (`CursorError::busy`).
warp_cursor
    Moves the cursor to `target`, in the window's logical units, inside its
    client area. `metrics` must be the window's current
    `Window::cursor_metrics`; older metrics are refused as `stale_metrics`.
    The same window conditions as `begin_cursor_hidden` apply, and the host
    must be able to warp. Counterpart of setting `Cursor.Position`.
revoke_cursor_interaction
    Ends an active cursor lease with `cause` and restores the cursor. The
    hosts call it before focus or capture loss, detach and close. A failed
    restoration stays visible on the lease and in
    `cursor_interaction_snapshot`; at close it is retried once.
set_cursor
    Shows one of the portable cursor shapes (capability `cursor`).
    Counterpart of `Cursor.Current` and `Control.Cursor`.
set_custom_cursor
    Shows a `CursorImages` cursor rasterized at `device_scale`. When the
    images are null, cannot be rasterized, or the host refuses them, it
    shows `fallback` instead and remembers the refusal, so the same images
    at the same scale go straight to the fallback. Success means a usable
    pointer, not that the custom image is shown.
set_pointer_capture
    Captures pointer `pointer_id` (default 1) to the window, or releases the
    capture (capability `pointer_capture`). A capture with pointer ID 0 is
    `invalid_argument`; repeating the current state does nothing.
    Counterpart of `Control.Capture`.
read_clipboard_text
    Reads the clipboard's text (capability `clipboard`). Text over 16 MiB or
    not valid UTF-8 is refused as `too_large` or `invalid_utf8`. Counterpart
    of `Clipboard.GetText`.
write_clipboard_text
    Replaces the clipboard's contents with UTF-8 text of at most 16 MiB
    (capability `clipboard`) and advances the clipboard generation.
    Counterpart of `Clipboard.SetText`.
query_auto_complete
    Completion candidates for a prefix from a source the host owns, for
    `TextBox` and `ComboBox` auto-complete. The stock hosts supply none, so
    the base implementation answers `unsupported`. Candidates past the
    request's maximum, empty, holding NUL or not valid UTF-8 are refused as
    `backend_failure`.
show_dialog
    Shows a message, open-file, save-file, folder or color dialog and
    returns when it closes (capability `dialogs`). The request needs a
    nonzero ID that no open dialog uses; at most 8 dialogs nest
    (`modal_limit`). The cursor lease is revoked first, and `modal_changed`
    is raised on entry and exit. A result that does not fit the request
    (wrong ID, a path count the request does not allow, a filter it does not
    name) is reported as `backend_failure`. While a GUI.Forms MCP call is
    running, the dialog is not shown: a message dialog takes the call's
    answer, and a file, folder or color dialog returns an empty result.
play_sound_cue
    Plays a semantic sound cue (capability `sound_cues`). The gain must be
    0 to 1 and the timestamp nonzero and not earlier than the last cue's. A
    gain of 0 plays nothing and counts as muted; the same cue within
    `sound_cue_coalescing_window` of the last plays nothing and counts as
    coalesced. Counterpart of `SystemSounds`.
update_tray_icon
    Replaces a live tray icon's images and tool tip (capability
    `notification_area`), with the same limits as `add_tray_icon`. An
    identity that is not live is `invalid_argument`.
remove_tray_icon
    Removes a live tray icon. Its identity is never reused. An identity that
    is not live is `invalid_argument`.
tray_icon_live
    Whether `icon_id` names a tray icon these services show.
apply_window_backdrop
    Applies the window's granted backdrop to the native window. The window
    calls it when its granted backdrop changes. `opaque` needs no
    capability and never fails; `transparent` needs `transparent_windows`,
    and the two materials need `window_backdrops`. A refused or failed
    request leaves the native window as it was.
apply_system_border_colour
    Colors the platform's own window border, or restores the system's color
    for none. Only Windows 11 draws such a border (`DWMWA_BORDER_COLOR`);
    other hosts refuse as `unsupported`. While a GUI.Forms MCP client drives
    the window, its in-use sign shows in this border. Refused off the UI
    thread and after shutdown; a refusal leaves the border as it was.
shutdown
    Ends the services, once, on the UI thread: revokes the cursor lease,
    gives back a relative pointer, removes every tray icon, forgets live
    notification identities (the notifications stay in the platform's
    list), abandons a running drag without a report and calls
    `shutdown_impl`. Every later request is refused as `after_shutdown`.
cursor_capabilities_impl
    Adapter: what the native cursor can do. The default reports nothing.
cursor_authority_impl
    Adapter: whether the application may hide or warp the cursor over
    `window` now (it is in front and, with `require_pointer`, has the
    pointer). The default refuses as `unsupported`.
hide_cursor_impl
    Adapter: hides the native cursor. The default refuses.
restore_cursor_impl
    Adapter: shows the native cursor again. The default refuses.
warp_cursor_impl
    Adapter: moves the native cursor to a client position in device pixels.
    The default refuses.
query_monitors_impl
    Adapter, required: enumerates the native monitors.
set_cursor_impl
    Adapter, required: shows one portable cursor shape.
set_custom_cursor_impl
    Adapter: shows a rasterized custom cursor image. The default refuses as
    `unsupported`, which makes `set_custom_cursor` show the fallback.
set_pointer_capture_impl
    Adapter, required: captures or releases the native pointer.
warp_pointer_impl
    Adapter: moves the pointer to a finite position in window logical
    units. The default refuses as `unsupported`.
read_clipboard_text_impl
    Adapter, required: reads the native clipboard's text and generation.
write_clipboard_text_impl
    Adapter, required: publishes validated UTF-8 text.
read_clipboard_image_impl
    Adapter: reads a clipboard image as owned premultiplied BGRA8. The
    default refuses as `unsupported`.
read_clipboard_files_impl
    Adapter: reads the clipboard's file paths. The default returns none.
    More than 64 paths, or paths too long, empty or not UTF-8, are refused.
query_auto_complete_impl
    Adapter: answers `query_auto_complete`. The default refuses as
    `unsupported`.
write_clipboard_image_impl
    Adapter: copies a validated image to the clipboard before returning.
    The default refuses as `unsupported`.
withdraw_desktop_notification_impl
    Adapter: takes a notification back from the platform's list. It must
    not fail in a way that leaves the notification there. The default does
    nothing.
show_dialog_impl
    Adapter, required: runs one validated dialog request in a native modal
    loop.
play_sound_cue_impl
    Adapter, required: plays one semantic cue.
shutdown_impl
    Adapter: releases native resources after the services have entered
    their shut-down state. The default does nothing.
update_tray_icon_impl
    Adapter: updates a live tray icon with a validated request. The default
    refuses as `unsupported`.
show_tray_notification_impl
    Adapter: shows a balloon or banner at a live tray icon. The default
    refuses as `unsupported`.
show_tray_menu_impl
    Adapter: shows a native menu at a live tray icon and returns the chosen
    item when it closes. The default refuses as `unsupported`.

See Also
--------
HostWindowing : The host's top-level windows: frames, order and monitors.
CursorImages : Custom cursor images at several scales.
SurfaceRoot : The window root that holds its host's services.

Notes
-----
Threads: every request runs on the UI thread that made the services; from
another thread it is refused as `wrong_thread`. Every refusal is counted in
`snapshot` (`rejected_requests`).

Limits, each enforced before the adapter runs: clipboard text 16 MiB;
dialog text 64 KiB; URLs 8 KiB; 64 dialog filters, extensions and paths; 8
nested dialogs; 16 tray icons with up to 8 images of at most 256 pixels a
side, tool tips of 127 bytes, balloon titles of 63 and text of 255 bytes, 64
menu items; desktop notification titles of 255 and text of 1,023 bytes, and
32 live notifications (showing one more withdraws the oldest).

A high-integrity build compiles out URLs, clipboard images and files,
auto-complete and desktop notifications (clipboard text by option): their
capabilities are never reported and the public members refuse as
`unsupported`.
