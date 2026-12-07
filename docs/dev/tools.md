# Repository tools

This page lists the scripts and programs under `tools/` that a contributor
runs. Commands run from the repository root. Each Python script prints its full options with
`--help`.

The shared CI tools and the checkers (`check_house_style.py`,
`check_lifetime_rules.py`, `check_state_machines.py`, `windows_toolchain.py`,
the `ci_*.py` tools and the rest that `tools/harness_link.py` lists) live in
template_harness, checked out beside this repository at the commit
`harness.lock` pins. Their `tools/` paths below are forwarding shims to it:
[GUI.Forms builds through template_harness](../building/template-harness.md).

## Documentation and the control registry

`tools/control_registry.py`
: Loads and validates `manifests/controls.json`. `check` validates the records
  and their header coverage, `render` writes the control indexes under
  `docs/controls/generated/` (or, with `--check`, verifies them; the README
  links to the by-function index), and `emit-cpp` writes or,
  with `--check`, verifies `demo/gallery_catalog.inc`. `members` writes the
  member manifest `manifests/members.json` (`tools/member_manifest.py`): every
  control's properties, events and methods against Windows Forms, supported,
  deferred, excluded or unclassified; `--catalogue` reads the Windows
  Forms catalog in the notes repository again, `--runtime` dotnet/runtime's reference sources for
  `Component` and `BackgroundWorker`, and `--check` fails when the manifest and the
  registry, schema or headers disagree.
  `python3 tools/control_registry.py check`
  `python3 tools/control_registry.py members --check`

`tools/winforms_divergences.py`
: Checks `manifests/winforms-divergences.json`, the record of every difference
  from a Windows Forms control's observable behavior (each entry complete,
  with its reason and decision), and `render` writes
  `docs/controls/generated/winforms-divergences.md`.
  `python3 tools/winforms_divergences.py check`

