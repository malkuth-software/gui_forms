# Reproduce a measurement

A GUI.Forms measurement states its machine, compiler, build options and data
size, and keeps its raw output. Nothing is called fast or lightweight
without the workload and the measurement ([Contributing](contributing.md#tests-and-evidence)).
This page says where a recorded measurement lives, how to run it again and
how to compare two runs.

## Where measurements live

| Location | Holds |
|---|---|
| [`results/`](https://github.com/malkuth-software/notes/tree/gui_forms/results) on the notes repository's `gui_forms` branch | each run's command, environment and raw JSON, CSV or log files |
| [`experiments/`](https://github.com/malkuth-software/notes/tree/gui_forms/experiments) on the same branch | the question, the workload and the alternatives measured |
| [Validation records](../_static/validation-records.txt) | the scope, assumptions and limits of the checks the reliability pages cite |
| {src}`manifests/` | artifact identities and the inputs downstream projects read |
| A CI run's job log and artifacts | the build phases (`ninja_phases.py`), cache statistics and the receipts of [Reusing CI caches](../building/reusing-ci-caches.md) |

A source comment `notes:<path>` names `<path>` on the notes repository's
`gui_forms` branch.

## Run it again

The measuring tools are listed with their commands on
[Run measurements and maintain CI](tools-measure.md) and
[Build, package and distribute](tools-build.md). The ones a page most often
cites:

| Measurement | Command |
|---|---|
| Lines of code by component, language and provenance | `python3 -B tools/code_statistics.py ../stx ../stxlib` |
| Compiler-cache reuse, cold and relocated, with the binary compared | `python3 tools/prove_compiler_cache.py --source . --scratch .build/cache-proof --jobs 4` |
| What the published caches give a newcomer and an app | `sh tools/measure_cache_bootstrap.sh <scratch> cold stable <commit>` |
| Which changed inputs make a newer tree miss an older cache | `python3 tools/cache_blast_radius.py <old workspace> <new workspace>` |
| Linux hot-path profile under `perf record` | `python3 -B tools/profile_cache.py --tests-checkout ../gui_forms_tests --jobs 4` |
| Factory bundle sizes and coverage | `python3 -B tools/factory_bundle_sizes.py --pack <build>/generated/bundled_fonts/bundled_fonts.fpk` |

Run the recorded command on the recorded configuration: the same commit, the
same LLVM 23.1.7 toolchain and runtime, the same `ci_build.py` options
(`GUI_FORMS_REFERENCE_ARITHMETIC` changes pixels; `GUI_FORMS_LTO` and
`GUI_FORMS_CHECKED_BORROWS` change timings) and the same input size.

## Compare two runs

1. Match the build configuration, processor architecture and input size.
   Record the machine and what else ran on it.
2. Run both builds in the same session, alternating, and keep each run's raw
   output beside the baseline.
3. Check that the two runs produced the same output (pixels, hashes,
   counters) before comparing time or memory. A faster run with different
   output measures a different program.
4. Report the median and the spread with units and the number of
   repetitions. Keep a negative result as a result.

A clock sample includes timer noise and scheduling: it is an observation,
never a time bound. A bound comes from a counter or a proof, and the
[Validation records](../_static/validation-records.txt) name the premises
of each proof the documentation cites.
