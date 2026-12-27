(host-dialogs)=
# Host dialogs

A GUI.Forms common dialog or message box is a request to the host (`dialogs`
capability): the component sends its settings, the host shows its platform's own dialog,
and the result comes back in a portable shape. `OpenFileDialog`, `SaveFileDialog` and
`MessageBox` keep Windows Forms' settings and defaults, so a ported dialog asks the same
questions on macOS and Linux. A dialog runs a nested loop, as `ShowDialog` does
([Order of events in a GUI.Forms window](order-of-events-in-a-window.md#rules)).
`OpenFileDialog::begin_dialog` (`HostServices::begin_dialog`) begins the dialog instead,
and its end is raised later as `dialog_ended`. Outside a guest the dialog still runs as
`show_dialog` runs it and ends before `begin_dialog` returns. A guest runs no loop of its
own, so `begin_dialog` is its one way to the file-open chooser
([GUI.Forms as a guest UI](guest-ui.md#dialogs)).

## File dialog settings

`OpenFileDialog` and `SaveFileDialog` send their settings in their host requests
(`HostOpenFileDialogRequest`, `HostSaveFileDialogRequest`), and each host applies them to
its own dialog.

| Setting | Request field | macOS | Linux (X11) | Windows |
| --- | --- | --- | --- | --- |
| `initial_directory` | `initial_directory` | the panel's folder | the listing's folder | the dialog's folder |
| `filter`, `filter_index` | `filters`, `initial_filter` | a filter menu | a filter box | file types |
| `multiselect` | `allow_multiple` | yes | yes | yes |
| `default_ext`, `add_extension` | `default_extension` | yes | yes | yes |
| `overwrite_prompt` | `confirm_overwrite` | always asks (`NSSavePanel`) | asks | asks |
| `check_file_exists` | `check_file_exists` | open: always on; save: told, shown again | refused, the dialog stays open | `FOS_FILEMUSTEXIST`, the dialog stays open |
| `check_path_exists` | `check_path_exists` | always on | refused, the dialog stays open | `FOS_PATHMUSTEXIST`, the dialog stays open |
| `create_prompt` (save) | `create_prompt` | asked; No shows the panel again | asked; No keeps the dialog open | `FOS_CREATEPROMPT`, asked by the shell |

The defaults are Windows Forms': opening checks that the file and its folder exist;
saving checks the folder only, and asks before replacing a file but not before creating
one.

Through the C ABI, `gf_dialog_request.flags` carries the checks, so that a request with
no flags keeps those defaults:

| Flag | Kind | Effect |
|---|---|---|
| `GF_DIALOG_FLAGS_ALLOW_MISSING_FILE` | open | turns `check_file_exists` off |
| `GF_DIALOG_FLAGS_REQUIRE_EXISTING_FILE` | save | turns `check_file_exists` on |
| `GF_DIALOG_FLAGS_ALLOW_MISSING_FOLDER` | open and save | turns `check_path_exists` off |
| `GF_DIALOG_FLAGS_CREATE_PROMPT` | save | turns `create_prompt` on |

A flag the dialog kind does not read is refused.

## File dialogs on Windows

The open, save and folder dialogs are the shell's common item dialog
(`IFileOpenDialog`, `IFileSaveDialog`). There is no fixed path buffer and no `MAX_PATH`
limit, and a chosen path that cannot be converted to UTF-8 is a failure.

The dialog's options follow the request (`open_dialog_options` and
`save_dialog_options` in the Windows host). They start from the shell's own defaults,
some of which set these flags, and each flag is set when its setting holds and cleared
otherwise:

- For `IFileOpenDialog`, `FOS_FILEMUSTEXIST` is set exactly when `check_file_exists`
  holds, and `FOS_PATHMUSTEXIST` exactly when `check_path_exists` holds. With
  `check_file_exists` false, a typed name of a missing file is returned as chosen.
- For `IFileSaveDialog`, `FOS_FILEMUSTEXIST` follows `check_file_exists`,
  `FOS_PATHMUSTEXIST` follows `check_path_exists`, `FOS_CREATEPROMPT` is set exactly when
  `create_prompt` holds, and `FOS_OVERWRITEPROMPT` follows `confirm_overwrite`.

A name the dialog refuses never reaches the result: the shell keeps its dialog open, as
the other hosts do. Options the shell refuses fail the request (`backend_failure`)
instead of showing a dialog with its own checks. In the tests repository,
`open_file_dialog_tests` and `save_file_dialog_tests` check what the component sends,
and `gui_forms_windows_live_idle_tests` checks each flag on the computed options and on
real dialog objects, which are created but not shown.

## Message boxes

`MessageBox` sends `HostMessageDialogRequest`. Its `icon_image` carries the stock icon
GUI.Forms bakes for its `icon` (`stock_alert_icon_image`), so the icon matches the theme
on every platform.

| Host | Icon |
|---|---|
| macOS | the baked icon, in the alert |
| Windows | the baked icon, in place of the system icon in the native message box |
| Linux X11 | the host's own icon |

On Windows, for the length of the `MessageBoxW` call, a thread-local CBT hook meets the
box as it is activated and gives its icon control (the static `SS_ICON` child an
`MB_ICON*` style creates) the picture, fitted to the control's size. This changes the
presentation only: without a picture, with no icon, or when a step fails, the box keeps
the system icon, and the result is the same. `gui_forms_windows_message_box_tests` shows
real boxes and reads the icon control's pixels.

## Under a model's call

A host dialog raised while a model's call runs is never shown as the native panel.
`HostServices::show_dialog` gives it to the model: an answer the call carried
(`on_unsaved`, `on_dialog`) answers it at once; otherwise it becomes a virtual dialog
that the model reads with `dialogs` and answers with `dialog_answer`. The dialog holds
the program's windows as the native panel would, and the host turns its loop nested
until the answer comes (`HostServices::run_nested_turns_impl`). The program's code reads
the same `HostDialogResult` either way. A path the model gives must lie in the dialog's
own folder or a declared one. A user who takes control back cancels the dialog. See
[GUI.Forms MCP limits and failures](mcp-limits-and-failures.md).

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| An open or save dialog | `OpenFileDialog`, `SaveFileDialog` with `ShowDialog` | The same components and settings, sent as a host request on every platform |
| A message box | `MessageBox.Show` | `MessageBox`, with the theme's stock icon |
| Paths longer than `MAX_PATH` | Depends on the dialog and the manifest | No path buffer and no `MAX_PATH` limit on Windows |

## See also

- [GUI.Forms host capabilities](hosts-and-capabilities.md)
- [GUI.Forms application and windows](application-and-windows.md)
