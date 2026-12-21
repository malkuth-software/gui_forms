# Check source and ABI compatibility

Check a change against the house style and source rules. Compare the ABI before you accept a change to a public declaration. Run commands from the repository root. See [Repository tools](tools.md) for the shared harness.

For the ABI comparison, see [ABI tools](tools-generate.md#the-c-abi-and-other-generated-sources).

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
  units that the C and C++ changes from BASE can affect, and passes at once
  when there are none. A manual run (`workflow_dispatch`) and a change to the
  checker itself check the whole tree.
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

`tools/docs_slop_lint.py`
: Reports tentative and sparse documentation: hedges and excuses in prose
  ("it is true when", "in principle", "may", "currently", "not yet" outside a
  status table), a page that opens with a disclaimer, few words per heading,
  headings with one line under them, and a how-to page with no command or code.
  It reads every hand-written page under the docs directories it is given,
  skipping generated and excluded trees, and writes a findings list. It is a
  report, not a gate: a finding is a place to read the page whole, and no job
  runs it. `python3 -B tools/docs_slop_lint.py --out FINDINGS.md docs ../gui_forms_devkit/docs`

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