`tools/generate_library_docs.py`
: Generates the API reference pages under `docs/api/` and the documented
  examples test, `tests/doc_examples_tests.cpp` in the gui_forms_tests
  checkout (`tools/tests_checkout.py` finds it; without one the examples
  test is left alone and gui_forms_tests' CI writes it). `--check`
  regenerates into a temporary directory and fails if the committed output
  differs.
  `python3 tools/generate_library_docs.py --check`

`tools/make_roadmap_svg.py`
: Draws the chevron bar at the top of the [Roadmap](roadmap.md) page,
  `docs/_static/roadmap.svg`, with the Portsmouth Rapids faces subset and
  embedded. Edit its `STAGES` list and the matching section of the roadmap
  page together, then commit the regenerated image.
  `python3 tools/make_roadmap_svg.py`

`tools/api_reference.py`
: Extracts the exact declaration inventory `docs/reference/inventory.json`
  with `clang -ast-dump=json` and validates the reviewed contracts in
  `docs/reference/contracts/`. Without options it rewrites the inventory;
  `--check` fails on a stale inventory or an invalid contract. The dump
  depends on the compiler build, so run it with LLVM 22.1.8 (`--clang`).
  The headers compile with the include directories a configured build tree
  records (`--build`): gui_forms_core's and its public dependencies', which
  CMake writes to `api_reference_include_directories.txt` in that tree.
  `python3 tools/api_reference.py --check --build /path/to/build --clang /path/to/clang++`

## House style

`tools/check_house_style.py`
: The spelling scanner the `house-style` CI job runs (see
  [Style guide](style.md)). Takes files or directories, reports one line per
  finding and exits non-zero on any finding or on an empty scope.
  `python3 -B tools/check_house_style.py src/core/image src/controls/badge`

`tools/check_lifetime_rules.py`
: The borrow and foreign-type checks the `house-style` job runs (house style
  sections 1 and 2). Heuristics over masked source, like the spelling
  scanner; they do not check destruction order. After the harness's rules
  the shim applies GUI.Forms' member-accessor rule
  (`tools/check_member_views.py`): an inline accessor returning a view of a
  data member (`std::span`, `std::string_view`, `BorrowedSpan`,
  `BorrowedText`) is qualified `const&` and has a deleted `&&` overload.
  The shim then applies the termination rule for statics in `src/`
  (`tools/check_exit_statics.py`), the tests' stable-ID literal rule
  (`tools/check_stable_id_literals.py`, `tests/` paths only) and, run from
  the repository root, the exception gates `catch-all` and `handlers` of
  `tools/check_exception_edges.py`. The `house-style` job runs the shim.
  `python3 -B tools/check_lifetime_rules.py src/core`

`tools/check_std_rules.py`
: The standard-library rules (`rand`, `strerror`, `setlocale`, `atoi`,
  pthread and `wchar_t` outside native code, and the rest; `--list-rules`
  prints them): STXlib's checker, copied with its source commit in its first
  lines and configured by `tools/std_rules.toml`, whose `host_paths` name the
  native code. It fails on any finding that the shrink-only allowance
  `tools/std_rules_allowance.txt` does not admit. Fix a finding and lower its
  count, or allow one use in the source with
  `// std-rules: allow(<rule>) <reason>`; never raise a count.
  `python3 -I tools/check_std_rules.py --config tools/std_rules.toml`

`tools/std_surface_census.py`
: Counts the standard vocabulary at the C++ surface (`std::string`,
  `std::vector`, the ownership pointers, `std::optional`,
  `std::string_view`, `std::span`, qualified, in `include/gui_forms/` without
  `c/`). It is a change report: standard types in public signatures are
  part of the API, and the census changes no signature. The baseline,
  `manifests/std_surface_census.json`, records the public surface of the
  current release. `check` fails when a count differs from it; `update`
  lowers it, and records a rise only with `--accept-rise`. The
  `house-style` job reports the result and never fails on it.
  `python3 -I tools/std_surface_census.py check`

`tools/lifetime_lint.py`
: Clang's experimental lifetime-safety analysis over the whole tree, in a
  build tree of its own (`gui-forms-lifetime-lint` beside the plain tree),
  report-only: it prints the findings, marks the six known false positives
  (a pointer taken through a local `std::unique_ptr` that then moves into a
  container) and always exits 0. `--stx-prefix` links an stx package
  already built.
  `python3 -B tools/lifetime_lint.py --jobs 4 --stx-prefix <stx-package>`

`tools/check_state_machines.py`
: The state-machine checker (house style sections 2 and 3). With
  `--build-dir`, it runs the compiler's switch warnings over a configured
  ninja tree. The `state-machine-gate` CI job
  (`.github/workflows/state-machines.yml`) runs it with `--gate`, which
  fails on a switch with no default that is not in the compliant form, and
  on a default that hides enumerators without a stated reason. `--changed-from BASE` checks only the translation
  units that the C and C++ changes since BASE can affect, and passes at once
  when there are none. The daily run checks the whole tree.
  `python3 -B tools/check_state_machines.py --root . --build-dir <tree> --gate --changed-from origin/main`

`tools/check_native_boundaries.py`
: Lists the native entries under `src/host/` (Windows `CALLBACK` and COM
  methods, Linux ATK and GLib callbacks, AppKit selectors) and fails on any
  that neither calls `call_failing_fast` nor is `noexcept`, unless it is in
  `tools/native_boundary_baseline.txt`, which may only shrink and is empty
  (every entry is routed). gui_forms_tests runs it and its `--self-test`
  against the test cache's sources (`gui_forms_native_boundary_check`).
  `python3 -B tools/check_native_boundaries.py --root .`

`tools/sanitizer/lsan.supp`, `tools/sanitizer/tsan.supp`
: LeakSanitizer and ThreadSanitizer suppressions for the sanitized trees
  built here (`ci_build.py --sanitize`, `abi_tsan.py`) and the test runs
  against them: system libraries only, never a first-party frame.

`tools/house_policy_check/`
: A Clang LibTooling checker for the full C++ subset, run over a build's
  compilation database and writing a JSON ledger; it is not linked into any
  product. Build it into `.build/house-policy-check/` against a current LLVM,
  configure the main build with `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`, then run
  the wrapper. Inventory mode records findings without failing; set
  `GUI_FORMS_HOUSE_POLICY_MODE=closure` to fail on any violation. Optional
  arguments write pointer-arrow and `auto` rewrite plans (applied with
  `apply_pointer_rewrites.py` and `apply_auto_type_rewrites.py`), select a
  `native` or `mingw` database, and widen the scope from `production`
  (`src/`) to `first-party`. The wrapper uses Homebrew LLVM and the Xcode SDK,
  so it runs on macOS.
  `tools/house_policy_check/run_inventory.sh "$PWD/build" ledger.json`

## The C ABI and other generated sources

Each writes a committed file, or one the build generates, and has a check
mode. The `house-style` CI job checks `abi_bindings.py`,
`abi_class_tables.py`, `drawing_bridge.py`, `export_annotations.py`,
`control_schema.py`, `stock_anatomies.py`, `paint_census.py` and
`host_trig_check.py`, so a stale file fails it; gui_forms_tests runs the ABI
audit and the stock icon oracle. Run the generator and commit its output
with the change that needs it.

`tools/abi_audit.py`
: Records and audits the C ABI (`include/gui_forms/c/gf_abi.h`). `extract`
  writes or checks the manifest under `manifests/abi/`, `check` applies the
  ABI rules and the recorded baselines (`--mode blocking` fails on any
  break), `probe` writes or checks the layout probe, `exports` checks a built
  library's exports and `coverage` requires every slot to be called. It
  parses with clang, so pass `--clang` with LLVM 22.1.8. gui_forms_tests
  runs the blocking check (`gui_forms_abi_audit`).
  `python3 -B tools/abi_audit.py check --clang /path/to/clang --mode blocking`

`tools/abi_bindings.py`
: Generates the C# interop (`csharp`) and the C++ wrappers (`cpp`) from the
  audited manifest.
  `python3 -B tools/abi_bindings.py csharp --check`

`tools/abi_class_tables.py`
: Generates the C ABI's class tables (`gf_abi_classes.h`, the C++ bridges,
  the C# hook classes, the conformance part and their ledger
  `manifests/abi/class_tables.json`), through which C and C# code overrides
  a control's `on_*` hooks, from the member manifest's `raiser` fields and
  the public headers, and checks that the ledger only grows: no entry,
  segment or class id is lost, reordered or renumbered.
  `python3 -B tools/abi_class_tables.py --check`

