# opt_lint: the optimisation lint and its gate

`opt_lint.py` reads AArch64 Mach-O objects of a macOS arm64 build with
`llvm-objdump` and reports three passes (the module docstring has the exact
rules):

- `spill`: stack loads and stores in a call-free innermost loop;
- `reload`: a constant-address load repeated across a store through another
  base (the aliasing case);
- `unwind`: unwind machinery in a function the exception facts
  (`tools/exception_graph`) mark noexcept, classed `escape`, `contained` or
  `terminate`.

Commands:

```text
python3 -B tools/opt_lint/opt_lint.py run --build DIR [--facts DIR] --out DIR --scope library
python3 -B tools/opt_lint/opt_lint.py check --json DIR/opt_lint.json [--passes ...] [--facts F]
python3 -B tools/opt_lint/opt_lint.py resummarise --json FILE --out DIR
```

## The gate

`check` compares a run's findings with the reviewed baseline,
`tools/opt_lint/baseline.txt`, under the same rules as the other shrink-only
gates (`check_globals.py`'s allowance, the STXC smell verdicts in
`tools/stxc_smells/`):

- a finding with no line fails (`NEW`);
- a line whose finding no longer fires fails (`STALE`), so the baseline only
  shrinks;
- every line carries a reason, and a line whose reason is `TODO` or empty
  fails (`UNREVIEWED`).

`--write-baseline` drops stale lines, keeps every other line and its reason,
and adds new findings with `--reason TEXT`, or with `TODO` when none is
given (which still fails, as in the smells gate). A malformed or repeated line
is a usage error (exit 2).

A noexcept function's implicit terminate pad (class `terminate`) is expected
compiler output: it is counted, not gated. An instance of a declared fail-fast
gate (`GATE_TEMPLATES`: `call_failing_fast`, `call_refusing_fast`,
`call_object_failing_fast`, `call_object_delivering`, `call_object_refusing`,
`Delegate::call_gated`, and Event's `Slot` and
`MemberSlot` `invoke`) that catches is the gate itself, class `gate`: counted,
not gated. Any other `contained` finding (the function catches inside) needs a
line; an `escape` is the case that contradicts the facts, a gate's instance
included.

Scope: only lines of a checked pass and of an object the run read are
compared. A run with `--passes spill,reload` neither matches nor stales the
`unwind` lines, and a run over fewer objects leaves the other objects' lines
alone (`out of scope` in the summary). The run records the objects it read in
`opt_lint.json`; a result without that list puts every object in scope.

Lines read:

```text
<pass> | <object> | <mangled symbol> | <site> | <reason>
```

## The key

A finding is keyed by its pass, its object, its mangled symbol and a
normalised site, never by an address or an offset into the object, because
those move whenever code earlier in the object changes.

- **Object**: the object's path relative to the build tree
  (`CMakeFiles/gui_forms_core.dir/src/.../x.cpp.o`). It names the target as
  well as the source, and it keeps apart internal-linkage functions of the
  same name in different units.
- **Symbol**: the mangled name, which is exact (parameters, template
  arguments, qualifiers) and fixed by the source, not by code generation. The
  demangled name is shown in the summary but not used, as it may contain `|`.
- **Site**: what the finding is inside its function, without addresses or
  registers:
  - `spill`: `loop`. A spill's instructions and stack offsets follow the
    frame layout and register allocation, so nothing finer is stable.
  - `reload`: the load's mnemonic and constant offset, `ldr #0x18` (`#0`
    when it has none). The offset is a field offset, fixed by the data
    layout; the base register is left out.
  - `unwind`: the class. A function moving from `contained` to `escape` is a
    new finding and makes the old line stale.

  Equal sites in one function are numbered in address order: `loop`,
  `loop #2`, ... (the smells gate's `#2` convention). Removing the first of
  two such loops leaves `loop #2` stale; remove that line.

What can still move a key without a source change: a different compiler or
optimisation level (other inlining puts a loop in another function), and
functions named only by an assembler local (`ltmpN`), which have no stable
name. Both show as a `NEW` plus a `STALE` line; regenerate those lines after
a toolchain change.

## Writing the baseline

On the M4, from a complete macOS arm64 build and that build's exception facts
(`tools/exception_graph/run.sh`), with the scope CI reads:

```text
python3 -B tools/opt_lint/opt_lint.py run --build .build/native-macos-arm64/gui-forms \
  --facts <facts-dir> --scope library --jobs 8 --out <out>
python3 -B tools/opt_lint/opt_lint.py check --json <out>/opt_lint.json --write-baseline \
  --passes spill,reload,unwind --reason "<the review's verdict>"
```

Without `--reason` each new line reads `TODO` and the gate fails until it has
a verdict. Pass `--reason` only for a set of findings that had one look
together (one pass at a time with `--passes`, for example).

## CI

The `native (macos-15, macos-arm64, bash) / build` job
(`.github/workflows/native-platform.yml`, macOS only) runs after the build:

1. `run --scope library` over the build tree. Only on sanitizer runs (a
   `native.yml` dispatch with `run_sanitizers`) does it then gate `check
   --passes spill,reload` against the baseline: an optimisation tool runs with
   the sanitizers, not on every pull request, push or merge. The scheduled
   sanitizer builds (`sanitizers.yml`) are Linux only and have no macOS
   objects, so a dispatch is the way to run it. The self-tests
   (`test_opt_lint*.py`) run in every native build's tools step.
2. It uploads `opt_lint.json` (findings, objects read, and every function's
   unwind evidence with its demangled name) as the artifact
   `opt-lint-objects-<commit>`.
3. If this commit's facts are already uploaded, it fetches them
   (`fetch_artifact.sh`) and runs `check --passes unwind --facts`.

The exception facts are written only by the `exception-graph` workflow
(Linux, about 20 minutes, in parallel with the native builds). After writing
complete facts, that job uploads their `N` records as
`opt-lint-facts-<commit>`. If the macOS job's artifact of the same commit is
already there, it runs the same unwind check. Each job uploads its half
before it looks for the other's, so at least one of them sees both, and
whichever finishes second runs the pass. No step waits.

The unwind pass is skipped in these cases:

- no C or C++ file changed (the exception graph writes no facts);
- the facts are incomplete;
- the native build was reused from an identical tree (no objects).
- a push to main whose tree the merged pull request's run already passed
  (the exception graph checks nothing again and writes no facts; the pull
  request ran the pass on the same tree).

The facts come from the exception graph's Linux tree, which does not
configure the macOS host, so functions of `src/surface/macos/` are unmapped
and not checked by the unwind pass.

Scope and budget: the library objects only (`LIBRARY_EXCLUDES`, about 750 of
the tree's 870 objects). Programs, labs, the Gallery model and the ABI
conformance kit are left out. They are not shipped library code, and the
Gallery model alone is a sixth of the object bytes. This keeps the step within
the one-minute step budget on the three-core runner. The check's summary line
prints the run's seconds; if it grows past a minute, narrow the scope or split
the run. Never raise the limit.

Tests: `python3 -B tools/opt_lint/test_opt_lint.py` (the passes, on recorded
objdump text) and `python3 -B tools/opt_lint/test_opt_lint_check.py` (the
gate, on synthetic findings). Both run in the `house-style` job.
