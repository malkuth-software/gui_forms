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
| X11 | The embedder's loop, through `GuestLoop`: the guest asks it to watch two descriptors (its connection and its wake pipe) and to run one timer for its next deadline. VST3's `IRunLoop` has this shape. Without a loop, the embedder calls `pump()` once per idle turn, as LV2's idle interface does. With neither, `attach` answers `no_loop`. |

Each turn on X11 takes the guest's events, its posted work and its timers. It then lays
out and paints, and returns without waiting.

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
dialog is the platform's file-open chooser:

| Platform | File-open chooser |
| --- | --- |
| Windows | `IFileOpenDialog`, owned by the embedder's top-level window. The embedder's thread must be in a single-threaded apartment. |
| macOS | `NSOpenPanel`, application-modal. |
| X11 | None. X11 has no native chooser, and the host's own would be a window of its own with its own loop. The request answers `unsupported`, and the model asks inside its surface. |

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
  so content surfaces that need one are not available in a guest.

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

On macOS, dyld does not unmap an image that registered Objective-C classes. The module
then stays mapped after `dlclose`, but none of its code runs.

The embedder detaches the guest before it destroys the parent view. A native child that
was destroyed with its parent cannot be shown again: `attach` answers `surface_lost`.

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
