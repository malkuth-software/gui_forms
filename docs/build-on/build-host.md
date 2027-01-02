# GUI.Forms build host

A **GUI.Forms build host** is one Linux machine that runs an organization's Linux CI jobs.
It registers with GitHub as runners in an organization runner group. Each job runs in a
fresh rootless container that starts from an image kept in memory, with the toolchain, the
caches and a work folder mounted into it. A GitHub-hosted runner starts a clean virtual
machine and downloads its caches each time. A build host starts a clean container and finds
its caches already in place, so a job spends its time compiling what changed.

The figure shows what is on the machine: the job queue feeds two slots for long jobs and
one for short jobs, each slot runs one job container at a time, and four stores are mounted
into every container.

![The GitHub job queue feeds three runner slots through single-use registrations: two for long jobs, one for short jobs under its own label. Each slot runs a job container from the slim job image. Four stores are mounted into every job container: the image store and the toolchain volume, read-only, and the cache in memory and the work folder.](diagrams/build-host-inside.svg)

## The rules

| Rule | What it causes or prevents | What enforces it |
|---|---|---|
| One job per container, one container per job | no state passes between jobs except through the mounted caches | `gf-runner-slot`: `podman run --rm` per job |
| A runner registration serves one job | no long-lived runner token on the machine | just-in-time configs minted through the GitHub App (`gf-jit.sh`); a failed start deletes its own registration |
| The GitHub App key never enters a job | a job cannot register runners | the key is read by the slot, outside the container |
| Jobs run as an unprivileged CI user, under rootless podman | a job cannot reach the host's root | the `gfci` user has no sudo; containers have no user-namespace remapping |
| A long job runs on its slot's own whole cores, with 24 GB | one job cannot starve another, and `nproc` in a job counts only its own threads | `gf-runner-slot` splits the cores equally from `lscpu`'s topology; `--cpuset-cpus`, `--memory 24g` |
| A short job runs in the small slot, under a label of its own | a one-minute gate never queues behind a long compile | `LABELS_SMALL`; the job names `vars.LINUX_X64_SMALL_RUNNER` |
| The cache server answers only the host and its containers | the cache is not reachable from the network | `etc/nftables.d-gf-cache.nft` |
| Pull requests from forks never reach the host | a stranger's code never runs on it | the same-repository condition in every routed `runs-on`, and the organization's approval policy for outside contributors |
| A different `toolchain.lock` is a different toolchain volume | jobs never see a half-updated toolchain | the volume's directory is keyed by the lock's SHA-256 |

## Long and short jobs

A build host has two kinds of slot. The numbered slots (`gf-runner@1`, `gf-runner@2`)
take the long jobs, anything that compiles; each owns whole cores and 24 GB. The small
slot (`gf-runner@small`) takes the short jobs: house style, change detection, coverage
lookups, receipts, cache prunes, publication. It runs on the cores the equal split leaves
over. With none left over it runs on the last core, which it shares with the last numbered
slot at CPU shares of 128 against their 1024. It has 4 GB.

A short job pays little for sharing a core, and it does not wait. Without the small slot,
a one-minute gate waits for a free long-job slot, which can take as long as a compile.

## The job image

The job image is Ubuntu 24.04 (glibc 2.39, as GitHub's `ubuntu-24.04` runners) with only
what the routed jobs run, built with `--squash-all` in three tags, each on the one before:

| Tag | Adds | Size |
|---|---|---:|
| `gf-ci:24.04` | the packages jobs use, the Mesa, DRM, libinput and udev client libraries a panel needs; no documentation, locales or recommends | 675 MB |
| `gf-ci-runner:24.04` | actions/runner, pinned by SHA-256, trimmed | 887 MB |
| `gf-ci-runner-cache:24.04` | the local cache hook, the shared ccache settings and the live-job agent | 888 MB |

The image carries no compiler. `/usr/lib/llvm-23` and the `-23` programs are links into
the toolchain volume, so a toolchain bump rebuilds no image.

## The stores

| Store | Where | Lifetime |
|---|---|---|
| Image store | `/srv/gf-images`, 12 GB in memory; loaded at boot from one compressed archive | replaced by each image rebuild |
| Toolchain volume | `/srv/gf-toolchain/<lock key>`, read-only: the pinned LLVM, the Linux, musl and Windows runtimes, the arm64 glibc and FreeBSD sysroots | one per `toolchain.lock` |
| Cache | `/srv/gf-cache`, 16 GB in memory, saved to disk every 10 minutes and at shutdown: the Actions cache entries and ccache | least recently used entries go past 12 GiB |
| Tool cache | `/srv/gf-toolcache`: `setup-python`'s installs | persistent |
| Work folder | `/var/lib/gf-work/<job>`, on disk, so it does not count against the job's memory | removed with the container |

The cache server, `gf_cache_server.py`, speaks GitHub's cache service: a job's
`actions/cache` steps work unchanged. The runner in the image is patched so that its
`ACTIONS_RESULTS_URL` points at the host, and entries are scoped by the repository and ref
in the job's own token, as GitHub scopes them. Artifact uploads pass through to GitHub.

## Start time

The image store sits in memory, so a container start reads no disk. On the NUC 11 build
host (i7, 8 threads, 61 GB), at load 9 with two CI jobs running, `podman run --rm` of the
job image with `true` as its command took 0.10 to 0.49 s over five runs from the store in
memory. The same command took 4 to 55 s with a 5 GB image in a disk store that also served the two running jobs.

## Local builds beside CI

CI's step timeouts are set for a machine running only CI. A build an operator runs on
the same host starts at a low weight, for the operator's whole user slice and for the
command:

```sh
sudo systemctl set-property user-$(id -u).slice CPUWeight=20 IOWeight=20
systemd-run --user --scope -q -p CPUWeight=20 -p IOWeight=20 podman run ...
```

An idle machine still gives that build every core.

## What a build host does not replace

A build host runs Linux x86-64 jobs. By
[GUI.Forms toolchain and cross builds](../building/compile-anywhere.md#hosts-and-targets),
from Linux x86-64 GUI.Forms builds and tests Linux x86-64, cross-builds FreeBSD for
a test host that runs the tests over ssh, and cross-builds macOS arm64 from STXlib's
declarations for a Mac that runs what the host built and compiles nothing: GitHub's
`macos-15` runner, or the organization's own [macOS appliance](set-up-a-mac-appliance.md),
which also runs STXlib's macOS census. Programs for Windows and Linux arm64 build and run on their own systems, so those
jobs stay on GitHub's `windows-2022` and `ubuntu-24.04-arm` runners, or on the
organization's own machines registered as ordinary self-hosted runners. The kit covers the
Linux host only.

## Where it lives

template_harness `runner/`: `nuc/bootstrap.sh`, `nuc/gf-runner-slot`, `nuc/image/`,
`nuc/toolchain-volume.sh`, `nuc/gf-images`, `nuc/systemd/`, `gf_cache_server.py`,
`gf_jobs.py`, and `nuc/README.md`, the operator's reference.

## See also

- [Set up a build host](set-up-a-build-host.md): from a bare machine to routed jobs.
- [GUI.Forms live jobs](live-jobs.md): what happens to a job that fails here.
- [Set up a macOS appliance](set-up-a-mac-appliance.md): the one Mac that runs and packages
  what the host built for macOS.
