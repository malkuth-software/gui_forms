# Fast, reproducible builds

GUI.Forms builds the same way on macOS, Windows and Linux, and CI keeps those
builds quick by not compiling the same thing twice wherever it can
prove it is the same. It has three parts, used together:

- **the configuration**: one pinned LLVM 23 toolchain, one fixed directory
  layout and one set of `ccache` settings, identical on every platform;
- **the reuse**: a source tree that a platform's job already built and
  checked is recognized and not rebuilt;
- **the caching**: each platform's checked object cache is published, so a
  fresh checkout, a later commit or another project starts warm.

Each part depends on the other two. A cache built under a different layout or
compiler identity is a miss. Reuse is only safe because the configuration
pins everything the identity covers. This page describes the configuration and
the loop it gives you. [Reusing CI caches](reusing-ci-caches.md) covers reuse,
publication, restoring a published cache, and a checklist for copying the
method into your own project. The method works only when it is copied exactly.

## The loop: edit, commit, push

A push needs no build step by hand. `.github/workflows/native.yml` runs one job per platform (`ubuntu-24.04`,
`ubuntu-24.04-arm`, `windows-2022`, `windows-11-arm` on a push to `main`, and macOS arm64 on the
Linux build host, whose result `macos-15` runs). Each job:

1. reuses an earlier successful result for the identical tree if one exists;
2. otherwise restores the closest object cache, compiles only what changed
   (`tools/ci_build.py --test-cache`), installs the SDK, builds and runs the
   installed reference examples against it, and packs the test cache; a
   pull request that changes only documentation builds nothing;
3. uploads its cache archive, the test cache and a validation receipt;
4. on `main`, publishes the cache archive to the `build-<sha>` pre-release
   at once, without waiting for the other platforms, and the test cache to
   the `test-cache-<sha>` pre-release.

A pull request is documentation only when every path it changes is documentation that no test reads
(`tools/ci_docs_only.py`). Such a pull request merges on its required checks alone, with no admin merge:

- `changes` classifies it on GitHub's `ubuntu-24.04`;
- `house-style` and `docs` check it there, with the Sphinx build as the docs check;
- the four `native (...) / build` checks report success without building, and the pull request's
  cache pruning is skipped, since nothing saved a cache;
- `state-machine-gate` passes at once there, and its tools shards skip;
- `exception-graph` passes at once there: its tools shards and facts skip, and its prepare job
  finds nothing to check;
- `code-integrity` passes at once there;
- the three web jobs (`Native build-time tools`, `Browser host (Emscripten)` and
  `STXlib web tests (Node)`) pass at once there. They record no receipt, so the push to `main`
  that merges the pull request builds the web host;
- `docs-notes` checks it there in full.

None of these checks waits for the Linux build host. Code pull requests, merge groups, pushes to `main`,
manual runs, and any pull request that cannot be classified run every check as before.

The tests do not run in this repository's jobs. They live in
[gui_forms_tests](https://github.com/malkuth-software/gui_forms_tests), build
against the test cache of the commit their `gui_forms.lock` names, and run in
that repository's CI ([Build from source](index.md#tests)).

`.github/workflows/release.yml` builds the deployment tree (the toolkit and
the Gallery model, without the reference arithmetic) on all five platforms,
starting from the object caches the native jobs saved, packs its test
cache, packages the C ABI library and the source SDK, and on a push to
`main` publishes a `v*` release. The demonstration programs are built and
packaged by gui_forms_devkit against each passing revision. What you get
back is a result per platform, a published cache per platform, and a
release. A later push to the same branch cancels the run in progress
(`concurrency: cancel-in-progress`).

The local build uses the same toolchain file and
`ccache` settings, so the second local build of a small edit only recompiles
what changed. A developer machine rarely has a compiler binary and SDK
byte-identical to a hosted runner's, and `CCACHE_COMPILERCHECK=content`
treats a different binary as a different compiler. Expect CI's caches to help
CI and your local cache to help you.

## One toolchain, pinned and checked

Every platform builds with LLVM 23.1.7, selected and checked in three places:

| Check | Where | Rejects |
|---|---|---|
| Configure | root `CMakeLists.txt` | any compiler that is not Clang 23.1.x |
| CI identity | `tools/compiler_identity.py` | any `clang --version` other than 23.1.7 |
| Cache manifest | `tools/cache_manifest.py` | an archive without LLVM 23.1.x; records the SHA-256 of the `clang` binary |

`cmake/llvm.cmake` is passed to both the toolkit and every consumer. It
selects `clang` and `clang++` from `PATH` for C, C++ and Objective-C++. On
macOS it also fixes the SDK to macOS 15 by template_harness's rule (the newest
`MacOSX15.x.sdk` of the Command Line Tools or the selected Xcode; stops when
there is none; `HARNESS_MACOS_SDK` names another deliberately), arm64, a 14.0
deployment target and the matched libc++ runtime in `GUI_FORMS_LLVM_RUNTIME`.

