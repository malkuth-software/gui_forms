#!/usr/bin/env python3
"""Skip, on a push to main, the work the merged pull request's run already did on the same tree.

  python3 gui_forms/tools/ci_main_coverage.py lookup --kind <kind> --job <producer job name>
      [--needs-artifact <name>]...

A checkpoint merges only green (merge-checkpoint), as a merge commit of a
branch that is up to date with main, so the commit a push to main builds has
the tree of the pull request's test merge commit, which that pull request's
native.yml run built and checked. Building it again on main repeated the
work (owner, 2026-11-30: "it runs once on the actual merge and once on the
pr. so it is actually excess work").

A job whose pull-request run can stand for main's records a receipt when it
passes on a pull request or a merge group (`tools/ci_tree_receipt.py write
--kind <kind>`, the artifact gui-tree-<kind>-<tree>). On a push to main,
`lookup` finds that receipt for main's tree and accepts it only when:

- the producer is an older native.yml run of this repository, of a pull
  request from a branch of it or of a merge group: never a fork's, never a
  push, a schedule or a dispatch;
- that whole run completed with success. A cancelled run (a pull request
  merged or closed while its run was going, which
  cancel-closed-pull-requests.yml cancels), a failed one or one still going
  covers nothing, whatever its jobs had finished;
- its job named --job succeeded;
- the receipt is intact, names this tree, the producer run and full
  coverage, and was not itself carried from another run;
- the producer checked out this tree: its head, or a test merge commit of
  its head (template_harness ci_tree_receipt.checked_out_tree);
- every artifact named by --needs-artifact is in the producer run and has
  not expired, so the job can take what it reuses from there.

It then writes the step outputs covered=true and producer-run. Otherwise
covered=false and the job runs as before. Every other event (a pull request,
a merge group, the daily schedule, a dispatch) is never covered: the pull
request's run stays the gate before a merge and the schedule the full
backstop. A lookup that fails is never covered and never fails the job.
"""
from __future__ import annotations
import argparse
import os
import subprocess
import sys
from typing import Any

import harness_link  # noqa: F401  (puts the harness's tools on sys.path)
import ci_tree_receipt

MAIN_REF: str = 'refs/heads/main'
# The runs whose work a push to main may carry: the merged pull request's,
# and a merge group's (whose commit main becomes).
PRODUCER_EVENTS: tuple[str, ...] = ('pull_request', 'merge_group')


class GitHub(ci_tree_receipt.GitHub):
    """ci_tree_receipt's view of the repository, with a run's artifacts by name."""

    def run_artifacts(self, run_id: int, name: str) -> list[dict[str, Any]]:
        listing: dict[str, Any] = self.api('actions/runs/' + str(run_id) + '/artifacts?per_page=100&name=' + name)
        artifacts: list[dict[str, Any]] = listing['artifacts']
        return artifacts


def on_main_push(event: str, ref: str) -> bool:
    """Whether this run is a push to main, the only run a pull request's work can cover."""
    result: bool = event == 'push' and ref == MAIN_REF
    return result


def completed_with_success(run: dict[str, Any]) -> bool:
    """Whether the whole run finished and succeeded (not cancelled, failed, skipped or still going)."""
    result: bool = run.get('status') == 'completed' and run.get('conclusion') == 'success'
    return result


def full_receipt(receipt: dict[str, Any]) -> bool:
    """Whether a receipt records work its own run did over everything, not work carried from another run."""
    result: bool = receipt.get('coverage') == 'everything' and not receipt.get('carried_from')
    return result


def artifacts_present(github: GitHub, run_id: int, names: list[str]) -> bool:
    """Whether the run holds an unexpired artifact of every name in names."""
    name: str
    for name in names:
        found: bool = False
        artifact: dict[str, Any]
        for artifact in github.run_artifacts(run_id, name):
            if artifact.get('name') == name and not artifact.get('expired'):
                found = True
        if not found:
            print('Run ' + str(run_id) + ' has no unexpired artifact ' + name, flush=True)
            return False
    return True


