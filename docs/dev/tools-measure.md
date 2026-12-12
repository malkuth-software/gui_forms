# Run measurements and maintain CI

Choose a reproducible workload, record the environment and diagnose a CI run. Run commands from the repository root. See [Repository tools](tools.md) for the shared harness.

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
: A Lima definition for an Alpine aarch64 (musl) guest with Clang 23 and
  libc++ 23 (with LLVM's unwinder and compiler-rt), Xvfb and Weston, for building and graphically testing the Linux host. It covers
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
