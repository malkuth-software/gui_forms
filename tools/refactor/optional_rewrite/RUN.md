# optional_rewrite: the integration run

This is the run sheet for the integrator. Follow it in order on the M4;
nothing here runs on the laptop. `README.md` beside this file explains the
tool and how to read the residue. The owner's goal (2026-11-28): move the
remaining `std::optional` uses in gui_forms' public headers to
`stxlib::Optional` "procedurally in one swoop and test-built proven safe".

Each step names its outcome. Do not go past a step whose outcome is wrong:
stop and send the output to the coordinator.

## 0. Preconditions

- STXlib at or after `claude/optional-clone`, which adds
  `stxlib/fallible_copy.hpp` and `Optional::clone()`. It must be pinned
  through stx's `stxlib.lock` and gui_forms' `stx.lock`. It must also have
  the guarded copy in its single-behaviour form (stxlib
  `claude/optional-clone` at 63165f4 or later, decision
  2026-11-28-optional-guarded-copy as amended): without it
  `stxlib::Optional` of a record holding `std::string` or `std::vector`
  has no copy, and the converted headers do not compile. Do not pin
  520c06f alone: its copy existed only in units with exceptions. With
  63165f4 the copy is the same in every build (one guard compiled in
  STXlib, `src/core/optional_copy.cpp`), so gui_forms' configurations with
  and without exceptions both compile the converted headers.
- gui_forms at the 1.0.6 tree with `claude/optional-string` merged, which
  adds `gui_forms::String`, the pilot records and this tool.
  gui_forms_tests with its `claude/optional-string` merged.
- Each consumer at the head that builds against that gui_forms.
- A clean working tree in every checkout. Cut a branch in each before
  step 5, for example `claude/optional-sweep`.

## 1. Lay out the workspace

The source root is one directory holding every checkout side by side,
under these names (the defaults of `optional_rewrite.sh`):

```
$W/gui_forms          the 1.0.6 tree
$W/gui_forms_tests
$W/gui_forms_devkit   (Pocket Reference is in it)
$W/plan-paint
$W/games              (PlaySuite)
$W/books              (Pocket Library)
$W/swiftedit
$W/pocket_reference   (only if it is built on its own as well)
```

The file manager is `file_manager_demoboard` in gui_forms and in
gui_forms_tests, so it is covered by those two checkouts.

Use symlinks or a fresh set of worktrees. Every path below is under `$W`:

```sh
export W=<the workspace directory>
export OPTIONAL_REWRITE_WORKSPACE=$W
export OUT=$W/.optional-rewrite          # optional_rewrite.sh's default
```

Outcome: `ls $W` shows the checkouts.

## 2. Build the 1.0.6 tree and export compile_commands.json

Follow `tools/d15_rewrite/README.md`, "compile_commands.json per
configuration", from `$W/gui_forms`:

```sh
cd $W/gui_forms
python3 -B tools/ci_build.py
cmake -S . -B .build/native-macos-arm64/gui-forms -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
python3 -B tools/ci_build.py --high-integrity
cmake -S . -B .build/native-macos-arm64/gui-forms-high-integrity -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
```

Then install the package that the consumers built from an installed GUI.Forms
use, from this checkout, into `$W/.install` (the install step `ci_build.py`
or the README of the 1.0.6 tree names; `--features all` for the apps).

Linux (recommended, so the Linux host is rewritten by type rather than by
the textual scan): in the Lima guest, as the d15 README shows, giving
`.build/native-linux-arm64/gui-forms`.

Outcome: each tree has `compile_commands.json`, and `$W/.install/include/gui_forms`
exists.

## 3. Build the tool and run its fixtures

