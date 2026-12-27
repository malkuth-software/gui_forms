# Reusing CI caches

GUI.Forms CI compiles a tree once. A later job with the same inputs restores
the validated result instead of compiling, and every push to `main` publishes
its compiler cache, C++ runtime and SDK for machines outside CI.
[Fast, reproducible builds](fast-builds.md) gives the pinned configuration
that makes the objects reusable; this page gives what CI does with it, how
to restore a published cache, and what must match to copy the method.

The tools named here are template_harness's (`harness/` at the commit
{src}`harness.lock` pins); `tools/ci_reuse.py` and the other `tools/`
paths of the same names are forwarding shims to them
([GUI.Forms builds through template_harness](template-harness.md)).

## Identity

A native job names its inputs with four values (`ci_reuse.py identity`, from
`compiler_identity.py`):

| Value | Made from |
|---|---|
| `tree` | `git show -s --format=%T HEAD`: the complete tracked tree, not the commit |
| `compiler` | SHA-256 over the `clang` binary's hash, the runner's `ImageVersion`, the architecture, `clang --version`, `ccache --version`, on macOS the SDK version and the pinned `ld64.lld` (tag and program hash), on Linux `ld.lld`'s hash and version |
| `environment` | the compiler fields plus `cmake --version`, `ninja --version` and the installed package list (`brew list --versions` on macOS, `dpkg-query -W` on Linux, the digest of `harness/windows_toolchain.json` on Windows) |
| `platform` | `macos-arm64`, `linux-x64`, `linux-arm64`, `windows-x64` or `windows-arm64` |

Two commits with one tree, such as a merge group's commit and the push to
`main` it becomes, are one input. A different runner image is a different compiler
identity even when the `clang` binary is unchanged.

Every job checks out the commit its workflow files come from: for a pull
request the test merge commit (`refs/pull/N/merge`), for a merge group or a
push that commit itself. A pull request behind `main` records its merge
commit; a lookup accepts it only if that commit has the claimed tree and
has the producer run's head as a parent (`merge_of_head`).

## What a native job tries, in order

| Step | When | Result |
|---|---|---|
| Promotion, `ci_promote.py lookup` | a push to `main`, before any tool is installed | the same tree passed on this platform: publish those bytes and that run's test cache; install and build nothing |
| Exact reuse, `ci_reuse.py lookup` | after the tools and the identity | the same tree, compiler and environment passed: restore that archive and test cache; skip the build |
| Actions caches | otherwise | `.ccache` from `gui-objects-v2-<platform>-<compiler>-<tree>`, else the pull request's own family (`...-pr<number>-`), else the newest for the compiler, else for the platform; the stx package from a key over `stx.lock`, the package recipe, the toolchain file, the platform and the compiler |
| Seed, `ci_promote.py seed` | no reuse, no `cold_build` | objects from the first acceptable of at most eight recent validated archives of any branch with the same compiler identity; the whole build and its checks run |
| Build | otherwise | `ci_build.py --test-cache`: the toolkit, the installed SDK and its checks, the installed reference examples and the test cache |

On a push to `main` the build also adds the objects of the merged pull
request's run of the same tree (`ci_main_coverage.py`) and, on Linux x64,
those of the run's three compile shards. `ccache` checks every hit against
the compiler and inputs, so these unions only save compiles.

Exact reuse accepts only an older run of `.github/workflows/native.yml` in
this repository, never a fork's, whose commit has the same tree (asked of the
Git API, not read from the receipt), whose single job for the platform
succeeded, and whose receipt (schema 2, at most 256 KiB, artifact digest
checked) names the same tree, compiler, environment and platform and a
`gui-forms-cache-<platform>` archive of that run. When an older identical
job is still running, the lookup waits for it for up to 30 minutes rather
than compile the tree twice. A missing or rejected receipt means a fresh
build. A downloaded archive whose SHA-256, member paths or manifest disagree
with the receipt fails the job. The dispatch inputs `force_validation`
(skip reuse and promotion) and `cold_build` (no compiler cache and no seed)
force the work.

