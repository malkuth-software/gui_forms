# GUI.Forms implementation guardrails

This subtree is the independent GUI.Forms proving project. It may be built from
this directory without File Manager. The repository root may consume it; this
subtree may never include, link, inspect, or depend on sources outside
`gui_forms/`, except pinned third-party dependencies explicitly declared by its
own build.

## Code style (mandatory)

All first-party C++ and Objective-C++ in this repository follows the house
style. Its canonical text is `HOUSE_STYLE.md` on the `main` branch of
`malkuth-software/notes`
(https://github.com/malkuth-software/notes/blob/main/HOUSE_STYLE.md). Read it
in full before writing or changing code. One line per section, in its order
(most important first, the owner's 2026-10-27 ranking), so a skim still covers
all eleven:

1. **Memory use:** every datum has an owner and a lifetime; allocate before
   repeated processing and reuse; transfer ownership explicitly; raw
   addresses only at boundaries; name storage operations (fill, reserve,
   reset, clear, release) precisely; check size arithmetic; keep borrows
   valid through use (a function returning a borrow of an argument deletes
   its rvalue overload; declare a borrower after what it borrows); memory
   errors and undefined behaviour are defects in tests too, checked by
   sanitizer runs of the whole suite.
2. **Failure and foreign interfaces:** say what a failure leaves behind;
   validate before mutating; explicit results for expected alternatives and
   exceptions only at subsystem boundaries; switches and state machines keep
   a default that reaches one fallback; foreign interfaces state types,
   counts, ownership and errors, and take entry-point types from their
   declarations, never retyped by hand.
3. **Types and values:** spell types; separate confusable quantities (byte
   offsets and character positions, identities and indices) with wrapper
   types; one numeric precision per computation; named record fields, enums
   and explicit initialization; state array shape and capacity versus live
   length.
4. **Objects and authority:** parents own children and back links only
   observe; cross authority boundaries through named capabilities; define
   the fallback when an owner disappears (reject stale identities, stop
   revoked callbacks).
5. **Callbacks and execution:** named targets with explicit context; specify
   event order, reentrancy and revocation; complete a state change before
   notifying, and carry nothing taken from state across a call into
   application code; name asynchronous work, completion, cancellation and
   shutdown; one execution context per piece of mutable state.
6. **Procedures and data:** state inputs, outputs and permitted mutation;
   fill caller-supplied storage for bulk work; name intermediate forms; state
   overlap rules.
7. **Admitted abstractions:** standard algorithms with named predicates;
   templates for declared choices; virtual dispatch and type erasure only
   where runtime variation is required; no universal callable frameworks or
   speculative portability layers.
8. **Repeated kernels:** no decisions inside the loop: a per-element branch
   marks an unfinished formulation, so find the reformulation rather than
   evaluating both alternatives; break the local paradigm, then restore
   exactness with corrections outside the interior, proved against a kept
   reference; bookkeeping lives outside the loop; then layout, hoisting and
   stated numerical freedoms.
9. **Statements and expressions:** write in execution order; no lambdas or
   anonymous callbacks; one recognizable operation per expression; calculate,
   then return; break chains that hide types, state or allocation.
10. **Source layout and comments:** meaningful source boundaries with the
    main sequence easy to find; no accessors or wrappers that add no
    invariant; explain non-obvious dimensions, lifetimes and surprising
    operations; remove stale comments.
11. **C++ spelling:** no `auto`, trailing returns or structured bindings;
    `(*pointer).member` instead of `->`; no lambdas; hand-written comparisons
    (no `= default`); no coroutines or ranges pipelines.

Match the surrounding code's naming and comment density.

Before committing, run the spelling check over everything you touched; the
`house-style` CI job runs it over every first-party directory and fails on any
finding:

```text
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

The last fails on an example that places a control by coordinates in a
container not marked for it: a `bounds` in a form whose parent lacks
`placement="absolute"`, or a literal `set_bounds` or `set_requested_bounds`
in C++ without a `// placement: absolute` comment. Docs, examples, templates,
mockups and the Gallery's page forms teach flow
([Layout](docs/user/layout.md)); write the mark only where the subject is
absolute placement, dock, anchor or a design-space composition. Children of
the Windows Forms compatibility panels and the responsive panels keep their
bounds unmarked: those engines read only each child's size.

The third fails on a public declaration under `include/gui_forms/` that lacks
its library's export macro (`GUI_FORMS_API`), or when the shipped libraries'
export lists (`cmake/exports/`) differ from the marks; `python3 -B
tools/export_annotations.py apply` adds the missing marks and `exports`
rewrites the lists. Commit both.

The fourth fails when the member manifest (`manifests/members.json`, 1.0
condition 3) and the registry, schema or public headers disagree: a control,
property, event or method that is not listed, or a listed one that no longer
exists, or an entry without a status, reason or question. `python3 -B
tools/control_registry.py members` writes it again (keeping the statuses
people set), and `python3 -B tools/generate_library_docs.py` and `python3 -B
tools/control_registry.py render` regenerate the pages read from it.

The fifth fails when the C ABI's class tables (`gf_abi_classes.h`, the C++
bridges, the C# hook classes, the conformance part and their ledger
`manifests/abi/class_tables.json`) differ from what the member manifest's
`raiser` fields and the public headers give, or when the ledger would lose,
reorder or renumber an entry, a segment or a class id (append-only, the class
tables decision). `python3 -B tools/abi_class_tables.py` writes them again.

The sixth (D15, decision 6a) checks the standard-library rules STXlib's audit
B governs (`rand`, `strerror`, `setlocale`, `atoi`, pthread and `wchar_t`
outside native code, and the rest; `--list-rules` prints them). It is
STXlib's `check_std_rules.py`, copied with its source commit in its first
lines, configured by `tools/std_rules.toml` (whose `host_paths` name the
native code), and fails on any finding its shrink-only allowance
(`tools/std_rules_allowance.txt`) does not admit. Fix a finding and lower its
count, or allow one use in the source with `// std-rules: allow(<rule>)
<reason>`; never raise a count.

The seventh counts the standard vocabulary at the C++ surface
(`std::string`, `std::vector`, the ownership pointers, `std::optional`,
`std::string_view`, `std::span`; qualified names in `include/gui_forms/`
without `c/`, read with `check_std_rules.py`'s comment and literal
stripping). It is a change report, not a goal: std types in public
signatures are fine (owner, 2026-11-17, restated 2026-11-24; D15 V2 to V6
dropped), so never change a public signature's type for it. The baseline,
`manifests/std_surface_census.json`, is the shipped 1.0 surface (1.0.4);
the check fails when a count differs, `python3 -I
tools/std_surface_census.py update` lowers it, and `update --accept-rise`
records a rise. CI reports it without blocking. Conversions between the two vocabularies inside
GUI.Forms go through the private bridge, `src/platform/stxlib_bridge.hpp`.

The eighth runs the STXC smell triggers (summary group E): a function in a
call-graph cycle without a `// recursion-bound: <limit>; stack <N> bytes per
level` line, a floating `==` that is not change detection, value equality or
a compare with zero or an infinity, a `new` not handed to an owner, a
single-argument constructor that is not `explicit`, and a `dynamic_cast`
outside the generated C ABI catalogue. Each finding needs one look: fix it,
or add its line with the verdict to its baseline in `tools/stxc_smells/`
(`--write-baseline` adds new findings as TODO, which still fails). The cycle
list comes from the audit's call graph (`--import-cycles`); `--report`
prints each cycle's limit, stack per level and worst case.

`stx_skia/` and what remains of the third-party data (the Unicode data) live
in the stx repository since 2026-11-08; this repository pins that checkout in
`stx.lock` and carries no third-party sources. Fonts, shaping, hinting, bidi,
line breaking, script runs and Markdown are STXlib's since 2026-11-16
(stxlib::glyphs, stxlib::textlayout, stxlib::markdown); FreeType, HarfBuzz,
SheenBidi, libunibreak and MD4C are no longer built. `stx_skia/`'s own style check, with its shrink-only
allowance, runs there (`stx_skia/AGENTS.md` in stx).

The second checks two rules of sections 5 and 9: a function returning a
borrow of a container or snapshot argument deletes its rvalue overload, and a
function pointer looked up by name takes its type from the declaration. The
`sanitizers` CI job builds the sanitized tree and its test cache, and
gui_forms_tests' `sanitizers` job runs the whole suite against it under ASan,
UBSan and LSan on Linux and fails on any report, both only when requested by
hand (owner ruling, 2026-11-03): the gate is the local sanitized run of every
test when a checkpoint is folded.

Every build tree keeps a sanitizer tree beside its ordinary one, on every
platform it builds on:

```text
python3 -B tools/ci_build.py --sanitize --test-cache <dir> [--gallery]
```

It builds `.build/native-<host>-<arch>/gui-forms-sanitize` with CI's flags
(ASan and UBSan everywhere, LSan on Linux and macOS; the Windows MinGW runtime
has none) and packs the sanitize test cache into `<dir>`; gui_forms_tests'
`tools/ci_tests.py --kind sanitize --archive <dir>/<archive> --unpinned` runs
the tests against it and fails on any report. Run it over the tests your
change touches before pushing C++, and the whole suite before a stage gate.

The checks cover spelling and those two rules only. Ownership, lifetime, initialization and
naming still need review against the full document.

## Forward programme (read before starting new work)

Plans, stage briefs, measurements, experiments, decision records and working
notes are not kept in this repository. They live on the `gui_forms` branch of
`malkuth-software/notes` (https://github.com/malkuth-software/notes/tree/gui_forms),
under `planning/`, `results/`, `experiments/`, `decisions/` and `docs-notes/`
(the former `docs/notes/`). A code comment that cites `notes:<path>` means
`<path>` on that branch. Record new plans, gate measurements and evidence
there, not here.

The current programme (articulated controls, one theme engine, the design
language, accessibility verification, the C ABI, the C# sibling and the
visual tools) is defined in `planning/FORWARD_PROGRAMME.md` on that branch,
with the visual rules in `planning/DESIGN_LANGUAGE_SPECIFICATION.md`. Find
your stage there, start it only once its dependencies' gates are recorded,
and record your own gate's measurement. Open owner decisions are listed in
both files; do not assume them. Each stage has a working brief in
`planning/stages/` on that branch (why, what, how, current code, house-style
points, open decisions and lessons from the owner's discussions); read
`planning/stages/README.md` and your stage's brief before starting. What is
left before 0.5 is in `planning/ROADMAP_TO_0.5.md`. A readable stage board for
sibling threads is published at
https://claude.ai/artifact/D9d2SUvkiKQETiVnmwnEt4 (read it with the Artifact
tool); the planning files are authoritative where they differ.

## Consumers inside this repository

The Gallery model (`demo/`, `src/controls/gallery/`) began as the first
proving slice; it is now one consumer among others and is held to the same
public seams. The SDK installs it as the `GalleryControls`
and `GalleryGraphics` components, one per program, over the shell they share.

The programs live in
[gui_forms_devkit](https://github.com/malkuth-software/gui_forms_devkit): the
two Gallery programs (GUI.Forms Controls and GUI.Forms Graphics) and their host mains, the labs, the demonstrators
(process control, data workbench, touch start, code zoom), Correspondence,
the File Manager demoboard (Explore) and their packaging. They build against
the installed SDK, in lockstep with each green revision of this repository
(`native.yml`'s `devkit-dispatch` job), so a change here that breaks them
shows in the devkit's lockstep run.

## Hard boundaries

- C++20 is admitted. Objective-C++ is admitted only in the macOS host adapter
  (`src/surface/macos/`); the macOS program entry points are
  gui_forms_devkit's.
- No .NET, Java, browser engine, or Godot dependency.
- GUI.Forms has no GPU capability. Do not compile, link, initialize, probe, or
  expose Ganesh, Graphite, GL, Vulkan, Metal, Direct3D, Dawn, or WebGPU.
  One written exception (owner, 2026-10-27, confirmed 2026-11-15): the
  Emscripten browser host (`src/surface/web/`) presents the window manager's
  CPU-composed surface with WebGL2, uploading its pixels to one texture and
  drawing it as a quad. WebGL2 is only that host's present backend; nothing
  renders with it, and no other target may use it.
- Skia may be used only through a private CPU renderer adapter. No Skia type may
  appear in public headers, DML, demo-facing control APIs, C ABI, or tests of the
  renderer-neutral core.
- **GIVEN:** the GUI.Forms core and host protocol target Windows, macOS, and
  Linux equally. No portable semantic, event order, path/dialog model, or
  scheduler rule may encode AppKit, Win32, Wayland, or X11 assumptions. Honest
  platform differences are capability-reported adapter behavior, not hidden
  core policy. Private Skia extensions may use platform-specific CPU details but
  may not change or leak through the portable contract.
- PNG is the only image codec admitted to the renderer/resource core: the
  first-party `stx_png` (over `stx_zlib`), reached only through
  `src/core/image/`, for resources, the clipboard, imports, export and
  GUI.Drawing. The registry, renderers and hosts see codec-neutral types
  only. Other codecs are excluded.
- Platform API calls (owner, 2026-11-16, host adapter consolidation) live in
  `src/surface/<platform>/`: AppKit, CoreGraphics, CoreText and IOSurface
  in `src/surface/macos/`; Win32, COM, WIC, MSAA and UIA in
  `src/surface/windows/`; Xlib, xcb and Wayland in
  `src/surface/linux/`; POSIX memory mapping, sockets and processes in
  `src/surface/posix/`; Emscripten in `src/surface/web/`. The rest of
  `src/host/` is platform-neutral host logic and includes no platform
  header. After 1.0 this folder moves into STXlib as its surface.
- AppKit types remain inside `src/surface/macos/`.
- Win32, COM, WIC, MSAA, and UIA types remain inside `src/surface/windows/`.
- The core is retained; do not introduce an immediate-mode control API or a
  perpetual redraw loop.
- ADR-013's reservation of persistent side panels to File Manager was retired
  by the owner on 2026-10-13: any consumer may compose panels from the
  reusable panel controls, and owned dialogs remain first-class capabilities.
- Authored accessibility/help metadata is optional secondary hook data and is
  not required to instantiate a control. Supported stock controls still supply
  default semantic adapters; File Manager requires native accessibility
  publication and does not treat it as a user-disabled product mode.
- Portsmouth Rapids 1.0 faces are supplied for the Gallery.
  **GIVEN forward direction:** M4/M9 use STXlib's glyph library (font
  reader, shaper and hinter, in place of FreeType and HarfBuzz since
  2026-11-16), bundled Portsmouth control faces, a selected bundled Tahoma/Calibri-like body face,
  and bounded bundled fallback packs. Portsmouth is the repository owner's own
  typeface, bundled under MIT (`assets/fonts/LICENSE-PortsmouthRapids.txt`);
  body-face coverage assets remain a gate; do not silently use arbitrary host
  fonts.
- Preserve user files and unrelated working-tree changes.

## Public seam

- Portable C++ headers live under `include/gui_forms/`.
- Renderer-neutral implementation lives under `src/core/` and
  `src/controls/`.
- Skia implementation lives under `src/render/skia/`.
- Native macOS code lives under `src/surface/macos/`; its program entry
  points and platform-neutral rules under `src/host/macos/`.
- GUI.Forms' own window manager for single-surface hosts lives under
  `src/host/surface/` (portable C++; owner decision, 2026-11-15).
- Browser (Emscripten) code lives under `src/surface/web/` and its
  platform-neutral rules under `src/host/web/`; its page half is
  `src/surface/web/page/web_host.js` and the hosted page shell `web/paint/`.
- Native Windows code lives under `src/surface/windows/`; its program entry
  points under `src/host/windows/`.
- Native Linux code lives under `src/surface/linux/`; its platform-neutral
  rules under `src/host/linux/`. Program entry points are gui_forms_devkit's.
- The Gallery model and its page documents live under `demo/`;
  authoritative Web.Forms language work lives in the sibling `web_forms/`
  project and consumes only an explicitly negotiated public manifest.
- Tests live in their own repository, `malkuth-software/gui_forms_tests`
  (owner, 2026-10-29 and 2026-11-17), with the test CMake, the test-only
  tools, goldens and fixtures, the engine gate and the sanitizer runs. They
  never compile GUI.Forms: they build against the test cache this tree
  packs (`GUI_FORMS_TEST_CACHE`, `cmake/TestCache.cmake`,
  `tools/test_cache.py`), which gui_forms CI publishes per commit as the
  prerelease `test-cache-<commit>`, and which gui_forms_tests'
  `gui_forms.lock` pins. A change here that a test must see lands here
  first; the tests move their pin to it. This tree keeps the library, its
  build and packaging, and the installed reference examples as its smoke
  check.
- Instrumentation must be queryable as structured counters/snapshots, not only
  prose logs.

The public ABI may begin as disciplined portable C++ for the spike, but no
compiler-specific type may be assumed to be the eventual stable C ABI.

Cross-project consumption is negotiated through
`docs-notes/ORCHESTRATOR_INTERFACE_NEGOTIATION.md` on the notes `gui_forms`
branch. GUI.Forms records its reply and evidence there; Orchestrator reconciles the canonical program contract. Do not
freeze an ABI merely because the current frontend experiment calls it.

## Build contract

The lower build must eventually support commands equivalent to:

```text
cmake -S gui_forms -B gui_forms/build
cmake --build gui_forms/build
ctest --test-dir gui_forms/build --output-on-failure
```

No benchmark result may be labelled fast or lightweight without recording the
workload and measurement. A working demonstration is evidence only for the
behaviors it exercises.

## Codec experiments

The owned codecs' oracle, fuzz and benchmark experiments (`validate_inflate.py`,
`validate_png.py`, the `benchmark_*` runners, `review_deflate_memory.py`, the
pinned-reference manifests and `codec-differential.yml`) live in
malkuth-software/stx with the codecs: `tools/CODEC_EXPERIMENTS.md` there.

## M4 checks for private sequences

Run from this worktree on the laptop. The helper selects the M4 and mirrors
the current checkout. The baseline supplies the gf1 toolchain and pinned
STX package. The second directory holds a separate Ninja tree and logs.
Use a distinct output directory for each worktree.

```sh
baseline=/Volumes/Storage/gui_forms_integration/san-399797694/.build/native-macos-arm64/gui-forms-sanitize
workspace=/Volumes/Storage/gui_forms_integration/codex-forms-8e714b3ce136
~/.local/bin/m4build -- bash tools/sequence_checks/check.sh "$baseline"
~/.local/bin/m4build -- python3 tools/sequence_checks/rebuild.py "$baseline" "$workspace"
```

The owner checks exercise both borrowing modes, including two intentional
checked failures. The kernel checks run native arm64, portable C++ and
x86-64 under Rosetta. The rebuild reads the recorded configuration and
writes `configure.log` and `build.log` in the separate workspace.

The optional checks below run the Z3 arithmetic obligations, report the
median kernel times, inventory the remaining declarations and build the
selected sanitizer consumers against a fresh local test cache. Run the
consumer after a successful rebuild. The test checkout is a private clone
of the pinned baseline. Its logs stay under the isolated workspace.

```sh
~/.local/bin/m4build -- bash tools/sequence_checks/prove.sh
~/.local/bin/m4build -- bash tools/sequence_checks/measure.sh
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/sequence_checks/audit.py --lint --summary
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/sequence_checks/consumer.py "$baseline" "$workspace"
```

For one supervised run, the following command stops on the first failed
stage and prints its diagnostics. The logs stay on the M4. The two
expected stale-borrow aborts must emit their specific diagnostics.

```sh
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/sequence_checks/supervise.py "$baseline" "$workspace" --consumer pack
```

Omit `--consumer` for just the library, kernels, arithmetic and audit.
For private implementation changes with the same configuration, SDK
and dependencies, `--consumer relink` refreshes the extracted local
sources and static libraries. Use a fresh pack for a checkpoint.

To compare owners and views with libc++ on an idle M4, use the pinned
compiler and a Release package with matching STXlib storage headers.
The CSV at `.build/sequences/comparison.csv` on the Mini contains three
process runs with eleven alternating samples per operation and size.

```sh
release=/Volumes/Storage/gui_forms_integration/r2/.build/native-macos-arm64/gui-forms
~/.local/bin/m4build -- bash tools/sequence_checks/compare.sh "$baseline" "$release"
~/.local/bin/m4build -- bash tools/sequence_checks/growth.sh "$baseline" "$release"
```

The growth run writes `.build/sequences/growth.csv`. Each process reports
the median of eleven samples. The cold columns describe a separate first
fill, including for the reuse rows. Peak bytes count simultaneously live
heap requests, excluding allocator rounding, inline slots and the common
input. Relocation counts existing element bytes transferred during growth
or flattening. Standard vector requests follow observed capacity changes.
STXlib grants are cross-checked with its vocabulary counter. A bulk call
has no individual append timing. Individual clock samples include timer
noise and scheduling. They provide observations only, never a time bound.

For the single-threaded vector publication experiment, use the same
baseline and release paths as above. This runs ASan, UBSan and integer
checks before measuring three release processes. The output is
`.build/sequences/publication.csv`.

```sh
~/.local/bin/m4build -- bash tools/sequence_checks/publication.sh "$baseline" "$release"
```

The I/O window and ticketed lane experiment uses the same build paths.
The script checks sanitizer and release configurations and writes
`.build/sequences/io_window.csv`.

```sh
~/.local/bin/m4build -- bash tools/sequence_checks/io_window.sh "$baseline" "$release"
```

After the supervised library checks, build all pinned sanitizer consumers
and run unfiltered CTest against a fresh pack with the same paths.

```sh
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/sequence_checks/consumer.py "$baseline" "$workspace" --full
```

The separate workspace holds full-build.log, full-tests.log and full-tests.xml.

## M4 host checks

Use the existing sanitizer workspace for this checkout. First sync the
matching gui_forms_tests checkout with m4build -- pwd and set tests to the
mirror it prints. Run from the gui_forms root. The graph supplement exits
nonzero on outstanding callback or exception findings. It leaves the Linux
ledger and baseline intact. Run timing separately on an idle M4.

```sh
workspace=/Volumes/Storage/gui_forms_integration/codex-forms-8e714b3ce136
tests=<the gui_forms_tests mirror that m4build -- pwd printed>
~/.local/bin/m4build -- bash tools/host_audit/run.sh "$workspace"
~/.local/bin/m4build -- env PATH=/opt/homebrew/bin:/usr/bin:/bin /opt/homebrew/bin/python3 -B tools/host_audit/relink.py "$workspace" "$tests"
~/.local/bin/m4build -- env PATH=/opt/homebrew/bin:/usr/bin:/bin /opt/homebrew/bin/python3 -B tools/host_audit/probe.py "$workspace" "$tests"
```

The graph and the negative scheduler compiles use .build/host-audit in the
mirror. The relink helper only replaces the listed archive members in fresh
copies for this change. It assumes the remaining objects match the checkout
and the layout is unchanged. The probe uses a temporary instrumented copy
of the view source and writes cost-new.log and caret-new.log. The timing
run succeeds only if both experiments accept all four intervals.

Preview availability (PublicationGate, FramePublication, LiveSurfacePacer)
is covered by gui_forms_tests' gui_forms_publication_tests and the pacer
tests, which replace the standalone FrameUpdate check.

For the attachment pilot on the M4, use the host audit compile database
above. Rebuild the isolated members after header edits with
`~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/host_audit/attachment.py /Volumes/Storage/gui_forms_integration/codex-forms-8e714b3ce136 refresh suite`.
From the same checkout, index ownership sites with
`python3 -B tools/host_audit/ownership.py > /tmp/forms-ownership.csv`.
Run the syntax-only conversion sample with
`~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/host_audit/conversion_cost.py`.
For the optimized pilot, rebuild `gui_forms_core` in the isolated
`attachment-opt/build` below that M4 workspace, then substitute `optimized`
for `refresh suite`. This configuration keeps checked borrows and the
existing instrumented STX dependencies.

For SVG and CSS layout checks use the host audit database above. Sync
the sibling stx worktree first by running `~/.local/bin/m4build -- pwd`
there. For this pair of checkouts the returned directory is the sibling
`stx-23523073032d` on the M4. Use the actual path if the mirror changes.
Run in gui_forms:

```sh
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/host_audit/svg.py /Volumes/Storage/gui_forms_integration/codex-forms-8e714b3ce136 ../stx-23523073032d/stx_svg icons
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/host_audit/svg.py /Volumes/Storage/gui_forms_integration/codex-forms-8e714b3ce136 ../stx-23523073032d/stx_svg bench
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/host_audit/svg.py /Volumes/Storage/gui_forms_integration/codex-forms-8e714b3ce136 ../stx-23523073032d/stx_svg replay
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/host_audit/flex.py /Volumes/Storage/gui_forms_integration/codex-forms-8e714b3ce136 suite
```

The SVG benchmark rebuilds the pinned reader from the sanitizer cache and
the candidate at O3 against the same STXlib. Run these commands serially.
The layout and SVG probes are isolated relinks. A regular build of this
pair needs `-DFETCHCONTENT_SOURCE_DIR_GUI_FORMS_STX=/absolute/path/to/stx`
and a fresh package until the new reader is published and pinned. Rebuild
C++ consumers together with the layout records.

For the valid XML timing pass, sync stxlib and stx with
`~/.local/bin/m4build -- pwd` in each checkout. In gui_forms use

```sh
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/host_audit/xml_perf.py /Volumes/Storage/gui_forms_integration/codex-forms-8e714b3ce136 ../stxlib-0fccd0572158 before parser after checked surface
```

The original STXlib mirror snapshot is `.build/xml-before-6790bc26`
under the stxlib mirror. The Forms reference is
`.build/xml-perf/form_model.cpp` under the Forms mirror. On a new machine,
stage the reference checkout's include and src trees and run the
`save-reference` mode once against the original form model. The `parser`
mode links the updated XML code with the original Forms builder. The
`after` and `checked` modes use the current pair. The `surface` mode
checks the bounded objects' imports.

For the valid JSON reader timing pass, sync the sibling `stx` and `stxlib`
checkouts with `~/.local/bin/m4build -- pwd` in each. Then run from this
checkout

```sh
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/host_audit/json_perf.py /Volumes/Storage/gui_forms_integration/codex-forms-8e714b3ce136
```

The baseline adapter was captured once in the isolated M4 mirror with the
same command followed by `save`. The script compares it against the current
adapter and the pinned STX JSON document. Its inputs are generated valid
documents and three repository JSON files. It checks equal value tree
fingerprints. This is a timing pass, not a substitute for the JSON suites.

For the bridge control pilot run these from the Forms checkout. The demo
uses the installed Mac and Windows SDKs on the M4. The checked gauge
probe compiles current source against the host audit workspace above.

```sh
~/.local/bin/m4build -- bash examples/bridge_touch/m4.sh both
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/host_audit/gauges.py /Volumes/Storage/gui_forms_integration/codex-forms-8e714b3ce136
```

The demo's --check is an offscreen simulation. Physical touch must be
verified separately. The optional stage-mac.sh stages a signed local
Helm Dial application on the M4 desktop only when no such app exists.

For the paint cost comparison use the isolated M4 compile database above.
Save the original LCD, bitmap and stock icon sources once with the first
command before applying the patch. The second command uses that snapshot.
The reference directory on this M4 already exists.

```sh
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/host_audit/paint_cost.py /Volumes/Storage/gui_forms_integration/codex-forms-8e714b3ce136 save
~/.local/bin/m4build -- /opt/homebrew/bin/python3 -B tools/host_audit/paint_cost.py /Volumes/Storage/gui_forms_integration/codex-forms-8e714b3ce136 before after checked
```

The valid fixtures compare binary output at O3 and with address and
undefined behaviour sanitizers. The executor probe uses the Skia link
settings and compares its palette output directly to Bitmap::adjusted.
