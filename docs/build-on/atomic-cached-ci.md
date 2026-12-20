# GUI.Forms atomic cached CI

**GUI.Forms atomic cached CI** treats each CI job as an atom: one tree, built by one
compiler in one environment for one platform. An atom that has passed once is never built
again. A later job with the same atom takes the recorded result. A job with a different
atom compiles only the units whose inputs changed. GitHub Actions caches by key and
leaves the rest to the workflow, so a push to `main` normally rebuilds what its pull
request built minutes earlier. Under atomic cached CI the push takes the pull request's
result and builds nothing.

## The atom

A job's atom is four values (`ci_reuse.py identity`):

| Value | Made from |
|---|---|
| tree | `git show -s --format=%T HEAD`: the tracked tree, not the commit |
| compiler | the `clang` binary's SHA-256, its version, the runner image, the architecture, ccache's version, and on macOS the SDK version |
| environment | the compiler's values, plus CMake's and Ninja's versions and the installed package list |
| platform | `macos-arm64`, `linux-x64`, `linux-arm64`, `windows-x64` and so on |

Two commits with one tree are one atom: a pull request's head and the merge commit that
lands it unchanged. A fresh runner image is a different compiler, even when the `clang`
binary is the same. [Reusing CI caches](../building/reusing-ci-caches.md#identity) gives
every field.

## What a job tries, in order

A job climbs a ladder before it compiles anything. The figure shows the five steps; the
first yes ends the climb.

![Five steps in order. Covered push, promotion and exact reuse each end the job with nothing compiled. Warm caches compile only the changed units. Build compiles everything and writes the receipt that makes the atom a yes next time.](diagrams/atomic-ci-ladder.svg)

- **Covered push** (`ci_main_coverage.py lookup`, a push to `main` only): the merged pull
  request's run passed this tree and completed with success. The push takes its result and
  saves that run's compiler cache into `main`'s cache scope, so `main` stays warm without
  a build.
- **Promotion** (`ci_promote.py lookup`, `main` only): this tree passed on this platform
  in another run. The tested archive is published under the `main` commit unchanged, with
  only its manifest rewritten.
- **Exact reuse** (`ci_reuse.py lookup`): a run with the same atom succeeded. Its archive
  and test cache are restored; if that run is still going, the lookup waits up to 30
  minutes instead of building the tree a second time.
- **Warm caches**: the nearest object cache (`actions/cache`, else a seed from a recent
  validated archive with the same compiler) is restored, and ccache compiles only units
  whose preprocessed input, compiler binary or options changed.
- **Build**: the full build and its checks, then the caches, the test cache and a
  receipt.

## The rules

| Rule | What it prevents | What enforces it |
|---|---|---|
| A result is taken only from an older, successful run of the same workflow in the same repository, never a fork's | a failed, cancelled or foreign run turning a check green | `ci_reuse.py`, `ci_main_coverage.py`: run, job and repository checks |
| The producer must have checked out this tree: its head, or a test merge commit of its head | a receipt naming a tree it did not build | `merge_of_head`, asked of the Git API, not of the receipt |
| A receipt's artifact digest, member paths and manifest match, or the job fails | a swapped or truncated archive | the lookup's digest check |
| A lookup that fails, for any reason, is a no | a broken lookup failing a job, or skipping one | every lookup writes `covered=false` on error |
| ccache checks the compiler by content, with no sloppiness beyond `pch_defines,time_macros` | an object from another compiler or another option set | `CCACHE_COMPILERCHECK=content` in every job and in `.ci/local-build-env.sh` |
| Source and build trees sit at the same places under one root | a relocated checkout missing every unit | the workspace layout; `CCACHE_BASEDIR` is the root |
| A published asset is never replaced | a release changing under a pinned consumer | `publish_cache.py` accepts a rerun only with identical bytes |

## What makes an atom miss

| Change | Result |
|---|---|
| one `.cpp` file | that unit recompiles |
| a widely included header | every unit that includes it recompiles |
| a compiler option | every unit recompiles |
| a toolchain, runner image or package bump | a different atom: no reuse; its first build fills fresh caches |
| a different checkout directory, same layout | nothing: paths hash relative to the root |
| a commit message, or a rebase that keeps the tree | nothing: same tree, same atom |

`tools/prove_compiler_cache.py` measures exactly these cases on every run of
`cache-proof.yml`; [What the cache proves](../building/fast-builds.md#what-the-cache-proves)
has a recorded run.

## What a product gets

- **Through `harness-native.yml`** (the reusable workflow an app calls): the pinned
  toolchain, warm caches, and, with `hand_cache_to_main` and `main_cache_run`, the covered
  push. [Add CI to an app](ci-for-an-app.md) shows the call.
- **By calling the tools**: promotion and exact reuse, as GUI.Forms' own `native.yml`
  does. template_harness's
  [Adopting the harness](https://github.com/malkuth-software/template_harness/blob/main/docs/adopting.md),
  section 4, lists the cache keys.
- **On a build host**: the same rules, with the Actions cache and ccache served from the
  host's memory ([GUI.Forms build host](build-host.md)). The tools that ask GitHub's cache
  API directly, `ci_cache.py`'s prune and the handed-cache lookup of `main`'s scope, see
  GitHub's cache and not the host's. On the host they report what GitHub holds, which is
  not what the host's jobs restore.

## Where it lives

- template_harness `harness/ci_reuse.py`, `ci_promote.py`, `ci_tree_receipt.py`,
  `ci_main_coverage.py`, `ci_cache.py`, `compiler_identity.py`, `publish_cache.py`.
- GUI.Forms {src}`.github/workflows/native.yml`, the fullest caller.

## See also

- [Fast, reproducible builds](../building/fast-builds.md): the pinned configuration the
  atom depends on.
- [Reusing CI caches](../building/reusing-ci-caches.md): identity, promotion and
  publication in full, and the checklist for copying the method.
