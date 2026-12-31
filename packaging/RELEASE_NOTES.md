<!-- Appended verbatim after the generated header by tools/publish_tested_release.py,
     and included by docs/release/unreleased.md. Newest release first. Keep
     "Breaking changes" separate from "Other changes"; group "Other changes" by
     control or area; attach one screenshot for anything visual. Describe what
     changed for a program, not how it was made. Rewrite this file for each release
     series; the generated header carries version, commit and platforms. Earlier
     series' notes are kept in docs/release/ (0.1.md to 0.5.md). -->

## Unreleased: a theme package chooses any registered base, or none

### Other changes

- **Themes:** `ThemeCompileOptions::base_theme` compiles a package onto any
  registered theme by its id, as `built_in_theme_named` resolves it, and
  `ThemeCompileOptions::bare_base` compiles it onto the engine's defaults with
  no built-in theme underneath. An id the registry does not hold, or both set
  at once, refuses the package with E608 `base_not_registered`.
  `ThemeCompileOptions::base` and its default, GUI.Theme in Depth, are
  unchanged.
- **Theme packages:** a `gui-forms-theme/2` manifest may name its base:
  `"base"` is a registered theme's id or `"none"`, and `"base-variant":
  "color"` picks GUI.Theme Color. The package then compiles on that base. A
  base the registry does not hold, or a variant its base lacks, is E608. A
  manifest without `base` compiles as before.

## Unreleased: every stock control answers its own type name

### Breaking changes

- A class of your own derived from `TextBoxBase`, `ListControl`,
  `UpDownBase` or `GaugeBase` without an `anatomy()` of its own now answers
  that base's name to the theme (`text-box-base`, `list-control`,
  `up-down-base`, `gauge-base`) instead of `panel` or `range-control`. A
  sheet that styled such a class through `panel` or `range-control` names
  the base instead.
- `PropertyRangeBounds::none` is a `std::optional<double>`, empty when the
  property has no "nothing" value; it was a `double` holding NaN. Test
  `bounds.none.has_value() && value == *bounds.none` where a program
  compared `value == bounds.none`. `value_within_bounds` takes the bounding
  properties' current values as `std::optional<double>`: pass
  `std::nullopt`, not NaN, for a value that is unknown.

### Other changes

- **Themes:** `classic`, the Windows 2000 look, is a current built-in theme
  again. `built_in_themes()` lists it after GUI.Theme, so a theme chooser built
  from the registry, the Gallery's among them, offers it. Saved settings and
  programs that name `classic` work as before.
- **Themes:** a rule naming `help-book-viewer`, `wizard-page`,
  `plot-axis-item`, `plot-series-item`, `plot-annotation-item` or one of
  the four bases above now matches that control, as the subject or as an
  ancestor. GUI.Theme's help viewer page takes the window's surface instead
  of the tool-tip paper.
- **Help:** `HelpBookSystem::relabel` takes a new language's labels at run
  time: the viewers shown now and an open popup change at once, and every
  help window, popup and card made later uses them.

## Unreleased: a material's color filter is made by name

### Breaking changes

- Debug and trace switches are words of one variable,
  `GUI_FORMS_DIAGNOSTICS` (`GUI_FORMS_DIAGNOSTICS=invalidation,press`).
  The separate `GUI_FORMS_TRACE*`, `GUI_FORMS_DEBUG_*`, `GUI_DRAWING_TRACE_*`,
  `GUI_DRAWING_NO_BORROW`, `GUI_FORMS_NO_ITEM_PIECES`,
  `GUI_FORMS_PUBLISHED_CHECKING`, `GUI_FORMS_IMMEDIATE_PRESENTING` and
  `GUI_FORMS_MCP_DIAGNOSTICS` variables are no longer read. The list of
  every word and variable is in Debugging.
- `GUI_FORMS_REQUIRE_LIBRARY_ALLOCATOR` is no longer read: no variable ends
  a program. `GUI_FORMS_DIAGNOSTICS=allocator` prints which allocator
  `operator new` is, and `tools/check_allocator_startup.py` and
  `tools/check_mcp_launch.py --require-library-allocator` judge that line.
- `--` ends GUI.Forms' options: an argument after it is the program's,
  and `--` is never an option's value.
- A `--theme` or `GUI_FORMS_THEME_SHEET` request stands only under
  `UserThemePolicy::replaces_program_sheet`, as the user theme; under
  `layered` and `refused` it is ignored by policy.
- `stxlib::PeerRefusal::other_privilege`: a local endpoint refuses a peer of
  the same user at another privilege (another integrity level on Windows,
  another effective group on Linux, macOS and BSD); the automation's attach
  socket says so on standard error.
- **`MaterialColourFilter` is no longer made implicitly from a
  `MaterialColourMatrix`**, because making one allocates. Write
  `material.colour_filter = gf::MaterialColourFilter(matrix);` where a
  program wrote `material.colour_filter = matrix;`.

## Unreleased: a client's exception goes around the library

### Breaking changes

- **C#: `CallbackFailure.unhandled_policy` is `end_run` by default.** An
  exception in a handler under the event loop, which `unhandled` does not
  handle, closes the window and is thrown by `windows.run` (or `show_modal`).
  Set `fail_fast` to end the process instead.
- **C#: a library call whose callback threw returns
  `GF_STATUS_CALLBACK_FAILED`**, not `GF_STATUS_OK`. `Abi.check` throws the
  failure as before; code that compares a status itself uses
  `Abi.accepted(status)`.

### Other changes

- **C ABI 1.11:** `gf_dispatch_table` gains `callback_failed`,
  `take_callback_failure`, `write_failure_report` and `failure_route`. A
  client reports its callback's exception and gets it back from the call it is
  waiting in. A client that does not call them sees no change.
- **C++ clients of the C ABI:** `gui_forms/c/gf_callback_guard.hpp`, header
  only, does this for C++ exceptions with the client's own compiler and
  runtime. See "Exceptions in a client's callbacks" in the user guide.

## Unreleased: forms place by flow

### Breaking changes

- **`bounds` inside a CSS container is refused** (E822). A child of a
  `FlexPanel`, `GridPanel` or `BlockPanel` takes its content's size; a size
  it must have is its `item-style` `width` and `height`. A form that wrote
  `bounds="0 0 90 28"` there writes `item-style="width: 90px; height: 28px"`.
- **`placement` is a reserved form attribute** (E823): `placement="absolute"`
  on a panel, group box, their scaled kinds, a tab page or a user control;
  refused on a CSS container.
- **Hosted programs are removed.** `ContentSurface::start_hosted_content`,
  `ContentSurface::hosted_input`, `HostedDocument`, frame programs and the
  `GUIForms::HostedClient` component are gone, as are the hosted capability
  (`HostCapability::hosted_content`, `GF_HOST_CAPABILITY_HOSTED_CONTENT`) and
  the `GUI_FORMS_HOSTED_*` start variables. In the C ABI, `GF_TABLE_CONTENT`
  slots 3, 14 and 15 (`start_hosted`, `hosted_input`, `hosted_support`) are
  retired: their fields stay, always null, and are never reused. Content on
  a `ContentSurface` runs in the program's own process.

### Other changes

- **Forms:** `client-size="content"` sizes a window to its root and its
  minimum size to the root's narrowest layout (`Window::size_client_to_content`;
  generated classes carry `window_sizes_to_content`).
- **GroupBox:** a child docked to fill sits below the caption, and a group
  box with such a child measures through it, so it can stand in a flex or
  grid layout.
- **Docs and examples** place by flow; coordinates appear only on a
  container marked `placement="absolute"`, checked by
  `tools/check_example_placement.py`.
- **Gallery:** every page whose subject is not absolute placement, dock,
  anchor or a scaled composition flows. Its form holds one `FlexPanel`
  column that takes the page body's place, so a larger text scale or a
  longer string grows the page instead of clipping it. The dock, anchor,
  docking, anchored-overlays and responsive pages keep their design
  surfaces, marked `placement="absolute"`, as does the industrial page's
  reference dialog; the lint covers `demo/pages`.
- **Focus ring:** the ring is still: blue with its gold glints at full
  strength on every system, with no pulse. It is composed as the window is
  presented, never painted into the window's raster. A focused, ringed list, tree or grid scrolls by the
  window system's copy on Windows and X11.
- **Draft CSS:** `flex-wrap: balance` and the gap rules (`row-rule`,
  `column-rule`) are listed as draft features in the layout guide. Listing
  them as drafts is the coordinator's ruling in the layout study, not the
  owner's.

## 1.0.9: start order and the first frame

- **The host connects at `Application::create`** (macOS `NSApplication`,
  its menu and a hidden first window; Windows COM, DPI awareness and the
  window class; Linux the X display), so those waits overlap the program's
  own start. A program that loads data at start does it on a worker started
  before `create`. A program that never shows a window sets
  `ApplicationConfig::connect_host` to false.
- **No window appears before its first frame**, popups and splash screens
  included. `first_frame_show_ceiling` is clamped to 300 to 1000 ms; when
  it passes, the host paints one complete frame and shows the window with
  it. Windows keeps a window cloaked until that frame is on it.

## 1.0.7: XML reading and writing in STXlib

- **The XML reader and writer moved to STXlib** as `stxlib::xml`
  (`<stxlib/xml.hpp>`, in `stxlib::algorithms`). `read_xml`, `write_xml` and
  the located read behind the dock layout keep their signatures, subset,
  limits, error codes, positions and written bytes; they convert between
  `stxlib::xml`'s flat document and the public `XmlElement` tree. An
  allocation failure is `std::bad_alloc`, as before.
- **The XML fuzz target moved with it:** `stxlib_xml_fuzz` in STXlib
  replaces the tests repository's `xml_reader` target.

## 1.0.6: MCP control at rest

### Breaking changes

- **MCP launch flags.** `--mcp` no longer launches MCP: it prints the MCP
  help (modes, doors, the send line, chaining, help paths, release and
  disconnect) and exits. `--mcp-shared` is the permission-led launch (the
  user keeps control until the first act's 10 s countdown) and `--mcp-fcfs`
  the first-come-first-served one (the first act takes control at once; the
  user gets it back only by asking). Both serve MCP on standard input and
  output, the command folder `/tmp/<id>` and the socket at once, each a
  backup for the others: the end of standard input ends only the stdio
  session, never the program. A program launched with neither has no MCP at
  all: no folder, no socket, no discovery entry, no start-up text.
  `--mcp-folder` and `--model-directed` are gone, and `GUI_FORMS_MCP` takes
  `shared` or `fcfs`. A client's `.mcp.json` that passed `--mcp` passes
  `--mcp-shared` or `--mcp-fcfs`; a script that ended the program by closing
  its input sends `disconnect` first.

### Other changes

- **Quiet under control.** The AI-mode veil does not animate. The band's
  strips repaint on their own instead of merging into a full-window paint,
  and the glint ends in an ambient wake. On an Apple M4, a program's idle
  CPU use under control falls from 17.5% to under 3%, with no full-window
  paints.
- **Idle means idle.** The idle check ignores decoration wakes and timers,
  so a socket call does not wait out its timeout while the decoration
  moves. Program tools (registry and command acts) settle within 100 ms and
  reply "replied after".
- **One question per session.** For a program launched without an MCP flag,
  the Allow on connect is also the consent to control. Only
  `release_control`, the user's take-back and a new connection ask again.
  The session token stands on its own line.
- **No take-back on activation.** Alt-Tab, Cmd-Tab, the title bar, the Dock
  and modifier keys never offer take-back.
- **Tooltips rest** while a model holds control, and resume on release.
- **The program can always close.** A dropped connection, the end of
  standard input and the end of a session close every open model-question
  scope and return control at once. Before 1.0.6 an open scope answered the
  program's save question (close, File > Exit) as Cancel without showing
  it, so the program could not be closed.
- **Help in the console:** `help`, `help tools`, `help <tool>`, `help mcp`
  and `help gui.forms`. Tool help comes from the tools' descriptions and
  schemas, and topics from talk-to-a-program.md.
- **Held alerts hold every press (macOS).** While a model holds control, a
  click that AppKit's modal session sent to an alert's button on its own,
  or an accessibility press on one, answered the alert. Such a press is
  held at the button too and offers take-back, and the alert stays open.

## 1.0.5: the MCP console and attach, HelpBook, layout liveness, mockups and Windows fixes

### The MCP console and attach

- **The console.** In AI mode a small dark button with a turning spinner and
  "thinking..." sits in the upper right of the program's window; a click
  opens the console, another closes it. It is hidden by default. The
  console is a slightly transparent dark panel that fills the window's
  height like a terminal, in Portsmouth Mono, recording every MCP call and
  its reply: the instruction in orange, values and wrapped text in green
  (r = c·0.5v + (1−c)·v, g = c·v + (1−c)·0.5v, b = c·0.25v over black, v
  about 0.8 with a slight variation per glyph run, dithered). A press on
  the console offers the take-back dialog. The button and the console are
  their own popup windows owned by the program's window: a line added
  repaints only the console, they are never in a capture, the automation
  never reads or drives them, and they follow the window when it moves or
  is resized.
- **Attach.** Every program listens on a local socket only its own user can
  reach, each peer's user checked again by the kernel. A program launched
  with an MCP flag accepts a connection at once and keeps that launch's
  rules. A program launched without a flag asks its user in the program for
  every connection ("Allow a connection to this program?"), naming the
  client by what it reports and saying that name is not verified; Allow and
  Don't Allow, no countdown, nothing remembered. One client at a time. When
  an attached client goes, its session ends and control returns to the
  user; the program stays open. Captures always use the engine's own
  capture. `GUI_FORMS_MCP_ATTACH=0` turns the endpoint off; high-integrity
  builds and `--mcp-script` runs have none.
- **The socket speaks MCP** (newline-delimited JSON-RPC, MCP's stdio
  framing), so a client needs no bridge. A first line that is not JSON opens
  a plain-text console on the same socket (`help`, `tools`,
  `call <tool> <json or key=value ...>`, `transcript`, `resume <token>`,
  `quit`), whose replies are the tools' MCP text. AF_UNIX on every desktop
  host, Windows included. The run directory is
  `~/Library/Caches/gui-forms/run` (macOS), `$XDG_RUNTIME_DIR/gui-forms`
  else `/tmp/gui-forms-<uid>` (Linux), `%LOCALAPPDATA%\gui-forms\run`
  (Windows, a protected DACL for the user's SID), with `<pid>.sock` and a
  discovery entry `<pid>.info` (name, identity, pid, executable, socket,
  tool count, the note's first line); ended processes' entries are removed
  by the next listing. The program prints `GUI.Forms: MCP socket: <path>`
  on standard error, and `--mcp-socket` prints the socket of each running
  instance and exits.
- **Sessions survive reconnects.** Initialize's instructions carry a session
  token, and for 120 seconds after a connection drops, `params.resume` on
  initialize (or `resume <token>` in the console) takes the session back
  without a new question. A client without the token ends the waiting
  session and starts over: the destructive-act answer given to the last
  model is asked again.
- The visible console is the one transcript: a JSON session's calls show as
  `call <tool> <args>`, a console's lines as typed, each session's lines
  labeled by its client and token. Every program's `--help` says it speaks
  MCP and how to reach its socket. `gui-forms-attach` is a plain relay (its
  `--list` reads the discovery entries). Documentation:
  docs/user/talk-to-a-program.md.
- **Native alerts on Windows.** A MessageBoxW message box the program runs
  while the model holds control holds the user's input, as an NSAlert does
  on macOS: a thread WH_MSGFILTER hook holds the box's input, a click offers
  the take-back dialog, and the take-back and countdown dialogs are topmost.

### MCP fixes

- The default window of a call is a program window: a tooltip's or passive
  popup's window holding the activation is never it (a hidden 1x1 tooltip window had become the default after the first act), and the
  program window then reads as active in `windows` and `snapshot`.
- Acts settle while AI mode's stripes move: a paint completes the settling
  work it started with even when an ambient effect keeps damage coming, so
  generic acts (select, pointer, keyboard) do not wait out their 5 seconds
  with "a frame is wanted".
- `snapshot` marks a dialog's default button (`default`:
  `Button::default_button` or the window's accept button) and cancel button
  (`cancel`: the window's cancel button or a button whose dialog result is
  cancel).
- Act replies name their effect: a window that closed
  (`closed: window [id]`), a modal that gave way, or `effect: none` when
  nothing changed.
- A batch holds up to 512 steps (64 in 1.0.4).
- `capture` takes `points` and answers the color at each point instead of an
  image, so a model can check a drawing without a full capture.

### Layout and text

- **Layout liveness.** A control that never settles cannot hang its window.
  A control that invalidates its own layout from its arrange is arranged
  again once; doing it again in the same bounds is recorded as
  `layout_loop` and its geometry kept. A layout still dirty after the four
  passes is recorded as `layout_not_converged` and shown as reached,
  instead of flushing at every frame and geometry read (docs/user/layout.md,
  "Retained layout").
- TextShapeEngine keeps the sorted face candidates of the last eight fonts.
- BreadcrumbTrail and RibbonGallery keep their layout across arranges.
- TextBox computes grapheme positions from one shaping of the whole text,
  so the selection band covers the glyphs as painted.
- The custom controls guide (docs/user/custom-controls.md) and its LinkPage
  example (examples/link_page).

### HelpBook

- HelpBook draws reference pages: tables, definition lists, cards,
  signatures, captions, find and syntax highlighting. It lays a page out
  only when its inputs change, states its scroll range when the page
  changes, and scrolls to an anchor asked for before it has a size. The
  body is in the content face and code in the monospace role's.

### Mockups

- `FormMockup` loads a `.form`, its fixture and a theme at run time into a
  host control, with E8xx diagnostics that give a line and column. The
  devkit's mockup factory is built on it.

### Windows

- The title bar follows the window's color scheme. `run_windows` opens its
  window inside the work area.
- The menu bar works from the keyboard, with keyboard cues. White space does
  not mark a mnemonic, the programs' controls have spoken names, and the
  Gallery's access keys are unique.
- Explore's installed shortcut starts the product, and `--help` prints
  usage. The installers remove the vendor folders with the last program.
- CorrespondenceView shows a vertical scroll bar while its content
  overflows.

### The programs move to gui_forms_devkit

- The Gallery, Correspondence, Explore, the labs and their installers live
  in malkuth-software/gui_forms_devkit, which builds and releases them
  against this release's SDK. GUI.Forms publishes the SDK manifest the
  devkit resolves (`gui-forms-sdk-manifest.json` beside each build's SDK,
  cache and runtime archives) and installs the Gallery model as an SDK
  component. `GUI_FORMS_BUILD_GALLERY` and `tools/release_tests.py` are
  gone.

### Library and build

- `library_memory.hpp` keeps only the allocation primitives. Diagnostics,
  teardown and the program allocator moved to
  `library_memory_diagnostics.hpp`, `library_teardown.hpp` and
  `program_allocator.hpp`, with no name or ABI change, so most objects do
  not rebuild when those change.
- The AppKit host tests NSEventType kinds without a switch that hides cases.
- CI caches a newcomer can use: the locale is out of the keys, and the
  runtime and SDK archives sit beside the cache.
  `tools/measure_cache_bootstrap.sh` measures a cold bootstrap against a
  restored one.

### STXlib 1.0.4: windows.h's headers complete

- On Windows, STXlib's headers hold everything the SDK's windows.h includes,
  checked rather than claimed: STXlib's CI fails when a header of
  windows.h's default include set lacks a declaration, unless it names the
  system DLL it leaves out and why (mpr, winspool, winscard, crypt32 and a
  few others no program here links). `winver.h` includes `verrsrc.h`, so a
  resource script's `VS_FFI_FILEFLAGSMASK`, `VOS_NT_WINDOWS32` and `VFT_APP`
  resolve; `dlgs.h`, `cderr.h`, `mmsystem.h`, `nb30.h`, `winperf.h`,
  `stralign.h` and `mcx.h` are there, as in the SDK.
- `GetFileVersionInfo` and `VerQueryValue` (version.dll) and `PlaySound`,
  `timeBeginPeriod` and the waveform audio functions (winmm.dll) are
  declared, with import lists for both DLLs.
- `GetProcessMemoryInfo`, `EnumProcesses` and the other psapi.h names map to
  their `K32` exports in kernel32.dll, as the SDK maps them under
  `PSAPI_VERSION` 2.
- The neutral type names (`WNDCLASS`, `LOGFONT`, `STARTUPINFO`,
  `SHELLEXECUTEINFO`, `FONTENUMPROC`, ...) are defined, as the W form under
  `UNICODE`; in STXlib 1.0.3 only their A and W forms were.
- Winsock 2 and `AF_UNIX` are declared (`winsock2.h`, `ws2def.h`,
  `ws2tcpip.h`, `afunix.h`, with an import list for ws2_32.dll), which the
  attach endpoint needs on Windows, and the own runtime ships an empty
  `m.lib`, so a link line that names the math library needs no workaround.
- GUI.Forms builds with stx 1.0.4 on STXlib 1.0.4.

## 1.0.4: MCP control model

The launch flags described here change in 1.0.6.

- **Launching.** `--mcp` is an AI-led launch: the model holds control from
  its first call, with no question and no return after idle.
  `--mcp-shared` (or `GUI_FORMS_MCP=shared`) is the shared launch: the user
  keeps the program until the model's first act. With no flag nothing is
  served. `--model-directed` is the old name of `--mcp`.
  `automation::take_mcp_arguments` removes all of these from `argv`.
  Attaching to a program the user already has open needs a transport other
  than standard input and output; 1.0.5 adds it (a local socket).
- **The control model.** Reads never need control. In a shared launch the
  model's first act asks the user in the program, with a 10 s countdown
  that allows when it ends; the act waits for the answer, runs once
  allowed, and its reply carries the window's snapshot. Don't Allow refuses
  the act ("the user declined"), and the next act asks again. Later acts
  run at once. Control returns to the user when the model calls
  `release_control`, after 30 s without a call (shared launches only), or
  when the user takes it back; the model's next reply says which.
- **AI mode, the in-use sign.** While the model holds control, every
  control surface of the window (buttons, fields, lists, toolbars: not
  content such as a canvas, an image or a document) is covered by gray
  barber-pole stripes that move slowly (still under reduced motion, none in
  high contrast), the cursor over the window is an X, and the user's input
  never reaches the program: a click anywhere shows "Do you want to take
  back control of this program?" ("<model> has not yet released the
  application."). Taking back ends control at once and interrupts the
  model's call; Keep Waiting leaves the model in control. The 5 px accent
  band with its glint stays while a model is connected, and the title says
  "— <model> is connected", or "is in control" in AI mode. Captures leave
  the sign out unless `include_sign` asks for it. `--mcp-appearance-review`
  (debug and test builds) shows none of it. The earlier gray wash is gone;
  `ThemeDefinition::model_wash_saturation` and `Window::set_content_wash`
  remain and the automation does not use them.
- **Tool names and arguments.** Tool names have no dots: commands are
  `command_<id>` and program tools use underscores (`register_model_tool`
  refuses a dot). `release_control` is reserved. Pointer arguments are typed
  with their coordinate space (`target_point`, `window_point`, `path_point`,
  `wheel_delta`); pointer takes a target or a position, not both, and a
  drag's path is read in the target's space. A failed `batch` returns every
  step as JSON (`{"steps":[...]}`) beside the message. `expect` with nothing
  to check and `wait` on a user step the program never declared are
  refused. `keyboard` replies with what changed, as `act` does. `windows`
  lists only real windows, counts tooltip and popup windows, reads a window
  run modally as a dialog, and says who holds control. The served tool list
  is the same all launch long (no `tools/list_changed` for state changes),
  and commands sharing a stable ID are one tool. The destructive act
  question, when it cannot be shown, fails the act with the reason.
- **For programs.** `set_model_app_note` gives a model the program's own
  note, in the server's instructions and as the `gui://app/note` resource.
  `set_model_pending_state` names state that floats (a shape not yet placed)
  in every reply with how to settle it.
