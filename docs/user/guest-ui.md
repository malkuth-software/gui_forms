(guest-ui)=
# GUI.Forms as a guest UI

A GUI.Forms guest is a form, or a root control, shown inside a native view that another
program owns: a plug-in's editor, an application extension, a panel in an IDE, an
inspector. The embedder owns the process, the event loop, the parent view and the
lifecycle. The guest owns everything inside its rectangle: layout, theme, painting, input
and accessibility. GUI.Forms never knows what it is embedded in; an adapter for a plug-in
format (its editor interface, its loop interface) is the embedder's code, outside
GUI.Forms.

The guest is `GUIForms::Guest`, a static library built with `GUI_FORMS_GUEST=ON` and
linked into the embedder's own shared module. The API is
{src}`include/gui_forms/guest/guest_surface.hpp`.

## The surface

```cpp
#include <gui_forms/guest/guest_surface.hpp>

gui_forms::GuestSurface editor(std::make_unique<EditorForm>(), {640.0, 420.0});

gui_forms::GuestOptions options;
options.theme = my_theme;                      // optional; else the form's own
options.size_request = std::bind_front(&Plugin::host_resize, this);
const gui_forms::GuestAttachStatus status =
    editor.attach(gui_forms::GuestWindowsParent{parent_hwnd}, std::move(options));
...
editor.detach();                               // repeatable
```