## Promotion to `main`

Actions caches saved by a pull request or a merge group are invisible to
`main`, and `main` can run on a newer runner image, which changes the
compiler identity. Promotion handles both. It matches on platform and tree
alone across at most 500 recent artifacts, then applies the trust checks
above to the receipt's own identity. It downloads the tested archive, checks
its digest and copies every object and runtime file unchanged into another
archive. Only `cache-manifest.json` is rewritten: the revision and run become
the `main` commit's, `validation_provenance` names the run that tested it,
and the compiler, SDK, runtime and runner fields stay the producer's. On
Windows it also fetches the toolchain archive the cache records, from a
release or the producer's unexpired artifact, and fails when neither exists.

A merge group never promotes and saves no Actions cache; it reuses a pull
request's validation of the same tree, as `main` then promotes the merge
group's.

## Jobs that carry an earlier run of the same tree

A pull request merges through the merge queue: each merge group runs every
required check on the commit `main` becomes. The push to `main` that follows
carries those results instead of repeating them, and every job reports
success under its own name:

| Job | Carried with | What the push then does |
|---|---|---|
| `native (...)` | `ci_promote.py lookup`, `ci_reuse.py lookup` | promotes or restores the tested archive, and publishes it |
| `house-style`, `source-gates (linux-x64)` | `ci_main_coverage.py lookup` | checks nothing again |
| `deployment-<platform>` | `ci_main_coverage.py lookup --kind deployment-<platform>` | links, packages and smoke-launches under its own version from the tested objects |
| `docs` | `ci_tree_receipt.py lookup --kind docs` | builds nothing |

`ci_main_coverage.py` accepts a receipt only from an older pull request or
merge group run of the same workflow in this repository that completed with
success as a whole (never a cancelled one), whose named jobs succeeded, whose
receipt is intact and names this tree, and whose named artifacts have not
expired. `ci_tree_receipt.py` writes `gui-tree-<kind>-<tree>` for the docs,
sanitizer and source-gate jobs: the tree, the revision checked out, the run,
what it covered and, for a carried job, the run it carried. A failed lookup
runs the job.

`native.yml` declares no `schedule` trigger, so no run revalidates carried
results by itself. A `workflow_dispatch` with `force_validation` validates
every native job afresh.

## The sanitizer job's cache