- **Input.** The model's injected pointer events carry their own pointer
  identity; the user's idle pointer never feeds the model's drag, and the
  user's press ends it. Idle waits ignore the sign's motion and ambient
  animation. A tooltip window does not get the sign (it had opened nested tooltip windows, 65 deep).
- **Window corners** are reported with their source
  (`WindowCornerReport::source`: `platform`, `layout_region`,
  `private_getter` or `unknown`). macOS 26 reads the corner from layout
  regions; earlier macOS reads `-[NSWindow _effectiveCornerRadius]`, behind
  the CMake option `GUI_FORMS_MACOS_PRIVATE_CORNER_RADIUS` (on; off in
  high-integrity builds; turn it off for sandboxed or App Store builds). A
  window whose corner no source reports is drawn square.
- **Dialogs and models.** A model closes a dialog its own act opened as
  Cancel and never submits one; a window run modally is a dialog whatever
  its root's role. Controls that open a dialog are marked `needs_user` with
  their dialog-free tool (`set_opens_dialog`). The `reset` tool closes the
  model's dialogs, popups, menus and tooltips and releases held input. A
  native alert is reported as `native`, never as a tooltip's window.
- **Tools.** Unknown argument keys are refused; `batch` is served again (its
  schema had left the MCP server's subset); `find` is added; per-node
  actions, rows a list does not show (reached by ID), `scroll_into_view` and
  full text. The tool reference is generated from a running program
  (`tools/mcp_tool_reference.py`, docs: MCP tools), and CI's docs job
  checks it.
- **The std census is a change report.** `manifests/std_surface_census.json`
  records the 1.0 surface. Standard types in public signatures are part of
  the 1.0 API: no public signature changes type for the census, and CI
  reports it without blocking. `tools/std_surface_census.py update
  --accept-rise` records a rise.
- Configuring a build directory reached through a symbolic link does not
  refuse to rebuild its own stx package (the package's owner and the tree
  are compared by their real paths).
- **The program's questions belong to the model.** While the model's call
  runs, a question the program raises (save changes, a file or color dialog
  opened through the host) is answered for the model and never shown. A
  message is canceled unless the call says otherwise: `act` and the command
  tools take `on_unsaved` (`save` answers Yes, `discard` No). The reply
  carries the question, its choices and the answer, and says the program
  stopped there and stays as it was, with nothing left waiting. The smooth
  path is save first (the program's own save tool), then close; the tool
  descriptions say so. Once the user takes control back, questions are
  shown as usual. `act` close on a program window's own ID asks that window
  to close; a window that closes during the call replies `ok`.
- **`disconnect`.** The model ends its session with `disconnect`. `mode`
  `soft` (the default) asks every program window to close with the
  program's questions the model's: one asked stops it, nothing closes or
  shows, and the reply names the work to save; save, then disconnect again.
  `mode` `hard` ends the session regardless: control returns to the user and
  the program's save question is shown to the user, or with
  `discard_unsaved` true the changes are discarded and nothing is asked. A
  transport that ends with no `disconnect` (a client that crashed or was
  killed) is a hard disconnect with the default. With the user in control,
  only the session ends. Later calls are refused.
- **Native alerts.** A host alert (an NSAlert on macOS) the program runs
  while the model holds control holds the user's input; a click on it
  offers the take-back dialog, which shows above it and works over it, and
  taking back leaves the alert open for the user.
- **Nested loops and modality.** The window's dispatcher runs a turn one item
  at a time and keeps a wake pending while more work is queued, so a
  callback that runs a nested modal loop does not strand the rest of the
  turn (an act that opened a dialog from posted work had hung for 60 s). `ApplicationWindow::outside_modality` keeps a window interactive
  under any modal state at any depth (macOS panels that work when modal;
  the Windows, X11, surface-desk and headless modal loops skip it); the
  take-back and countdown dialogs use it, and taking back leaves a dialog
  the model opened in place. `reset` waits for the dialogs it canceled to
  close before it replies, and a modal window's own ID names it as an act
  target. The take-back dialog's paragraphs sit closer together.

## 1.0.3: the allocator opt-in for subdirectory consumers, Explore's MCP

- GUI.Forms builds with stx 1.0.3 on STXlib 1.0.3. On Windows, STXlib's C
  library headers declare the secure printf and scanf family (`sprintf_s`,
  `vsnprintf_s`, `sscanf_s`, ... and the wide forms) and `_scprintf`, so
  third-party code such as tinyxml2 compiles on the own runtime.
- `gui_forms_use_library_allocator` works in a project that adds GUI.Forms
  with `add_subdirectory`. Before 1.0.3 it compiled nothing into such a
  program, which stayed on the toolchain's `operator new`.
  `gui_forms_add_theme` and `gui_forms_verify_effects` work there too, and
  the stx packages' imported targets (`stxlib::boundary`, `stxlib::state`,
  ...) are visible from the consumer's directory.
  `tools/subdirectory_consumer` is such a project: CI builds it on every
  desktop host and runs its allocator probe, which fails unless the
  replacement is live.
- `host::run_linux_application`, `run_macos_application` and
  `run_windows_application` start the automation, as `Application::run`
  does, when a program calls them directly. Explore runs its windows this
  way, and before 1.0.3 it ignored `--mcp` on every host.
- `tools/check_allocator_startup.py` checks the allocator opt-in of a
  program that takes no `--mcp`. It runs the program with
  `GUI_FORMS_REQUIRE_LIBRARY_ALLOCATOR=1` and fails it if it exits at
  startup. Plan Paint and Pocket Reference use it in CI.
- `tools/check_mcp_launch.py` names the exit status of a program that does
  not answer. It waits for a window's tools, which appear when the window
  joins the automation.

## 1.0.2: STXlib 1.0.2, the library allocator in GUI.Forms' programs

- GUI.Forms builds with stx 1.0.2 on STXlib 1.0.2. On Windows, STXlib's
  headers declare the whole API of every system DLL it ships an import list
  for, and the C runtime's POSIX names (`open`, `fileno`, `stat`, ...), so
  third-party C code such as the image codecs compiles on the own runtime.
  A program may replace only some of the global `operator new` and `delete`
  forms and still link.
- GUI.Forms' own demo and demonstrator programs, the Gallery included, put
  their C++ allocations on STXlib's allocator
  (`gui_forms_use_library_allocator`). Sanitizer builds keep the toolchain's
  `operator new`.
- The opt-in is proved, not assumed. `gui_forms_allocator_probe` opts in and
  checks that the blocks `operator new`, `new[]`, the aligned form and
  `std::allocator` return are STXlib's: STXlib's release refuses a block
  that is not its own. Under a sanitizer it checks that the replacement left
  itself out. `gui_forms_allocator_probe_control` does not opt in and checks
  that `operator new` is the toolchain's. CI runs both on every desktop
  host, the Windows own runtime and the sanitizer builds included.
- `gui_forms::detail::program_allocator()` reports what a program's
  replacement said at startup: not linked, left out, or replaced. With
  `GUI_FORMS_REQUIRE_LIBRARY_ALLOCATOR=1`, a program whose `operator new` is
  not STXlib's exits with status 70 before its window opens.
  `tools/check_mcp_launch.py --require-library-allocator` sets it, so the
  demonstrator check and the package smoke fail a program whose opt-in is
  not live.
- The test cache's loader does not override a consumer's own cache entries
  (the own-runtime and libc++ prefixes) with the values recorded on the
  machine that built the cache.
- `THIRD_PARTY_NOTICES.md` and the Windows packages' `licenses/` match the
  own runtime: libc++ is the only LLVM runtime linked, and the MinGW-w64
  rows are gone. The reliability page says where each allocation route
  ends up.

## 1.0.1: MCP in every program

- A program that calls its host's single-window entry (`host::run_macos`,
  `run_windows`, `run_linux`) serves `--mcp` and `--mcp-script` as one run
  by `Application::run` does; its window joins the automation as `main`. Before 1.0.1 every demonstrator, the Gallery among them, ignored both on every
  host without a word. The automation's run and transport moved from the
  Application library into their own archive (`gui_forms_automation`),
  which the Application library links whole and each desktop host links.
