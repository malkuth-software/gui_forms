# GUI.Forms application and windows

A GUI.Forms program has one **application** and one or more **windows**.
The application is made first and owns what every window shares; a window
is made next, from a form document's generated class or in code; then the
program attaches its behavior and runs the window:

```text
load        configure              construct                       set up                  run
worker   -> Application::create -> MainWindow window(model)     -> handlers and rules   -> application.run(window)
  data        theme, host connect    tree and bindings, at once                            first frame, then shown
```

Each step needs the one before it, and the types enforce it: the generated
window takes its model at construction, so it is bound when it exists, and
`run` takes a window that has been made.

## Making the application

```cpp
#include <gui_forms/application.hpp>

namespace gf = gui_forms;

gf::ApplicationConfig config{};
config.theme.base = gf::ThemeBase::gui_forms;            // the base sheet
config.theme.packages.push_back(my_app::my_app_theme()); // the program's packages, in order
gf::ApplicationCreateResult created = gf::Application::create(std::move(config));
if (!created) {
    // created.error: already_exists or theme_refused; for theme_refused,
    // created.findings hold the compile's diagnostics. Nothing was made.
}
gf::Application& application = *created.application;     // owned by created.application
```

`ApplicationConfig` holds:

- `theme`: the base (`ThemeBase::gui_forms` or `windows_professional`), the
  program's packages in compile order, the installed library a package's
  `@import` may name, the program's own control types a selector may name,
  and the effect registry a sheet's `effect` may name ([Themes](themes));
- `presentation`: the presentation defaults (text scale, contrast, motion,
  color scheme and the rest of `PresentationSettings`) every window starts
  from until the host reports its own;
- `image_limits`: the quotas of the shared image registry;
- `damage_limits`: how many rectangles damage keeps before it becomes their
  bounds (`DamageLimits`): `region_rectangles` for every `DamageRegion`
  (64), and `present_rectangles` for one present of GUI.Forms' window
  manager (32). Each is clamped to 1 through 256 and holds for the process
  while the application is current;
