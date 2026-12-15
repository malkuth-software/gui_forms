# STXC integrity: the proof

This document states what GUI.Forms and STXlib claim about memory safety,
undefined behaviour, exceptions, concurrency, input handling, hangs, the
toolchain and the dependency structure, and for every claim names the
mechanism that enforces it and where that mechanism lives. A claim with no
enforcing mechanism is listed as a gap; it is never asserted.

It is the integrity document of the 1.0.8 line (STXC audit summary, item
L1). The reader's introduction to the same rules, with the reasons and the
standards they draw on, is [STXC: the rules the code is held to](../user/reliability-stxc.md);
where the two differ, this document's claims, each tied to a commit, govern.

> **Status of this document.** Written 2026-11-30 against the trees listed
> below. Two events will change it: rollup 2 landing (the I/O migration, the
> wait-rule gate, the wave 2 sweep and the analyser gate move from PEND to
> CI), and the lower-diagonal restructure (R1 to R3, R5), after which
> section 5 is regenerated. Section 6 is the checklist for both.
>
> This is a maintainer document, read in the repository; it is not a page of
> the documentation site (`docs/conf.py` excludes `integrity/`).

## 0. How to read this document

### Trees read

Every path, job name and count below was read in these trees on 2026-11-30.
Nothing was built or run for this document.