- CI checks this on every platform: the package smoke launches each
  packaged program with `--mcp` and expects answers to `initialize` and
  `tools/list`, then an exit once its input closes
  (`tools/check_mcp_launch.py`), and the installed reference examples run
  the same check on `collection_gallery`.
- `collection_gallery` (installed reference example) started with a theme
  error, because its sheet named a color role outside the theme language's
  vocabulary. It uses `ink-on-paper`.
- The installed package's config sets `GUIForms_MCP`.

## 1.0.0: from 0.5 to 1.0

### Focus

1.0 covers the library, its C ABI and its C# bindings, built on the
interfaces 0.5 sealed (see the 0.5 release notes). GUI.Forms does its best not
to make breaking changes; it is moving toward a stable ABI, and there have
been few changes since 1.0.

Builds between 0.5 and 1.0.0 carried the 0.6 number and were tagged
`v0.6.N`, from `v0.6.1541`; earlier builds were tagged `v0.2.N`. Those tags
are kept.

### Breaking changes

- **The package version is 1.0.0.** Release tags are `v1.0.N`, and
  consumers ask for `find_package(GUIForms 1.0 ...)`. The version file
  accepts the same minor version only, so `find_package(GUIForms 0.2 ...)`
  and `find_package(GUIForms 0.6 ...)` do not find it. The C ABI keeps its
  own version (1.7).