`tools/abi_event_catalog.py`
: Generates the C ABI's event catalog from the interaction declarations.
  `python3 -B tools/abi_event_catalog.py --check`

`tools/drawing_bridge.py`
: Generates the System.Drawing facade's native bridge
  (`generated/facade-v1/System.Drawing.Common/DrawingBridge.g.cs`) from its
  template, `tools/drawing_bridge/DrawingBridge.cs.in`. Both imports load the C ABI library,
  `gui_forms_abi<GF_ABI_MAJOR>`, which holds the drawing ABI and its raster
  service. Edit the template, not the generated file.
  `python3 -B tools/drawing_bridge.py --check`

`tools/module_exports.py`
: Writes the `gui_forms` C++20 module's interface unit,
  `modules/gui_forms.cppm`: the consumer headers in its global module
  fragment and every exportable namespace-scope name of the consumer
  surface, internals and internal-linkage entities left out.
  `python3 -B tools/module_exports.py check --root .`

`tools/consumer_shield.py`
: Writes the consumer-macro shields for consumers who cannot
  `import gui_forms;`: the C shield (`gf_c_shield_begin.h`,
  `gf_c_shield_end.h`, checked in) around the C ABI headers, and the full
  shield over every header, generated at build time
  (`cmake/ConsumerShield.cmake`). `tools/consumer_macros.py` decides which
  identifiers a consumer may define.
  `python3 -B tools/consumer_shield.py c --root . --check`

`tools/export_annotations.py`
: Checks that every public declaration carries its library's export macro
  (`check`), adds missing ones (`apply`) and writes the export lists under
  `cmake/exports/` (`exports`).
  `python3 -B tools/export_annotations.py check`

`tools/property_codemod.py`
: Generates and checks the property families' code from
  `tools/property_families/*.json` (`generate`, `rewrite`, `check`,
  `selftest`).
  `python3 -B tools/property_codemod.py check`

`tools/control_schema.py`, `tools/stock_anatomies.py`, `tools/stock_specimens.py`
: Check and render the control schema (`manifests/control-schema.json`,
  written from a laid-out Gallery), and project it into the stock anatomy
  table the core compiles and the stock specimen catalog.
  `python3 tools/control_schema.py check`
  `python3 -B tools/stock_anatomies.py --check`

`tools/dither_tables.py`
: Writes the engine's blue-noise dither table for gradient dithering.
  `python3 -B tools/dither_tables.py --check`

`tools/paint_census.py`
: Counts control code that paints without the theme engine; the count in
  `manifests/paint_census.json` may only fall.
  `python3 -B tools/paint_census.py check`

`tools/host_trig_check.py`
: Refuses the host's `sin`, `cos`, `tan`, `atan2` and `hypot` (and their C
  forms) in `src/core`, `src/controls` and `src/render`, which call the
  deterministic functions of STXlib's `stxlib/math.hpp` instead; the allowance in
  `manifests/host_trig_allowance.json` may only shrink.
  `python3 -B tools/host_trig_check.py check`

## Source checkers

The STXC checks ([STXC rules](../user/reliability-stxc.md)). The
`house-style` job runs each that needs no build, with its unit tests.

`tools/check_platform_headers.py`
: Refuses an operating-system, window-system or platform-framework header
  (`windows.h`, `unistd.h`, `pthread.h`, X11, AppKit and the rest) anywhere
  in `include/` and `src/` outside `src/surface/<platform>/`; the rest of
  the library reaches the system through STXlib. The allowance in
  `manifests/platform_header_allowance.json` may only shrink.
  `python3 -B tools/check_platform_headers.py check`

`tools/check_layers.py`
: The layering gate (STXC R5): refuses a reference that points up the layer
  table in `manifests/layers.toml` (the library layers, then the seven core
  areas presentation, theme, display, dispatcher, control, surface_root and
  window), apart from its named exceptions ([Layer order](../user/layer-order.md)). It counts `#include`
  edges and type names, attributed through namespaces, from the source tree
  alone. The baseline, `manifests/layers_baseline.json`, may only shrink;
  `record --accept-rise "<reason>"` records a rise, and `report` also lists
  the unranked core areas' mutual references.
  `python3 -B tools/check_layers.py check`

