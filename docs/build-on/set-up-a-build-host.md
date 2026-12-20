# Set up a build host

This page takes a bare Linux machine to a [GUI.Forms build host](build-host.md) that runs
an organization's Linux jobs. The machine keeps only caches and images, so a replacement
is the same steps again. The examples use the organization `example-org`, the machine
`build-1`, its runner label `example-build` and the repository `example-org/taskboard`.

## Prepare the machine

1. Install Ubuntu 26.04 server, minimal, on an x86-64 machine with 8 threads and 64 GB
   or more ([What you need](index.md#what-you-need)).
2. Give your user sudo and SSH key login.
3. Clone template_harness on it:

   ```sh
   git clone https://github.com/malkuth-software/template_harness
   ```

## Run the bootstrap

```sh
bash template_harness/runner/nuc/bootstrap.sh
```

The script is idempotent: every step checks before it changes anything, so it is run
again after each later step. It installs:

- the host packages (podman, uidmap, passt, fuse-overlayfs, nftables, gh and the rest);
- the CI user `gfci`, with no sudo and with subordinate ids;
- the cache in memory, the image store in memory, and their mount, save and load units;
- the cache server (with the live-job registry) and its firewall rule;
- `gf-runner-slot`, `gf-job` and `gf-images`, and the sudoers rule that lets your user reach held jobs;
- the three job images, built and archived;
- the toolchain volume.

Without the GitHub App's two secrets it stops before it enables the slots.

The toolchain volume needs a GUI.Forms checkout for the Windows runtimes:
`--gui-forms DIR` names one, and without it the script clones GUI.Forms' `main`. Other
options: `--slots N` (default 2) and `--operator USER`.

## Create the GitHub App

The App mints the single-use runner registrations. It needs one permission and holds
no access to code.

1. In the organization's settings, under **Developer settings**, choose **GitHub Apps**,
   then **New GitHub App**.
2. Name it, give any homepage URL, and turn **Webhook** off.
3. Under **Organization permissions**, set **Self-hosted runners** to
   **Read and write**. Leave every other permission at **No access**.
4. Set **Where can this GitHub App be installed?** to **Only on this account**, and
   create it. The App's settings page shows its **App ID**.
5. Under **Private keys**, choose **Generate a private key**. The browser downloads a
   `.pem` file.
6. Choose **Install App** and install it on the organization. The installation's
   settings page address ends in its **installation ID**.

## Create the runner group

1. In the organization's settings, under **Actions**, choose **Runner groups**, then
   **New runner group**.
2. Limit it to the repositories whose jobs the host takes. If any of them is public,
   turn on **Allow public repositories**.
3. Read the group's id:

   ```sh
   gh api orgs/example-org/actions/runner-groups --jq '.runner_groups[] | {id, name}'
   ```

4. Under **Actions**, **General**, set fork pull request approval to
   **Require approval for all external contributors**.

## Install the secrets and enable the slots

On the host, write `/etc/gf-runner/app.env` from `runner/nuc/app.env.example`:

```sh
APP_ID=<the App ID>
INSTALLATION_ID=<the installation ID>
ORG=example-org
RUNNER_GROUP_ID=<group id>
LABELS='["self-hosted","linux","x64","example-build"]'
LABELS_SMALL='["self-hosted","linux","x64","example-build-small"]'
```

`LABELS_SMALL` adds the small slot for short jobs; leave it out for none. The bootstrap's
`--slots N` (default 2) sets the number of slots for long jobs, which share the cores out
whole.

Copy the key to the host as `/etc/gf-runner/app.pem` and delete the downloaded copy:

```sh
sudo install -o gfci -g gfci -m 0640 app.env /etc/gf-runner/app.env
sudo install -o gfci -g gfci -m 0400 example-build.pem /etc/gf-runner/app.pem
bash template_harness/runner/nuc/bootstrap.sh
```

The second bootstrap run enables `gf-runner@1`, `gf-runner@2` and `gf-runner@small`.
Each slot registers one runner, which shows as idle in the runner group:

```sh
gh api orgs/example-org/actions/runners --jq '.runners[] | {name, status}'
```

For a second host, generate a second private key on the App's page. Never copy a key
between machines.

## Route the jobs

One organization variable names the host's label. Each Linux x64 job names the variable,
and falls back to GitHub's runner when the variable is empty or the event is a fork's
pull request:

```sh
gh variable set LINUX_X64_RUNNER --org example-org --visibility all --body example-build
gh variable set LINUX_X64_SMALL_RUNNER --org example-org --visibility all --body example-build-small
```

```yaml
runs-on: ${{ (github.event_name != 'pull_request' || github.event.pull_request.head.repo.full_name == github.repository) && vars.LINUX_X64_RUNNER || 'ubuntu-24.04' }}
```

A short job names the small slot's variable first:

```yaml
runs-on: ${{ (github.event_name != 'pull_request' || github.event.pull_request.head.repo.full_name == github.repository) && (vars.LINUX_X64_SMALL_RUNNER || vars.LINUX_X64_RUNNER) || 'ubuntu-24.04' }}
```

A label is chosen when a job is queued. Clearing `LINUX_X64_SMALL_RUNNER` sends short
jobs to the long-job slots; clearing both sends every job back to GitHub's runners. Then give the routed
jobs the live-job steps, and commit the edit:

```sh
python3 template_harness/runner/nuc/route_live.py apply .github/workflows/*.yml
python3 template_harness/runner/nuc/route_live.py apply --check .github/workflows/*.yml
```

[GUI.Forms live jobs](live-jobs.md#the-workflow-steps) shows the two steps it adds.

## Check the first job

Start a routed workflow by hand (`gh workflow run ci.yml -R example-org/taskboard`). Then:

- `sudo -iu gfci podman images` lists the three job image tags;
- `gf-job list --table` lists the running job;
- the job's log shows `/opt/gf-toolchain` mounted.

## Keep it current

- GitHub refuses runners that are too old. Bump `RUNNER_VERSION` and `RUNNER_SHA256` in
  `runner/nuc/image/Containerfile.runner` from the actions/runner release page, then run
  the bootstrap or `gf-images rebuild`.
- Rebuild the images weekly for security updates. Every job starts from the tag, so the
  next job takes the rebuilt image.
- A change to `toolchain.lock` makes a fresh toolchain volume; `current` names the one the
  slots mount.

## When a job does not start

| Symptom | Cause |
|---|---|
| The job waits in the queue | its `runs-on` label is not in `LABELS`, the repository is not in the runner group, or the group does not allow public repositories |
| An offline runner stays in the group | a container failed after its registration; delete it with `gh api -X DELETE orgs/example-org/actions/runners/<id>` |
| Jobs fail with a runner version error | the image's actions/runner is too old: bump it |
| `actions/cache` restores nothing on the host | the image is not the `-runner-cache` tag, so the runner talks to GitHub's cache |