- **The default theme is GUI.Forms' own (`gui-forms`).** `default_theme()`,
  `default_theme_base`, `ApplicationConfig`'s default base,
  `ThemeCompileOptions::base` and the C ABI's `themes.reset` all start from
  `gui-forms`. A theme base of zero in the C ABI means the default base. A
  program that relied on the Windows-familiar look names it:
  `ThemeBase::windows_professional`, or `GF_THEME_BASE_WINDOWS_PROFESSIONAL`.
- **`ApplicationWindowOptions::minimum_size` defaults to {0, 0}**, no
  minimum beyond the host's own, as Windows Forms' empty `MinimumSize`.
  `Application::validate` names why it refused (`ApplicationResult::refusal`).
- **Flat control headers.** Every control header moved to
  `include/gui_forms/controls/<name>.hpp`, with no forwarding headers;
  `tools/control_header_moves.json` maps the old paths to the new, and
  `tools/flatten_control_headers.py check` finds old spellings. The
  umbrella headers (`basic_controls.hpp` and the others) are unchanged.
- **Lab controls left the installed library.** CorrespondenceView,
  ReviewCard and InstrumentRack moved to the optional `GUIForms::Lab`
  (`lab/include/gui_forms_lab/`, installed with `GUI_FORMS_INSTALL_LAB`);
  EasingPreview, TypographySpecimen and the visual inspector moved to the
  Gallery's own controls and are not installed.
