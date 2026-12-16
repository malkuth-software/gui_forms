# Generate documentation and declarations

Refresh the reference, control registry and ABI declarations after a public API change. Run commands from the repository root. See [Repository tools](tools.md) for the shared harness.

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

`tools/api_reference.py`
: Extracts the exact declaration inventory `docs/reference/inventory.json`
  with `clang -ast-dump=json` and validates the reviewed contracts in
  `docs/reference/contracts/`. Without options it rewrites the inventory;
  `--check` fails on a stale inventory or an invalid contract. The dump
  depends on the compiler build. The headers compile with the build's own
  compiler and flags (`--build`): one unit's command from the tree's
  `compile_commands.json` (a gui_forms_core unit in a GUI.Forms tree, the
  first unit that includes the public headers in a gui_forms_tests tree;
  `--unit` names another), with its source, outputs, dependency files,
  precompiled header and `-Werror` dropped and this checkout's `include/`
  first. Nothing is guessed: no include path, sysroot or standard library
  of the script's own. Both trees write the database by default; `--clang`
  swaps only the compiler. The gui_forms_tests target `gui_forms_api_reference`
  runs the same command on its own tree.
  `python3 tools/api_reference.py --check --build /path/to/build`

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
  parses with clang, so pass `--clang` with LLVM 23.1.7. gui_forms_tests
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