- `connect_host`: whether `create` connects to the native host (true by
  default; see [Start order](#start-order)).

The theme compiles once, in `create`. A window holds a reference to the
compiled, immutable theme and never compiles it again, so making a window
costs no theme work ([Painting and damage](painting-and-damage) lists the
instrumentation).

## Start order

`create` connects to the native host before it compiles the theme: on
macOS, `NSApplication`, the application menu and a first window made
ahead and kept hidden; on Windows, COM, DPI awareness and the window
class; on Linux, the X display. Those are waits on the operating system,
and they overlap the theme compile, the window's construction and whatever
the program loads meanwhile. The
first `run` takes what `create` connected; `close` and the application's
destructor release what no run took.

A program that loads data at start loads it on a worker started before
`create`, and joins the worker after `create`, before it makes the window
that shows the data:

```cpp
ContentLoad load{pack_path};                       // the program's own loader
stxlib::Thread worker = start_content_load(load);  // reads and parses off the main thread
gf::ApplicationCreateResult created = gf::Application::create(std::move(config));
std::shared_ptr<const Content> content = take_content(load, worker);  // joins; rethrows a failure
my_app::MainWindow window(application, *content);
```

Nothing is shown early. `run` makes each window's first frame before the
host displays the window (paint first, then display), on every host: a
window made ahead stays hidden until then, and a splash screen is shown
when its first frame is presented. The Pocket Reference sample in the
devkit loads its book this way.

`connect_host = false` is for programs that never show a window, such as
an offscreen capture or a figure tool: the host then starts only if `run`
is called. A program linked without a host library connects nothing.

## The current application

While it lives, the application is the **current application**, and there
is one at a time: a second `create` is refused with `already_exists`.

- **Windows join it.** A top-level window made on the application's thread
  joins the current application: it shares its resources (the image
  registry and the theme), starts from its presentation, reads its tooltip
  switch and uses its keyboard-command keys. Each generated window class also
  has a constructor that takes the application first
  (`MainWindow window(application, model);`), for a program that wants the
  dependency visible.
- **Owned surfaces never take it.** Popups, dialogs, menus and tooltips open
  from a window or a control and take that window's configuration.
- **Without an application**, as in a test, a window makes its own resources
  with the built-in theme and the default presentation.
- **Closing.** `application.close()` ends its time as current, and is
  refused with `windows_alive` while a joined window lives. Destroying the
  application while windows live reports them on standard error; they keep
  the theme and resources they share and read nothing more from it.
  `Application::current()` returns the current application, or null.

## Changing settings during a run

- `application.set_theme(theme)` replaces the theme of every joined window,
  in the order they joined.
- `application.set_presentation_settings(settings)` gives new presentation
  defaults to every joined window. Each window keeps its own overrides
  (`window.set_presentation_overrides(overrides)`, a `PresentationOverrides`
  of optional fields) and raises `presentation_changed` when its settings in
  force change.
- `application.set_tool_tips_shown(false)` turns tooltips off in every window
  whose own switch is unset (`window.set_tool_tips_shown`).
- `application.key_bindings()` is the one set of keyboard-command keys. A
  rebinding made in any window holds in all of them.

A window can also show a theme of its own with `window.set_theme(theme)`; a
control can override it with `set_theme_override` ([Themes](themes.md#which-theme-a-control-uses)).

## Windows

A `gui_forms::Window` is a complete model of a top-level window: its control
tree, its thread, its dispatcher, its focus, its rules and its dirtiness. It
is a surface root ([GUI.Forms surfaces](surfaces.md)), and runs with or
without a native window; its loop is [GUI.Forms window loop](the-window-loop.md). The window class a form document
generates is a `Window` subclass whose controls are typed members
([Forms](forms.md#the-window-is-the-form)); a window built in code passes its
root control to `Window(root, client_size)`.

A program makes and runs only full top-level windows. Popups and Splash
windows (alerts, menus, drop-downs, tooltips, the splashscreen) are opened
from their owner window; the kinds are defined in
[Overlays, Popups and Splash](overlays-popups-and-splash).

## Running

`run` hands a window to the native host for your platform, presents it,
runs the host's event loop until it closes, and returns an `ApplicationResult`:

```cpp
my_app::Settings settings{};   // the model, declared before the window it binds
std::unique_ptr<my_app::MainWindow> window = std::make_unique<my_app::MainWindow>(application, settings);
gf::ApplicationWindowOptions options{};
options.title = std::string(my_app::MainWindow::window_title);
options.initial_size = {640.0, 420.0};
const gf::ApplicationResult result = application.run(std::move(window), options);
const int exit_code = result.accepted() ? 0 : 1;
```

- **Ownership.** `run` takes the window by `std::unique_ptr` and owns it for
  the run, even when it fails. Make the window on the thread that calls
  `run`.
- **Options.** `ApplicationWindowOptions` holds the title, the initial and
  minimum sizes, and the `ready`, `closing` and `closed` callbacks;
  `closing` receives a `HostCloseRequest` whose `cancel` keeps the window
  open. `print_metrics_on_close` prints the instrumentation snapshot as one
  JSON line when the window closes.
- **Several windows.** `run(std::vector<gf::ApplicationWindow>)` runs up to
  64 windows in one host; each `ApplicationWindow` names its `stable_id`, its
  `model`, its options and, for an owned window, its `owner_id`
  ([GUI.Forms multiple windows](multiple-windows.md)).
- **The result.** `accepted()` is true for an ordinary close. Otherwise
  `error` says why: `wrong_thread`, `already_running`, `unsupported`,
  `backend_failure`, `callback_failure` (the exception is in
  `callback_exception`) and the others of `ApplicationError`.
- **The end.** `Application::shutdown()` frees the rendering library's
  caches once per process, after the last `run` has returned and every
  window is gone. A process that ends without it leaks nothing.

## Window properties

A `Window` has Windows Forms' window properties, written and read like any
other property (`(*window).text = "Report"`, `window.opacity.read()`). The
properties are:
- `text` (the title) and `icon`;
- `form_border_style`, `minimize_box`, `maximize_box` and `control_box`;
- `window_state`, `top_most`, `opacity` and `start_position` (which
  applies before the window is first shown);
- `show_in_taskbar` and `minimum_size`.

A write is validated first: an invalid value throws `std::invalid_argument`
and changes nothing. Only the properties a program wrote are sent to the
host, when the native window appears and at once while it exists. Each host
reports which properties it honors (`supported_window_chrome`). macOS has
no icon or taskbar setting, for example.

`ApplicationWindowOptions::minimum_size` defaults to {0, 0}: no minimum
beyond the host's own, as Windows Forms' empty `MinimumSize`. When
`Application::validate` refuses a window, `ApplicationResult::refusal`
names why.

## Modal and owned windows

During a run, `ApplicationWindows` (from an `ApplicationWindowHandle`) can
open more windows:

- `open_window` opens an owned or tool window.
- `show_modal` opens an owned window and runs a nested event loop until it
  closes, as `Form.ShowDialog` does. While it runs:
  - the run's other windows refuse input;
  - posted work, timers and repainting continue everywhere;
  - setting a dialog result on the window's model asks it to close.

  It returns an `ApplicationModalResult` with that dialog result, or
  `cancel` when the window closed without one. Nesting is bounded
  (`HostWindowing::maximum_modal_depth`). A host without a nested loop
  refuses (capability `supports_modal_windows`).

When a modal window closes, its owner gets focus back.

## Files the platform asks to open

A platform can ask a running program to open documents. On macOS these
come from the Finder: a double-click, a drop on the Dock icon, or Open With.
The application keeps the paths, in order, until
`Application::take_open_files` takes them, and raises
`open_files_requested` after each request. A program that subscribes late
still takes what came at launch. A program may hand its own command line to
`request_open_files`. On Windows and Linux, files arrive on a new process's
command line.

## The business card

Every GUI.Forms program can show one business card with its product,
version, vendor, website, copyright and credits:
[GUI.Forms business card](business-card.md).

## Tests and headless use

Construct the window without running it: `my_app::MainWindow window(settings);`.
It works without a native window, joins the current application if there is
one, and makes its own resources otherwise. Drive its members, send keys with
`window.dispatch_key`, read `window.interaction_snapshot()`, and read the
instrumentation. Every GUI.Forms test runs this way. A test or tool that
makes an application and never calls `run` sets `config.connect_host = false`.

## The C ABI

The C ABI keeps the same order. `GF_TABLE_APPLICATION`'s `create` makes the
application from a `gf_application_config` (the theme base, the packages in
compile order and the presentation source) and reports the theme compile in
a `gf_theme_report`; `close` and `state` complete it. `GF_TABLE_THEMES` holds
the one theme every window shows, so a theme loaded before a run is each
window's from its first frame. A window is made with `windows.create(root)`.
The splashscreen calls of `GF_TABLE_RUNTIME` work before anything else, on
the thread that will be the UI thread.

Later C ABI versions add slots, each additively:

| Slots | What they do | C ABI |
|---|---|---|
| `windows.show_modal`, `windows.show_owned` | open modal and owned windows over the running window | 1.2 and later |
| `overlays.open_anchored`, `close_anchored` | open menus and drop-downs | 1.2 and later |
| `properties.get`, `set`, `reset` on a window (schema component type `window`) | the window properties above | 1.2 and later |
| `windows.key_state`, `windows.focused_control` | read keys and focus ([Input and focus](input-and-focus.md#key-events)) | 1.2 and later |
| `GF_TABLE_CLASSES` | objects made from class tables: a C or C# program overrides a stock class's raisers (`on_click`, `on_key_down`, `on_paint_background` and the rest) for the objects it makes, as a C++ subclass does ([Overriding the raisers](input-and-focus.md#overriding-the-raisers)); generated into `gui_forms/c/gf_abi_classes.h`, which `gf_abi.h` includes | 1.3 and later |
| `GF_TABLE_CONTENT` | the content boundary: content surfaces and the content editor ([Content surfaces](content-surfaces.md)) | 1.4 and later |
| `windows.declare_band`, `undeclare_band`, the other band slots and the window shaping slots | reserve and drive the window outer band; ask for and report corner shapes ([The window band](window-band.md)) | 1.5 and later |
| `windows.pointer_location` | where the pointer is, as a window last saw it | 1.5 and later |
| `application.set_program_identity` (`gf_program_identity`), `windows.show_business_card`, `diagnostics.set_diagnostic_overlay`, `toggle_diagnostic_overlay` | the business card and its counters card | 1.5 and later |

See the C ABI header {src}`include/gui_forms/c/gf_abi.h` and
[Run the C ABI conformance kit](c-abi-conformance-kit).