| Repository | Ref | Commit | Note |
|---|---|---|---|
| gui_forms | `origin/main` | `764c7f21a` | rollup 1 merged as `4c3f7ccd5` (#500) |
| stxlib | `origin/main` | `99883b7` | rollup 1 merged (#15) |
| gui_forms_tests | `origin/main` | `eec3bea8` | rollup 1 **not** merged |
| gui_forms_tests | `origin/checkpoint/2026-11-29-rollup-1` | `cf8f929f` | rollup 1 for the tests, open |
| template_harness | `origin/main` | `57f7dc5` | |
| stxlib, gui_forms, gui_forms_tests | `origin/claude/io-migration-2` | `36fb2a37e`, `facc89240`, `4661cec75` | rollup 2: the I/O migration and the wait-rule gate |
| gui_forms, stxlib, stx, devkit | `claude/stxc-leftovers` (local) | `ff3330151`, `2f59360`, `ef9335e`, `671ff70` | rollup 2: E1 for STXlib, E3 and E5 verdicts, the analyser gate |
| gui_forms, stxlib, stx | `claude/stxc-wave2-sweep` (local) | `3ea0617f7`, `1a8b352`, `091e93c` | rollup 2: the open D1 gates and D2 |

The rollup 2 branches are described from the integration queue's entries
(`desks/coordinator/INTEGRATION_QUEUE.md` in the projects repository) and,
for `claude/io-migration-2` and `claude/stxc-leftovers`, from the branch
contents.

The interdependency data comes from the ecosystem audit
(`~/Developer/work/audit`, `out/analysis.json`, written 2026-11-29), which
read GUI.Forms `6ebed1b4b` (1.0.6), stx `77f5280` and STXlib `ce44834`. Its
SHA-256 is recorded in `diagrams/audit_digest.json`.

### Status of a claim

Each claim row ends in one status.

| Status | Meaning |
|---|---|
| **CI** | A check runs in CI on every change it can affect (or on the stated schedule) and fails on a violation. |
| **INT** | A check is run by the integrator on the M4 at checkpoint fold (or by hand), not in CI. Owner ruling 2026-11-03 for the GUI.Forms sanitizers. |
| **REC** | A proof run (model checker) is recorded with the hashes of the files it read; CI fails when a recorded file changes and the run is not recorded again. |
| **PEND** | The mechanism is written on a branch that is not on `main` (rollup 1 for the tests, or rollup 2). |
| **GAP** | No mechanism enforces the claim, or the mechanism exists and is not run. |

Claims are counted by `python3 -B docs/integrity/generate_diagrams.py --claims`,
which reads this file. The counts:

<!-- claim-counts:begin -->
| Status | Claims |
|---|---|
| **CI** | 61 |
| **INT** | 9 |
| **REC** | 8 |
| **PEND** | 18 |
| **GAP** | 24 |
| **Total** | 120 |
<!-- claim-counts:end -->

### What counts as proof

STXC-CPP-8 (ledger B1) names the accepted means for the mandatory memory
properties, and this document uses the same scale for every claim:

- **analyser clean**: a sound static analysis reports nothing (Clang's
  path-sensitive analyser, Clang's thread-safety analysis);
- **by construction**: the code cannot express the error (a generator that
  checks every access before it writes code; a type that cannot hold the
  bad value);
- **exhaustive checked execution**: every input of a finite,
  data-independent domain run with every access checked;
- **model checked**: every execution a memory model allows, for a stated
  bound (GenMC under RC11; ESBMC within stated unwinding bounds).

Sanitizer runs and tests are **evidence**, not proof, unless they cover the
whole domain. A row that rests on evidence says so.

## 1. What STXC is, and its scope

STXC (Standard Technical eXtended C++) is the rule set GUI.Forms and STXlib
are written and checked against. It **includes by reference, and changes
none of**:

- the house style (`HOUSE_STYLE.md`, notes repository, `main` `e194765`);
- the state-machine procedure (house style section 2; template_harness
  `harness/check_state_machines.py`);
- the undefined-state procedure (house style section 2: a record holds only
  the fields of its state; what the shape cannot exclude goes to the state
  machine's one fallback).

Owner, 2026-11-28: "Nothing that requires us to change from house style can
be allowed." STXC is not part of the house style (ledger A7): what can be
checked mechanically is a gate, what needs one human look is a smell with a
recorded verdict, and only what neither can decide is a written rule.

**Code in scope.** First-party code of STXlib and GUI.Forms (library, hosts,
C ABI, in-tree programs), the checks in gui_forms_tests, and the checkers
and CI tools of template_harness. stx is in scope for the gates its CI
runs, named where they apply.

**Out of scope.** Third-party code: the Skia fork in stx, miniaudio, the
Unicode and tzdata inputs. The host surface (code whose job is to call the
operating system or the window system: the platform hosts, STXlib's
`src/hosted/`, the C ABI's foreign side) is exempt from the rules a portable
program would break by calling the system (owner, 2026-11-28: "Anything part
of our surface to the host technically does not count"), but not from the
checks that make sense there; each row says which.

**Platforms.** GUI.Forms CI builds macOS arm64, Linux x64, Linux arm64 and
Windows x64 (gui_forms `.github/workflows/native-platform.yml`, job `build`;
gui_forms_tests `.github/workflows/tests.yml`, job `tests`). STXlib CI runs
Linux x86-64 glibc (five legs, including ASan+UBSan and TSan), Linux musl,
Linux aarch64 and Windows (stxlib `.github/workflows/ci.yml`). macOS for
STXlib, and every sanitizer run of GUI.Forms, are the integrator's on the M4.

## 2. The six memory-safety classes

The owner's question for 1.0.8: do we cover use after free, double free,
leaks, out-of-bounds access, null dereferences and uninitialized reads?
Three of them (uninitialised reads, use after free, every index in range)
are mandatory to prove (STXC-CPP-8, ledger B1: "lets treat no reading of
uninitialized memory and use after free and indice/range bounding as
mandatory to prove by some way or another").

The sanitizer facts every class below relies on:

- STXlib: the `asan` leg of `linux-glibc` builds every target with
  `-fsanitize=address,undefined -fno-sanitize-recover=all` and runs the
  whole suite; the `tsan-1` and `tsan-2` legs run it under TSan; a separate
  step runs the module-unload test under LSan (stxlib `ci.yml`). Linux
  x86-64 only.
- GUI.Forms: `tools/ci_build.py --sanitize` builds the sanitizer tree with
  template_harness's flags (`harness/ci_build_steps.py`: ASan and UBSan,
  `halt_on_error=1`, LSan on Linux and macOS) and checked borrowed views
  (`-DGUI_FORMS_CHECKED_BORROWS=ON`, `tools/ci_build.py:308`); gui_forms_tests
  runs the whole suite against it. The CI jobs exist (gui_forms `native.yml`
  job `sanitizers`; gui_forms_tests `tests.yml` job `sanitizers`) but run
  only on a manual dispatch. The gate is the integrator's sanitized run of
  every test at checkpoint fold (gui_forms `AGENTS.md`, owner ruling
  2026-11-03).
- MemorySanitizer is not run anywhere.

### 2.1 Use after free (CERT MEM50-CPP)

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| UAF-1 | A `std::string_view` or `std::span` bound or assigned to a temporary is a compile error. | `-Werror=dangling-gsl -Werror=dangling-assignment-gsl` on first-party targets (Clang) | gui_forms `CMakeLists.txt:3086-3090`; every native build job | GUI.Forms, all four platforms | **CI** |
| UAF-2 | A function returning a borrow of a container or snapshot argument deletes its rvalue overload; a member view cannot outlive its owner's storage. | `check_lifetime_rules.py` (template_harness) and `tools/check_member_views.py` | gui_forms `tools/check_lifetime_rules.py`; `native.yml` job `house-style` | GUI.Forms `include src lab demo examples tools` | **CI** |
| UAF-3 | A source shape that leaves storage or lifetime uncertain (a reference or iterator held across a reallocating call, and the rest of the checker's list) is either guarded, reviewed in `reviews.json`, or fails. | `code_integrity_checker/check.py --gate` | gui_forms `code_integrity_checker/`; `code-integrity.yml` job `code-integrity` | GUI.Forms `include src` | **CI** |
| UAF-4 | A cast to an object type is to a live object: it goes through `storage_as` (alignment asserted, result laundered) or carries a reviewed lifetime verdict (smell S1). | zone gate `check_casts.py` and smell `cast_smells.py` S1 | gui_forms `tools/check_casts.py`, `tools/cast_smells_baseline.txt` (4 verdicts), job `house-style`; stxlib ctest `stxlib_cast_zones`, `stxlib_cast_smells` (215 verdicts) | both, every platform's files | **CI** |
| UAF-5 | In the sanitizer tree, every borrowed view is checked against its owner at run time. | `GUI_FORMS_CHECKED_BORROWS=ON` (`gui_forms/borrow/borrowed_view/borrowed_view.hpp`) | gui_forms `tools/ci_build.py:305-308` | GUI.Forms sanitizer tree | **INT** |
| UAF-6 | No heap use after free in STXlib's tests. Evidence. | ASan over the whole suite | stxlib `ci.yml` job `linux-glibc (asan)` | STXlib, Linux x86-64 | **CI** |
| UAF-7 | No heap use after free in GUI.Forms' tests. Evidence. | ASan over the whole suite against the sanitize test cache | gui_forms `tools/ci_build.py --sanitize`; gui_forms_tests `tools/ci_tests.py --kind sanitize` | GUI.Forms, Linux and macOS (M4) | **INT** |
| UAF-8 | The path-sensitive analyser (`clang-analyzer-core.*`, `cplusplus.*` including NewDelete and Move, `unix.*`, `nullability.*`) reports nothing that is not a reviewed false positive. | `tools/check_analyzer.py`, baseline `tools/analyzer_baseline.txt` (12 verdicts), run by `tools/ci_build.py` after the CERT gate | gui_forms `claude/stxc-leftovers` `ff3330151` | GUI.Forms, Linux x64; `.mm` sources not analysed in CI | **PEND** |
| UAF-9 | The allocator's cross-thread ownership protocol loses no release, frees a page exactly once, never stops on integrity and has no data race, under every execution RC11 allows (three scenarios). | GenMC model `proofs/genmc/stx_minmallocpp_ownership.c` (3 scenarios pass, 2 broken variants fail), recorded 2026-11-29 in `proofs/ic/model_checks.json`, obligation `stxlib.stx_minmallocpp.ownership_weak_memory` | stxlib; ctest `stxlib_ic_declarations`, `stxlib_ic_model_checks` | `stx_minmallocpp`, model bound: the scenarios | **REC** |
| UAF-10 | The allocator's page protocol keeps its invariant and never refuses a held block's release, for any number of threads, pages and blocks. | IC deduction from step lemmas (`tools/ic_deduce.py`), premises stated in `proofs/REPORT.md` (sequential consistency per segment) | stxlib; ctest `stxlib_ic_deductions` (deductions current) | `stx_minmallocpp` | **CI** |
| UAF-11 | A release of an address that is not the first byte of a live block is refused without reading or writing it or anything near it. | argued from the code (`proofs/REPORT.md`, `allocator.cpp` release); tested by the direct tests' `refusals` | stxlib | `stx_minmallocpp` | **GAP** |
| UAF-12 | An I/O stream's slot is not reused while an operation on it is outstanding, and a cancel never releases a slot the kernel still writes. | GenMC model `proofs/genmc/stxlib_io_cancel.c` (2 pass, 3 broken fail, including `BROKEN_RELEASE_ON_CANCEL`), recorded 2026-11-29, obligation `stxlib.io.detail.streamlife.cancel_race_weak_memory` | stxlib; ctest `stxlib_ic_declarations` | the I/O layer, every backend's model of one wake per operation | **REC** |
| UAF-13 | A send lane is not returned to the free mask before the I/O thread has gathered it. | GenMC model `proofs/genmc/stxlib_io_lanes.c` (2 pass, 4 broken fail, including `BROKEN_FREE_EARLY`), recorded 2026-11-29 | stxlib; ctest `stxlib_ic_declarations` | the I/O layer | **REC** |
| UAF-14 | An XML document borrowed from bounded storage cannot be read after the storage is set up again: the borrow is generation-checked and a stale read fails fast. | death test `xml_stale_document` | stxlib `tests/death_tests.cpp`; ctest `stxlib_death_xml_stale_document` | `stxlib::xml` | **CI** |
| UAF-15 | Once a trampoline handle is revoked no new invocation starts, and revoke returns only after running ones leave. | argued in `src/core/trampoline.cpp`; tested on one forced interleaving | stxlib `proofs/REPORT.md` ("not yet proved") | STXlib | **GAP** |

Residual gaps: no ASan on Windows for either library, none in CI for
GUI.Forms; UAF-11 and UAF-15 rest on arguments; the analyser gate (UAF-8)
has not landed, and the compliance ratchet's one MEM50-CPP row
(`src/controls/panel/domain_up_down/domain_up_down.cpp:52`, read as the
standard sort moving its pivot) waits for its verdict there.

### 2.2 Double free

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| DF-1 | A second release, or a release of a block another image allocated, ends the process in tag mode (Debug and check builds). | registry check in `memory::release`; must-end tests `double_release`, `foreign_release`, `foreign_release_page` | stxlib `src/core/memory.cpp`, `tests/death_tests.cpp`; ctest in every leg | STXlib's tagged builds; not claimed under TSan | **CI** |
| DF-2 | Every `new` whose result is not handed straight to an owner has a reviewed verdict. | smell E3 `raw_new` | gui_forms `tools/check_stxc_smells.py`, `tools/stxc_smells/raw_new.txt` (113 verdicts); job `house-style` | GUI.Forms | **CI** |
| DF-3 | The same for stx and the devkit. | smell E3 with verdicts (stx 25, devkit 1) | `claude/stxc-leftovers` stx `ef9335e`, devkit `671ff70` | stx, devkit | **PEND** |
| DF-4 | No module frees another module's memory, and none is redirected onto another's allocator. | `cmake/CheckAllocatorBoundary.cmake` | gui_forms_tests `main`; job `tests` | GUI.Forms modules | **CI** |
| DF-5 | The allocator frees a page exactly once when its last block returns (weak memory). | as UAF-9 | stxlib `proofs/genmc/stx_minmallocpp_ownership.c` | `stx_minmallocpp` | **REC** |
| DF-6 | The page bitmap's free and remote bits are exactly the free and remotely released blocks, through make, take, release, remote release and collect. | ESBMC 8.6 harness `harness_page_bitmap` (up to 2 words, 8 operations), VERIFICATION SUCCESSFUL on the M4 2026-11-29, recorded in `proofs/REPORT.md` | stxlib `proofs/esbmc/stx_minmallocpp_bitmap.cpp` | `stx_minmallocpp`, within the bounds | **INT** |
| DF-7 | No double free in STXlib's tests. Evidence. | ASan over the whole suite | stxlib `ci.yml` job `linux-glibc (asan)` | STXlib, Linux x86-64 | **CI** |

Residual gaps: DF-6's run is recorded as text, not hash-checked, so a change
to `heap.cpp` does not invalidate it mechanically; GUI.Forms' double frees
are covered only by its sanitizer run (UAF-7, INT); STXC-CPP-5 (ownership stated in the result) is a
judgment rule (section 4.3), not a check.

### 2.3 Leaks

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| LK-1 | STXlib's tests leak nothing, and a dlclosed module that links `stxlib_state` statically leaves nothing for LSan. Evidence. | LSan (ASan leg on Linux) and the step "Module unload under LSan (static state)" (`stxlib_allocator_unload_tests`) | stxlib `ci.yml` job `linux-glibc (asan)` | STXlib, Linux x86-64 | **CI** |
| LK-2 | GUI.Forms' tests leak nothing outside the suppressed system libraries. Evidence. | LSan in the sanitizer tree; 84 suppressions, all host libraries (X11, xcb, fontconfig, glib, atk and the like) | gui_forms `tools/sanitizer/lsan.supp` | GUI.Forms, Linux and macOS | **INT** |
| LK-3 | Process exit releases no first-party state, by design; statics in `src/` follow the exit-releases-nothing rule. | `tools/check_exit_statics.py` (through `check_lifetime_rules.py`); stxlib `AGENTS.md` ("Process termination releases none of our state") | gui_forms job `house-style` | GUI.Forms `src/` | **CI** |
| LK-4 | The allocator loses no released block under weak memory. | as UAF-9 | stxlib | `stx_minmallocpp` | **REC** |
| LK-5 | A hardened program's memory is one block sized at build time; the fixed-region allocator objects reach no mapping call. | `STXLIB_MINMALLOCPP_FIXED_REGION` (built in every configuration) and the object-surface check `stxlib_stx_minmallocpp_fixed_surface` | stxlib `CMakeLists.txt:339-361`, `tools/object_surface/stx_minmallocpp_fixed.toml` | STXlib, POSIX families with Ninja or Makefiles | **CI** |
| LK-6 | GUI.Forms' high-integrity tree builds against the fixed region (`GUI_FORMS_HIGH_INTEGRITY_MEMORY`) and its programs hold exactly what they reach. | `cmake/HighIntegrity.cmake`; `tools/ci_build.py --high-integrity`; `gui_forms_high_integrity_surface` | gui_forms; no workflow builds the high-integrity tree | GUI.Forms high-integrity | **INT** |
| LK-7 | Each thread's records are created on first access and released exactly once. | argued; tested | stxlib `proofs/REPORT.md` (`thread_records.hpp`: "not yet proved") | STXlib | **GAP** |

Residual gaps: leaks in host libraries are suppressed, not checked; the
post-start-up allocation measurement (summary G2;
`include/gui_forms/allocation/allocation_sites/allocation_sites.hpp`)
exists, but no recorded run sizes the block, so the block size of LK-6 is a
setting, not a measured bound.

### 2.4 Out-of-bounds access (CERT CTR50-CPP, CTR52-CPP)

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| OOB-1 | Every access of the generated FFT kernels (offset and width, SIMD lanes included) is within its buffer; the generator writes nothing on a miss. | by construction: `tools/fft/gen_walk_small.py` checks every emitted access; `static_assert(P::L == L)` ties the lane width; nine planted misses refused | stxlib ctest `stxlib_fft_walk_generator`, `stxlib_fft_walk_generator_self_test` | `walk_small_f32.inc`, `walk_small_f64.inc` | **CI** |
| OOB-2 | Every lane load and store of the hand-ported FFT kernels is within its extent, for every power-of-two size to 2^16 on every SIMD tier, and above the cap by the uniformity argument. | exhaustive checked execution: `STXLIB_FFT_CHECKED_LANES` with `tests/fft_checked_lanes_tests.cpp`; argument in `proofs/REPORT.md` "stx_fft lane extents" | stxlib; the option is OFF by default and in no CI leg; REPORT.md: "to be run" | `lanes.inc`, `walk_lanes.inc`, `dit.inc`, `dif.inc`, `bodft.inc`, `walk.inc` | **GAP** |
| OOB-3 | The FFT's scalar subscripts and the about 88 intrinsic loads that bypass `lanes.inc` stay in range. Evidence. | ASan over the same exhaustive run | stxlib `proofs/REPORT.md` ("to be run") | `dif.inc`, `bodft.inc` | **GAP** |
| OOB-4 | The allocator's size classes, alignment rule, block index and run lists are correct for every size in their domains. | ESBMC 8.6 harnesses `harness_class_of`, `harness_alignment_rule`, `harness_block_index`, `harness_run_list_floor`, VERIFICATION SUCCESSFUL 2026-11-29 (`--no-unwinding-assertions`); the class table's invariants `static_assert`ed | stxlib `proofs/esbmc/stx_minmallocpp.cpp`, `proofs/REPORT.md` | `layout.hpp`, `page.hpp`, `region.hpp` | **INT** |
| OOB-5 | Every free run of the allocator's region is maximal, tagged at both ends and filed in the list of its length. | argued in `region.hpp`; no harness | stxlib `proofs/REPORT.md` ("not yet proved") | `region.cpp` | **GAP** |
| OOB-6 | STXlib's containers refuse an out-of-range request through the predicate generated from their declaration, before any write. | IC declarations (`vector.ic.toml`, `buffer.ic.toml`, `frozen_map.ic.toml`, `frozen_text_map.ic.toml`); obligations Vector 10/10, Buffer 1/1, FrozenMap 2/2, FrozenTextMap 2/2 discharged; the engine in CI with 200 cases (the gate's recorded run: 20,000 legal and 20,000 misuse) | stxlib `proofs/ic/GATE.md`; ctest `stxlib_ic_declarations`, `stxlib_ic_engine_run` | STXlib containers | **CI** |
| OOB-7 | A push or insert into reserved capacity never reallocates: missing capacity or a reallocation fails fast at the named site. A `string_view` slice at a proven offset asserts the range. | `push_within_capacity`, `insert_within_capacity`, `text_slice` | gui_forms `src/core/failure/proven_calls.hpp`; tests `gui_forms_fail_fast_push_within_capacity`, `gui_forms_fail_fast_text_slice` on gui_forms_tests rollup 1 `cf8f929f` | GUI.Forms | **PEND** |
| OOB-8 | Every numeric or index property declares its range or a type that is its range. | `tools/check_property_ranges.py` over `PropertyRange` (`include/gui_forms/binding/property_range/property_range.hpp`) | gui_forms; the script is in no workflow and no test | GUI.Forms property tables | **GAP** |
| OOB-9 | Out-of-range values through every door of every property table leave the program sane or stop it at once through `fail_fast`. | the property-range engine `gui_forms_property_range_tests` and libFuzzer target `property_range`; under ASan and UBSan in the sanitizer tree | gui_forms_tests rollup 1 `cf8f929f`, `cmake/sections/main.cmake:1090-1097`, `cmake/sections/fuzzers.cmake:90` | GUI.Forms | **PEND** |
| OOB-10 | The parsers (XML, JSON, theme sheets, RTF, PNG, deflate and inflate, Vorbis, markdown, dock layout, form documents, help books, clipboard images) survive hostile input. Evidence. | libFuzzer targets under ASan and UBSan | gui_forms_tests `.github/workflows/fuzz-smoke.yml` (weekly, Saturday 04:37 UTC, and by dispatch) | GUI.Forms parsers | **CI** |
| OOB-11 | A bounded XML read or write never exceeds its storage: running out is a named refusal (`node_storage_exceeded`, `attribute_storage_exceeded`, `arena_storage_exceeded`, `entity_storage_exceeded`, `output_storage_exceeded`, `depth_exceeded`). | `xml::Storage`, bounded `Writer`; tests | stxlib `include/stxlib/xml.hpp`; ctest `stxlib_xml_bounded_tests` (every build) | `stxlib::xml` | **CI** |
| OOB-12 | Every call-graph cycle in GUI.Forms either names the enforced limit constant and its stack per level, or carries a reviewed re-entry verdict. | smell E1 `recursion`: 138 `recursion-bound:` annotations, 108 cycles imported from the audit, 18 re-entry verdicts | gui_forms `tools/check_stxc_smells.py`, `tools/stxc_smells/recursion*.txt`; job `house-style` | GUI.Forms | **CI** |
| OOB-13 | The same for STXlib's cycles (6 live of the audit's 13; 5 annotated, 1 verdict). | smell E1 with ctest `stxlib_stxc_smells` | `claude/stxc-leftovers` stxlib `2f59360` | STXlib | **PEND** |
| OOB-14 | No out-of-bounds access or other undefined behaviour in STXlib's tests. Evidence. | ASan and UBSan (`-fno-sanitize-recover=all`) | stxlib `ci.yml` job `linux-glibc (asan)` | STXlib, Linux x86-64 | **CI** |
| OOB-15 | The same for GUI.Forms' tests. Evidence. | ASan and UBSan in the sanitizer tree | as UAF-7 | GUI.Forms, Linux and macOS | **INT** |

Residual gaps: OOB-2 and OOB-3 have every piece but the run; the GUI.Forms
property gate (OOB-8) exists and runs nowhere; the stack figures of OOB-12
were measured once at `6ebed1b4b` (arm64, `-O3`) and are not re-measured by
CI.

### 2.5 Null dereferences

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| NUL-1 | Each C ABI entry refuses a null argument its declaration forbids, as declared, in every admitted state. | the IC fuzz table: misuse blocks with a parameter nulled, run by the engine in legal and misuse modes with the state query as oracle | gui_forms `tools/ic_abi_fuzz.py`, `tools/ic/abi_fuzz.toml`; gui_forms_tests `cmake/sections/c_abi.cmake:248-255` (`gui_forms_ic_abi_fuzz_tests`); job `tests` | the C ABI | **CI** |
| NUL-2 | No null dereference in STXlib's tests. Evidence. | UBSan (`null`, `nonnull-attribute`, `returns-nonnull-attribute` are in `undefined`) and ASan | stxlib `ci.yml` job `linux-glibc (asan)` | STXlib, Linux x86-64 | **CI** |
| NUL-3 | The same for GUI.Forms. Evidence. | UBSan and ASan in the sanitizer tree | as UAF-7 | GUI.Forms | **INT** |
| NUL-4 | The analyser's `core.NullDereference`, `core.NonNullParamChecker` and `nullability.*` report nothing unreviewed. | `tools/check_analyzer.py` (the branch's K1 triage also fixes a real dangling pointer in `RuleSet::offer`) | `claude/stxc-leftovers` `ff3330151` | GUI.Forms, Linux x64 | **PEND** |
| NUL-5 | Pointer and integer conditions are written out (`p != nullptr`, `n != 0`), so a test for null is always visible. | wave 2 sweep pass `implicit-bool`, strict (owner, 2026-11-29: "bool conversion: strict") | `claude/stxc-wave2-sweep` (`tools/stxc_passes/`) | GUI.Forms, STXlib, stx | **PEND** |
| NUL-6 | Public signatures take no nullable raw pointer for an optional value. | none (house style sections 2 and 3, review only) | | | **GAP** |

### 2.6 Uninitialized reads (CERT EXP53-CPP)

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| UNI-1 | GUI.Forms compiles without a `-Wuninitialized` or `-Wsometimes-uninitialized` warning. | `-Wall -Wextra` (`cmake/Hardening.cmake`) with `-Werror` (`GUI_FORMS_WARNINGS_AS_ERRORS=ON`, `tools/ci_build.py:335`) | gui_forms; every native build job | GUI.Forms, four platforms | **CI** |
| UNI-2 | The same for STXlib. | `-Wall -Wextra -Wpedantic -Wconversion -Wshadow` are warnings only; STXlib's only `-Werror` is `thread-safety` | stxlib `CMakeLists.txt:145-160` | STXlib | **GAP** |
| UNI-3 | Every variable is initialised at its declaration. | wave 2 sweep pass `initialised` (clang-tidy fix-its; the FFT kernels exempt, covered by OOB-1 and OOB-2) | `claude/stxc-wave2-sweep` | GUI.Forms, STXlib, stx | **PEND** |
| UNI-4 | The analyser's `core.uninitialized.*` reports nothing unreviewed. | `tools/check_analyzer.py`; the K1 run's EXP53-CPP count was 0 (audit `tools/compliance/BASELINE_INPUTS.md`) | `claude/stxc-leftovers` `ff3330151` | GUI.Forms, Linux x64 | **PEND** |
| UNI-5 | No read of uninitialised memory at run time. | MemorySanitizer | not run in any repository | | **GAP** |
| UNI-6 | Static tables are constant-initialised: no dynamic initialisation and no allocation before `main`. | clang-tidy `cert-err58-cpp` as a gate | gui_forms `tools/check_cert_tidy.py` (`CHECKS = ('cert-err33-c', 'cert-err58-cpp')`), run by `tools/ci_build.py` on the plain Linux x64 tree | GUI.Forms first-party units, Linux x64 | **CI** |
| UNI-7 | The allocator's tables in zero pages from the host are objects: every table type is implicit-lifetime, checked at compile time. | `static_assert`s (trivially default-constructible and destructible, lock free in place) in `page.hpp`, `region.hpp`; the remaining assumption (the standard does not name `mmap` among operations that create objects) is stated | stxlib `proofs/REPORT.md` ("the region tables") | `stx_minmallocpp` | **CI** |

Residual gaps: no MSan; STXlib's warnings do not fail its build; the GUI.Forms
half of UNI-3 waits for rollup 2 and its 13 clang baselines start as
`# state: pending`.

## 3. The other STXC areas

### 3.1 CERT C++ coverage

The audit tool covered 39 of about 83 CERT C++ rules, plus ERR33-C and
ENV33-C, and ran the path-sensitive analyser only in the K1 re-run (ledger
B1). CERT C is not run: GUI.Forms has no C sources (owner, 2026-11-28). The
compliance ratchet (`~/Developer/work/audit/tools/compliance/test_compliance.py`,
baseline taken at GUI.Forms `6ebed1b4b`) runs in the audit workspace only,
not in CI. This table maps the CERT rules STXC acts on to their claims.

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| CERT-1 | A C library result whose failure matters is checked; a result discarded on purpose is `static_cast<void>(...)` with a reason (ERR33-C, STXC-CPP-4). | clang-tidy `cert-err33-c` as a gate | gui_forms `tools/check_cert_tidy.py`; `tools/ci_build.py` (Linux x64, plain tree; a pull request checks the units it can affect) | GUI.Forms first-party | **CI** |
| CERT-2 | No floating-point loop counter (FLP30-C, JSF AV 197, STXC-CPP-7). | rule `float-loop-counter` | gui_forms `tools/std_rules.toml`; `tools/check_std_rules.py`, job `house-style` | GUI.Forms `src include examples demo lab` and two tools | **CI** |
| CERT-3 | The same for STXlib and stx. | none: STXlib's `tools/check_std_rules.py` has no such rule | stxlib | STXlib, stx | **GAP** |
| CERT-4 | No bare `abort`, `terminate`, `_Exit` or `quick_exit`; every defect stop reports through `fail_fast` (ERR50-CPP, STXC-CPP-6). The automation runner's exit status is the one allowed site. | rule `bare-termination` with one `[[allow]]` | gui_forms `tools/std_rules.toml`, job `house-style` | GUI.Forms | **CI** |
| CERT-5 | The same for STXlib and stx. | none | | STXlib, stx | **GAP** |
| CERT-6 | No code is unreachable (MSC12-C, JSF AV 186). | `-Werror=unreachable-code -Werror=unreachable-code-return` | gui_forms `CMakeLists.txt:3091-3098`; native builds (Clang) | GUI.Forms | **CI** |
| CERT-7 | A `noexcept` function provably does not throw (DCL57-CPP, ERR55-CPP, STXC-CPP-1). | clang-tidy `bugprone-exception-escape` (summary A5, G-EXC-3) | not in the gate's `CHECKS`; the A5 fixes landed in rollup 1 (`src/core/failure/proven_calls.hpp` and the fail-fast gates), but nothing holds them | GUI.Forms | **GAP** |
| CERT-8 | A non-character object is not read through a different character type, and `const` removed is not written through (EXP55-CPP, the aliasing half of JSF AV 182). | gate G3: the Clang plugin's cast pass, a compile error at the cast | gui_forms `tools/localizable_plugin/cast_pass.hpp`, `cmake/LocalizablePlugin.cmake` (on by default; off for Emscripten; a toolchain that cannot load the plugin builds without it) | GUI.Forms first-party | **CI** |
| CERT-9 | No use of a moved-from object (EXP63-CPP). | analyser `cplusplus.Move` | `claude/stxc-leftovers` | GUI.Forms | **PEND** |

Recorded deviations (MEM52-CPP, ERR50-CPP-EX1, DCL50-CPP-EX1, OOP50-CPP,
DCL51-CPP) are in section 4.4.

### 3.2 Casts and the one conversion path

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| CAST-1 | No raw `reinterpret_cast`, C-style pointer cast or pointer-integer cast outside the cast helpers, the host surface and the allocator zone (gate G1; JSF AV 182). | `check_casts.py` over every platform's files, zones and shrink-only allowance in `tools/cast_zones.toml` | gui_forms job `house-style`; stxlib ctest `stxlib_cast_zones` and `stxlib_cast_zones_self_test` | both | **CI** |
| CAST-2 | Each allowed cast kind is a `constexpr` helper whose static assertions reject a wrong use at compile time: `byte_view`, `address_value`, `storage_as`, `first_member_of`, the typed function handle (gate G2). | the helpers | stxlib `include/stxlib/casts.hpp` | both (GUI.Forms uses STXlib's) | **CI** |
| CAST-3 | Every remaining cast that could break lifetime, alignment, representation, provenance or a caller-supplied layout (S1 to S5) has a reviewed verdict. | `cast_smells.py`; S5 also over the C ABI record walks | gui_forms `tools/cast_smells_baseline.txt` (4); stxlib `tools/cast_smells_baseline.txt` (215); job `house-style`, ctest `stxlib_cast_smells` | both | **CI** |
| CAST-4 | A raw `dynamic_cast` outside the generated C ABI catalogue has a reviewed verdict (a polymorphic downcast at a dispatch boundary). | smell E6 | gui_forms `tools/stxc_smells/dynamic_cast.txt` (69 verdicts); job `house-style` | GUI.Forms | **CI** |
| CAST-5 | A constructor callable with one argument is `explicit`, or has a reviewed verdict. | smell E5 | gui_forms `tools/stxc_smells/implicit_ctor.txt` (13 verdicts); STXlib's 8 verdicts on `claude/stxc-leftovers` | GUI.Forms (CI); STXlib (PEND) | **CI** |
| CAST-6 | Property values convert through one path: `type()` and `as_type(...)` on PropertyCell and PropertyView (ledger B10, summary H1); a new hand-written value conversion is flagged. | smell trigger `tools/check_value_conversions.py`, verdicts `tools/value_conversion_verdicts.txt` (3) | gui_forms; the script is in no workflow and no test. `as_type(` appears at 48 sites in `src` and `include` | GUI.Forms | **GAP** |
| CAST-7 | No product is computed in `int` from a promoted unsigned operand narrower than `int` (`uint16_t`, `unsigned short`, `char16_t`) when the operands' ranges let it exceed `INT_MAX` (integrity upgrade 3.1). | sweep pass `narrow-multiply` (`stxc_rewrite`); sees `*` and `*=` with their operands' types and constant values; ranges come from those, not from data flow, so a bounded variable is reported as its type's range | `claude/conversion-bans` (`tools/stxc_passes/`), baseline empty | both, units of one build | **PEND** |
| CAST-8 | No array decays to a pointer unless something re-establishes its bound: a named helper the decay is in, or an extent check that registers the array (a local made from it by a named extent check, earlier in the same block or an enclosing one: the FFT kernels' `CheckedLocalExtent`, STXC C2). A subscript, a string literal and `__func__` are not decays of a bound (integrity upgrade 3.2). | sweep pass `array-decay`, helpers and extent checks in `passes.toml`; sees each decay and the helper declarations in its function; `&array[0]` and `std::data` lose a bound unseen, and a registration is trusted, not checked against the accesses (the checked-lane run checks those) | as CAST-7; baseline empty, existing sites not yet fixed | both, units of one build | **PEND** |
| CAST-9 | No implicit conversion leaves a view of a dead object, and none is undefined: no view (`std::span`, `std::string_view`, the STXlib views, the borrow types, a `gsl::Pointer`) made implicitly from a temporary owner when the view outlives the statement and -Wdangling does not see it; no `std::unique_ptr` with the default deleter made, assigned or reset from a derived class whose base has no virtual destructor; no `std::string` or `std::string_view` from a character pointer that may be null (integrity upgrade 3.3: the dangerous conversions only; a safe implicit conversion is allowed). Implicit narrowing and sign changes, through a user-defined conversion included, are the D1 `narrowing` sweep pass's (`-Wconversion`, `-Wsign-conversion`); a view -Wdangling sees is the lifetimebound gate's; neither is reported again. | sweep pass `dangerous-conversion`; sees the conversion's source expression and the statement around it; misses a view kept through a by-value parameter of another object (stored by a constructor), a pointer proved non-null by a check before it, comparisons and `find` with a character pointer, and owners other than `std::unique_ptr` | as CAST-7; baseline empty | both, units of one build; the checked-borrow build is not read | **PEND** |
| CAST-10 | No derived-to-base conversion goes through a virtual base, except of an object named by value or inside a named helper (integrity upgrade 3.4). | sweep pass `virtual-base`; sees each conversion's operand: a variable that is not a reference or pointer, or a temporary, is alive by its own expression; every other operand is reported whether or not its object is alive (no liveness is followed) | as CAST-7; baseline empty | both, units of one build | **PEND** |

### 3.3 Exceptions and fail-fast

STXC-EXC (ledger B11): an exception is allowed when it ends in a result, a
refusal or a `fail_fast` at a declared edge (C ABI entry points, MCP
handlers, event dispatch, host callbacks, thread entry functions, a
program's `main`, STXlib's gates; the list is `tools/exception_edges.toml`
in gui_forms). STXlib's own code is the zero-throw profile of the same rule.

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| EXC-1 | STXlib builds every target with `-fno-exceptions` in the no-exceptions configuration, and its objects reference no exception runtime outside the recorder files. | the `no-exceptions` leg; `tools/check_no_exceptions.py` with a probe that must show references, so the scan cannot pass by not seeing them | stxlib `ci.yml` job `linux-glibc (no-exceptions)`; ctest `stxlib_no_exception_symbols` | STXlib | **CI** |
| EXC-2 | `catch (...)` appears only in a declared edge (smell E4). | `check_exception_edges.py catch-all`, shrink-only baseline of the known sites being removed | gui_forms `tools/catch_all_baseline.txt` (301 sites), run by `tools/check_lifetime_rules.py`, job `house-style` | GUI.Forms | **CI** |
| EXC-3 | Every handler in a declared edge ends in a failure result, a refusal or `fail_fast` (G-EXC-2). | `check_exception_edges.py handlers` | gui_forms `tools/edge_handler_baseline.txt` (22 sites); job `house-style` | GUI.Forms | **CI** |
| EXC-4 | Every throw is caught on every path or reaches a declared edge; no exception type leaves a `noexcept` function, a destructor or an edge (G-EXC-1). | `check_exception_edges.py graph` over `tools/exception_graph` facts | gui_forms; the facts extractor and the check exist, the baseline is empty, and no workflow or test runs them | GUI.Forms | **GAP** |
| EXC-5 | A listener that throws during a `noexcept` teardown is reported through `fail_fast` and stops the program (STXC-CPP-2; owner: "I accept fail fast stop"). | `call_object_failing_fast`, `emit_failing_fast` in `src/core/failure/fail_fast.hpp`; test `gui_forms_fail_fast_object` | gui_forms; the test on gui_forms_tests rollup 1 | GUI.Forms | **PEND** |
| EXC-6 | Every entry from the operating system goes through a fail-fast gate. | `tools/check_native_boundaries.py` (baseline empty) | gui_forms_tests `main` `cmake/sections/main.cmake:559-562`; job `tests` | GUI.Forms hosts | **CI** |
| EXC-7 | A fail-fast report completes while another thread holds the console lock or a C stream's lock: the default reporter writes with no lock, no C stream flush and no allocation, once per process. | the contract in `include/stxlib/fail_fast.hpp` and `src/core/failure/fail_fast.hpp:66`; death tests `reporter_contract`, `reporter_nested`, `callback_frames` | stxlib `tests/death_tests.cpp` (ctest `stxlib_death_*`, every leg); GUI.Forms' case `gui_forms_fail_fast_locks_held` is on gui_forms_tests rollup 1 | the tested paths | **CI** |
| EXC-8 | The report path allocates nothing and takes no lock on every path (not only the tested ones). | none mechanical: no object-surface check covers `fail_fast` | | STXlib, GUI.Forms | **GAP** |

### 3.4 Concurrency

The principle (STXC-CONC, ledger B5 and B6): concurrency is correct by
design and proved at build time; runtime validation beyond that is itself a
defect. Owner: "everything that touches threading must be proven
concurrency-safe", ownership across threads first.

The wait rule (owner, 2026-11-29; `DECISIONS_2026-11-29_io.md`): correctness
comes from construction. Every wait can be ended by its owner (a cancel
reaches it without queuing behind it and stays set); lifetimes are
structured (cancel before join); no thread waits on the thread that must
wake it. Timeouts are optional application policy, never a safety
mechanism. Hang detection is progress-based and in one place (section 3.7).
The owner rejected the earlier draft that required a deadline on every wait
("bounding and deadlining is ceremonial").

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| CONC-1 | Guarded data is touched only with its lock held, and a lock taken is released, in every STXlib target. | Clang thread-safety analysis, `-Werror=thread-safety`, on by default under Clang (`include/stxlib/thread_safety.hpp`); self-test that the misuse does not compile | stxlib `CMakeLists.txt:145-160`, ctest `stxlib_thread_safety_gate`, `stxlib_thread_safety_gate_refuses` (WILL_FAIL) | STXlib, Clang builds | **CI** |
| CONC-2 | The same for GUI.Forms, with the UI thread as a capability so touching a control off the UI thread does not compile (summary F1). | none: GUI.Forms carries no thread-safety annotations and no `-Wthread-safety`; the runtime `WrongThreadError` is the only check | | GUI.Forms | **GAP** |
| CONC-3 | Every mutable global or static local is atomic, thread-local and trivially destructible, guarded by an annotated lock, or written only before threads start behind a constant-initialised flag (F4; JSF AV 207). | `check_globals.py`, shrink-only allowance | gui_forms `tools/globals_allowance.txt` (35), job `house-style`; stxlib ctest `stxlib_globals` (allowance 33) | both | **CI** |
| CONC-4 | GUI.Forms reaches threads, locks, waits, stop tokens and file operations only through STXlib (the shield). | `check_std_rules.py` rules `std-threads`, `std-atomic-wait`, `std-stop-token`, `std-files`; allowance empty | gui_forms `tools/std_rules.toml`, job `house-style` | GUI.Forms | **CI** |
| CONC-5 | The allocator's ownership protocol is correct under every interleaving with up to two forced preemptions, sequentially consistent, two threads, five scenarios. | the interleaving checker (the allocator's own code, each shared-memory step a hand-over) | stxlib `tests/stx_minmallocpp_interleave.cpp`; ctest `stxlib_stx_minmallocpp_interleave` (POSIX) | `stx_minmallocpp` | **CI** |
| CONC-6 | The allocator's ownership, the I/O lanes and the I/O cancel race are correct under weak memory (RC11). | three GenMC records (UAF-9, UAF-12, UAF-13) | stxlib `proofs/ic/model_checks.json` | as recorded | **REC** |
| CONC-7 | A context's cancel never loses a waiter's wake (weak memory). | GenMC model `proofs/genmc/stxlib_context_wake.c` (2 scenarios, 1 broken variant), declared in `tools/ic/model_checks.toml` as `stxlib.context.wake_never_lost`; the run is not recorded | stxlib `claude/io-migration-2` `36fb2a37e` | channels' context wait | **PEND** |
| CONC-8 | Channels, `AtomicPool` and the atomic waits are correct under weak memory (summary F2). | none beyond CONC-7's part of channels: AtomicPool's IC obligations (17/17) are sequential | stxlib | STXlib | **GAP** |
| CONC-9 | No data race in STXlib's tests. Evidence. | TSan, two legs splitting the suite | stxlib `ci.yml` jobs `linux-glibc (tsan-1)`, `(tsan-2)` | STXlib, Linux x86-64 | **CI** |
| CONC-10 | No data race in GUI.Forms' whole suite (F5). Evidence. | `tools/abi_tsan.py --set whole`; the last recorded run (2026-11-29, 659 tests) had one report, fixed in STXlib's allocator (`src/state/allocator.cpp`, the per-process value made atomic), and 16 failures, all macOS host probes and timeouts | gui_forms `tools/abi_tsan.py`; gui_forms_tests `tools/abi_tsan.py` | GUI.Forms, Linux and macOS | **INT** |
| CONC-11 | Every blocking wait in GUI.Forms and STXlib is registered with its class (host-idle, host-modal, host-unbounded, worker-idle, lock, disk, runtime, abandoned, join, peer, legacy-io, drain) and a reason, and no raw blocking I/O call sits outside the I/O layer's backends (STXC-CONC-W rules 1 to 4, lexically). | `tools/check_wait_rules.py` with shrink-only baselines (gui_forms `manifests/wait_baseline.txt` 43 lines; stxlib `tools/wait_baseline.txt` 40 lines) and in-source `// stxc-wait:` registrations (22 and 23) | `claude/io-migration-2`: gui_forms `native.yml` job `house-style`; stxlib ctest `stxlib_wait_rules` | both | **PEND** |
| CONC-12 | A worker never calls a synchronous `invoke` on the UI thread while the UI thread joins it. | documented contract (`background_worker.hpp:94-99`), not enforced | gui_forms | GUI.Forms | **GAP** |

### 3.5 The I/O layer: state machines, lanes and cancellation

STXlib's I/O layer (`include/stxlib/io.hpp`, `src/core/io.cpp`,
`docs/dev/io_layer.md`; rollup 1) is one loop per I/O thread, readiness on
every OS with STXlib-owned receive windows, atomically managed send lanes
(a free bitmask claimed with ctz and compare-exchange, an order ticket from
one `fetch_add`, gather in ticket order) and IOCP with zero-byte probes on
Windows. Cancellation is by construction: the cancel is a posted fact the
loop reads before it sleeps, never a call that queues behind the blocked
operation.

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| IO-1 | The five declared machines (Lane, ListenerMachine, StreamLife, ReceiveDirection, SendDirection) refuse every undeclared transition through their generated checks; their obligations are discharged (29/29, 33/33, 26/26, 106/106, 90/90). | IC declarations beside `src/core/io/`; `tools/ic_declarations.py`, `tools/ic_deduce.py` | stxlib `proofs/ic/GATE.md`; ctest `stxlib_ic_declarations`, `stxlib_ic_deductions` | the I/O layer | **CI** |
| IO-2 | The lanes keep producers' order and lose no message under weak memory. | as UAF-13 | stxlib `proofs/genmc/stxlib_io_lanes.c` | | **REC** |
| IO-3 | A cancel reaches the waiting I/O thread without queuing behind it, and a slot is released only after its last wake (one IOCP packet per started operation). | as UAF-12 | stxlib `proofs/genmc/stxlib_io_cancel.c` | | **REC** |
| IO-4 | The I/O layer's tests pass under ASan, UBSan and TSan. Evidence. | `stxlib_io_tests`, `stxlib_io_machines_tests` | stxlib ctest in every leg | Linux x86-64 legs; other families plain | **CI** |
| IO-5 | `Loop`, `LoopThread` and `Stopping` meet their declared obligations. | IC; 17/18, 1/3 and 1/2 discharged, the open ones covered by named tests | stxlib `proofs/ic/GATE.md` | | **GAP** |
| IO-6 | The poll fallback backend (`STXLIB_IO_POLL`) behaves as the epoll and kqueue backends. | the same tests in a poll configuration | in no CI leg | Linux, macOS | **GAP** |
| IO-7 | The MCP server, the attach bridge, the endpoints, the command folder and hosted content run on the I/O layer, with the Windows endpoint on named pipes, removing the three hangs the blocking-wait sweep confirmed (B1 to B3). | the migration | `claude/io-migration-2` (stxlib, gui_forms, gui_forms_tests) | both | **PEND** |

IO-5 is a gap only in the strict sense: the open obligations are named and
covered by tests (`tests/io_tests.cpp`), which are evidence, not proof. The
block engine has not run over the I/O components ("not run" in GATE.md's
states-reached column).

### 3.6 Bounded XML

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| XML-1 | The bounded reader and writer reach no allocation: their objects' undefined symbols are a listed set with no allocator, `malloc` or `operator new`. | object-surface check | stxlib `tools/object_surface/xml_bounded.toml`; ctest `stxlib_xml_bounded_surface` (POSIX, Ninja or Makefiles) | `stxlib::xml` bounded | **CI** |
| XML-2 | With `STXLIB_XML_BOUNDED_ONLY` a consumer cannot name `read()` or the `Utf8String` writer. | refusal compile tests (WILL_FAIL), registered in every build | stxlib `CMakeLists.txt:1429-1442` | consumers of `stxlib::xml` | **CI** |
| XML-3 | Exceeding a limit is a named refusal (OOB-11), never an unbounded allocation. | as OOB-11 | | | **CI** |
| XML-4 | Every GUI.Forms XML read and write in a high-integrity build uses storage set up at start-up and never grown; the five recursive walkers move onto `Walk` over the flat `Document`. | the consumer migration | `claude/xml-hardened-consumers` gui_forms `5f2a55722`, tests `2cf5c9a5` (local) | GUI.Forms high-integrity | **PEND** |

### 3.7 The CI hang watchdog and the budget

The budget (owner, 2026-11-29): a run takes 30 minutes; over 50 is a
problem; any test over 1 minute is a problem. Hang detection is
progress-based, in four layers (`HANG_WATCHDOG_INVESTIGATION_2026-11-29.md`).

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| WD-1 | A test program that runs past 60 seconds ends through `fail_fast`, naming the program and its last phase (layer A). | in-process watchdog armed before `main` (`GUI_FORMS_TEST_WATCHDOG`, default ON) | gui_forms_tests rollup 1 `cf8f929f`: `cmake/TestWatchdog.cmake`, `tests/support/test_watchdog.{hpp,cpp}`, `tests/test_watchdog_tests.cpp` | GUI.Forms tests that link core | **PEND** |
| WD-2 | A GUI.Forms test with no limit of its own stops at 60 seconds, and a TIMEOUT over 60 needs a listed reason (layer B). | `ctest --timeout 60` (`tools/ci_tests.py`); `tools/check_test_registration.py` (`TIMEOUT_CAP_SECONDS = 60`) | gui_forms_tests rollup 1 | GUI.Forms tests | **PEND** |
| WD-3 | An STXlib test with no limit of its own stops at 60 seconds times its tree's multiplier, and a test over 60 seconds is named in a warning. | `tools/ci_ctest.py` | stxlib, every leg | STXlib | **CI** |
| WD-4 | The build and test step is supervised: 20 minutes for the build, 10 for the tests, a 5-minute stall rule, a deadline 45 minutes after the job starts; a trip prints the unfinished tests and kills the process tree (layer C). | `tools/step_watchdog.py`, `tools/ci_tests.py` | gui_forms_tests rollup 1 | GUI.Forms tests | **PEND** |
| WD-5 | No job's limit exceeds 50 minutes, the owner's problem line (layer D, a backstop). | `timeout-minutes: 50` on the tests job | gui_forms_tests rollup 1 `tests.yml`; but gui_forms `native-platform.yml` (120 Windows, 60 others), `native.yml` `sanitizers` (120), stxlib `linux-glibc` (90), `windows` (80), `linux-aarch64` (60) exceed it | all CI | **GAP** |
| WD-6 | No STXlib test keeps a limit over 60 seconds. | none: `stxlib_fft_checked_lanes` 3600, `stxlib_xml_tests` 300 and others keep long TIMEOUTs (split after rollup 1's first measured run, `DECISIONS_2026-11-29_io.md`) | stxlib `CMakeLists.txt` | STXlib | **GAP** |

### 3.8 The reproducible toolchain

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| TC-1 | GUI.Forms builds with the pinned LLVM 23.1.7 release compiler, verified before each build. | `compiler_identity.py` step "Identify and verify LLVM release compiler" | template_harness `harness/compiler_identity.py`; gui_forms `native-platform.yml` job `build` | GUI.Forms, four platforms | **CI** |
| TC-2 | STXlib builds with the same compiler. | none: STXlib's jobs install the newest 23.1.x (apt.llvm.org, Alpine, MSYS2; GUI.Forms' own Linux jobs use the sha256-pinned release archive, template_harness `harness/linux_llvm.py`) and only warn when it is not 23.1.7 (stxlib `ci.yml` header) | stxlib | STXlib | **GAP** |
| TC-3 | Every GUI.Forms platform links with lld of the pinned LLVM. | `-fuse-ld=lld --ld-path=<pinned>` | gui_forms `cmake/llvm.cmake:93`, `cmake/llvm-windows-msvc-own.cmake:120` | GUI.Forms | **CI** |
| TC-4 | The SDK carries plain machine code: link-time optimisation is off by default and on only for high-integrity and final release links (owner, 2026-11-29: "lets pin lld"). | `GUI_FORMS_LTO` default OFF; `cmake/HighIntegrity.cmake` sets it ON | gui_forms `CMakeLists.txt:256-264` | GUI.Forms SDK | **CI** |
| TC-5 | The Windows build reads only STXlib's own C and C++ runtime and the system DLLs: no link names `ucrtbase.lib`, and no program or DLL imports `ucrtbase.dll`, an `api-ms-win-crt-*` forwarder or any other C or C++ runtime DLL. | `own_runtime.py evidence` (include list, link commands, link maps, import tables) | gui_forms `native-platform.yml` step "Prove the Windows build read only the own runtime" | Windows x64 and arm64 (the same runtime) | **CI** |
| TC-6 | The C ABI library imports only the operating system's libraries, and one compression and one PNG implementation are linked. | gui_forms `cmake/CheckSystemImports.cmake`, run by gui_forms_tests (`cmake/sections/c_abi.cmake`; for high-integrity programs `cmake/HighIntegrityTests.cmake`, INT); link-map step "Prove one compression and PNG implementation in the link map" | gui_forms_tests job `tests`; gui_forms `native-platform.yml` | GUI.Forms | **CI** |
| TC-7 | No build contracts floating-point operations or enables fast math. | configure-time flag check `stxlib_check_float_flags` (every target carries `-ffp-contract=off`) | stxlib `CMakeLists.txt` | STXlib | **CI** |

### 3.9 Integrity of the build

| ID | Claim | Mechanism | Where | Scope | Status |
|---|---|---|---|---|---|
| BLD-1 | From an empty directory, the real entry a person runs (`bootstrap.sh`, `bootstrap.ps1`) sets a product's workspace up, its smoke build passes, and a second run changes nothing. | the bootstrap proof | template_harness `.github/workflows/bootstrap.yml`, `harness/bootstrap_proof.py` (on a change to a bootstrap input; the push to `main` skips jobs that passed on the same tree) | every product with a `[bootstrap]` table, Windows, macOS, Linux | **CI** |
| BLD-2 | The harness GUI.Forms uses is the commit `harness.lock` pins, and that commit's own tests pass once per pin. | `harness-checkout` action; receipt keyed on the pinned commit | gui_forms `native.yml` job `house-style` ("Check the pinned harness") | GUI.Forms | **CI** |
| BLD-3 | Generated outputs are current: control registry, C ABI bindings and class tables, IC declarations, control schema, stock anatomies, library docs. | each generator's `--check` | gui_forms `native.yml` job `house-style` | GUI.Forms | **CI** |
| BLD-4 | A reused validation is for the identical tree: every tracked input and the build environment are fingerprinted. | `ci_reuse.py`, `ci_promote.py` | template_harness; gui_forms `native-platform.yml` | GUI.Forms | **CI** |

## 4. Gates, smells, judgment rules and deviations

This is section L of the STXC audit summary. Rule numbers: the CERT
identifiers are the public CERT wiki's and the JSF AV numbers the public
document's; the AUTOSAR and MISRA numbers come from the audit's rule table
(`tools/compliance/rules.py` in the audit workspace), written from memory of
those documents, and must be checked against licensed copies before they
are cited elsewhere.

### 4.1 Gates

A gate fails the build or the CI job on a violation. "Status" is the
gate's own, in the claim scale above.

| Gate | Check | Rules covered | CI job | Status |
|---|---|---|---|---|
| Warnings are failures | `-Werror` with `-Wall -Wextra` (`GUI_FORMS_WARNINGS_AS_ERRORS`) | whatever the warnings cover | gui_forms native builds | CI (GUI.Forms); GAP (STXlib) |
| Dangling views | `-Werror=dangling-gsl`, `-Werror=dangling-assignment-gsl`, `-Werror=self-assign` | CERT EXP54-CPP in part | gui_forms native builds | CI |
| D1 unreachable code | `-Werror=unreachable-code`, `-Werror=unreachable-code-return` | JSF AV 186; MISRA 0.0.1; CERT MSC12-C | gui_forms native builds | CI (GUI.Forms); GAP (STXlib, stx) |
| D1 float loop counters | `check_std_rules.py` `float-loop-counter` | CERT FLP30-C; JSF AV 197 | gui_forms `house-style` | CI (GUI.Forms); GAP (STXlib, stx) |
| D1 bare termination | `check_std_rules.py` `bare-termination` | CERT ERR50-CPP; MISRA 18.5.2 | gui_forms `house-style` | CI (GUI.Forms); GAP (STXlib, stx) |
| D1 one declarator | sweep pass `one-declarator`; generated FFT by C1 | JSF AV 152; AUTOSAR A7-1-7; MISRA 10.0.1 | `claude/stxc-wave2-sweep` | PEND |
| D1 no comma operator | sweep pass `comma` | JSF AV 168; MISRA 8.19.1 | sweep | PEND |
| D1 no C-style casts | pointer casts: `check_casts.py`; all others: sweep pass `c-style-cast` | JSF AV 185; AUTOSAR A5-2-2; MISRA 8.2.2 | `house-style`; sweep | CI (pointer casts); PEND (rest) |
| D1 complete switches | `-Wswitch` under `-Werror` for a switch with no default; a default hiding enumerators: the state-machine gate, report-only since 2026-11-17 (`continue-on-error`); sweep pass `switch-default` | JSF AV 194; MISRA 9.4.2 | gui_forms native builds; `state-machines.yml` job `state-machine-gate` | CI (missing enumerators); GAP (hidden enumerators) |
| D1 `constexpr` for macros | sweep pass `macro` (verdicts: gui_forms 46, stxlib 174, stx 31) | JSF AV 29 to 31; AUTOSAR A16-0-1; MISRA 19.0.2 | sweep | PEND |
| D1 public data means struct | sweep pass `public-data-struct` | JSF AV 67; AUTOSAR M11-0-1 | sweep | PEND |
| D1 `-Wshadow` | sweep pass `shadow` (renames by a person, in batches) | AUTOSAR A2-10-1; MISRA 6.4.1 | sweep | PEND |
| D1 narrowing | sweep pass `narrowing` | AUTOSAR A4-7-1; MISRA 7.0.5, 7.0.6 | sweep | PEND |
| D1 overrider default arguments | sweep pass `virtual-default-argument`; the seven `painter.hpp` sites fixed on the sweep | MISRA 13.3.2 | sweep | PEND |
| D1 special members | sweep pass `special-members` (reviewed by hand in batches) | AUTOSAR A12-0-1; MISRA 15.0.1 | sweep | PEND |
| D1 initialised declarations | sweep pass `initialised` | AUTOSAR A8-5-0; MISRA 11.6.1, 11.6.2; CERT EXP53-CPP | sweep | PEND |
| D1 no `<cctype>` | sweep pass `cctype` | MISRA 24.5.1 | sweep | PEND |
| D1 unused entities | `-Wextra -Werror` (unused variables, parameters); sweep pass `unused` | AUTOSAR A0-1-x; MISRA 0.2.x | gui_forms native builds; sweep | CI (in part); PEND |
| D1 thrown types | sweep pass `thrown-type` | AUTOSAR A15-1-1 | sweep | PEND |
| D1 no implicit bool | sweep pass `implicit-bool`, strict | MISRA 7.0.1, 7.0.2 | sweep | PEND |
| D2 integer types | sweep pass `integer-types` (count-down and subtracting loops left as smells) | JSF AV 209; AUTOSAR A3-9-1; MISRA 6.9.2 | sweep | PEND |
| A6 static tables | clang-tidy `cert-err58-cpp` | CERT ERR58-CPP; AUTOSAR A3-3-2 | gui_forms `tools/ci_build.py` (Linux x64) | CI |
| A7 checked results | clang-tidy `cert-err33-c` | CERT ERR33-C | same | CI |
| A5 / G-EXC-3 `noexcept` | clang-tidy `bugprone-exception-escape` | CERT DCL57-CPP, ERR55-CPP; AUTOSAR A15-5-1 | none | GAP |
| G-EXC-1 escape graph | `check_exception_edges.py graph` | STXC-EXC | none | GAP |
| G-EXC-2 edge handlers | `check_exception_edges.py handlers` | STXC-EXC; CERT ERR51-CPP in part | gui_forms `house-style` | CI |
| No exceptions in STXlib objects | `check_no_exceptions.py` | JSF AV 208 (STXlib's zero-throw profile) | stxlib ctest | CI |
| Native boundaries | `check_native_boundaries.py` | CERT ERR50-CPP's exception at the host boundary | gui_forms_tests `tests` | CI |
| B2 / G1 cast zones | `check_casts.py` | JSF AV 182; AUTOSAR A5-2-4; MISRA 8.2.5 | gui_forms `house-style`; stxlib ctest | CI |
| B1 / G2 cast helpers | static assertions in `stxlib/casts.hpp` | JSF AV 182 as a closed list | every build | CI |
| B3 / G3 cast types | plugin cast pass | CERT EXP55-CPP; AUTOSAR A5-2-3; MISRA 8.2.3 | gui_forms native builds where the plugin loads | CI |
| C1 FFT generator | `gen_walk_small.py --check`, `--self-test` | CERT CTR50-CPP for the generated kernels | stxlib ctest | CI |
| C2 FFT checked lanes | `STXLIB_FFT_CHECKED_LANES` run | CERT CTR50-CPP for the hand-ported kernels | none | GAP |
| F1 thread safety | `-Werror=thread-safety` | (STXC-CONC) | stxlib every build; none in GUI.Forms | CI (STXlib); GAP (GUI.Forms) |
| F2 lock-free protocols | GenMC records, hash-checked | (STXC-CONC) | stxlib ctest `stxlib_ic_declarations` | REC (three protocols) |
| F3 allocator proofs | IC gate row, ESBMC harnesses, the three open properties | (STXC-CPP-8) | stxlib; ESBMC by hand | INT (bitmap, layout); GAP (free-run index) |
| F4 globals | `check_globals.py` | JSF AV 207; MISRA 6.7.1, 6.7.2 | gui_forms `house-style`; stxlib ctest | CI |
| F5 TSan whole suite | TSan | evidence | stxlib CI; GUI.Forms by the integrator | CI (STXlib); INT (GUI.Forms) |
| F6 analyser | `check_analyzer.py` | CERT EXP53-CPP, MEM50-CPP, EXP63-CPP and the analyser's checkers | `claude/stxc-leftovers` | PEND |
| STXC-CONC-W waits | `check_wait_rules.py` | (STXC-CONC-W) | `claude/io-migration-2` | PEND |
| H2 declared ranges | `check_property_ranges.py` | (B9 P1) | none | GAP |
| IC declarations | `ic_declarations.py check`, `ic_deduce.py check` | (house style section 2) | gui_forms `house-style`; stxlib ctest | CI |
| R5 layering | a table of allowed area directions and a check on upward references | (B8) | not written | PEND |

### 4.2 Smells

A smell is a finding that needs one human look. A person records a verdict
in the baseline; only a finding the baseline does not hold, or a baseline
line that no longer matches, fails.

| Smell | Detector | Baseline | Verdicts | Where it runs |
|---|---|---|---|---|
| S1 to S5 casts | `tools/cast_smells.py` | gui_forms `tools/cast_smells_baseline.txt`; stxlib `tools/cast_smells_baseline.txt` | 4; 215 | gui_forms `house-style`; stxlib ctest |
| E1 recursion bounds | `tools/check_stxc_smells.py recursion` | `tools/stxc_smells/recursion.txt`, `recursion_cycles.txt` | 18 verdicts; 108 cycles; 138 annotations | gui_forms `house-style` (STXlib on rollup 2) |
| E2 float equality | `check_stxc_smells.py float_equality` | `tools/stxc_smells/float_equality.txt` | 320 | gui_forms `house-style` |
| E3 unowned `new` | `check_stxc_smells.py raw_new` | `tools/stxc_smells/raw_new.txt` | 113 | gui_forms `house-style` (stx, devkit on rollup 2) |
| E4 catch-all outside an edge | `check_exception_edges.py catch-all` | `tools/catch_all_baseline.txt` | 301 known sites, shrink-only | gui_forms `house-style` |
| E5 implicit constructors | `check_stxc_smells.py implicit_ctor` | `tools/stxc_smells/implicit_ctor.txt` | 13 | gui_forms `house-style` (STXlib on rollup 2) |
| E6 raw `dynamic_cast` | `check_stxc_smells.py dynamic_cast` | `tools/stxc_smells/dynamic_cast.txt` | 69 | gui_forms `house-style` |
| H1 hand-written value conversions | `tools/check_value_conversions.py` | `tools/value_conversion_verdicts.txt` | 3 | nowhere (GAP) |
| D2 count-down loops | sweep pass `integer-types` | sweep baselines | pending | rollup 2 |
| Waits | `check_wait_rules.py` | gui_forms `manifests/wait_baseline.txt`; stxlib `tools/wait_baseline.txt` | 43; 40 lines | rollup 2 |

E4's baseline holds sites known and being removed, not reviewed verdicts;
it can only shrink.

### 4.3 Judgment rules

Only what no tool can decide (ledger A7). Each rule names the gate that
finds its candidates, where one does.

| Rule | Statement | Candidates found by |
|---|---|---|
| 1 (STXC-CPP-1) | A precondition that rules out a throw under `noexcept` is asserted through a non-throwing helper (`text_slice` and the other proven calls), never left implicit. | `bugprone-exception-escape` (not yet a gate, CERT-7) |
| 2 (STXC-CPP-5) | An operation that may or may not take ownership says which in its result ("taken", or "refused, here it is back"); the caller never infers it from a moved-from argument. | none |
| 3 (the cast kinds) | A pointer cast is a byte view, an address value, storage, a first member or a typed function handle, through its helper; the allocator and the host surface cast directly, under the smells. | G1, S1 to S5 |
| 4 (STXC-CONC) | Concurrency is correct by design and proved at build time; validation or ceremony beyond that is a defect. | F1, F2, F4 |
| 5 (the mandatory properties) | No uninitialised read, no use after free, every index in range (STXC-CPP-8), and everything that touches threading proven concurrency-safe; each module records its means. | section 2 and CONC rows |
| 6 (STXC-EXC) | An exception is allowed when by nature it ends in a result, a refusal or a fail-fast at a declared edge; try blocks are allowed where efficient and correct. | E4, G-EXC-2 (G-EXC-1 not yet run) |
| 7 (the wait rule) | Every wait can be ended by its owner; cancel before join; no thread waits on its own waker; timeouts are policy, not safety. | `check_wait_rules.py` (rollup 2) |
| 8 (sanity, not refusal) | A program is immediately sane whatever value a property is given, or stops at once through `fail_fast`; validation at every door is ceremony (ledger B9). | the property-range engine (OOB-9) |

### 4.4 Deviations

Each deviation is a rule of a published standard STXC knowingly does not
follow, with its reason. Most follow from the house style, which STXC never
overrides.

| Rule | What STXC does instead | Reason |
|---|---|---|
| CERT MEM52-CPP | The interface's own structures are not built to recover from exhaustion; content allocations are bounded and fail with a named failure; in a hardened block, interface structures stop through `fail_fast`. | House style section 2; ledger B1, B3 (F4). |
| CERT ERR50-CPP | `fail_fast` stops after reporting. | CERT's own exception ERR50-CPP-EX1. |
| CERT DCL50-CPP | A declared-only variadic overload in an unevaluated `sizeof` (STXlib `detail/construct.hpp`). | DCL50-CPP-EX1: nothing is called. |
| CERT OOP50-CPP | A virtual call in a `final` class's destructor. | It can reach only the class's own function. |
| CERT DCL51-CPP | Reserved identifiers where the host's interface uses them (`__ulock_wait`). | Host surface. |
| JSF AV 8 | C++20. | The house style fixes the language mode. |
| JSF AV 113 | Early returns. | House style section 9. |
| JSF AV 190, 191 | `continue`, and `break` outside switches. | Flat loop bodies with visible exits. |
| JSF AV 208 | Exceptions under STXC-EXC; STXlib builds without them. | Ledger B11 (one policy, two profiles). |
| JSF AV 151 | Magic numbers not adopted. | A named constant for every literal hides the formula (house style section 9; ledger B4, J4). |
| JSF AV 153 | Unions inside STXlib's vocabulary types. | They implement the result and optional types that make contradictory states unrepresentable. |
| JSF AV 178 | Downcasts through `type()` and `as_type(...)` for values; a polymorphic downcast at a dispatch boundary carries an E6 verdict. | Ledger B10 and the closing notes of 2026-11-28. |
| JSF AV 215 | Pointer arithmetic in proved kernels (C1, C2) and the allocator. | The proofs cover what the rule protects against, at no runtime cost. |
| JSF AV 17, 21, 22, 24, 25 | `errno`, signals, stdio, `getenv`, `time.h` in the host surface and the automation tools. | That code exists to talk to the operating system. |
| JSF AV 26, 31 | `#pragma once` and platform `#if`. | Every supported compiler honours `#pragma once`; platform selection has to happen somewhere. |
| JSF AV 206 | Allocation after start-up is allowed; the hardened build bounds memory with one fixed block (LK-5, LK-6); the literal rule needs strict forms (`docs/dev/strict_forms.md`). | A retained-mode toolkit allocates while it runs (ledger B3). |
| JSF AV 1, 3 | Function size and complexity reported, not gated; reviewed after the restructure. | Owner, ledger B4 (J3). |
| AUTOSAR, MISRA: switch default | A switch that names every enumerator may omit `default`. | House style section 2: omitting it keeps the compiler's warning when an enumerator is added. |
| MISRA 21.6.3 placement new | Allowed in the allocator and storage helpers. | How storage becomes an object; S1 checks each use. |
| MISRA 24.5.2 `memcpy` and kin | Allowed on trivially copyable data. | The defined way to reinterpret bytes (replaces unsafe casts, B5). |
| Signed bitwise operations | Allowed where the value is known non-negative. | Fixed-width types (D2) make the cases visible. |
| AUTOSAR A18-1-1, MISRA 11.3.1 C arrays | Allowed for fixed bounds. | House style section 11; STXlib's public headers may not use `std::` types. |
| MISRA 19.6.1 `#pragma`, 30.0.1 stdio | `#pragma once`; stdio in tools and host code. | As AV 26 and AV 22. |
| The host surface | Exempt from the portable rules, not from the checks that apply there (fail-fast entries, listed imports, S5). | Owner, 2026-11-28. |
| Process exit | Releases no first-party state. | STXlib `AGENTS.md` (termination); `check_exit_statics.py` holds it (LK-3). |
| GUI.Forms sanitizers | Run by the integrator at checkpoint fold, not on every pull request. | Owner ruling 2026-11-03 (gui_forms `AGENTS.md`, `native.yml` job `sanitizers`). |

## 5. The interdependency bounds

> **To be regenerated after the lower-diagonal restructure (R1 to R3, R5).**
> Every diagram in this section is drawn from the ecosystem audit of
> GUI.Forms `6ebed1b4b` (1.0.6), before the STXC cleanup and before the
> restructure. After R1 to R3 and R5 land, re-run the audit
> (`~/Developer/work/audit`, `tools/run_audit.sh`), regenerate with
> `python3 -B docs/integrity/generate_diagrams.py`, and rewrite the
> readings. Each subsection ends with what its diagram must show then.

The diagrams are generated, not drawn: `docs/integrity/generate_diagrams.py`
reads the audit's `out/analysis.json` (and its `tools/report/meta.json`) and
`docs/integrity/required_bounds.toml`, and writes `diagrams/*.svg` and
`diagrams/audit_digest.json`, which holds every number quoted below and the
input's SHA-256 (`56ffa3f7...`). `--check` fails when a committed diagram is
not what the inputs give. Each SVG carries its own background and palette
for light and dark pages.

How the audit counts (ledger B8; the audit's `tools/analyze.py`): a cell
counts the distinct entities of the column's area that definitions in the
row's area name. A definition belongs to the folder of its file, so a
function body living in the wrong folder inflates the count; `#include`
lines are counted separately and do not enter the matrices.

### 5.1 The layer map

![The module graph folded into its twelve layer groups](diagrams/layer_map.svg)

Reading: 15 cells sit above the diagonal, 701 entity pairs in all
(`audit_digest.json`, `layer_map.upward`). The largest is platform naming
controls (345). Core names platform (39), controls (61), generated code
(19) and in-tree programs (56). Core, platform and controls each name test
code (2 each), which a library should never do.

After the restructure the map must show: every upward cell either 0 or
listed in the R5 table with its reason; the core, platform and controls
rows naming nothing in tests or in-tree programs.

### 5.2 The six core areas today

![The six-way coupling of the core areas in the audit's best order](diagrams/six_area_today.svg)

Reading: in the order with the least upward weight (theme, display,
dispatcher, surface_root, control, window), 301 of the 1,594 cross-area
entities still point up; reangularity 0.44 and semangularity 0.52 (1 and 1
would be uncoupled); 9 of the 15 pairs depend on each other both ways, and
all six areas form one strongly connected set. The window row is mostly
SurfaceRoot's own code: `src/core/window/` holds about 470 `SurfaceRoot::`
definitions (ledger B8), which R1 moves to `src/core/surface_root/`.

After the restructure the diagram must show: the window row shrunk by the
moved definitions, the surface_root to window cell at 0, and, in the
required order of 5.3, only the one bounded pair above the diagonal.

### 5.3 The bounds still required

![Each six-area cell with its required bound and today's count](diagrams/six_area_bounds.svg)

This is the strict bound on interdependency the design still requires. The
order (theme, display, dispatcher, control, surface_root, window) and each
cell's bound come from `required_bounds.toml`, which is the seed of the R5
table, not that table. A solid frame follows from a ruling (summary R1 to
R3, ledger B8); a dashed frame follows from this order and R5's rule of no
upward references, or is proposed for R5, and waits for the owner.

The bounds:

- **Theme is a leaf**: it names nothing in control, surface_root or window
  (R3). Today: 24, 3 and 17 entities.
- **The dispatcher works on opaque wake handles** (R3): proposed 0 towards
  control, surface_root and window. Today: 2, 2, 1.
- **Control and its root are the one mutual pair** (ledger B8: "a control
  tree and its root ... That two-way relationship is the design. The defect
  is that the interface is unbounded"). Control reaches the root only
  through `detail::SurfaceTreeAccess` (today 60 entities); the root reaches
  Control's private members only through `ControlTreeAccess` (R2; today 32
  private).
- **SurfaceRoot names nothing in window** (R1 moves the presentation value
  types down). Today: 180 entities, 162 of them private.
- **Control names nothing in window** (proposed). Today: 21.
- **Every private reference that crosses an area goes through a named
  access class** (R2). Today: 918 private references across 7 cells, 573 of
  them from window into Control.

In all, 8 cells that must be 0 hold 250 entities today: 224 under rulings
and 26 under proposed bounds (`audit_digest.json`,
`six_area_bounds.violations`).

After the restructure the diagram must show: every forbidden cell at 0; the
bounded cell's references all through `detail::SurfaceTreeAccess`; no
private reference except through the named access classes. The audit tool
then needs one addition so the private count can say so: it must attribute
a reference made through an access class to that class, not to the area of
the function that calls it.

### 5.4 Friends replaced by named access

![Friend lists of the principal classes by kind](diagrams/friend_bounds.svg)

Reading: Control names 47 friends: 35 capability mixins, 2 named access
classes (`detail::ControlInputAccess`, `detail::StateFlipAccess`) and 10
other classes and functions, SurfaceRoot and Window among them. (The ledger
counted 34 capability mixins; the audit's list has 35 names ending in
`Capability`.) Window names 17 (12 capability, 5 other). SurfaceRoot names
15, of which 12 are already named access classes. WindowDispatcher's one
friend is SurfaceRoot; Theme's is `detail::ThemeAccess`.

After the restructure the diagram must show: Control's list holding only
access classes (`ControlStorageAccess`, `ControlTreeAccess` and the
existing named ones), no capability or other bar on any class, and the
dispatcher's friend edge gone.

### 5.5 Dependency cycles

![Strongly connected sets among the library's modules and the core areas](diagrams/module_cycles.svg)

Reading: of the library's 186 modules, 145 form one strongly connected set
(core, controls, platform, the C ABI and stx together), STXlib's 7 form
another, and two pairs form the rest. Of the 58 core areas, 39 form one
set.

After the restructure the diagram must show: no set larger than before
(with no new upward reference none can grow), the six areas reduced to the
one bounded pair (control and surface_root), and the core set smaller by
every area R1 moves out of it. A target size for the 145-module set is not
ruled; R4 is where it is planned.

### 5.6 STXlib's own cycle

![STXlib's seven areas as a matrix in the least-upward order](diagrams/stxlib_areas.svg)

Reading: STXlib's areas, counted among themselves only (summary K1, for
R5), form one cycle. In the order with the least upward weight (hosted,
header-only, state, zones, core, algorithms, mcp) 1,141 of 16,460 pairs
point up; the largest is hosted naming core (731), then hosted naming
header-only (192), header-only naming core (135), hosted naming state (55)
and header-only naming mcp (20).
`header-only` is the audit's name for public headers with no implementing
area.

After the restructure the diagram must show: STXlib's areas in the order
the R5 table fixes for STXlib, with every upward cell 0 or listed with its
reason. Which order that is has not been ruled; this diagram is the input
for that decision.

## 6. Gaps and the update list

### 6.1 Claims not yet enforced

Every GAP row above, in one list:

- UAF-11, UAF-15, LK-7, OOB-5: properties argued in `proofs/REPORT.md`
  with no machine check.
- OOB-2, OOB-3: the FFT checked-lane run (C2) is written and not run; no
  CI leg enables `STXLIB_FFT_CHECKED_LANES`.
- OOB-8: `check_property_ranges.py` runs nowhere.
- NUL-6: no check that public signatures avoid nullable pointers for
  optional values.
- UNI-2: STXlib's warnings do not fail its build.
- UNI-5: no MemorySanitizer.
- CERT-3, CERT-5: STXlib and stx lack the float-counter and
  bare-termination rules.
- CERT-7: `bugprone-exception-escape` is not a gate.
- CAST-6: `check_value_conversions.py` runs nowhere.
- EXC-4: G-EXC-1 is not run.
- EXC-8: the fail-fast path's "no allocation, no lock" is not checked on
  every path.
- CONC-2: no thread-safety analysis in GUI.Forms.
- CONC-8: channels, `AtomicPool` and atomic waits are not checked under
  weak memory.
- CONC-12: synchronous invoke against a UI-thread join is not enforced.
- IO-5, IO-6: open I/O obligations; the poll backend is untested in CI.
- WD-5, WD-6: job limits over 50 minutes; STXlib TIMEOUTs over 60 seconds.
- TC-2: STXlib's compiler is not pinned.

Also known, and not a claim row: `proofs/REPORT.md` still calls the GenMC
ownership model "written, not yet run" although `proofs/ic/model_checks.json`
records its run; the state-machine gate is report-only although
[STXC: the rules the code is held to](../user/reliability-stxc.md) lists it
among the gates that run; that page also names baseline locations
(`manifests/stxc/`, `tools/stxc/`) that do not exist and says the downcast
mechanism is still being located (it is `type()` and `as_type(...)`).

### 6.2 Update checklist

After rollup 2 lands:

- [ ] Move to CI, citing the merged commits: UAF-8, NUL-4, UNI-4, CERT-9 (`check_analyzer.py`); DF-3, OOB-13 and STXlib's CAST-5 half (`claude/stxc-leftovers`); NUL-5, UNI-3 and every D1 sweep gate in 4.1 (`claude/stxc-wave2-sweep`, after the integrator's `record` and the reviews of special members and shadowing); CONC-11 and IO-7 (`claude/io-migration-2`); XML-4.
- [ ] Record the GenMC run of `proofs/genmc/stxlib_context_wake.c` and re-record the lanes and stream-life runs the migration made stale; then move CONC-7 to REC.
- [ ] Move WD-1, WD-2, WD-4, OOB-7, OOB-9 and EXC-5 to CI once gui_forms_tests rollup 1 is on `main`.
- [ ] Re-count every baseline quoted in 4.2 and in the claim rows.
- [ ] Rebaseline the audit's compliance ratchet after the STXC fold (`BASELINE_INPUTS.md` says so) and update 3.1.
- [ ] Re-run `generate_diagrams.py --claims --check` and update the counts table.
- [ ] Correct [STXC: the rules the code is held to](../user/reliability-stxc.md): the state-machine gate's status, the baseline locations, the downcast mechanism, and its "gates added in 1.0.7" table against 4.1.

After the restructure (R1 to R3, R5):

- [ ] Re-run the audit on the restructured tree and regenerate every diagram in section 5.
- [ ] Rewrite each reading in 5.1 to 5.6 with the new numbers.
- [ ] Replace `required_bounds.toml` by the R5 table once it exists (or make the generator read R5's table), and drop the dashed frames the owner has ruled on.
- [ ] Add the R5 gate to 4.1 as CI with its job name, and a claim row for it.
- [ ] Teach the audit tool to attribute references made through access classes (5.3), then confirm the private count is 0 outside them.
- [ ] Confirm the benchmarks (`gui_forms_tree_cost_benchmark`, the per-frame benchmark) were run before and after each stage (ledger B8, P2) and cite the runs.
- [ ] Re-run the E1 import (`check_stxc_smells.py --import-cycles`) from the new audit, since cycles move with the code.

At any time:

- [ ] Close each GAP in 6.1, or record the owner's decision to accept it as a deviation in 4.4.
- [ ] Correct the stale GenMC row in `proofs/REPORT.md`.

## Inputs

The owner set the frame this document follows: that the 1.0.8 integrity
documentation show coverage of use after free, double free, leaks,
out-of-bounds access, null dereferences and uninitialized reads; that it
cover all of STXC, "not just the 6 classes"; that it carry the survey's
diagrams, updated after the reduction, "to show the strict bounds on the
interdependency that we still require"; and that it be "not only a high
integrity but a high quality proof". The rulings it cites are the owner's,
recorded in the STXC audit ledger (A5 to A7, B1 to B11), the coordinator's
decision records of 2026-11-24 and 2026-11-29 and the integration queue.
The ecosystem audit supplied the interdependency data. The claim scale, the
proposed bounds marked as such in section 5 and the reading of each tree
are this document's.
