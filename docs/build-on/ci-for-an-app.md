# Add CI to an app

A devkit app's CI job runs the same command a developer runs, `python3 build.py`, so CI
and a local build cannot disagree about how the app is built. `new-app` writes no
workflow. This page gives the job for a [GUI.Forms build host](build-host.md), which has
the toolchain in its job image, and names what the macOS and Windows legs add.

## What one job does

| Step | Command | What it needs |
|---|---|---|
| Check out the app | `actions/checkout` | |
| Restore the compiler cache | `actions/cache` on `.ccache` | a key naming the platform and `harness.lock` |
| Build and test | `python3 build.py --jobs 4` | LLVM 23.1.7 on `PATH`; `GH_TOKEN` set, for the release list |
| Save the compiler cache | the cache step's post action | |

`build.py` does the rest: it clones the devkit at the commit `harness.lock` pins, resolves
the GUI.Forms pin, downloads and checks the SDK, sets up the C++ runtime, configures,
builds, and runs the tests under `xvfb-run` when there is no display. It compiles none of
GUI.Forms. The build guard stops the configure if the build would compile GUI.Forms or
miss the cache, and says why.

On the build host, with the SDK and runtime fetched, the template app's build compiles 10
edges and runs its 3 tests in 24 s on one job slot (4 CPUs of an i7 NUC 11). After a touch of the form's source file,
ninja reruns 7 edges: that file's three objects and the links.

## The workflow, for the build host

```yaml
name: CI
on:
  push:
    branches: [main]
  pull_request:
  workflow_dispatch:
permissions:
  contents: read
concurrency:
  group: ci-${{ github.head_ref || github.ref_name }}
  cancel-in-progress: ${{ github.ref != 'refs/heads/main' }}
jobs:
  linux-x64:
    runs-on: ${{ (github.event_name != 'pull_request' || github.event.pull_request.head.repo.full_name == github.repository) && vars.LINUX_X64_RUNNER || 'ubuntu-24.04' }}
    timeout-minutes: 30
    env:
      GH_TOKEN: ${{ github.token }}
      CC: clang
      CXX: clang++
    steps:
      - uses: actions/checkout@v4
      - uses: actions/cache@v4
        with:
          path: .ccache
          key: ccache-linux-x64-${{ hashFiles('harness.lock') }}-${{ github.sha }}
          restore-keys: ccache-linux-x64-${{ hashFiles('harness.lock') }}-
      - name: Build and test
        run: |
          export PATH=/usr/lib/llvm-23/bin:$PATH
          python3 build.py --jobs 4
```

On the build host the cache step talks to the host's cache server, so a restore reads
memory on the same machine. With `LINUX_X64_RUNNER` empty, or for a fork's pull request,
the job runs on GitHub's `ubuntu-24.04`. That runner has no LLVM 23.1.7, so the job also
needs the toolchain step below. Then run `route_live.py apply` on the file to give the job its
[live-job steps](live-jobs.md#the-workflow-steps).

## The other platforms

| Platform | Runner | What the job adds |
|---|---|---|
| Linux x64, hosted | `ubuntu-24.04` | LLVM 23.1.7 and the packages of the devkit's `[linux_packages.consumer]` profile, as `.devkit/harness/harness/install_linux_ci_packages.sh` installs them |
| Linux arm64 | `ubuntu-24.04-arm` | the same |
| Windows x64 | `windows-2022`, `shell: bash` | nothing: `build.py` fetches the pinned LLVM, CMake, Ninja and ccache archives and GUI.Forms' own runtime |
| macOS arm64 | `macos-15` | LLVM 23.1.7 on `PATH` and Xcode 16.4 named in `DEVELOPER_DIR`, as the devkit's `devkit-setup` action does |

The devkit's own
[`build.yml`](https://github.com/malkuth-software/gui_forms_devkit/blob/main/.github/workflows/build.yml)
runs all four legs with these steps, and its `devkit-setup` action is the reference for
the toolchain on each runner.

## Keys and pins

- The cache key names `harness.lock`, so moving the devkit pin starts a fresh cache family,
  and the restore key takes the newest entry of the same family.
- `CCACHE_COMPILERCHECK=content`, set by `build.py`, rejects an object from another
  compiler binary whatever the key says.
- The GUI.Forms build a job used is recorded in `.ci/gui_forms-resolved.json`; upload it
  with the job's artifacts to know what a green run was built against.

## See also

- [GUI.Forms atomic cached CI](atomic-cached-ci.md): how GUI.Forms' own CI avoids
  building a tree twice, and what a product takes from it.
- [Set up a build host](set-up-a-build-host.md#route-the-jobs): the variable this
  workflow names.