```sh
cd $W/gui_forms
cmake -S tools/d15_rewrite -B .build/d15-rewrite -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_COMPILER=/opt/homebrew/opt/llvm@23/bin/clang++ \
    -DLLVM_DIR=/opt/homebrew/opt/llvm@23/lib/cmake/llvm -DClang_DIR=/opt/homebrew/opt/llvm@23/lib/cmake/clang
cmake --build .build/d15-rewrite
STX=$(dirname "$(find .build/native-macos-arm64 -path '*/stx/include/stxlib' -type d | head -n 1)")
for fixtures in tools/d15_rewrite/tests/fixtures tools/refactor/optional_rewrite/tests/fixtures; do
    python3 -B tools/d15_rewrite/tests/run_fixtures.py --fixtures $fixtures \
        --tool .build/d15-rewrite/gui_forms_d15_rewrite --stxlib-include "$STX" \
        --extra-arg=-resource-dir=$(/opt/homebrew/opt/llvm@23/bin/clang -print-resource-dir) \
        --extra-arg=-isysroot$(xcrun --show-sdk-path) --compile-results
done
```

Outcome: every fixture prints `ok`. The d15 fixtures must pass unchanged:
the new options are off by default, and the V1 rules added after the
2026-11-28 rebuild (function addresses, template instantiations, braced
standard lists, class-template members' parameters) touch no d15 fixture.
The eight optional_rewrite fixtures were written without running the tool. If one fails on include
placement or spacing alone, correct its `expected/` tree and note it.
Anything else goes to the coordinator.

## 4. Configure and build every consumer against this gui_forms

Each consumer builds once with `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`. The
build also generates the sources compiled from forms and controls, which
the tool needs in order to parse. Point each one at `$W/gui_forms`, either
as source or through `$W/.install`:

| checkout | how it finds GUI.Forms | build tree (example) |
|---|---|---|
| gui_forms_tests | `-DGUI_FORMS_SOURCE_DIR=$W/gui_forms` | `$W/gui_forms_tests/.build/tests` |
| games | `-DGAMES_TOOLKIT_SOURCE_DIR=$W/gui_forms` | `$W/games/.build/sweep` |
| books | `-DGAMES_TOOLKIT_SOURCE_DIR=$W/gui_forms` | `$W/books/.build/sweep` |
| plan-paint | `-DRAINSTAR_TOOLKIT_SOURCE_DIR=$W/gui_forms` (source, not the SDK) | `$W/plan-paint/.build/sweep` |
| swiftedit | installed: `-DCMAKE_PREFIX_PATH=$W/.install` | `$W/swiftedit/.build/sweep` |
| gui_forms_devkit | its SDK at `.sdk/gui-forms-sdk`: install this gui_forms there, as its README says | `$W/gui_forms_devkit/build` |
| pocket_reference | installed: `-DCMAKE_PREFIX_PATH=$W/.install` | `$W/pocket_reference/.build/sweep` |

Build trees must sit under `.build/`, `build/` or `_deps/` inside their
checkout, where the tool never writes.

The consumers built from an installed copy need it mapped onto the
checkout (README.md, `--path-map`):

```sh
export OPTIONAL_REWRITE_PATH_MAPS="$W/.install/include=gui_forms/include $W/gui_forms_devkit/.sdk/gui-forms-sdk/include=gui_forms/include"
```

Outcome: every consumer builds, and each build tree has
`compile_commands.json`.

## 5. Plan, make the edits, look at the dry run, apply

Give each build tree a name. Plan all of them first, then make the edits
of all of them, so each edits run sees every plan:

```sh
S=$W/gui_forms/tools/refactor/optional_rewrite/optional_rewrite.sh
TREES="gf:$W/gui_forms/.build/native-macos-arm64/gui-forms
gfhi:$W/gui_forms/.build/native-macos-arm64/gui-forms-high-integrity
tests:$W/gui_forms_tests/.build/tests
games:$W/games/.build/sweep
books:$W/books/.build/sweep
paint:$W/plan-paint/.build/sweep
swiftedit:$W/swiftedit/.build/sweep
devkit:$W/gui_forms_devkit/build
reference:$W/pocket_reference/.build/sweep"
for entry in $TREES; do $S plan  "${entry#*:}" "${entry%%:*}"; done
#   (Linux guest: $S plan .build/native-linux-arm64/gui-forms linux, over the same $W)
for entry in $TREES; do $S edits "${entry#*:}" "${entry%%:*}"; done
#   (Linux guest: $S edits ... linux)
$S dry-run $W/gui_forms/.build/native-macos-arm64/gui-forms
```

`optional_rewrite.sh` passes the owner's rule of 2026-11-28 to the tool:
`--guarded-copy` (a value type whose copy may throw converts, copied through
STXlib's guarded copy), `--move-only-values` (a value type whose copy is
deleted converts as move-only) and `--exclude-value-types the_13.txt` (the 13
types in THE_13.md, and any type holding one, stay `std::optional`).

Outcome of the dry run:

- `$OUT/dry-run.diff` is the whole change and nothing has been written.
- `$OUT/residue.txt` lists the sites left.
- `$OUT/report.json` lists the entities converted.

Check:

- The diff touches only `std::optional` declarations and their uses, plus
  added includes.
- No file under `include/gui_forms/c` changes; the C ABI is untouched.
- No file under an installed copy or a build tree changes.
- Count the residue by reason:

  ```sh
  cut -d: -f4- $OUT/residue.txt | sed 's/ |.*//' | sort | uniq -c | sort -rn
  ```

  Read it with README.md, "Reading the residue". Expect one `excluded
  until the owner's careful pass` line per optional of the 13 (about 300,
  most of them `std::optional<BindingValue>`); they are not to be fixed. Lines saying `the
  installed copy ... differs from the checkout` mean step 2's install is
  stale: reinstall and start this step again.

Then apply once:

```sh
$S apply $W/gui_forms/.build/native-macos-arm64/gui-forms
```

Outcome: `git -C $W/<checkout> diff --stat` matches the dry run. The
residue file is rewritten with the same count.

## 6. Fix the residue by hand

Work through `$OUT/residue.txt`, using the remedies in README.md:

- Boundaries and text uses: fix each one at its site.
- Declarations left standard stay as they are: the excluded 13 (THE_13.md),
  value types whose move or destructor can throw, templates, and so on.
  The 9 records that hold `std::string` (ThemeFallback, StockIcon,
  DataGridViewRowId, PropertyGridEditError, ToolTipRequestRecord,
  DockWindowFrame, DockFloatingMemory, DockEdit, DockDropTarget) and the 4
  move-only ones (DocumentPage, MotionValue, EnginePartRecord,
  PropertyEditorBinding) now convert, so they should not appear. List any
  other public ones for the coordinator.
- Do not convert any record's fields to `gui_forms::String` to make an
  optional eligible. The owner limited String to the pilot records and the
  optional-bearing sites.

Outcome: no boundary or text-use line is left unfixed.

### Lines "not compiled in any configuration given"

These come from the textual scan of files no configuration compiled
(Windows, Linux and web hosts, vendored code, test caches and SDK copies).
It lists every identifier that shares a name with a converted entity, so
most are name collisions (`format`, `page`, `help`, `snapshot`, `title`).
The 2026-11-28 sweep's 1,234 platform lines were checked by hand against
the converted entities' qualified names (report.json `converted`): no
Windows, Linux or web source of gui_forms or gui_forms_tests uses a
converted field, return or parameter, overrides a converted virtual, or
uses the String pilot types; the app lines (plan-paint, swiftedit, the
devkit's file manager, the games' stb_truetype.h) are collisions too.

To check by type instead, on the Linux guest (step 2): configure and build
`.build/native-linux-arm64/gui-forms` (and gui_forms_tests' Linux tree)
with `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON` over the swept checkouts, then
run the tool in check mode on it with the same arguments:

```sh
$S plan  $W/gui_forms/.build/native-linux-arm64/gui-forms linux
$S edits $W/gui_forms/.build/native-linux-arm64/gui-forms linux
$S dry-run $W/gui_forms/.build/native-linux-arm64/gui-forms
```

Outcome: `$OUT/dry-run.diff` is empty or touches only Linux sources; any
Linux residue that is not "excluded until" is a real site. Windows has no
local toolchain: its sources are proven by the checkpoint's CI only.

## 7. Regenerate and check gui_forms' generated outputs

```sh
cd $W/gui_forms
python3 -B tools/abi_event_catalog.py --check            # must pass: the C ABI is unchanged
python3 -B tools/abi_class_tables.py --check
python3 -B tools/export_annotations.py exports           # cmake/exports (new String-typed symbols)
python3 -B tools/export_annotations.py check
python3 -B tools/member_manifest.py check
python3 -B tools/generate_library_docs.py                # docs/api
python3 -B tools/std_surface_census.py scan
python3 -B tools/std_surface_census.py update            # the optional count drops; record it
python3 -B tools/check_house_style.py include src demo tests examples tools file_manager_demoboard
python3 -B tools/check_lifetime_rules.py include src demo tests examples tools file_manager_demoboard
python3 -B tools/check_std_rules.py
```

If `abi_event_catalog.py --check` fails, the rewrite reached something the
C ABI publishes. Stop and send the diff: an ABI change is 1.1, not 1.0.x.

Outcome: every check passes, and the generated files are part of the
change.

## 8. Rebuild everything

```sh
cd $W/gui_forms && python3 -B tools/ci_build.py && python3 -B tools/ci_build.py --high-integrity
python3 -B tools/ci_build.py --sanitize
```

Then reinstall into `$W/.install` (and the devkit's SDK) from the rewritten
checkout, and rebuild every consumer of step 4 in its build tree.

Outcome: everything compiles with no warnings that are new against the
step 2 builds. A compile error is a gap the residue did not name: fix it,
and note the pattern for the coordinator so the tool can learn it.

## 9. Idempotence

With the rebuilt trees, a second run must change nothing:

```sh
for entry in $TREES; do $S check "${entry#*:}"; done
```

Outcome: every check exits 0.

## 10. The full tests

- gui_forms: what `ci_build.py` ran in step 8, plus the Linux guest's
  `ci_build.py` if step 2 included Linux.
- gui_forms_tests: `ctest --test-dir $W/gui_forms_tests/.build/tests --output-on-failure -j 8`,
  including `gui_forms_membrane_string_tests`, `pie_chart_tests`,
  `task_dialog_tests`, `list_view_tests`, `gf_abi_event_fields` and the
  dock and page tests.
- Each consumer: `ctest --test-dir <its build tree> --output-on-failure`.

Outcome: everything passes. A run-time failure with `std::invalid_argument`
from `gui_forms::String` is a test storing bytes that are not UTF-8 in what
used to be `std::optional<std::string>` (README.md, "Coverage and known
gaps"). Fix the test data, not the type.

## 11. Launch the four applications

From the rebuilt trees:

| application | built from |
|---|---|
| Plan Paint | `$W/plan-paint/.build/sweep` (the `plan-paint` bundle) |
| Pocket Reference | `$W/gui_forms_devkit` (its `pocket_reference` program) |
| Pocket Library | `$W/books/.build/sweep` |
| PlaySuite | `$W/games/.build/sweep` |

In each one:

1. Open it.
2. Use a few controls, including a dialog, a list or tree selection, and
   a docked panel or page strip where the application has one.
3. Rename something in a list where it allows that.
4. Quit.

Outcome: each application starts, responds and quits cleanly, and stderr
shows no `fail_fast` report and no exception. Take one screenshot per
application for the queue entry.

## 12. Commit and register

- Commit per checkout, on the branch from step 0. The commit message gives
  the residue count before and after step 6, the census change, and the
  tests run.
- The gui_forms commit includes the generated outputs from step 7.
- Register each branch in the integration queue with the dry-run diff's
  size, `$OUT/residue.txt` as left, and the screenshots.
