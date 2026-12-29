# GUI.Forms live jobs

A **GUI.Forms live job** is a CI job on a [GUI.Forms build host](build-host.md) whose
failure can be inspected, fixed in place and resumed instead of rerun. When a phase
fails, the job's check reports the failure at once. The job's container stays, with its
build tree, its compiler cache and its environment. A fix then reruns only the phases that
failed, and ninja and ccache rebuild only what the fix changed. A GitHub-hosted job ends
with its machine. A hosted debugging step can hold the machine open for a shell, but a
fix there is not the job's result: the job must run again from the start.

The figure shows the path of a failed job: hold, then a small fix in place or a pushed
fix adopted by the held job, then a rerun of the failed phases.

![A job runs configure, compile and test. A failing phase sends one hilltop event with all its errors and the job holds, its check failed and its container kept. A small fix in place or a larger pushed fix, adopted by the held job, leads to a rerun of the failed phases only.](diagrams/live-job-states.svg)

## Phases and hilltops

The job image puts `ninja`, `cmake` and `ctest` shims first on `PATH`. Each top-level call
is a **phase**: configure, compile or test. ninja runs with `-k 0`, so every independent
target is tried and one phase reports every error it can reach. The output passes through
unchanged and is parsed into records:

- clang diagnostics, with file, line, column and target;
- lld errors and their references;
- ninja's failed edges;
- CMake errors;
- CTest failures.

A phase's end is its **hilltop**: one event with all of that phase's errors. A step reports
work no shim sees with `gf-report` (`phase-begin`, `error --file F --line N --message M`,
`phase-end --rc N`).

## The hold

| Rule | What it causes | What enforces it |
|---|---|---|
| A job holds only on failure, and only on a build host | GitHub-hosted runs and passing jobs are unchanged | the hold step's condition, `failure() && runner.environment == 'self-hosted'` |
| The check fails at once | nothing waits on a held job | `gf-hold` returns at once; the container outlives its runner |
| A hold ends 20 minutes after the last activity, on release, or on a hand-off | a held container never stays forever | the registry's timer |
| At most two jobs hold on one host | held jobs cannot fill the machine | the registry's `--max-held`; past it a failure does not hold |
| A held job does not block its slot | the queue keeps moving | the slot starts its next runner once the registry reports the hold |
| Registry writes carry the job's own token, operator commands sign as admin | one job cannot change another's entry | HMAC of the host's secret and the job id |

## Fixing a held job

| Command (on the host) | What it does |
|---|---|
| `gf-job list [--table]` | every job, as JSON |
| `gf-job show ID` | one job: its phases, errors, log tail, failed step and hold |
| `gf-job events [--since N] [--once] [--type hilltop,hold]` | the event stream, one JSON object a line |
| `gf-job shell ID [-- CMD]` | a shell, or a command, in the held container, in the failed step's directory and environment |
| `gf-job resume ID [--step] [-m MSG]` | commits the edits, one commit per file, and reruns the failed phases (`--step`: the whole failed step) |
| `gf-job publish ID` | the fixes as a git bundle on standard output |
| `gf-job adopt ID SHA` | takes a pushed commit into the held tree and reruns from the earliest phase it touches |
| `gf-job release ID` | ends the hold |

**A small fix in place.** Edit through `gf-job shell` and run `gf-job resume`, again while the phase
fails; then push the fix from a machine with push rights:

```sh
ssh build-1 gf-job publish <id> > fix.bundle
git fetch fix.bundle HEAD
git push origin FETCH_HEAD:refs/heads/<pull-request-branch>
```

`publish` refuses anything larger than a slip: more than 3 fixes, a fix that touches more
than one file or more than 40 lines, or one that adds, deletes or renames a file.

**A larger fix.** Write it from the registry's errors and push it to the pull request as
usual. The push starts a fresh run. Its first step asks the registry for a held job with
the same key (repository, pull request, workflow, job and matrix leg), and that job
adopts the pushed head:

1. The held job applies the change.
2. Configure reruns only when a CMake input or a lock file changed.
3. It reruns every work step of the job, from the first through the failed one, whatever
   the change. Ninja and ccache keep that incremental, and no step's result is taken from
   the old head.

When no work step comes after the failed one, the held job's result is the whole job's.
The fresh run reports it as its own check and builds nothing. When a work step follows,
or the change does not apply, the fresh run builds as usual on a warm ccache, and the held
job is released. A work step is any step except those that run only on a failure or a
cancel, or under `always()` alone: a step under a matrix or outcome condition is work.

## The workflow steps

`route_live.py apply` adds two steps to every job whose `runs-on` names
`vars.LINUX_X64_RUNNER`. It also gives every step an id and adds
`steps.gf-live.outputs.adopted != 'true'` to every step's condition:

```yaml
      - name: Live-job hand-off (NUC)
        id: gf-live
        if: runner.environment == 'self-hosted'
        env:
          GF_LIVE_MATRIX: ${{ toJSON(matrix) }}
        run: gf-live begin
      # ... the job's own steps ...
      - name: Hold for a live fix (NUC)
        if: failure() && runner.environment == 'self-hosted' && steps.gf-live.outputs.adopted != 'true'
        env:
          GF_LIVE_STEPS: ${{ toJSON(steps) }}
          GF_LIVE_MATRIX: ${{ toJSON(matrix) }}
          GF_LIVE_ALL: <every step id, in order>
          GF_LIVE_ORDER: <the ids of the work steps>
        run: gf-hold
```

GitHub-hosted runs skip both. The edit is textual, keeps comments and layout, and is
idempotent; `route_live.py apply --check` lists files that still need it.

## Limits

- A job that is adopted runs none of its own steps, so its outputs are empty: a job
  downstream of it sees what it sees for a skipped job.
- Steps in `shell: python` or another non-bash shell are not captured. A hold still lets
  them be inspected, but a rerun covers only their recorded phases.

## Where it lives

template_harness `runner/nuc/live/gf_live.py` (the agent in the image),
`runner/gf_jobs.py` (the registry, served by `gf_cache_server.py` at `/jobs`),
`runner/nuc/gf-job` and `runner/nuc/route_live.py`.

## See also

- [Set up a build host](set-up-a-build-host.md#route-the-jobs): routing the jobs that
  get these steps.
- [GUI.Forms atomic cached CI](atomic-cached-ci.md): a pushed fix that leaves a tree
  already passed is taken without a build.
