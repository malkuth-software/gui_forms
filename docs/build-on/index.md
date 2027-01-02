# So you want to build on GUI.Forms

A GUI.Forms program builds with the same machinery GUI.Forms itself builds with:

- one pinned LLVM toolchain;
- a prebuilt GUI.Forms SDK per platform;
- a compiler cache that hits across machines;
- CI that never builds the same tree twice.

This section takes an organization from an empty repository to pull requests that build on
its own Linux machine with warm caches. That machine is a **GUI.Forms build host**: one
Linux computer that runs each CI job in a fresh container that starts in well under a
second, with every cache that should outlive a job kept in memory and on its own disk.

For one team, the build host covers most of what a hosted runner service sells: fast
job start, caches local to the runner, and a way into a failed job. The cost is the
machine's power. Jobs that must run on macOS go to the organization's
[macOS appliance](set-up-a-mac-appliance.md) or stay on hosted runners, jobs that must run on
Windows stay on Windows runners, and
[What a build host does not replace](build-host.md#what-a-build-host-does-not-replace) says which.

The figure shows the three places a program builds. A developer's machine and every CI
job take the same prebuilt SDK, so a GUI.Forms program never compiles GUI.Forms.

![A developer machine runs new-app and build.py and pushes to a pull request. GitHub queues the jobs. Linux jobs go to the build host, which runs each in a fresh container with caches in memory; macOS and Windows jobs go to hosted runners. Every job reads the GUI.Forms release its pin names.](diagrams/build-on-routes.svg)

## The parts

| Part | What it is | Where it lives |
|---|---|---|
| The devkit | `new-app` makes the app; `build.py` fetches the prebuilt SDK, builds and tests | [gui_forms_devkit](https://github.com/malkuth-software/gui_forms_devkit) |
| The harness | the pinned toolchain, the cache tools, the reusable workflows, the checkers | [template_harness](https://github.com/malkuth-software/template_harness) |
| GUI.Forms atomic cached CI | the rules that let a job take an earlier job's result instead of building | the harness's `harness/ci_*.py` tools |
| The build host kit | the bootstrap script, the job image, the cache server, the runner slots, live jobs | template_harness `runner/` |
| The cross toolchain | one clang builds Linux, Windows, macOS and FreeBSD targets | [GUI.Forms toolchain and cross builds](../building/compile-anywhere.md) |

## What you need

- A GitHub **organization**. Runner groups and organization-level GitHub Apps exist only
  in organizations; a personal account cannot host the build host's runners.
- One x86-64 Linux machine for the build host, on Ubuntu 26.04 server. The kit's defaults
  give each of two long-job slots 4 threads and 24 GB, a small slot for short jobs 4 GB,
  and keep 28 GB of caches and images in memory, so they are sized for 8 threads and 64 GB. An Intel NUC 11 (i7, 8 threads, 61 GB, 4.5 TB)
  runs them.
- A developer machine (macOS arm64, Windows or Linux) with Git, Python 3.11 or later,
  CMake, Ninja and ccache, and on macOS and Linux LLVM 23.1.7 on `PATH`
  ([Installing](https://github.com/malkuth-software/gui_forms_devkit/blob/main/docs/installing.md)).

## The route through this section

1. [Make and build an app](make-an-app.md): the app and its first local build, against
   the prebuilt SDK.
2. [GUI.Forms atomic cached CI](atomic-cached-ci.md): why a job is fast, and what makes
   it slow.
3. [Add CI to an app](ci-for-an-app.md): a workflow that builds every platform through
   the harness.
4. [GUI.Forms build host](build-host.md): what runs on the machine and why.
5. [Set up a build host](set-up-a-build-host.md): the machine, the GitHub App and the
   routing, end to end.
6. [GUI.Forms live jobs](live-jobs.md): inspect a failed job, fix it in place and resume
   only what failed.
7. [Build an app for the web](web.md): the web site of an app that builds GUI.Forms from
   source, on a Linux machine, in the steps GUI.Forms' CI runs, and from a kept tree.
8. [Set up a macOS appliance](set-up-a-mac-appliance.md): one Mac of the organization's own
   that runs and packages what the build host built for macOS, and STXlib's macOS census.

Steps 1 and 3 give a program GitHub-hosted CI with the GUI.Forms caches. Steps 4 to 6 move its
Linux jobs onto the organization's own machine, and step 8 its macOS packaging.

## Coming from hosted CI

| Need | GitHub-hosted runners | A hosted runner service | GUI.Forms build host |
|---|---|---|---|
| Job start | a fresh virtual machine per job | a fresh runner instance per job | a fresh container per job, image in memory |
| Compiler cache | `actions/cache`, downloaded per job | a cache volume attached to the runner | a ccache in memory, shared by every job on the host |
| Actions cache | GitHub's service, 10 GB per repository | the provider's volume | a cache server on the host, scoped per repository and ref as GitHub scopes it |
| Toolchain | installed per job, or cached | cached on a volume | a read-only volume keyed by `toolchain.lock` |
| A failed job | logs only | SSH into the runner for a set time | the container held for 20 minutes; fix, resume the failed phase, or adopt a pushed fix |
| Same tree built twice | yes, unless the workflow prevents it | yes, unless the workflow prevents it | no: GUI.Forms atomic cached CI on every runner, hosted or not |
| macOS and Windows execution | yes | yes | macOS on the organization's [macOS appliance](set-up-a-mac-appliance.md); Windows jobs stay on Windows runners |
| Capacity | elastic | elastic | the host's slots; jobs queue |

```{toctree}
:hidden:

make-an-app
atomic-cached-ci
ci-for-an-app
build-host
set-up-a-build-host
live-jobs
web
set-up-a-mac-appliance
```