`tools/check_casts.py`
: The cast zone gate (STXC G1): refuses a raw `reinterpret_cast`, C-style
  pointer cast or pointer-to-integer cast outside STXlib's cast helpers
  (`stxlib/casts.hpp`: `byte_view`, `address_value`, `storage_as`,
  `first_member_of`, the erased function handle), the host surface and the
  allocator zone, all named in `tools/cast_zones.toml`, whose allowance may
  only shrink. STXlib runs the same script on its own tree.
  `python3 -B tools/check_casts.py check`

`tools/cast_smells.py`
: The cast smell triggers (STXC S1-S5): lifetime, alignment,
  representation, provenance and caller-supplied layout. A smell is a cast a
  person looks at once; the verdict goes in `tools/cast_smells_baseline.txt`,
  and only a smell missing from it fails. `baseline` rewrites the file,
  keeping the verdicts of entries still found.
  `python3 -B tools/cast_smells.py check`

The plugin's cast pass (`tools/localizable_plugin/cast_pass.hpp`, STXC G3)
runs inside every toolkit compile while the plugin is usable
(`GUI_FORMS_CAST_CHECK`, on by default): a cast that reads `char16_t`,
`char8_t`, `char32_t` or `wchar_t` objects as another type in place, or
removes `const` and writes through the result at once, fails the compile.

`tools/check_wait_rules.py`
: The wait rule (STXC-CONC-W): every blocking wait can be ended by the code
  that started it; lifetimes are structured (stop, then join); no
  thread waits on its own waker; no raw blocking I/O call outside STXlib's
  I/O layer backends (a Loop's streams, or a BlockingEdge for an inherited
  synchronous handle). It finds the primitives that block with no stop
  from the code that started them (synchronous `ReadFile`/`WriteFile`, `INFINITE` waits,
  `GetOverlappedResult(..., TRUE)`, `FlushFileBuffers`, `ConnectNamedPipe`
  without `OVERLAPPED`, POSIX `read`/`write`/`recv`/`send`/`accept`/`connect`,
  `waitpid` without `WNOHANG`, pthread joins and waits, dispatch waits for
  ever, `dispatch_sync`, `waitUntilDone:YES`, `CFRunLoopRun`, `XNextEvent`,
  `SendMessage`, `getaddrinfo`, host modal loops, Xlib round trips,
  `WaitForVBlank`, and every `join()`) and fails on each one not registered,
  in its source with `// stxc-wait: <class> <reason>` or in
  `manifests/wait_baseline.txt`, which may only shrink.
  `python3 -B tools/check_wait_rules.py --baseline manifests/wait_baseline.txt --exclude 'src/abi/conformance/*' --exclude '*_fixture.inc' src tools`