| Call | What it does |
| --- | --- |
| `GuestSurface(form, size)`, `GuestSurface(root, size)` | Makes the guest. Nothing native exists yet. |
| `attach(parent, options)` | First call: makes the native child under `parent` and shows it once its first frame is painted. Later calls: moves the child under the new parent. Answers a `GuestAttachStatus`. |
| `detach()` | Hides the child and takes it out of its parent. The guest keeps its state. |
| `GuestOptions::parent_lost` | Called when the parent goes before `detach`. The guest has already detached itself (see [Parent lost](#parent-lost)). |
| `set_size(size)` | The embedder's size, in logical units at the parent's scale. Laid out once, at the next settle. |
| `request_size(size)` | The guest asks for a size through `GuestOptions::size_request`. The embedder may refuse; if it accepts, it calls `set_size`. |
| `pump()` | X11 with `GuestOptions::pumped`: one non-blocking turn. Elsewhere it does nothing. |
| `window()` | The guest's `Window`: its content, its theme, its controls. |
| destructor | Releases everything the guest made. The module's last guest releases what the module keeps for all its guests. |

The parent is a closed variant, one alternative per platform:

| Platform | `GuestParent` alternative | The guest's native child |
| --- | --- | --- |
| Windows | `GuestWindowsParent{HWND}` | A `WS_CHILD` window |
| macOS | `GuestMacParent{NSView*}` | A subview |
| X11 | `GuestX11Parent{Window, Display*}` | A child window, on a connection of the guest's own to the same display |

The scale comes from the parent: the parent window's DPI on Windows, the backing scale of
the view's window on macOS, the desktop's scale on X11. The theme is the form's own, or the
one the embedder gives in `GuestOptions::theme`; it is never read from the environment.

Every call is made on the embedder's UI thread. That thread is the guest's UI thread.
A call from another thread answers `wrong_thread`.

## The loop

The guest never runs a loop of its own. It never spins a nested one and never starts a
thread to pump events.

| Platform | How the guest's work runs |
| --- | --- |
| Windows | Messages and timers on the guest's own child window, which the embedder's message loop dispatches. The live and scheduler clocks are threadpool waits that post to that window, as inside the native size/move loop. |
| macOS | Timers and sources in the common modes of the main run loop, so they run inside the embedder's modal and tracking loops as well. The wake is a dispatch source on the main queue. |
| X11 | The embedder's loop, through `GuestLoop`: the guest asks it to watch two descriptors (its connection and its wake pipe) and to run one timer for its next deadline. VST3's `IRunLoop` has this shape. While a file chooser is open, a third descriptor is watched too: the session bus's. Without a loop, the embedder calls `pump()` once per idle turn, as LV2's idle interface does. While a chooser is open, `pump()` then asks for a turn at least every 50 ms. With neither a loop nor `pumped`, `attach` answers `no_loop`. |

Each turn on X11 takes the guest's events, its posted work and its timers. It then lays
out and paints, and returns without waiting.

On Windows the vertical-blank thread belongs to the module. It times the monitors that DWM
does not time (`WindowsVBlankClock`). The module's first guest starts it, every guest
window uses it, and the last guest stops and joins it. It is never one thread per guest
window. On macOS the display link and on X11 the guest's timer run on the main thread, so
neither starts a thread.

## Paint first

The native child stays hidden until its first frame is painted (the first-frame gate, as
for every GUI.Forms window): on Windows the child is shown after the first frame is in its
raster. On macOS the content is drawn while transparent and then revealed. On X11 the child
is mapped once its first frame is in the raster. `GuestOptions::first_frame_show_ceiling`
bounds the wait.

## Keyboard and focus

A key the guest leaves unhandled goes back to the embedder:

| Platform | Route |
| --- | --- |
| Windows | Sent to the parent window as the message it was. The guest answers `WM_GETDLGCODE` with every key, so a dialog box's navigation reaches it first. |
| macOS | Up the responder chain (`nextResponder`), for keys that type no text. Text still goes to the input method. |
| X11 | Sent to the parent window (`XSendEvent`), for keys that type no text. |

Tab past the last tab stop, or Shift+Tab before the first, is such a key: the guest's
focus order does not wrap, so focus can leave the guest. The guest is active while it
holds the keyboard. A click inside it takes the keyboard.

## Dialogs

A guest's dialogs are in-surface overlays (message boxes, pickers, menus). Its only native
dialog is the platform's file-open chooser. The chooser runs no loop of the guest's own.
The program begins it with `OpenFileDialog::begin_dialog` (`HostServices::begin_dialog`)
and hears its end through `dialog_ended`. In a guest, `show_dialog` answers `unsupported`
for every request, because it returns only when its dialog closes.

```cpp
open_dialog.dialog_ended().subscribe(OnOpened{this});  // FileDialogEnded: ok, cancel or none
if (!open_dialog.begin_dialog(editor.window())) {
    // not begun: open_dialog.status() says why
}
```

| Platform | File-open chooser |
| --- | --- |
| Windows | `IFileOpenDialog` on a thread of the module's own, a single-threaded apartment made for the one chooser and joined when it ends. The dialog is owned by the embedder's top-level window, across threads, and keeps it disabled while it is up. The shell's modal loop runs on that thread, so the embedder's loop never nests. The result is posted to the guest's window and ends the dialog in a later turn of the embedder's loop. A parent destroyed while the chooser is up closes it, and the cancelled result arrives the same way. |
| macOS | `NSOpenPanel`, begun as a sheet on the parent view's window (`beginSheetModalForWindow:completionHandler:`). If the view has no window, the panel is begun on its own (`beginWithCompletionHandler:`). The panel's completion ends it. Nothing in a guest calls `runModal`. |
| X11 | The XDG desktop portal's chooser (`org.freedesktop.portal.FileChooser.OpenFile`), on the session bus through STXlib's D-Bus client. Its parent is the embedder's top-level window, given as `x11:<window>`. The call returns at once. The portal's `Response` signal ends the dialog and arrives in the guest's turns. The request is refused only when no portal answers: without a session bus, `begin_dialog` answers `unsupported`; when no portal replies, `dialog_ended` reports `none` with `unsupported`. Paths come from `file://` URIs; other URIs are skipped. |

One begun dialog runs at a time. Another, while the first is open, answers `modal_limit`.
Every other native dialog request answers `unsupported`. Capabilities outside the guest's
rectangle are withheld: tray icons, extra windows, window frames and ordering, transient
surfaces, backdrops, menus, desktop notifications, printing and frame capture
(`guest_withheld_capabilities`).

## What a guest never does

A guest changes nothing that belongs to the whole process. A guest build compiles none of
these:

- touching `NSApp` (activation, delegate, menus, policy) or the embedder's window (its
  colour space, order, key status);
- setting the process's DPI awareness. The guest's window is made and moved inside a
  per-thread DPI context that matches its parent's;
- changing the thread's COM apartment, the locale, Xlib's locale modifiers or signal
  dispositions;
- registering `atexit` handlers;
- reading environment variables;
- opening an MCP door (`GUI_FORMS_MCP` is off);
- creating tray icons or global hotkeys;
- starting a `ManagedThread` (STXlib refuses it with `ManagedThreadStart::refused_in_guest`),
  so content surfaces that need one are not available in a guest;
- looking up fonts. Interface and drawing text use only the bundled font pack. A guest
  reads no font directory and asks no host font catalogue: no fontconfig, no CoreText
  family lookup, no GDI face probe. So a guest never initialises fontconfig and never
  calls `FcFini`, which would tear down the embedder's fontconfig.

## Host libraries a guest uses

The libraries below keep state in the process's own heap. A guest's allocations go through
STXlib's allocator and are released with the module, but these libraries allocate with
the process's `malloc`. Each row says what a guest leaves in them.

| Library | What a guest leaves there |
| --- | --- |
| Xlib (X11) | The guest's own connection: its buffers, its atom and keymap caches, and the input method that `XOpenIM` opened. All of it goes with `XCloseDisplay` when the last window of the guest goes. This is the cost of a connection to the display. The locale database and any input-method module that `XOpenIM` loaded stay loaded for the whole process, as they do for any Xlib client. Xlib's error handler belongs to the process. The guest installs its own only around its own calls and turns, and takes only the errors of its own connection. On leaving, it restores the previous handler only if its own is still the installed one. A handler the embedder installed meanwhile stays in place. |
| GLib, GIO, ATK (X11) | Linked by the X11 host but never called by a guest: the accessibility bridge and desktop notifications are off. Their load-time initialisers run once per process, when the module loads them, unless the embedder has loaded them already. |
| libdbus | Not used. The session bus goes through STXlib's own client, whose state is the module's. |
| comctl32 (Windows) | Loaded for the parent watch (`SetWindowSubclass`), and freed by the module's last guest. |
| The shell (Windows) | `IFileOpenDialog` loads the shell's objects into the process, in the chooser thread's apartment. Their caches outlive the dialog, as they do for any program that shows one. |
| DXGI (Windows) | Loaded by the module's vertical-blank thread and released when that thread ends. |
| AppKit (macOS) | `NSOpenPanel`'s shared panel state is AppKit's own. |

## Several copies in one process

Two modules that each link `GUIForms::Guest` can be loaded in one process at once:

- Every symbol of the guest is hidden, and so are the C++ runtime's inline functions and
  STXlib's.
- STXlib's state (its allocator, identities and registries) is private to each module
  (`STXLIB_STATE_PRIVATE`).
- The Windows window class is named from the module's address
  (`GUIForms.Guest.v1.<module>`) and registered under the module.
- The Objective-C classes are renamed per module, because the Objective-C runtime has one
  flat class namespace per process. `gui_forms_guest_module` compiles the macOS host into
  each module with that module's prefix (`OBJC_PREFIX`, by default the target's name).

