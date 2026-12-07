(host-input-settings)=
# Host input settings and keyboard commands

Each native host reports the platform's input settings to every window and names the
keys of the platform's keyboard conventions. Controls read both from the window, never
from the platform, so a Windows Forms habit such as reading `SystemInformation.DoubleClickTime`
becomes a read of the window's `PresentationSettings`. What each host offers for click
counts, hover and context requests is in
[GUI.Forms mouse events: what each host offers](mouse-events.md#what-each-host-offers).

## Input settings

Every host reports the platform's double-click interval after a window attaches, and
again when the system setting changes (`HostInputSettingsEvent`, protocol version 10).
The window keeps it in its `PresentationSettings` as `double_click_milliseconds`. A
control that tells a slow second click from a double-click, such as a list starting a
label edit, compares against it. `double_click_origin` says where the value came from:
`SettingOrigin::host` for the platform's setting, or `SettingOrigin::default_value` for
the GUI.Forms default of 400 ms (`default_double_click_milliseconds`). The interval lies
between 1 and 5000 ms. A report changes only these two fields, so the application's own
presentation settings stay as they are.

| Host | Source | Refreshed |
|---|---|---|
| Windows | `GetDoubleClickTime` | on `WM_SETTINGCHANGE`, when the value moved |
| macOS | `NSEvent.doubleClickInterval` | on each activation, when the value moved; AppKit posts no change notification |
| Linux X11 | the XSETTINGS manager's `Net/DoubleClickTime` | on the manager's property change, a new manager, or the manager's exit; without a manager, the 400 ms default, reported as a default |
| Headless | a fixed test value, 500 ms (`host::headless_double_click_milliseconds`) | never |

## Pointer settings

`PresentationSettings::pointer` (`PointerSettings`, protocol version 11) holds the drag
size, which a press's movement must exceed before drag and drop starts, and the hover
time and rectangle for `MouseHover`, each with its origin. `native_hover` says the host
reports hover itself (`HostHoverEvent`), which turns the window's own hover timer off.

| Host | Drag size | Hover |
|---|---|---|
| Windows | `SM_CXDRAG`, `SM_CYDRAG` | `WM_MOUSEHOVER` (`TrackMouseEvent`), with `SPI_GETMOUSEHOVERTIME` and the hover rectangle reported |
| macOS | none offered: the 4 by 4 default | the window's timer, 400 ms by default |
| Linux X11 | `Net/DndDragThreshold` (a rectangle twice the threshold) | the window's timer, 400 ms by default |
| Headless | the defaults | the window's timer |

`PointerSettings::menu_show_milliseconds` is how long the pointer rests on a menu row
before its submenu opens, or before another row's open submenu closes. It is 300 ms on
every host (`default_menu_show_milliseconds`). No host reads a platform setting for it,
Windows' `SPI_GETMENUSHOWDELAY` included, and a host's report leaves it as it is, so a
program that sets another delay through `Application::set_presentation_settings` keeps
it.

## Caret settings

`PresentationSettings::caret` (`CaretSettings`, protocol version 13) holds how long a
text caret stays shown or hidden before it toggles: 530 ms by default
(`default_caret_blink_milliseconds`, Windows' default), at most 10,000 ms. Zero means
the user turned blinking off; the caret then stays shown with no timer. `TextBox` and
`RichTextBox` read the setting whenever they start a blink, on focus and after each
caret movement. A caret already blinking keeps its phase until then, except that a
change to "never" stops it at the next toggle, with the caret shown.

| Host | Source | Refreshed |
|---|---|---|
| Windows | `GetCaretBlinkTime` (`INFINITE` is 0; a failed read keeps the default) | on `WM_SETTINGCHANGE`, with the other input settings |
| macOS | the `NSTextInsertionPointBlinkPeriodOn` user default where set, a period above 10,000 ms reporting 0; otherwise the default | on each activation |
| Linux X11 | `Net/CursorBlink` (0 is off) and `Net/CursorBlinkTime` (a whole cycle, halved into the phase) | with the other XSETTINGS values |
| Headless | the default | never |

## Pointer input from the host

Every pointer press carries the host's click count; the GUI.Forms core counts no clicks.
Controls raise the Windows Forms mouse events in the order recorded in
{src}`manifests/abi/interaction_order.json`, which is stated in
[GUI.Forms mouse events: order](mouse-events.md#order).

The first click on an inactive window both activates it and acts on the control under
the pointer, as Windows does when `WM_MOUSEACTIVATE` answers `MA_ACTIVATE`. On macOS the
view accepts the first mouse (`acceptsFirstMouse:`), so AppKit makes the window key,
which is GUI.Forms activation, and then delivers the press. The press, release and click
follow in the usual order. Clear pixels of a transparent window still receive the
pointer on every host ([Compositor cooperation](compositor-cooperation.md)).

A context request comes from the host only (`HostContextRequestEvent`, with a pointer or
keyboard origin); the core has no key route of its own for it.

Present limits of the native hosts:

- The extra mouse buttons (X1 and X2, Windows `WM_XBUTTON*`, macOS buttons 3 and up, X11
  buttons 8 and 9) are dropped: `PointerButton` names only the primary, secondary and
  middle buttons.
- A pen on X11 is the server's pointer emulation. Touch and pen on Windows and touch on
  X11 follow the [touch rules](mouse-events.md#touch-and-pen).
- Horizontal wheel scrolling arrives on every native host: Windows `WM_MOUSEHWHEEL`,
  macOS `scrollingDeltaX`, X11 buttons 6 and 7.

## Drag and drop with other programs

A drop from another program reaches the window as `DragEvent`s
(`typed_drag_destination`): enter, over, then drop or leave. Each carries the drag's
items as `DragFileListData`, `DragTextData` and `DragBinaryData`, and the effects the
source allows. The window answers with one effect (copy, move or link) or none, and the
platform shows it.

| Host | Destination | Formats read | Source |
|---|---|---|---|
| macOS | the window's view (`NSDraggingDestination`) | file URLs, string, `public.data` | `NSDraggingSource`, items written as file URLs, strings and pasteboard types |
| Windows | `RegisterDragDrop` (`IDropTarget`) | `CF_HDROP`, `CF_UNICODETEXT`, `PNG` | `DoDragDrop` (`IDropSource`, an `IDataObject` offering `CF_HDROP`, `CF_UNICODETEXT` and media types) |
| Linux X11 | XDND, versions up to 5 | `text/uri-list` (local files) | XDND versions 3 to 5: `XdndSelection` offering `text/uri-list`, `UTF8_STRING`, `text/plain;charset=utf-8` and media types; `XdndStatus` and `XdndFinished` honored |

`HostServices::start_drag` starts a drag from the program (`typed_drag_source`). It is
called while a pointer press, or a move with a button held, is being handled. The end
arrives once through `drag_source_ended`, with the effect the destination took (none when
canceled); the program removes its own copy only on `move`. On Windows and X11 the drag
runs a modal loop and ends before `start_drag` returns; on macOS it ends later, from the
run loop. The platform takes the button's release; on macOS and X11 the window receives
it right after the end is reported. The program's own windows are destinations too, so a
drag can be dropped back into the window it started from. A high-integrity build
compiles none of this and reports neither capability.

## Keyboard-command defaults

Some keys differ by platform convention: closing a document is Ctrl+F4 on Windows and
X11 desktops and Cmd+W on macOS. The core names such keys as keyboard commands
(`KeyCommand`): `close_document`, `next_tab`, `previous_tab`, `move_tab_later`,
`move_tab_earlier`, `cycle_forward`, `cycle_backward`, and the docking commands
`next_document`, `previous_document`, `next_tool_panel`, `previous_tool_panel`,
`position_menu`, `return_to_document`, `hide_tool_panel`, `maximize_document_area` and
`move_panel`. Each host reports the keys its convention gives them in
`HostCapabilities::key_map`; `to_json` lists them as HID usages and modifier bits.

An application has one set of keys for all its windows (`KeyBindings`,
`Application::key_bindings`). The first host session seeds it with its host's map, and
controls ask their window (`Control::effective_key_map`) instead of naming keys.
`Window::rebind_key_command`, called from any window, rebinds a command in every window
of the application, whatever host attaches.

| Command | Windows, X11, headless (`pc_key_map`) | macOS |
|---|---|---|
| `close_document` | Ctrl+F4 | Cmd+W |
| `next_tab`, `previous_tab` | Ctrl+PageDown, Ctrl+PageUp | the same |
| `move_tab_later`, `move_tab_earlier` | Ctrl+Shift+PageDown, Ctrl+Shift+PageUp | the same |
| `cycle_forward`, `cycle_backward` | Ctrl+Tab, Ctrl+Shift+Tab | the same |
| docking commands | Ctrl+F6, Ctrl+Shift+F6, Alt+F7, Alt+Shift+F7, Alt+Hyphen, Escape, Shift+Escape, Ctrl+Shift+F12, Ctrl+Alt+Shift+M (move) | the same |

`PageStrip` and `PageView` use the tab commands and close, and answer a keyboard context
request with the tab menu. `TabControl` uses the tab and cycle commands and leaves close
to the controls around it. `DockSite` uses the docking commands and the cycle commands
(its navigator), and answers a keyboard context request with a panel's position menu.

## See also

- [GUI.Forms host capabilities](hosts-and-capabilities.md)
- [GUI.Forms mouse events and context requests](mouse-events.md)
- [GUI.Forms input and focus](input-and-focus.md)