`tools/check_abi_handles.py`
: The ABI handle gate: every handle the stable C ABI hands a client is a
  generation-checked identity, so a stale or forged handle is refused instead
  of reaching freed memory.
  Every `void*` in `include/gui_forms/c/*.h` is classified (a client's
  pointer, a caller's buffer, or a token the library issues); no handle
  typedef is a pointer; every function in `src/abi` taking an issued token
  looks it up with the token table's `live_entry`, directly or through a
  function that does; and no issued token is cast to a pointer.
  `python3 -B tools/check_abi_handles.py`

`tools/check_iteration_appends.py`
: The iteration-append gate: no member list is changed while a loop holds
  an iterator into it. It finds range-for and iterator loops over a member
  (`name_`) whose body changes it, directly or through the class's own
  non-const methods, transitively. A loop by position that
  re-reads the size and copies the element is the form for a list that
  grows while it is walked. `manifests/iteration_append_baseline.txt`
  holds the known safe sites, with reasons, and only shrinks.
  `python3 -B tools/check_iteration_appends.py --baseline manifests/iteration_append_baseline.txt src`

`tools/check_globals.py`
: The globals gate (STXC F4): every mutable global or static local is
  atomic, a lock, `thread_local` and trivially destructible, a
  `ProcessStatic`, `GUARDED_BY` a lock, or written only before threads start.
  The allowance `tools/globals_allowance.txt` only shrinks.
  `python3 -I tools/check_globals.py --root . --allowance tools/globals_allowance.txt src include`

`tools/check_stxc_smells.py`
: The STXC smell triggers: recursion bounds (E1), floating-point equality
  (E2), a `new` not handed to an owner (E3), implicit one-argument
  constructors (E5) and `dynamic_cast` (E6). Each finding is in its
  baseline under `tools/stxc_smells/` with a verdict, or fails;
  `--write-baseline` adds new findings as TODO, which still fails.
  `python3 -B tools/check_stxc_smells.py`

`tools/check_value_conversions.py`, `tools/check_property_ranges.py`
: Property values convert through `type()` and `as_type(...)`; a kind-level
  conversion outside the binding core needs its verdict in
  `tools/value_conversion_verdicts.txt` (STXC H1). Every numeric or index
  property declares its range (STXC H2).
  `python3 -B tools/check_value_conversions.py`
  `python3 -B tools/check_property_ranges.py`

`tools/check_call_outs.py`
: Application code runs only through the call-out primitive
  (`include/gui_forms/event/call_out/call_out.hpp`); an overridable `Control`
  handler is never called directly; a tail form sits in tail position. No
  baseline: every raw site fails.
  `python3 -B tools/check_call_outs.py`

`tools/check_theme_asks.py`
: Code under `src/controls/` and `src/core/control/` reads its look through
  `gui_forms::product`, never `effective_theme()`; the allowance
  `manifests/theme_ask_allowance.json` only shrinks.
  `python3 -B tools/check_theme_asks.py check`

`tools/check_exception_edges.py`
: The exception gates: `catch-all` (STXC E4) and `handlers` (G-EXC-2) read
  source, `graph` (G-EXC-1) reads the facts `tools/exception_graph/run.sh`
  writes from a configured Linux tree; the edges are declared in
  `tools/exception_edges.toml`. `.github/workflows/exception-graph.yml` runs
  `graph`.
  `python3 -B tools/check_exception_edges.py catch-all src`

`tools/check_cert_tidy.py`, `tools/check_analyzer.py`, `tools/stxc_passes/`
: The source gates over a built tree's compilation database: clang-tidy's
  `cert-err33-c`, `cert-err58-cpp` and `bugprone-exception-escape`; the
  path-sensitive analyzer against `tools/analyzer_baseline.txt` (STXC F6);
  and the STXC passes, whose baselines in `tools/stxc_passes/baselines/`
  only shrink ({src}`tools/stxc_passes/README.md`). CI runs them in shards
  through `ci_build.py --gates-only` and judges them with
  `tools/collect_source_gates.py`.
  `python3 -B tools/ci_build.py --gates-only --gate tidy`
  `python3 -B tools/stxc_passes/stxc_passes.py check --build <build>`

`tools/opt_lint/opt_lint.py`
: The optimization lint over a macOS arm64 build's objects: spills in
  call-free innermost loops, constant reloads across an aliasing store, and
  unwind code in `noexcept` functions, against the reviewed baseline
  `tools/opt_lint/baseline.txt` ({src}`tools/opt_lint/README.md`).
  `python3 -B tools/opt_lint/opt_lint.py run --build <build> --out <dir> --scope library`

`tools/check_state_agreement.py`
: Lists candidates where two facts that must agree are kept in step only
  by statement order. A report: it exits 0 unless `--strict` is given.
  `python3 -B tools/check_state_agreement.py src`

`code_integrity_checker/check.py`
: Lists references and storage shapes the source does not make evidently
  safe; with `--gate` it fails on a candidate that no recognized guard
  protects and no decision in `code_integrity_checker/reviews.json` covers,
  and on a stale decision (`.github/workflows/code-integrity.yml`).
  `python3 -B code_integrity_checker/check.py include src --gate`

`tools/warning_baseline.py`
: Counts the distinct warning sites per directory in a build's compiler
  output and compares them with `tools/warning_baseline.json`, per host.
  `python3 -B tools/warning_baseline.py check --log build.log --host macos`

## Migrations

`tools/flatten_control_headers.py`
: `check` fails on an include of a control header outside
  `include/gui_forms/controls/<name>.hpp`; `tools/control_header_moves.json`
  maps the old paths for consumers.
  `python3 -B tools/flatten_control_headers.py check`

`tools/migrate_right_to_left.py`
: Rewrites the `layout_direction` spelling to `right_to_left`.
  `python3 -B tools/migrate_right_to_left.py --write src/`

`tools/restructure/r1_move.py`
: Moves the presenting half of the window folders to
  `src/core/surface_root/` and `src/core/presentation/` (public headers to
  `include/gui_forms/presentation/` and `include/gui_forms/surface_root/`)
  and rewrites includes, CMake source lists and path-keyed baselines, here
  and in a consumer's tree. No forwarding headers exist at the old public
  paths, so a consumer runs it over its own sources. A second `apply`
  changes nothing; its tests are `tools/restructure/test_r1_move.py`.
  `python3 -B tools/restructure/r1_move.py --dry-run`

`tools/relocate_colours.py`
: Moves colors written in form documents into a theme sheet.
  `python3 -B tools/relocate_colours.py --sheet themes/app/app.theme.css --no-dark forms/main.form`

## Build, install and packaging

`tools/ci_build.py`
: Builds the toolkit exactly as the native CI job does: builds or reuses
  the stx package (the CPU renderer, the stx libraries and STXlib),
  configures with `cmake/llvm22.cmake` for the test cache, builds the whole
  tree, installs into a scratch SDK, checks its notices (and on Windows its
  DLLs' imports), and builds and runs `examples/reference/` against it. It
  runs no test of the library: `--test-cache <dir>` packs the test cache
  that gui_forms_tests builds against. It expects the checkout in a
  directory named `gui_forms` and writes to `.build/native-<host>-<arch>/`
  in the workspace that holds it. `--gallery` also builds the programs;
  `--sanitize` builds the sanitizer tree and packs the sanitize test cache
  ([Contributing](contributing.md)); `--install-only` stops after the SDK
  checks.
  `python3 tools/ci_build.py --jobs 4 --test-cache ../caches`

`tools/test_cache.py`
: Packs a configured tree's test cache (`pack`): one archive per commit,
  platform and kind (`gui_forms_test_cache-<platform>[-<kind>].tar.gz`,
  with its `.sha256`) holding the installed SDK, the sources the tests read
  and every target's built file, loaded in gui_forms_tests as imported
  targets of the same names. `publish` uploads an archive to the
  `test-cache-<commit>` pre-release. `ci_build.py --test-cache` calls
  `pack`; the programs job packs the `programs` kind itself.
  `python3 -B tools/test_cache.py pack --build-dir <tree> --platform macos-arm64 --kind normal --output ../caches`

`tools/tests_checkout.py`
: Finds the gui_forms_tests checkout for the tools that write or read a
  file of the tests: a tool's `--tests-root`, else `GUI_FORMS_TESTS_ROOT`,
  else a `gui_forms_tests` checkout beside this one. Without one, those
  tools leave the tests' files alone and say so.

`tools/abi_tsan.py`
: Builds the ThreadSanitizer tree for the C ABI's thread promises and the
  event stack; see [ThreadSanitizer](../building/sanitized-builds.md#threadsanitizer).
  `python3 -B tools/abi_tsan.py --jobs 4`

`tools/build_sdk.py`, `tools/package_sdk.py`
: The source SDK. `package_sdk.py` archives a release's tree with the stx
  checkout `stx.lock` names as `gui-forms-sdk-<version>-source.tar.gz`;
  `build_sdk.py` builds and installs GUI.Forms from that archive (or this
  tree) for one target, with `--features all` adding the optional
  components.
  `python3 tools/build_sdk.py --target macos-arm64 --prefix /path/to/sdk`

`tools/verify_install.py`
: Builds an independent consumer against an installed SDK prefix and checks
  that requests for missing CMake components fail. `--native` exercises the
  `Application` component, `--relocate` copies the SDK to a new prefix first,
  and `--toolchain` and `--runner` build the consumer with another CMake
  toolchain and run its tests through an emulator. `--feature-components`
  (with `--native`) also builds and runs gui_forms_tests'
  `tests/installed_feature_consumer/` against a `build_sdk.py --features all`
  prefix, through the `TextMasks` and `AudioLoopTransport` components.
  Without it, those two must be rejected. `--sdk-consumer` (with `--native`)
  builds and runs gui_forms_tests' `tests/sdk_consumer/`, which links every
  public component from the prefix's archives (the
  controls, a composite, an application font family, the drawing raster
  seam, `TextMasks` and the C ABI with `gd_get_api_v0`);
  `--sdk-consumer-text-masks OFF` and `--sdk-consumer-c-abi OFF` describe a
  prefix without those components.
  `python3 tools/verify_install.py /path/to/prefix --native`

`tools/sdk_consumer_link.py`
: The SDK-consumer link test, gui_forms_tests' `gui_forms_sdk_consumer_link`:
  installs a build tree into a temporary prefix and builds gui_forms_tests'
  `tests/sdk_consumer/` against that prefix alone, configured as the tree
  was. A symbol the installed archives lack fails the link; a separate
  program links `GUIForms::TextMasks` alone, so an empty interface fails
  too. CI's tree builds the text masks for it
  (`GUI_FORMS_BUILD_TEXT_MASKS=ON`, as `build_sdk.py --features all`); in a
  tree without them, or without the C ABI library, it says what it could not
  check and is reported skipped, not passed. With `--configured TREE` it
  builds only the consumer's directory of a tree configured already
  (gui_forms_tests' `tests/installed_consumers`, which one fixture configures
  for the three installed-consumer tests) and runs its tests.
  `python3 tools/sdk_consumer_link.py --build-dir build --scratch build/sdk-consumer-link -- -GNinja`

`tools/package_notices.py`
: The notice and runtime rules this tree's packaging shares:
  `copy_notices` copies `packaging/licenses.json`'s notices for a platform
  (`package_abi_library.py`), and `ci_build.py` checks the installed SDK's
  notices and Windows imports against its rules.

gui_forms_devkit's `programs/tools/package_programs.py`
: Packages the programs listed in its `programs/packaging/programs.json` from a build
  directory: an `.app` zip and `pkg` installer on macOS, a zip and NSIS
  installer on Windows, a `tar.gz` and Debian package on Linux, plus
  `SHA256SUMS.txt` and a `packages-<platform>.json` receipt. A program's
  `launch_arguments` go on the Windows Start menu shortcut and the Linux
  launcher (Explore starts with `--product-only`). `--dry-run` prints the
  plan; `--no-installer` writes archives only.
  `python3 programs/tools/package_programs.py --build-dir build --version <version> --out dist`

`tools/build_macos_runtimes.py`
: Builds the pinned LLVM runtimes (libc++ and its dependencies) with a
  macOS 14 arm64 minimum; the result is the prefix `GUI_FORMS_LLVM_RUNTIME`
  names. `tools/audit_macos_minimum.py PATH...` rejects Mach-O images outside
  that arm64 / macOS 14 contract.
  `python3 tools/build_macos_runtimes.py --work .build/runtimes-work --prefix .build/llvm-runtime`

`tools/prove_compiler_cache.py`
: Builds a clean source snapshot cold through a fresh compiler cache, then a
  relocated copy through the same cache, writes both timings and cache
  statistics to `receipt.json` in the scratch directory and fails if reuse
  changes the binary. Only copies under the scratch directory are edited.
  `python3 tools/prove_compiler_cache.py --source . --scratch .build/cache-proof --jobs 4`

`tools/measure_cache_bootstrap.sh`
: Measures what the compiler caches give a newcomer and an app on macOS or
  Linux, one scenario per run, each in its own workspace under a scratch
  directory: the real bootstrap then the smoke build, a cold build, a build
  seeded from another workspace's cache (another path or a newer revision),
  Pocket Reference compiling GUI.Forms in its tree, and Pocket Reference
  linking the packed SDK. Prints one line per scenario (exit status, seconds,
  cache hits and misses) and keeps the logs; the header lists a full batch.
  `sh tools/measure_cache_bootstrap.sh <scratch> cold stable <commit>`

`tools/cache_blast_radius.py`
: Names the changed inputs that make a newer workspace's objects miss an older
  workspace's cache, from Ninja's recorded dependencies: the objects affected,
  the origins of the inputs and the inputs read by the most objects.
  `python3 tools/cache_blast_radius.py <old workspace> <new workspace>`

## Windows and Wine

`tools/windows_toolchain.py`
: Restores the Windows tools template_harness pins in
  `harness/windows_toolchain.json` for the host's architecture: LLVM's own
  `clang+llvm-22.1.8-<arch>-pc-windows-msvc` archive (clang, lld, the LLVM
  tools and clang's resource headers), CMake, Ninja and ccache, each checked
  by size and sha256, and puts them on `PATH`. The steps around them run on
  the runner's Git Bash.
  `python tools/windows_toolchain.py restore`

`tools/own_runtime.py`
: Builds the Windows own runtime that `cmake/llvm22-windows-msvc.cmake` with
  `GUI_FORMS_MSVC_RUNTIME=OWN` links. It fetches STXlib at the commit stx
  pins and the LLVM 22.1.8 source (sha256-pinned), then builds static libc++
  (`_LIBCPP_NO_VCRUNTIME`) with STXlib's `tools/windows_libcxx/build_libcxx.sh`
  and STXlib's `src/hosted/windows/own_runtime` project. A stamp skips a
  build whose inputs match; on macOS it cross builds. `evidence` proves a
  built tree used only that runtime: its `#include` search list, its link
  maps and its DLLs' imports.
  `python tools/own_runtime.py build --out .ci/own-runtime --github-env`;
  `python tools/own_runtime.py evidence --build <tree> --dlls <tree>`

`tools/mcp_client.py`
: A small MCP client over a program's standard input and output: it starts a
  GUI.Forms program with `--mcp-fcfs`, sends `initialize` and calls the
  automation's tools (`snapshot`, `act`, `pointer`, `keyboard`, `capture`,
  ...). gui_forms_tests' contention fuzzer drives programs with it. `close` sends a hard
  `disconnect` before it closes the program's input, which alone ends only
  the stdio session. A program can also run a script
  of the same calls by itself: `--mcp-script <file.jsonl>`.

`tools/check_mcp_launch.py`
: Starts each program it is given with `--mcp-fcfs` and checks that it answers
  `initialize` and `tools/list`, then exits after a hard `disconnect`. One line per
  program; exit status 1 when any fails. gui_forms_devkit's package smoke runs
  it on every packaged program, and `examples/reference` on `collection_gallery`.
  It needs a window server (`xvfb-run` on Linux CI).
  `python3 tools/check_mcp_launch.py "<build>/GUI.Forms Gallery.app/Contents/MacOS/GUI.Forms Gallery"`

`tools/run_windows_wine_smoke.sh`, `tools/run_windows_gallery_text_smoke.sh`, `tools/run_windows_gallery_services_smoke.sh`
: Run a Windows build of the gallery under Wine with an automation script and assert
  on the structured log; see [Windows builds from a Mac and under Wine](../building/windows-builds.md#from-a-mac-and-under-wine).
  They need `wine` (`WINE_BINARY`, default `/opt/homebrew/bin/wine`) and
  `rg`. The plain and text smokes accept `GUI_FORMS_EVIDENCE_DIR` to redirect
  their logs and captures.
  `tools/run_windows_wine_smoke.sh build-windows-x64`

## Measurement, data and test machines

`tools/code_statistics.py`
: Counts the C++ and C at HEAD of this repository and of the checkouts named
  after it (stx, STXlib): files, lines (blank, comment, code), characters
  and bytes, by component, language and provenance, and the first-party
  C++ headline figure, from the git trees with no build. `--markdown` and `--json` write the other forms;
  `.github/workflows/code-statistics.yml` runs it on `main`
  ([code statistics](../user/code-statistics.md)).
  `python3 -B tools/code_statistics.py ../stx ../stxlib`

`tools/one_display/one_display.py`
: Draws the code map: a treemap of every code file of GUI.Forms, stx and
  STXlib sized by line count, with the include graph traced on hover, as one
  script that makes no network request (`widget.js` beside it holds the
  drawing code). `--docs docs` writes the script into the site and the
  [code map statistics](code-map-statistics.md) page; `--output DIRECTORY`
  writes a standalone page and an embeddable script; `--exhibit FILE`
  writes the counts beside those of a `--baseline` summary, as Markdown for
  release notes; `--locked` reads stx and STXlib at the
  commits the lock files pin ([code map](code-map.md)).
  `python3 -B tools/one_display/one_display.py --docs docs --locked gui_forms=. stx=../stx stxlib=../stxlib`

`tools/integrity_counts.py`
: Counts the findings in a set of review records, by source and severity,
  each traced to its finding IDs and commits; `--markdown` and `--json`
  write the other forms. The records live outside the repository, so every
  path is an argument.
  `python3 -B tools/integrity_counts.py --audit <audit folder> --queue <queue> --repo gui_forms=.@HEAD --repo stx=../stx@<pin>`

`tools/factory_bundle_sizes.py`
: Prints the factory bundle's sizes and character coverage for
  [Factory bundle](../user/factory-bundle.md): the faces the font pack
  embeds, its groups, each face's bytes and covered characters (it needs
  fontTools), and the installed license files. `--pack` also reads a built
  pack's coded group sizes.
  `python3 -B tools/factory_bundle_sizes.py --pack <build>/generated/bundled_fonts/bundled_fonts.fpk`

`tools/unicode/generate_grapheme_tables.py`
: Regenerates the Unicode 17.0.0 grapheme-break tables
  (`src/core/text/unicode/unicode_grapheme_data.hpp`) and the conformance
  cases, which belong to gui_forms_tests
  (`tests/unicode_grapheme_break_cases.hpp` in its checkout), from the
  downloaded Unicode data files, whose hashes it checks.
  `python3 tools/unicode/generate_grapheme_tables.py --grapheme GraphemeBreakProperty.txt --derived DerivedCoreProperties.txt --emoji emoji-data.txt --test GraphemeBreakTest.txt --tables-output src/core/text/unicode/unicode_grapheme_data.hpp --tests-output ../gui_forms_tests/tests/unicode_grapheme_break_cases.hpp`

`tools/profile_cache.py`
: The toolkit half of the Linux hot-path profile: builds GUI.Forms at
  Release with frame pointers and line tables (shipped arithmetic, no
  link-time optimization) in `.build/native-<platform>/gui-forms-profile`,
  packs it as a `profile` test cache, and runs gui_forms_tests'
  `tools/profile_hot_paths.py`, which builds the recorded workloads against
  it, samples them under `perf record` and lists every function's share of
  the samples. The workloads, the profiler and its weekly workflow
  (`profile-linux.yml`) are in gui_forms_tests.
  `python3 -B tools/profile_cache.py --tests-checkout ../gui_forms_tests --jobs 4`

`tools/linux_vm/`
: A Lima definition for an Alpine aarch64 (musl) guest with Clang 22 and
  libc++ 22 (with LLVM's unwinder and compiler-rt), Xvfb and Weston, for building and graphically testing the Linux host. It covers
  aarch64 musl only; CI's Ubuntu jobs cover glibc and x86-64.
  `limactl create --name=gui-forms-linux tools/linux_vm/gui-forms-linux.yaml`

Unit tests for the scripts
: `tools/test_*.py` cover the scripts above; the `house-style` job runs each
  file on its own.
  `python3 -B -m unittest discover -s tools -p test_control_registry.py`

## CI plumbing

These run inside the workflows and are rarely run by hand:
`ci_reuse.py` and `ci_promote.py` reuse or promote validation of an identical
tree; `ci_tree_receipt.py` lets the docs job carry an earlier run of the
same tree; `readthedocs_build.py` asks Read the Docs to build the site once
CI has passed (`.github/workflows/docs-publish.yml`); `compiler_identity.py`, `cache_manifest.py`, `publish_cache.py` and
`prune_cache_releases.py` describe, publish and prune the compiler-cache
pre-releases; `macos_runtime_manifest.py` and `prove_macos_runtime_restore.py`
check the published macOS runtime payload; `publication_version.py` and
`publish_tested_release.py` select a version and publish the tested source SDK.