- **Exports.** The shared libraries export exactly what `GUI_FORMS_API`
  marks, through generated export lists (`cmake/exports/`); a symbol without
  the mark is not visible to a program.
- **Per-event raisers.** `Control::on_pointer` and `Control::on_key` are
  gone. A control overrides the Windows Forms-shaped raisers instead
  (`on_mouse_down`, `on_key_down`, `on_click` and the others, 30 in all);
  `MouseEventArgs` gains the routed event's fields and `handled`. MouseUp is
  raised before Click, and `suppress_click` and `suppress_key_press` follow
  Windows Forms.
- **`right_to_left` replaces `layout_direction`** as the visible spelling
  (`no`, `yes`, `inherit`, inherited down the tree). A form document that
  writes `layout-direction` is refused with E820, which names the new
  spelling; `tools/migrate_right_to_left.py` rewrites forms, JSON and
  registry writes.
- **The 0.x C ABI is retired.** The sealed C ABI (`gf_abi.h`,
  `GUIForms::CAbi`) is the one C surface; `c_api.h` is gone.
- **Form documents are XML.** A form is an element in the
  `urn:gui-forms:form:1` namespace; each object is an element named by its
  type, with its stable ID in `id`. A document in the earlier syntax is
  refused (E821, `form_xml_invalid`). See
  [Forms](https://gui-forms.readthedocs.io/user/forms.html).
- **Form documents bind with `<bind>` elements.** A property is bound by a
  child element, `<bind property="checked" to="autosave"/>`, with `field`,
  `mode`, `update` and `converter` as its attributes. The `bind(...)`
  attribute form and its `\bind(` escape are gone: an attribute is always a
  value, so `text="bind(x)"` is that text. A `.control` document's child
  binds the same way (`to="self.title"`), and `ControlChildAttribute` loses
  `bound` in favor of `ControlChild::bindings`.
- **FreeType and HarfBuzz are gone.** STXlib's glyph library, text layout
  and Markdown reader replace FreeType, HarfBuzz, SheenBidi, libunibreak and
  MD4C. The package's `FreeType` and `HarfBuzz` components and
  `GUI_FORMS_INSTALL_TEXT_STACK` do not exist; a program that needs either
  links its own copy.
- **Fonts are compiled in.** Every bundled face is part of `Core` as one
  font pack. No face file is installed or packaged: the `fonts/` folder
  beside a program holds the fonts' licenses only, and `GUI_FORMS_FONT_DIR`
  is read only by a build configured with
  `GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY`.
- **STXlib types at the public surface.** Some public signatures moved from
  `std::optional` to `stxlib::Optional` (for example, `Window::paint`
  returns `stxlib::Optional<PaintReceipt>`). The package finds STXlib
  (`find_dependency(stxlib)`), which is installed with the stx packages.
- **Alignments are spelled `start` and `end`,** as CSS spells them.
  `HorizontalAlignment`, `VerticalAlignment`, `OverlayHorizontalAlignment`
  and GUI.Drawing's `StringAlignment` replace `near` and `far`, and mirror
  under right to left as before; the properties' values in form documents
  and the control schema follow. `DateTimeDropDownAlignment`'s `left` and
  `right` are `start` and `end`, `RibbonCommandSize::small` is `compact` and
  `SplitSeamState::near` is `nearby`. In the C ABI,
  `GF_ANCHORED_OVERLAY_ALIGN_FAR` is `GF_ANCHORED_OVERLAY_ALIGN_END` and
  `GD_STRING_NEAR` and `GD_STRING_FAR` are `GD_STRING_START` and
  `GD_STRING_END`, with their values unchanged.
- **The Ribbon's help event is `help_button_clicked`,** apart from
  `Control::help_requested`, which F1 raises.
- **The tests left this repository.** They live in
  [`malkuth-software/gui_forms_tests`](https://github.com/malkuth-software/gui_forms_tests)
  and build against the test cache CI publishes for each commit
  (`test-cache-<commit>`). This tree registers no tests (only the fuzz
  targets, when fuzzers are enabled), and the test CMake options are gone.
  The C conformance kit's sources are in `src/abi/conformance`.
- **Windows Forms panels contain what overflows them.** A `Panel`,
  `GroupBox`, `TabPage`, `UserControl` or `SplitterPanel` without
  `auto_scroll` whose children reach past it shows them scaled to fit
  (never below `PresentationSettings::minimum_content_scale`, 0.5), where
  Windows Forms clips. Positions read through `absolute_bounds`,
  `point_to_window` and the pointer follow the scale. Set `viewport_fit` to
  `clip` to cut instead. A root larger than its window is contained the
  same way.
- **`absolute_bounds` and the window mapping functions are scaled under a
  contain**: code that adds local lengths to `absolute_bounds()` by hand
  uses `rectangle_to_window` and `point_from_window` instead, as every
  control in the library does.
- **Host protocol 16** adds `HostSafeInsetsEvent` to `HostEventPayload`; a
  visitor over the payload needs its case.
- **`ScaledPanel` and `ScaledGroupBox` have no `design_size` of their own.**
  They use `Control::design_size`, which every control has: the same name
  and the same meaning for them, so code and form documents that set it
  keep working. Its default is 0 x 0 (the panels then map from the unit
  square, as their earlier default did), it refuses a size with one zero
  side, and `ScaledPanelCapabilities`, `ScaledGroupBoxCapabilities` and
  their `DesignSize` capabilities are gone.
- Hosts shrink a primary, standard or tool window whose frame is larger than
  its monitor's work area, unless it covers the whole monitor (full screen);
  a minimum size larger than the work area keeps the window and is counted
  (`HostWindowingSnapshot::unfit_frames`).

### Other changes

#### Keys and focus

- **Key events in the Windows Forms shape:** `preview_key_down`,
  `key_down`, `key_press` and `key_up` on controls; `key_down`,
  `key_press`, `key_up` (KeyPreview) and the raw `key_state_changed` on
  windows; `Window::is_key_down`. `KeyEventArgs` carries the Windows Forms
  key code, the physical key and the scan code. See
  [Input and focus](https://gui-forms.readthedocs.io/user/input-and-focus.html#key-events).
- **Composite focus:** focusing a combo box, an up-down control, a masked
  box, a token box or a search field puts the caret in its edit part
  (`Control::focus_target`). The composite is the active control.
  `focusable` is a schema property.
- **Focus restore:** a window gives focus back to the control that had it
  when its root is enabled or shown again, when it is reactivated, and when
  a modal window over it closes.
- Relative pointer mode, with raw motion, confinement and warping where the
  host offers them. See
  [Relative pointer mode](https://gui-forms.readthedocs.io/user/relative-pointer.html).
- The user's locale is read from the host on macOS, Windows and Linux.

#### Windows and hosts

- **Window properties:** Windows Forms' window chrome as properties on
  `Window`: `text`, `icon`, `form_border_style`, `minimize_box`,
  `maximize_box`, `control_box`, `window_state`, `top_most`, `opacity`,
  `start_position`, `show_in_taskbar` and `minimum_size`. Each host reports
  what it honors.
- **Modal and owned windows:** `ApplicationWindows::show_modal` runs a
  nested loop until the window closes, as `Form.ShowDialog` does, and gives
  back its dialog result. Owned non-modal windows and anchored overlays
  (menus and drop-downs) open over the running window. Modal loops wake for
  work scheduled outside them.
- **Files the platform asks to open:** `Application::take_open_files` and
  `open_files_requested`. macOS hands over documents opened from the Finder
  (double-click, a drop on the Dock icon, Open With). Windows and Linux pass
  them on the command line.
- **The window band:** per-edge reservations, color roles, cycling and
  textures, the control border as schema properties, and window shaping.
  See [The window band](https://gui-forms.readthedocs.io/user/window-band.html).
- **One presentation layer** on every host, with host scroll copies; a
  window stays off screen until its first frame is painted, on macOS and
  X11. See [Presentation](https://gui-forms.readthedocs.io/user/presentation.html).
- The business card, which shows the program's identity
  (`application.set_program_identity` in the C ABI), and the diagnostic
  overlay's counters card.
- Hosts: an idle handshake, input-method fixes, click-through on macOS,
  VoiceOver following keyboard focus, and MIT-SHM presentation on X11.
- Windows: the file dialog through `IFileDialog`, with check and create
  flags that follow the request; native MessageBox icons; horizontal wheel
  input (`WM_MOUSEHWHEEL`); scroll copies through `ScrollWindowEx`; canvas
  panning that replays occluded content under opaque live surfaces and
  reuses cached moved shadows; each damaged band presented as a
  whole-height top-down DIB.
- Linux file dialogs match filters regardless of case.
- macOS: native readback probes for window chrome, modal windows, composite
  focus and opened files. A termination fixture covers the quit, logout and
  restart checks.

#### Menus

- Menus open in Popup windows with the menu frame and the theme's look.
- Every menu surface, the ribbon's two-pane application menu included,
  opens a submenu after the pointer rests on its row and closes it after the
  pointer rests elsewhere, for 300 ms on every host
  (`PointerSettings::menu_show_milliseconds`), with a safe triangle toward
  the open submenu. ContextMenu separators follow the same rule.
- Menus jump to an item by its first letter when it has no mnemonic.
- On macOS and X11, moving or resizing the owner window closes its open
  menus, as on Windows.

#### Docking and the multiple document interface

- Docking: floating panels shown while inactive, side restrictions, a close
  button, SDI mode, hover and the area color; the C ABI docking table
  (`GF_TABLE_DOCKING`) with stable panel IDs and floating windows owned by
  the main window.
- The multiple document interface, as a presentation of the docking
  document area: `Window::is_mdi_container`, `mdi_children`,
  `active_mdi_child`, `activate_mdi_child`, `layout_mdi` and
  `mdi_child_activate`. DockSite draws each document as a frame with
  minimize, maximize and close buttons, minimized icons and a maximized
  frame whose buttons move to the main menu strip. Cascade, tiles and icon
  arrangement; Ctrl+F4 and Ctrl+F6; a document's MenuStrip merges into the
  window's while it is active; the menu strip lists the windows. The layout
  saves the presentation and each frame's memory with no format bump.
- Part marks for minimize, maximize and restore, drawn by the frame caption
  buttons.

#### Text and fonts

- STXlib's glyph library reads, shapes and hints every face, and its text
  layout handles bidirectional text, line breaks and script runs.
- The embedded font pack, with smaller fallback subsets for Chinese,
  Japanese, Korean, Arabic and Indic scripts.
- The font family registry: `FontFamilyId`, family stacks with a theme
  fallback that warns instead of refusing, and nearest faces, across the C
  ABI and C#.
- Application font families: a program loads its own families for its
  composites and sub-surfaces; stock controls and themes never draw them.
  See [Application font families](https://gui-forms.readthedocs.io/user/app-fonts.html).
- **Styled text runs in TextBox:** decoration layers over a multiline box's
  text, for syntax highlighting, diagnostics and search matches. Each layer
  gives byte ranges a theme ink or a color, a weight, italics, an underline
  or squiggle, and a background. They follow every edit and undo. A color
  change repaints only the affected rows. See
  [Styled text](https://gui-forms.readthedocs.io/user/styled-text.html).
- Paragraph layout, with glyph runs as output and `Painter::draw_glyph_runs`.
- Greedy wrapping measures each segment once, so a max-content measure of a
  long paragraph does not reshape it for every candidate break.

#### Controls

- The final controls: SevenSegmentDisplay, LinearGauge and RadialGauge,
  Dial, StepIndicator, Wizard, Callout, ModalLayer, LookupComboBox and
  AboutDialog, with arc, needle, beak and scrim theme parts.
- `Control::RightToLeft`; TextBoxBase, ListControl and UpDownBase as Windows
  Forms' shared bases; VirtualRowsView; IndicatorLamp, a lamp control in
  every theme with an optional light-plane lens, and its pinpoint style
  (`IndicatorLampStyle::pinpoint`); `Button::danger`, the danger key; the
  public NodeCanvas, a node graph canvas with its own theme parts and a
  spatial index.
- DataGridView on VirtualRowsView's row engine, with frozen rows and
  columns, click events, cell tooltips, hit testing, full-column selection
  and auto-generated columns. TreeListView shows virtual rows over a
  height-indexed tree.
- Composite controls written as `.control` documents and named in form
  documents. See [Forms](https://gui-forms.readthedocs.io/user/forms.html).
- The help system: help lines, help bodies and keywords in each control's
  text record, stand-alone topics, HelpBook and its CHM-shaped viewer and
  window, search, F1 and What's This, and a print layout.
- The declarative drag engine (Splitter and SplitContainer on it), the
  Blender-style value bar, batch and polyline drawing and a conic gradient,
  and the plots package (PlotView, its items and Sparkline). Plot3DView, 3D
  plotting over `stx_raster3d`.
- Ribbon: drop-down menus and Backstage take the ribbon's theme; the
  minimized popup; the Quick Access Toolbar on the tab row or below it; the
  help button; the group divider's width themeable through `min-width` on
  `ribbon::part(group-divider)`, in whole units from 1 to 8. Groups compact
  automatically after their authored layouts, first by image size and then
  by rows (up to three), before collapsing. A held tab shows the pressed
  dent. A checked command or a selected gallery item stands in the gold
  dithered bulge (the `gold` parameter of `smooth_bulge` and
  `dithered_bulge`). Split commands publish checked.
- Tooltips: a blank tooltip never shows, none shows under an open menu, and
  programs and windows can switch them off; tooltips bake on a worker
  thread. The wrap width follows the text, measured against a few candidate
  widths: short text stays on one line, and long text wraps toward a
  golden-ratio box. Ribbon tooltips use the same rule.
  `ToolTip::maximum_width` defaults to 2048.
- RadioButton's lamp look (`ChoiceIndicatorStyle::lamp`), with
  `RadioButton::lamp_color`; `IndicatorLampState::fault` makes a lamp
  flicker with a deterministic failing-lamp pattern.
- FlexPanel: a reversed axis opens on its main-axis start, and the
  auto-scroll extent covers all wrapped content; the layout panels take
  scroll properties in the form language.
- Stock icons from Heroicons, baked from embedded path records.
- ProgressRing draws a continuous arc as well as dots; an HSV color picker.
- Button paints the flat visual style; the conformance kit edits text
  through an editable combo box.

#### Themes and painting

- Every program takes a theme from its command line (`--theme`,
  `GUI_FORMS_THEME_SHEET`), and a plain sheet loads at run time
  (`themes.load_sheet` in the C ABI). The windows-professional theme is
  redrawn.
- Application color roles, a build-time theme check and window capture.
- Custom states in selectors (`:state(x)` against a control's declared
  states); the canvas theme with `:item()` selectors and world-anchored
  finish tiles; dithered gradient fills (ordered and blue noise).
- Content effects on a control and its descendants: filters, masks, blend
  modes, `backdrop-filter` and color stages (`fill()`, `duotone()`,
  `tritone()`).
- Linear-light gradients from exact tables; dithered gradients keep their
  level between bytes. Curved paths, trimmed strokes, text at any angle and
  shaded triangles in the Painter and in GUI.Drawing.
- Forced high contrast keeps content fills.
- Industrial surfaces: eight per-pixel paint finishes and the glint as a
  `finish(...)` material, the blasted enamel finishes
  (`finish(blasted-enamel-glint, …)`, `finish(blasted-enamel-heavy-glint,
  …)`), baked light planes composited at run time with compact light-map
  stores, jewel and pinpoint lamp shapes, world-tile painting for finishes
  over the bake budget, and the `light_map` engine primitive that draws lit,
  pressable keys from the bakes. The GOST paint palette and the industrial
  theme, with a Gallery page built around the process-control dialog.
- Carbon fiber as a procedural pattern (`pattern(carbon-fibre, ...)`), with
  fine strands and sparse glints, for materials, the node canvas and window
  band textures.
- The look integration: overlapping folder tabs with a shadow, dither
  hover, scale-1 faces, ribbon labels and row stacks, field hit areas,
  check-box sizing and label clipping.
- The invalidation overlay: areas presented again are outlined for 300 ms,
  colored by cause (environment variable, C++, C ABI and a Gallery switch).
- Images drawn below 1x scale go through `stx_conv`.

#### Visible-area guarantee

- Every control has `viewport_fit` (`ViewportFit`: what it does when its
  content does not fit its viewport; an owner that scrolls its content
  answers by scrolling) and `design_size`. Defaults by kind: Windows Forms
  panels contain (where Windows Forms clips), media contains with no floor,
  CSS panels scroll, a plain control clips.
- Contain and cover on any control, the root included, through the in-tree
  scale frame (`ScaleFrame`, `Control::window_frame`, `content_frame`,
  `Window::root_frame`): contained controls are recorded again at their
  effective scale and replayed through the frame; hit testing, the pointer,
  the caret, semantics (`SemanticNode::effective_scale`), anchors and damage
  map through it. A floor on the effective scale for controls
  (`PresentationSettings::minimum_content_scale`, 0.5).
- `PictureBox`'s zoom, `RasterCanvas::view_whole_bitmap` and `scene_framed`
  use the one contain computation.
- `ScaledPanel` and `ScaledGroupBox` stay an explicit stretch and gain
  `aspect` (`ScaledAspect::stretch`, the default, or `uniform`: one scale
  keeping the design's proportions, aligned by `viewport_fit`'s alignment).
- Safe insets from hosts (`HostSafeInsetsEvent`,
  `HostCapability::safe_insets`, host protocol 16): macOS in full screen,
  and the web host's visual viewport. `SafeInsets`, `set_safe_insets` and
  `visible_client_rectangle`: the root slot keeps clear of the edges a host
  reports hidden.
- The diagnostic overlay outlines unanswered (red) and clipped (amber)
  overflows; the visual inspection lists them as layout reasons.
- The window checks each layout's owners against their viewports and keeps
  `overflow_records()` (`OverflowRecord`, `OverflowCause`), diagnoses each
  overflow that appears or changes (`LayoutDiagnosticCode::content_overflow`),
  counts them (`MetricsSnapshot::overflow_*`) and reports the unanswered
  ones (`unanswered_overflow_count`).
- `SubSurfaceHost` with a design size lays its sub-surface out at that size
  and contains or covers it in its region, rendered at the real pixel size.
- `place_viewport_content` and `fit_to_work_area` are the pure
  computations.

#### Content boundary

- Content surfaces on their own execution context, with stale frames, a
  watchdog and termination; the content editing mode, in which the program
  draws the text and GUI.Forms supplies the caret, input, undo and
  accessibility; hosted content, the content program in its own process, on
  macOS, Linux and Windows (`GUIForms::HostedClient`). See
  [Content surfaces](https://gui-forms.readthedocs.io/user/content-surfaces.html).

#### Library and consumers

- **Public SHA-256** (`gui_forms/integrity/sha256/sha256.hpp`): a one-shot
  digest, a streaming `Sha256Hasher` and hex writers. It is the same digest
  the theme package compiler checks.
- DragTracker; NodeGraph undo, redo and the `gui-forms-graph 1` save
  format; ImageAtlas; allocation statistics.
- Row heights indexed by STXlib's `stx_btree` with fixed-point heights; 3 to
  5 times faster than the earlier index at 10 million rows in the package's
  timings. STXlib is pinned with the stx packages through `stx.lock`.
- **Borrowed views** with a checked build (`GUI_FORMS_CHECKED_BORROWS`, on
  in the sanitized tree), and the member manifest (`manifests/members.json`),
  which classifies every control member against Windows Forms.
- **Failure:** native entry points fail fast through one boundary that
  reports the site, the exception and a stack; housekeeping keeps counters
  against named expectations instead (`gui-forms-telemetry=expectation`).
- **API traps closed:** a direct child `arrange()` during a layout pass is
  refused and counted; stale image IDs are reported. Key dispatch, the drag
  engine, semantic actions and capture changes stop reading a window that a
  handler destroyed. Allocation-free unkept parts: a part the engine does
  not keep (a page strip's or tab control's tabs, for example) does not
  allocate on every paint; forty tabs under the dark variant paint with no
  allocation.
- The automation channel is off unless a program asks for it.
- The C++20 module `import gui_forms;` (`GUIForms::Module`, with
  `GUI_FORMS_BUILD_MODULE`), and a shield that keeps a consumer's macros out
  of GUI.Forms' headers.
- A program is one module: a C++ program links GUI.Forms statically, and a C
  or C# program loads only the C ABI library, which contains the drawing
  ABI.
- **Cost:** the window tree's paint cost falls from about 782,000 to about
  30,000 ns per control in the tree-cost benchmark; kept text layouts;
  content scroll copies (`Control::scroll_content`, RasterCanvas pans). The
  Windows application DLL shrinks from 38.8 MB to 23.9 MB.

#### C ABI, drawing ABI and host protocol (additions only)

- C ABI 1.2: the window, focus, decoration, anchored overlay, data grid,
  docking and font surfaces; custom-control layout callbacks; a
  data-provider binding (schema, provider, column store, sorted and
  filtered views, and the C# `BindingListProvider`); the help table. Within
  it: `windows.key_state`, key interactions and payloads on controls and
  windows, and NumericUpDown's minimum, maximum, increment and decimal
  places as schema properties; `windows.show_modal`, `windows.show_owned`,
  `overlays.open_anchored` and `overlays.close_anchored`; window properties
  through `properties.get`, `set` and `reset` on a window (schema component
  type `window`); `controls.focus`, `controls.focus_state` and
  `windows.focused_control`; five text-editing slots for styled runs
  (`set_decorations`, `replace_decorations`, `clear_decorations`,
  `decoration_count`, `decoration_at`). The C ABI host gives each
  `show_dialog` request an identity.
- C ABI 1.3: generated class tables, so C and C# programs can override a
  control's `On*` hooks; the audit against 1.1 and 1.2 reports no break.
- C ABI 1.4: the content boundary (`GF_TABLE_CONTENT`,
  `GF_HOST_CAPABILITY_HOSTED_CONTENT`).
- C ABI 1.5: the window outer band and shaping, the window's pointer
  location, the list view table (`GF_TABLE_LIST_VIEW`), failure detail
  (`diagnostics.failure_detail`), composite controls, the business card and
  the diagnostic overlay, relative pointer mode, application font families,
  the presentation capabilities and the control's content effect.
- C ABI 1.6: the multiple document interface (docking slots 16 to 24,
  windows slots 20 to 30, `mdi_child_activate`), with C# bindings
  (`Mdi.cs`), and `GF_PROCEDURAL_PATTERN_CARBON_FIBRE`.
- C ABI 1.7: `gf_viewport_fit`, `gf_overflow_record`, `gf_overflow_answer`,
  `gf_overflow_cause`, `gf_content_alignment`, the windows table's
  `overflow_records`, `unanswered_overflow_count` and `safe_insets`, the
  controls table's `set_viewport_fit` and `viewport_fit`, and
  `GF_HOST_CAPABILITY_SAFE_INSETS`.
- The drawing ABI (`gd_*`) is sealed at 1.0; 1.1, provisional, adds path
  flattening and the raster's entry in the table (`raster_initialize`),
  which replaces the `gdr_initialize` export.
- Host protocol 14 carries the locale, 15 relative pointer mode, 16 safe
  insets.

#### Programs

- `gui_forms_process_control` shows the industrial process-control dialog
  as a program of its own.
- `gui_forms_touch_start`, a demonstrator in the style of a tiled start
  screen: groups of live tiles on a surface that pans, with wheel, drag,
  click and keyboard, and launch animations. Its input runs through the
  touch seams (tap, flick, press-and-hold, inertia and overscroll).

#### Build, CI and documentation

- CI builds with warnings as errors (`GUI_FORMS_WARNINGS_AS_ERRORS`, which
  `tools/ci_build.py` sets); the CI tree builds without LTO, and SDK builds
  keep it.
- Each push to `main` publishes its test cache as the release
  `test-cache-<commit>`, which the tests repository pins.
- `tools/abi_tsan.py` builds and packs a ThreadSanitizer test cache, which
  gui_forms_tests runs.
- Bitmap IDs are unique across the toolkit; some public records gain
  default initializers, with no layout change.
- The installed-notices check requires `THIRD_PARTY_NOTICES.md` and refuses
  GPL text.
- The documentation reads every version and ABI number from its source at
  build time and links the reference to the source at the build's commit.
  `tools/capture_previews.py` makes the control previews it can show; the
  54 desktop control captures from the earlier atlas, which predate the
  theme engine, and the manual's capture fields that pointed at them leave
  the documentation. Previews come from headless captures in the
  windows-professional theme.
- The user, project and building pages are rewritten for 1.0. The README's
  documentation badge points at Read the Docs' current host.
