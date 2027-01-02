# Set up a macOS appliance

A **macOS appliance** is one Mac that runs only two kinds of CI job. The
[build host](build-host.md) builds every macOS program on Linux, from STXlib's
declarations; the appliance runs what it built, then strips, signs and packages it. It
also runs STXlib's macOS census, which writes those declarations from the SDK on a Mac
the organization owns. Nothing else runs on it, it holds no secret a job can read, and
nothing a job writes outlives the job.

With the build host and the appliance, an organization builds, tests and packages its
Linux and macOS programs on machines of its own: the appliance is the only macOS machine it
needs. Windows programs and tests still run on Windows ([Windows](#windows)).

The examples use the organization `example-org`, the Mac `mac-1` and the repository
`example-org/taskboard`.

![The GitHub queue feeds two runner slots, one per role. Each slot mints a single-use registration and runs one job as its role's account: gfpkg for packaging, gfcensus for the census. The two jobs share one job lock. The App key is readable only by root; the runner, the tool cache and the lock file are read-only.](diagrams/mac-appliance-inside.svg)

## What it runs

| Role | Label | Account | Runs |
|---|---|---|---|
| package | `gf-mac-package` | `gfpkg` | unpack a tree the build host built, run its Mac tests, strip it, sign it ad hoc (`codesign --sign -`), `ditto` and `pkgbuild`, upload |
| census | `gf-mac-census` | `gfcensus` | STXlib's `tools/macos_api`: scan, generate, check, the native facts, and the run and compare of the facts programs the build host cross-built |

A package job has no compiler (it sets `CC=/usr/bin/false`), no signing identity and no
secret. The census role is for an organization that maintains STXlib's macOS declarations,
or a fork of STXlib: a team that builds on the published GUI.Forms SDK needs only the
package role.

The kit is template_harness `runner/mac/`; its `README.md` is the operator's reference.

- **Two slots, one job at a time.** Each role is a launchd daemon that runs as root, mints a
  single-use runner registration through a GitHub App, runs exactly one job as the role's
  account and repeats. A registration carries one role's labels, and the account a runner
  runs as is fixed before GitHub gives it a job, so each role has its own slot. The two
  slots share one job lock: a job that starts while the other role's job runs waits for it,
  and the wait counts against its `timeout-minutes`.
- **Accounts instead of containers.** `gfpkg` and `gfcensus` are standard accounts with no
  password, no shell and no administrator, SSH or Screen Sharing rights. Each home is on the
  internal disk, mode 0700.
- **The wipe.** After each job the slot kills every process of the account and deletes its
  work folder, everything else in its home, its per-user temporary and cache folders and its
  files in `/tmp`. A registration that never took a job is deleted on GitHub.
- **Secrets out of reach.** The App's identity and key are in
  `/Library/Application Support/gf-runner/`, readable only by root. The runner's single-use
  config reaches it in the environment, never in a command line, which every account can
  read.
- **Pinned and read-only.** GitHub's runner for `osx-arm64` and the Python the jobs'
  `setup-python` asks for are pinned by version and SHA-256 and installed root-owned. A job
  cannot change what the next job runs.

## Windows

No census needs Windows. STXlib's Windows API headers are generated from Microsoft's Win32
metadata, and `llvm-dlltool` makes the import libraries from STXlib's export lists
([Windows builds](../building/windows-builds.md)). A system DLL such as `avrt.dll` is one the
packagers list as allowed; it needs no Windows machine. The tools the Windows packagers call,
`llvm-objdump`, `llvm-strip` and NSIS's `makensis`, exist on Linux.

What needs Windows, or Wine, is running Windows programs and their tests. And today the
Windows builds run on Windows too: Linux x86_64 to Windows x86_64 is not a pair CI builds
and tests ([Hosts and targets](../building/compile-anywhere.md#hosts-and-targets)), and the
applications' Windows jobs compile, test and package on GitHub's `windows-2022` runner. An
organization that ships Windows programs keeps those jobs on a Windows runner, hosted or its
own.

## Prepare the Mac

1. An arm64 Mac on macOS 15 or later, with FileVault on. The build host does the compiling,
   so any current Mac runs the package role; the jobs' work folders and a census's work go on
   its internal disk.
2. As an administrator, install:
   - the Command Line Tools (`xcode-select --install`), or Xcode, with the macOS 15 SDK
     (`MacOSX15*.sdk`); the package jobs use `codesign`, `strip`, `otool` and
     `install_name_tool` from them, and the census reads the SDK;
   - for the census only: Homebrew, then `brew install llvm@23`, and Rosetta 2
     (`softwareupdate --install-rosetta`), which runs the x86_64 facts programs.
3. Clone template_harness on it:

   ```sh
   git clone https://github.com/malkuth-software/template_harness
   ```

## The fence

A job account must not read any other account's files. Every job runs under a sandbox
profile, `job.sb`, which the runner slot applies through `sandbox-exec`, so every step of the
job inherits it:

- the job reads the system, the developer tools, Homebrew and the network as any standard
  account can;
- it cannot read, list or write another account's home or anything under `/Volumes`;
- nothing on the Mac changes: no other account's files, permissions or settings.

The bootstrap proves the fence as each job account before it enables a slot, and the slot
checks that the fence starts before each job.

### Optional: hardening

The fence covers the jobs. `--check` reports what exposes an account's files to every other
account on the Mac, and `--harden` fixes it, for operators who want that as well:

```sh
sudo bash template_harness/runner/mac/bootstrap.sh --check
```

| Finding | Why it matters | `--harden` |
|---|---|---|
| a volume with ownership disabled ("Owners: Disabled") | every account sees every file on it as its own | turns ownership on and closes the volume's root directory to its owner (`chmod 700`) |
| a home readable by group or others | every local account is in `staff` | `chmod 700` |

```sh
sudo bash template_harness/runner/mac/bootstrap.sh --harden
```

`--harden` lists each volume's top-level entries and the homes it will close, and asks
before it changes anything. Files written while a volume's ownership was off can belong to
`_unknown` once it is on; it lists them and changes no file's owner. The bootstrap reports
the findings and does not wait on them.

## Run the bootstrap

```sh
sudo bash template_harness/runner/mac/bootstrap.sh
```

The script is idempotent: every step checks before it changes anything, so it is run again
after each later step. It creates or checks:

- the accounts `gfpkg` and `gfcensus`, each with its own group;
- `/Library/Application Support/gf-runner/`, root-only, for the two secrets;
- the runner, the job-started hook that takes the job lock, the lock file, and the slot
  script, in `/usr/local/lib/gf-runner/` and `/usr/local/bin/`;
- the tool cache `/usr/local/gf-toolcache` with Python 3.12;
- the launchd daemons `gf-mac-runner.package` and `gf-mac-runner.census`.

The runner makes only outbound connections and opens no port, so the bootstrap leaves the
application firewall as it is.

Without the GitHub App's two secrets it stops before it enables the slots.

## The GitHub App and the runner groups

The App is the one that mints the [build host's](set-up-a-build-host.md#create-the-github-app)
registrations: it needs **Self-hosted runners: Read and write** on the organization and
nothing else. Generate a second private key on its page for `mac-1`; never copy a key between
machines.

Two runner groups, in the organization's settings under **Actions**, **Runner groups**:

1. **The package group** (for example `mac-package`): limited to the repositories whose
   packaging the appliance takes. If any of them is public, turn on **Allow public
   repositories**.
2. **The census group** (for example `mac-census`): limited to the STXlib repository, with
   **Allow public repositories** on if it is public, and its workflow access set to
   **Selected workflows** with the one entry

   ```
   example-org/stxlib/.github/workflows/macos-census.yml@refs/heads/main
   ```

   so no other workflow, branch or pull request can run on it.

Read the groups' ids:

```sh
gh api orgs/example-org/actions/runner-groups --jq '.runner_groups[] | {id, name}'
```

Under **Actions**, **General**, fork pull request approval stays at **Require approval for
all external contributors**.

## Install the secrets and enable the slots

On the Mac, write `/Library/Application Support/gf-runner/app.env` from
`runner/mac/app.env.example`:

```sh
APP_ID=<the App ID>
INSTALLATION_ID=<the installation ID>
ORG=example-org
RUNNER_NAME=mac-1
RUNNER_GROUP_ID_PACKAGE=<the package group's id>
LABELS_PACKAGE='["self-hosted","macOS","ARM64","gf-mac-package"]'
RUNNER_GROUP_ID_CENSUS=<the census group's id>
LABELS_CENSUS='["self-hosted","macOS","ARM64","gf-mac-census"]'
```

Leave out the two census lines for no census slot. Install it and the key, delete the
downloaded key, and run the bootstrap again:

```sh
sudo install -o root -g wheel -m 0600 app.env "/Library/Application Support/gf-runner/app.env"
sudo install -o root -g wheel -m 0400 mac-1.pem "/Library/Application Support/gf-runner/app.pem"
sudo bash template_harness/runner/mac/bootstrap.sh
```

Each enabled slot registers one runner, named `mac-1-package-<time>` or
`mac-1-census-<time>`, which shows as idle in its group:

```sh
gh api orgs/example-org/actions/runners --jq '.runners[] | {name, status}'
```

## Route the jobs

One organization variable names the package label. Each packaging job names the variable,
and falls back to GitHub's `macos-15` runner when the variable is empty or the event is a
fork's pull request:

```sh
gh variable set MACOS_PACKAGE_RUNNER --org example-org --visibility all --body gf-mac-package
```

```yaml
runs-on: ${{ (github.event_name != 'pull_request' || github.event.pull_request.head.repo.full_name == github.repository) && vars.MACOS_PACKAGE_RUNNER || 'macos-15' }}
```

Route only jobs that run what the build host built: a job that compiles belongs on the build
host, and on the appliance its compiler is `/usr/bin/false`. A routed job that names a path
of GitHub's image, such as `DEVELOPER_DIR: /Applications/Xcode_16.4.app/Contents/Developer`,
sets it only when `runner.environment` is `github-hosted`: the appliance's developer tools are
the ones `xcode-select -p` names. A job's plain `python3` is the tool cache's 3.12. A routed
job's `timeout-minutes` covers the wait for a running census, when the organization runs one.
Clearing the variable sends every packaging job back to GitHub's runners.

The census workflow names its own variable, visible to the STXlib repository:

```sh
gh variable set MACOS_CENSUS_RUNNER --org example-org --repos stxlib --body gf-mac-census
```

Without it the census workflow skips every job.

## Run a census

By the workflow, from `main`:

```sh
gh workflow run macos-census.yml -R example-org/stxlib --ref main
```

It runs in three legs: on the appliance, the census and the native facts; on the build host,
STXlib's macOS runtimes and the facts program built against the generated headers, for arm64
and x86_64; on the appliance again, the cross-built programs run and their facts compared
with the SDK's. On a match, and when the generated tree differs from `main`'s, the last leg
opens a pull request with `tools/macos_api/roots.txt` and `src/hosted/macos/api/`. A pull
request opened with a workflow's own token starts no workflow of its own: a push to its
branch, or closing and reopening it, starts its checks.

By hand, on the Mac:

```sh
sudo bash template_harness/runner/mac/census.sh --out ~/census --ref main
```

It stops the census slot for the run, waits for the job lock, runs the same steps as
`gfcensus` in a private work folder, and copies out only `roots.txt`, the generated tree and
the two native facts files. `--log FILE` keeps the full log on the Mac.

## What never leaves the Mac

STXlib builds macOS programs on Linux the way Go's toolchain does: its own generator runs on
the organization's Mac against the installed SDK, observes facts (values, sizes, offsets,
symbol spellings, install names) and writes them as STXlib's own declarations
(STXlib `tools/macos_api/README.md`;
[Anywhere-From-Anywhere C++ compiling Without the Headache](../user/anywhere-from-anywhere.md)).
No Apple header text, text stub, module map, library or SDK-built object leaves the Mac. On the
appliance that rule is mechanical:

- the AST dumps, trial compiles and full logs live in the job's work folder, which the wipe
  deletes;
- the census uploads a fixed list of paths: `roots.txt`, `src/hosted/macos/api/` and the two
  native facts files, with no globs over the work folder;
- the steps that read the SDK print only the tools' own status lines, since a compiler
  diagnostic can quote SDK text.

## Replace the machine

The appliance keeps nothing that is not rebuilt from template_harness and the two secrets.

1. On GitHub, delete the old Mac's key on the App's page, and any of its runners left in the
   groups.
2. Prepare the new Mac and run the bootstrap (above).
3. Generate a new key for it and install the two secrets; the second bootstrap run enables
   the slots. The runner groups and the routing variables stay as they are.

## Keep it current

- GitHub refuses runners that are too old. Bump `RUNNER_VERSION` and `RUNNER_SHA256` in
  `runner/mac/bootstrap.sh` from the actions/runner release page, run it, and restart each
  slot when it is idle (`sudo launchctl kickstart -k system/gf-mac-runner.package`).
- Install macOS and Command Line Tools updates when no job runs. STXlib's generation record,
  `src/hosted/macos/api/GENERATION.json`, names the SDK each census read.

## When a job does not start

| Symptom | Cause |
|---|---|
| The job waits in the queue | its `runs-on` label is not in the role's `LABELS_*`, the repository is not in the runner group, the group does not allow public repositories, or the slot is not enabled (the bootstrap says why) |
| The census waits in the queue | the run is not the census workflow on `refs/heads/main`, which the census group admits alone |
| A job spends minutes in "A job started hook" | it waits for the job lock while the other role's job runs |
| `setup-python` fails | the job asks for a Python the tool cache does not hold; a job account cannot install one |
| An offline runner stays in a group | a registration outlived its slot; delete it with `gh api -X DELETE orgs/example-org/actions/runners/<id>` |