def covering_receipt(github: GitHub, kind: str, job: str, tree: str, current_run: int,
                     needed: list[str], producer_workflow: str | None = None) -> dict[str, Any] | None:
    """The receipt of a successful pull-request or merge-group run that covers this tree's job, or None.

    producer_workflow is the workflow whose runs may cover it (its path, as a
    run reports it); by default the project's native workflow."""
    workflow: str = ci_tree_receipt.native_workflow() if producer_workflow is None else producer_workflow
    wanted: str = ci_tree_receipt.artifact_name(kind, tree)
    artifact: dict[str, Any]
    for artifact in github.artifacts(wanted):
        producer: int = int(artifact['workflow_run']['id'])
        # Older runs only: a rerun of this run, or a newer one, proves nothing here.
        if producer >= current_run or artifact.get('expired') or artifact.get('name') != wanted:
            continue
        if int(artifact.get('size_in_bytes', ci_tree_receipt.RECEIPT_BOUND + 1)) > ci_tree_receipt.RECEIPT_BOUND:
            continue
        run: dict[str, Any] = github.run(producer)
        if not ci_tree_receipt.trusted_run(run, github.repository, workflow) or run.get('event') not in PRODUCER_EVENTS:
            print('Run ' + str(producer) + ' is not a pull request or merge group run of ' + workflow, flush=True)
            continue
        if not completed_with_success(run):
            print('Run ' + str(producer) + ' ended ' + str(run.get('status')) + '/' + str(run.get('conclusion'))
                  + '; only a run that completed with success covers a tree', flush=True)
            continue
        if not ci_tree_receipt.job_succeeded(github.jobs(producer), job):
            print('Run ' + str(producer) + "'s job " + job + ' did not succeed', flush=True)
            continue
        receipt: dict[str, Any] | None = ci_tree_receipt.receipt_from_zip(github.download(int(artifact['id'])),
                                                                          str(artifact.get('digest', '')))
        if (receipt is None or not ci_tree_receipt.matching_receipt(receipt, kind, tree, producer)
                or not full_receipt(receipt)):
            print('Run ' + str(producer) + "'s receipt does not record its own full " + kind + ' on this tree',
                  flush=True)
            continue
        if not ci_tree_receipt.checked_out_tree(github, run, receipt, tree):
            print('Run ' + str(producer) + ' did not check out this tree', flush=True)
            continue
        if not artifacts_present(github, producer, needed):
            continue
        print('Run ' + str(producer) + ' (' + str(run.get('event')) + ') passed ' + job + ' on tree ' + tree
              + '; this push takes its work', flush=True)
        return receipt
    print('No successful pull request run passed ' + job + ' on tree ' + tree + '; running it', flush=True)
    return None


def main(argv: list[str] | None = None) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands: Any = parser.add_subparsers(dest='command', required=True)
    lookup_parser: argparse.ArgumentParser = commands.add_parser(
        'lookup', help="find the merged pull request's receipt for this tree")
    lookup_parser.add_argument('--kind', required=True, help='the receipt kind the producer job writes')
    lookup_parser.add_argument('--job', required=True, help="the producer job's name, as its run reports it")
    lookup_parser.add_argument('--needs-artifact', action='append', default=[],
                               help='an artifact the producer run must still hold (repeatable)')
    lookup_parser.add_argument('--workflow', default=None,
                               help="the producer's workflow path (default: the native workflow), for a job of"
                                    " another workflow, such as .github/workflows/web.yml")
    lookup_parser.add_argument('--repo', default=os.environ.get('GITHUB_REPOSITORY'))
    args: argparse.Namespace = parser.parse_args(argv)
    found: dict[str, Any] | None = None
    if not on_main_push(os.environ.get('GITHUB_EVENT_NAME', ''), os.environ.get('GITHUB_REF', '')):
        print('Not a push to main: ' + args.kind + ' runs in full', flush=True)
    elif not args.repo:
        print('No repository named: ' + args.kind + ' runs in full', flush=True)
    else:
        try:
            tree: str = ci_tree_receipt.git_field('%T')
            found = covering_receipt(GitHub(args.repo), args.kind, args.job, tree,
                                     int(os.environ['GITHUB_RUN_ID']), args.needs_artifact, args.workflow)
        except (subprocess.CalledProcessError, KeyError, ValueError, TypeError, OSError) as error:
            print('Coverage lookup failed (' + str(error) + '); running the job in full', flush=True)
            found = None
    if found is None:
        ci_tree_receipt.write_output('covered', 'false')
        ci_tree_receipt.write_output('producer-run', '')
        return 0
    ci_tree_receipt.write_output('covered', 'true')
    ci_tree_receipt.write_output('producer-run', str(found['run_id']))
    return 0


if __name__ == '__main__':
    sys.exit(main())