## Unload

When the module's last `GuestSurface` is destroyed, it releases what the module keeps for
all its guests:

- the window class;
- the shared worker pool, joined;
- the renderer's caches.

It then permits STXlib to release the module's memory when the module is unloaded
(`stxlib::permit_module_release`). A new guest withholds that release again. After the
unload, nothing of the module remains registered, mapped or running.

A `GuestSurface` may be destroyed from inside one of its own callbacks: a handler of its
form that closes the editor, or `parent_lost`. It is detached at once, and freed, with
what the module's last guest releases, when that dispatch has returned to the embedder.
On Windows, when the last guest goes inside its parent's `WM_DESTROY`, comctl32 (which
the guest loaded to watch its parents) stays loaded, because its dispatcher is still on
the stack; a later guest reuses it.

The module does not have to be unloaded. A host may keep it and open another guest later,
as often as it likes: the renderer makes its caches again as they are used, and the worker
pool opens with the first new guest. The form may be built before the last guest closes or
after. While no guest exists, no thread of the module runs, and work a form does then runs
on the calling thread.

On macOS, the module stays mapped after `dlclose` because of an operating-system limit.
dyld never unmaps an image that registered Objective-C classes, and the Objective-C
runtime cannot unregister a class. GUI.Forms cannot change this. The module's memory is
still released, its threads are joined, and none of its code runs after the unload. A
later `dlopen` of the same path maps the same image again. Each module keeps its own
renamed classes, so two modules never collide.

## Parent lost

A guest's parent can go before `detach`: the embedder destroys the parent window, or on
macOS the parent view leaves its window or the window closes. When that happens, the
guest reaches a defined state by itself. It detaches itself and keeps its state. It then
calls `GuestOptions::parent_lost`, and a later `attach` places it again. The guest never
waits for the embedder's next call to find out.

| Platform | How the guest sees it | What it does |
| --- | --- | --- |
| Windows | The parent and each ancestor on the guest's thread are subclassed (`SetWindowSubclass`) while the guest is attached. The first `WM_DESTROY` among them arrives before Windows destroys any child. | Inside that message, hides the child, moves it under the message-only parent (`HWND_MESSAGE`) and reports. The window and its session live on. |
| macOS | `viewWillMoveToWindow:` with no window, or `NSWindowWillCloseNotification` of the view's window, when the guest's host did not remove the view itself. | On the main run loop's next turn (common modes), takes the content out of its superview as `detach` does and reports. An embedder that moved its view to another window by then has not lost it. |
| X11 | `DestroyNotify` for the guest's own window. An X window cannot outlive its parent. | After that turn, makes its window again under the root, unmapped, which is the detached state, and reports. The model, its session and its raster are untouched, so the next `attach` maps it at once. |

`parent_lost` is called from the platform's teardown, so the embedder records the loss
there and attaches later, never inside the call. `surface_lost` remains for one case
only: an X server that refuses the new window, or a Windows parent on another thread or in
another process, which the guest cannot watch.

## Building an embedder's module

```cmake
# Configure GUI.Forms with -DGUI_FORMS_GUEST=ON.
add_library(my_plugin MODULE plugin.cpp editor.cpp)
gui_forms_guest_module(my_plugin OBJC_PREFIX MyPlugin_)
```

`gui_forms_guest_module` links `GUIForms::Guest` and hides every symbol the module does not
export. It also gives the module STXlib's allocator as its `operator new`, so every
allocation inside the module belongs to the module and is released with it. On Linux and
FreeBSD it links the C++ runtime statically and keeps it local (`--exclude-libs,ALL`).

## Related pages

- [GUI.Forms native hosts](native-hosts.md)
- [GUI.Forms hosts and capabilities](hosts-and-capabilities.md)
- [GUI.Forms managed threads](managed-threads.md)