| Platform | Runner | Compiler source |
|---|---|---|
| macOS arm64 | the Linux build host (`macos-15` runs the result) | The pinned LLVM 23.1.7 of the Linux row with the patched `ld64.lld` built for linux-x64 (template_harness `harness/toolchain.lock`, `[lld_host."linux-x64"]`), STXlib's `cmake/macos-from-linux.cmake` and generated declarations, and STXlib's libc++, libc++abi, libunwind and compiler-rt built from SHA-256-pinned 23.1.7 source for macOS 14 (`tools/macos_cross.py`) |
| Linux x64, arm64 | `ubuntu-24.04`, `ubuntu-24.04-arm` | LLVM's own 23.1.7 release archive, sha256-pinned in template_harness `harness/toolchain.lock` and installed by `harness/linux_llvm.py` as `/usr/lib/llvm-23` |
| Windows x64, arm64 | `windows-2022`, `windows-11-arm` | LLVM's own `clang+llvm-23.1.7-<arch>-pc-windows-msvc` archive with CMake's, Ninja's and ccache's own releases, sha256-pinned in template_harness `harness/windows_toolchain.json`, building `<arch>-pc-windows-msvc` on STXlib's own runtime (`tools/own_runtime.py`) |

The macOS runtime and the Windows toolchain are artifacts in their own right,
with manifests that are verified before use; see
[Reusing CI caches](reusing-ci-caches.md#matching-the-toolchain).

## One layout

CI checks the source out at `gui_forms/` under the job's workspace and builds
three levels below it. `tools/ci_build.py` derives every path from that
layout, so nothing in the job names an absolute directory:

```text
<workspace>/                               CCACHE_BASEDIR
├── gui_forms/                             the checkout
├── .ccache/                               CCACHE_DIR
├── cache-manifest.json                    written beside a cache archive
└── .build/
    ├── native-<platform>/gui-forms/       toolkit build tree (with stx-package/)
    ├── native-<platform>/gui-forms-sdk/   install prefix
    ├── native-<platform>/gui-forms-sanitize/  the sanitizer tree
    └── toolchain/llvm-23.1.7-macos14/     macOS runtime prefix
```

`<platform>` is `macos-arm64`, `linux-x64`, `linux-arm64`, `windows-x64` or
`windows-arm64`.
`ccache` rewrites absolute paths below `CCACHE_BASEDIR` into paths relative to
the compiler's working directory. With source and build tree at the same
relative positions, two checkouts in different places hash identically. Move
one relative to the other and compilations miss.

Two arguments are not paths `ccache` knows how to rewrite, so the build keeps
them free of the checkout's location. The localizable-literal plugin's source
root goes to the compiler relative to the build tree under Ninja
(`cmake/LocalizablePlugin.cmake`). The setting comes from CMake, so a local
build tree caches the same units as CI whatever its shell exports.

`ccache` also rewrites the paths in each object's dependency file, relative to
the compiler's real working directory. With the build tree behind a symlink,
its real depth differs from the logical one, so a header comes back spelled
as a long `../../…` path that Ninja treats as a different file. A header
generated in the build tree (a form or control header) would then not rebuild
the objects that include it. `gui_forms_add_form` and `gui_forms_add_control`
name the generated header as an explicit dependency of their target's own
objects, so this cannot happen to them; any other generated header of your
own needs the same (`OBJECT_DEPENDS`), or keep the build tree off symlinks.

### Local builds

Every local workspace shares one cache directory. Its size limit lives in
that directory's own `ccache.conf` (`ccache --set-config max_size=40G`), so
no shell exports `CCACHE_MAXSIZE`. One workspace exporting a smaller limit
would trim everyone's entries the next time it writes. Each workspace sets
`CCACHE_BASEDIR` to its own root, which holds `gui_forms/` and `.build/` in
the CI layout above, so worktrees share each other's objects.

## One compiler cache

Every job sets the compilers and launchers in its environment:

```yaml
env:
  OBJCXX: clang++
  CC: clang
  CXX: clang++
  CMAKE_C_COMPILER_LAUNCHER: ccache
  CMAKE_CXX_COMPILER_LAUNCHER: ccache
  CMAKE_OBJCXX_COMPILER_LAUNCHER: ccache
```

and then configures `ccache` from the workspace root, in the same step on
every platform:

```sh
cache_base="$PWD"
if [ "$RUNNER_OS" = Windows ]; then         # Windows: D:/a/x, as Windows programs read it
  cache_base="$(pwd -W)"
fi
cache_dir="$cache_base/.ccache"
echo "CCACHE_DIR=$cache_dir" >> "$GITHUB_ENV"
echo "CCACHE_BASEDIR=$cache_base" >> "$GITHUB_ENV"
echo "CCACHE_COMPILERCHECK=content" >> "$GITHUB_ENV"
echo "CCACHE_SLOPPINESS=pch_defines,time_macros,locale" >> "$GITHUB_ENV"
echo "CCACHE_MAXSIZE=2G" >> "$GITHUB_ENV"
```

The limit is above one full tree's objects (0.9 to 1.2 GB), so nothing is
evicted during a build; the sanitizer and profile jobs use the same limit.
The saved cache holds only the entries the build used (`ci_cache.py evict`).
Main saves its objects after a passing build. A pull request saves its own,
after a failed build too, under the family
`gui-objects-v2-<platform>-<compiler>-pr<number>-`, and its next push
restores that before main's; `cache-prune-pull-request` in `native.yml`
deletes the generations each save supersedes.

`CCACHE_COMPILERCHECK=content` hashes the compiler binary itself, not its
path or timestamp. `pch_defines` and `time_macros` are the options a
precompiled header needs; no unit of this tree reads one or reads
`__DATE__` or `__TIME__`, so they change no hash. `locale` keeps `LANG` and
`LC_*` out of every key: clang translates no message, so a machine whose
locale differs from the runner's still hits. The Objective-C++ launcher
matters on macOS, where the AppKit host is Objective-C++. The CPU renderer and the
text stack come from the stx package (`cmake/Stx.cmake`), which CI restores from an
Actions cache keyed by `stx.lock`, the package recipe, the platform and the compiler;
the build compiles none of it, and builds the package at configure time only when
the key changes. A build then runs as:

```sh
ccache --zero-stats
python gui_forms/tools/ci_build.py --jobs 4   # Linux: inside xvfb-run -a
ccache --show-stats --verbose
```

## What the cache proves

`tools/prove_compiler_cache.py` copies a clean source tree to two different
directories, builds the form compiler (the core, the controls and the form
language, with no renderer or platform code) in both with one cache, and
requires byte-identical executables. It then edits one source file, one
header and one compiler option, and fails unless each causes misses.
`.github/workflows/cache-proof.yml` runs it weekly on Linux x64 and on
demand. The recorded run below built the retained-control event test
fixture with LLVM 22.1.8 on an Apple M4 Mac mini
([`experiments/llvm22-platform-contract/cache-proof-summary.json`](https://github.com/malkuth-software/notes/blob/gui_forms/experiments/llvm22-platform-contract/cache-proof-summary.json)):

| Step | Change | Missed compilations | Build time |
|---|---|---:|---:|
| Cold | empty cache | 181 | 52.3 s |
| Relocated | different checkout directory | 0 of 181 | 1.0 s |
| Implementation | one `.cpp` file | 1 | 0.5 s |
| Header | one widely included header | 128 | 40.9 s |
| Option | `-fno-inline-functions` | 180 | 49.8 s |

Cold and relocated executables are the same 2,132,568 bytes. The times cover
only this fixture. The proof's option change must be a real code-generation
change: a preprocessor definition that no unit reads leaves the
preprocessed output unchanged, and `ccache` reuses it.