The `Sanitizers` and `Thread sanitizer` jobs of `native.yml` run on a
dispatch (`run_sanitizers`, `run_thread_sanitizer`);
`sanitizers.yml` runs them daily for the newest `checkpoint/*` head
([Sanitized builds](sanitized-builds.md#in-ci)). The sanitizer's compiler
cache crosses branches as an artifact: each successful job uploads its
`.ccache` as `gui-sanitize-ccache-linux-x64` (kept seven days), and the next
job takes the newest one of the nearest branch (`ci_sanitizer_seed.py`): a
pull request's own earlier push, then the branch it is stacked on; on
`main`, the merged pull request's head. Without one it restores `main`'s
Actions cache. The ThreadSanitizer job restores `gui-tsan-v1` and saves it
only off pull requests. Only `main` saves the object families, so per-run
entries do not evict the dependency caches from the repository's 10 GB.

## Publication

On a push to `main`, each platform publishes when its own job passes
(`publish_cache.py --platform <platform>`); Linux x64 publishes from
`publish (linux-x64)` after its source gates pass. It creates or reuses the
pre-release `build-<full-sha>`, checks that the tag names the tested commit,
and uploads:

| Asset | Contents |
|---|---|
| `gui-forms-cache-<platform>.tar.gz` | `.ccache/` (this build's working set only, about 25 MB) and `cache-manifest.json`; on macOS also `.build/toolchain/llvm-23.1.7-macos14/` |
| `gui-forms-runtime-<platform>.tar.gz` | the C++ runtime the objects were compiled against: `.ci/own-runtime` on Windows, the static runtime under `.build/toolchain/` on Linux |
| `gui-forms-sdk-<platform>.tar.gz` | the installed SDK (`gui-forms-sdk/`), which an application pinned to the commit links instead of compiling GUI.Forms |

A rerun is accepted only if it uploads identical bytes; a published asset is
never replaced. A platform missing from a release has not passed. The test
cache goes to `test-cache-<commit>` on a push to `main` or to a
`checkpoint/*` branch, where gui_forms_tests' `gui_forms.lock` names it; a
job that promoted or reused takes the producer's test cache, whose manifest
names the same tree (`test_cache.py publish` checks it).

The manifest records the revision, compiler version text and binary
SHA-256, launchers, runner and image version, layout, `ccache` settings and
version, minimum OS, build options, the macOS SDK and runtime manifest, the
Windows toolchain record, and under `environment` the build's
`CCACHE_COMPILERCHECK`, `CCACHE_SLOPPINESS` and locale variables with
`compiler_location`, the compiler's path relative to the workspace when it
lies inside it. template_harness's `build_environment.py` reads them back
for a consumer. `prune_cache_releases.py` lists the `build-*` releases that
are neither among the five newest nor in
{src}`packaging/pinned_cache_revisions.json`; `--apply` deletes them.

## Restore a published cache

The template_harness bootstrap restores the toolchain, the newest usable
cache and its runtime, builds the runtime when none was restored, writes
the build environment to `.ci/local-build-env.sh` and `.ps1`, names what
will make the cache miss on this machine, and runs the smoke build. It needs
no `gh` for this public repository:

```sh
sh template_harness/bootstrap.sh --workspace DIR --project gui_forms
```

`restore_local.py cache --platform <platform> --revision SHA` takes an older
commit's cache, such as the stable release's. Load `.ci/local-build-env.sh`
before later builds. By hand on Linux, with the pinned revision checked out
at `gui_forms/` in an empty workspace:

```sh
gh release download build-<full-sha> --repo malkuth-software/gui_forms \
    --pattern gui-forms-cache-linux-x64.tar.gz
sha256sum gui-forms-cache-linux-x64.tar.gz   # compare with the digest you pinned
tar -xzf gui-forms-cache-linux-x64.tar.gz
export CC=clang CXX=clang++ OBJCXX=clang++
export CCACHE_DIR="$PWD/.ccache" CCACHE_BASEDIR="$PWD" CCACHE_COMPILERCHECK=content
export CCACHE_SLOPPINESS=pch_defines,time_macros,locale
export GUI_FORMS_STX_PACKAGE_DIR="$PWD/.ci/stx-package"
export CMAKE_C_COMPILER_LAUNCHER=ccache CMAKE_CXX_COMPILER_LAUNCHER=ccache \
       CMAKE_OBJCXX_COMPILER_LAUNCHER=ccache
xvfb-run -a python3 gui_forms/tools/ci_build.py --jobs 4
ccache --show-stats
```

`ci_build.py` configures exactly as CI does. A hit needs the same compiler
binary, SDK headers and options; anything else compiles normally, with the
same result. Paths under `CCACHE_BASEDIR` hash relative to it, so the
workspace can be anywhere; paths outside it (the Linux compiler at
`/usr/lib/llvm-23`, the macOS SDK) must be the same on both machines. Never
loosen the `ccache` checks to force hits.

## Building applications outside CI

The caches above belong to CI's runners. On the project's own build host an
application inherits a *tapeout* instead: GUI.Forms, stx and STXlib built once
for a target and linked by every application. That one host builds every
target, macOS and Windows included; other machines get finished programs.
template_harness's `harness/tapeout.py` makes and keeps them:

```sh
python3 template_harness/harness/tapeout.py ensure --target linux-x64
python3 template_harness/harness/tapeout.py status
```

A tapeout's key is made of the source trees of STXlib, stx and GUI.Forms, the
target and its minimum system, the compiler's release and patch set, and the
build options. The building machine is not in it: every target has one
toolchain file on every host ([An SDK for another
target](compile-anywhere.md#an-sdk-for-another-target)). Two finished
programs are compared with `tools/compare_builds.py`. An
application's in-house build stops when there is no tapeout, and fails when
Ninja's log shows that a toolkit source was compiled. CI does not use this
path.

## Matching the toolchain

| Platform | Compiler and runtime | Check |
|---|---|---|
| macOS | the pinned LLVM package `llvm-23.1.7-gf1-macos-arm64` (`pinned_toolchain.py path --host macos-arm64`), the patched `ld64.lld` `cmake/llvm.cmake` fetches, and the runtime at `.build/toolchain/llvm-23.1.7-macos14` (`GUI_FORMS_LLVM_RUNTIME`) | `macos_runtime_manifest.py "$GUI_FORMS_LLVM_RUNTIME"` compares the three dylibs, their symlinks, the libc++ headers, the SDK version and `clang++` with `runtime-manifest.json` and fails on any difference |
| Linux | LLVM's 23.1.7 archive at `/usr/lib/llvm-23` (`linux_llvm.py install`) and the static runtime `build_linux_runtimes.py` builds | `linux_runtime_manifest.py "$GUI_FORMS_LLVM_RUNTIME"` |
| Windows | `restore_local.py toolchain --platform windows-x64` (or `windows-arm64`): LLVM's own Windows archive, CMake, Ninja and ccache from `harness/windows_toolchain.json`, each checked by size and SHA-256, under `.toolchain/windows-<arch>-<digest>/` in the workspace; `restore_local.py env` puts them first on `PATH` | `clang.exe` matches the manifest's `compiler_sha256` |

The Windows tools sit inside `CCACHE_BASEDIR`, so clang's resource headers
hash the same wherever the workspace is. A change of any pin is another
directory and another compiler identity. After a fresh macOS build CI extracts
the archive in a fresh directory and runs the form compiler with the three
relocated dylibs loaded through its own rpath
(`tools/prove_macos_runtime_restore.py`).

## Copying the method

Every row is load-bearing.

| Must match | Why |
|---|---|
| LLVM 23.1.7 from the pinned package or archive; `CC=clang`, `CXX=clang++`, `OBJCXX=clang++`; `cmake/llvm.cmake` (Windows: `cmake/llvm-windows-msvc.cmake`) on both sides | the content check hashes the binary; a CMake cache keeps its old compiler, so use a fresh build tree |
| `gui_forms/` and `.build/native-<platform>/gui-forms/` under one root | hits rely on equal paths relative to `CCACHE_BASEDIR` |
| `CCACHE_BASEDIR`, `CCACHE_DIR`, `CCACHE_COMPILERCHECK=content`, `CCACHE_SLOPPINESS=pch_defines,time_macros,locale` and nothing looser | `locale` keeps `LANG` and `LC_*` out of the keys; anything weaker reuses objects it must not |
| all three launchers as environment variables | CMake takes each language's launcher from the variable of that name, and `cmake/Stx.cmake` passes the C and C++ launchers to the stx package's build |
| the `ci_build.py` configure options | options are part of every hash |
| reuse only older, successful runs of the same workflow and repository with matching tree, compiler and environment | anything looser can turn an untested or failed result green |
| the macOS SDK version and runtime manifest; on Windows the pinned tools inside the workspace | the SDK lies outside the base directory; the runtime is checked byte for byte |
| the tree from `git show -s --format=%T HEAD` | Git Bash's argument conversion for native programs can rewrite `HEAD^{tree}` to `HEAD^tree` |
| the toolchain archive as published | an archive without `tmp/` breaks tools that write temporary files |
| per-image rpaths, not `DYLD_LIBRARY_PATH` | a global override replaces Apple's own C++ runtime |
