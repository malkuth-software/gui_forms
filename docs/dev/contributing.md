# Contributing

GUI.Forms accepts contributions through pull requests on GitHub. Before you
open one, read this page: it states the boundaries the build enforces, the
house style and how a change is tested. Review asks for the boundary and the
test first and the feature second; a change that adds a dependency or a
platform assumption crosses a boundary below.

## Boundaries that are not negotiable

- C++20. Objective-C++ only in the macOS host (`src/surface/macos/`); the
  macOS program entry points are gui_forms_devkit's. AppKit only under
  `src/surface/macos/`. Win32, COM, WIC, MSAA and UIA only under
  `src/surface/windows/`. X11 and Wayland only under `src/surface/linux/`.
  The rest of `src/host/` is platform-neutral host logic.
- No .NET, Java, browser engine or Godot dependency in the native runtime.
- No GPU: nothing compiles, links, probes or exposes Ganesh, Graphite, GL,
  Vulkan, Metal, Direct3D, Dawn or WebGPU. The one exception is the browser
  host (`src/surface/web/`), which puts the finished CPU-drawn picture on the
  page with WebGL2 and renders nothing with it.
- Skia only through the private CPU adapter in `src/render/skia/`; no Skia
  type in a public header, control API, DML, C ABI or renderer-neutral test.
- PNG (`stx_png`) is the only image codec, behind `src/core/image/`. There are no
  third-party text dependencies: font reading, shaping, hinting, bidi, line
  breaking, script runs and Markdown are STXlib's.
- The core is retained. No immediate-mode control API, no perpetual redraw.
- Instrumentation can be queried as structured counters and snapshots, not
  only read as log text.
- The portable core and host protocol encode no AppKit, Win32, Wayland or X11
  assumption. Platform differences are reported as host capabilities.
- Interface text draws only the bundled fonts, so it is identical on every
  host, and programs cannot register fonts with the interface engine. Do
  not add host font lookups or a font
  registration API for interface text; the GUI.Drawing C API's family
  lookup described in [Text engine](../user/text-engine) serves a program's
  own drawing and is the one existing exception.

The boundary checks ([Boundaries the build enforces](architecture.md#boundaries-the-build-enforces))
run in [gui_forms_tests](https://github.com/malkuth-software/gui_forms_tests)
against the test cache, so a violation fails before review.

## Code style

The project follows the house style, [`HOUSE_STYLE.md`](https://github.com/malkuth-software/notes/blob/main/HOUSE_STYLE.md), which can be
summarized as: spell the type, name the behavior, write in execution order.
In practice:

- Explicit types at declarations; no `auto`. Distinguish types whose
  confusion causes bugs (byte offsets vs. character positions, identities vs.
  indices) with wrapper types.
- Named functions, methods and functors instead of lambdas and anonymous
  callbacks. Retained state has named fields.
- One recognizable operation per expression; calculate, then return.
- Initialize every variable. Group related data in records; use enums for
  alternatives.
- Validate shape, extent and capacity before a kernel, not per element. Keep
  allocation, logging and callbacks out of per-element loops.
- Explicit ownership and explicit session shutdown; declare context before
  the worker that borrows it.

The `house-style` CI job in `.github/workflows/native.yml` runs the
repository's checkers over every first-party directory and fails on any
finding; the standard-surface census reports and never fails. Before you
commit, `python3 tools/preflight.py` runs the ones that apply to the files you
touched. Before you push, `python3 tools/preflight.py --all` runs these:

```sh
python3 -B tools/check_house_style.py include src lab demo examples tools fuzz
python3 -B tools/check_lifetime_rules.py include src lab demo examples tools
python3 -B tools/export_annotations.py check
python3 -B tools/control_registry.py members --check
python3 -B tools/abi_class_tables.py --check
python3 -I tools/check_std_rules.py --config tools/std_rules.toml
python3 -I tools/std_surface_census.py check
python3 -B tools/check_stxc_smells.py
python3 -B tools/check_example_placement.py docs examples demo/pages
```

[Repository tools](tools.md) describes each checker, the job's other
checkers among them. The checkers decide spelling and the rules they name; ownership, lifetimes
and initialization are judged in review against the full house style.

## Sanitizers

Before pushing C++, run the tests your change touches against the
sanitized tree, and the whole suite before a pull request that changes host
or threading code. [Sanitized builds](../building/sanitized-builds.md) gives
the commands, the suppressions and the CI jobs.

## Tests and evidence

Every behavioral change ships with a test. The tests live in
[gui_forms_tests](https://github.com/malkuth-software/gui_forms_tests), so a
change here and its test land as a pair
([Tests](../building/index.md#tests)). Core and control
behavior is tested renderer-free against the headless host; painting
against the identity and raster tests; host behavior on the platform of
that host.
A visual claim ("looks right") is not evidence; a counter, a trace or a hash
is.

Performance claims follow the same rule. Nothing is called fast or
lightweight without the workload and the measurement being recorded, and
negative results are kept. Measurements and experiment reports are kept in
the project's notes repository; see [Evidence](evidence).

## Documentation

User documentation is this Sphinx site under `docs/`, built with
`sphinx-build -W`; see `docs/README.md` for how to build it locally. Write in
the present tense for a user of the library. Control pages are generated
from `manifests/controls.json` and the headers; add a control there, not in
the generated files. The rules set by architecture decision records are
listed under [Design decisions](decisions).

A form shown in a ```` ```xml ```` block must load: gui_forms_tests'
form_overflow_tests loads every such block that declares the form namespace,
at three text scales and in both directions. An example that shows a
refusal is fenced ```` ```xml refused ````, and the diagnostics the text
after it names (`error: E8xx`, up to the next example or heading) must be
among those the form gives. A form that needs a composite the page compiles
with `--composite` is fenced ```` ```xml composite ```` and is not loaded.

## Workflow

1. Fork and branch from `main`.
2. Build on at least one platform with `tools/ci_build.py --test-cache <dir>`,
   then run gui_forms_tests against that cache
   ([Build from source](../building/index.md#tests)). CI builds macOS arm64,
   Linux x64, Linux arm64 and Windows x64 on every change, Windows arm64 on
   a push to `main`, and FreeBSD arm64 and x86_64 when the FreeBSD test
   hosts are on ([GUI.Forms toolchain and cross builds](../building/compile-anywhere.md)).
3. Keep unrelated working-tree changes out of the commit. Preserve user files.
4. Describe in the pull request what changed, which tests cover it, and the
   exact commands and environment you used for any measurement.

## License

GUI.Forms is MIT licensed. Bundled fonts carry their own licenses in
`assets/fonts/`; third-party sources live in the stx repository (pinned in
`stx.lock`), keep their licenses there, and are installed under
`share/licenses/`. A contribution is accepted under the
project license.
