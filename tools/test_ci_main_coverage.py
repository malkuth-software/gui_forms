#!/usr/bin/env python3
"""Tests of tools/ci_main_coverage.py: a push to main skips only what a successful pull request run did.

The lookup must never take a cancelled, failed or unfinished run, a fork's,
a push's or a schedule's, another tree's, or a receipt carried from another
run; and outside a push to main it must cover nothing. The workflow checks
keep native.yml's and release.yml's skipped steps behind the lookup's
decision, so a step added later cannot run (or be skipped) by accident.
"""
from __future__ import annotations
import hashlib
import io
import json
import os
from pathlib import Path
import re
import tempfile
from typing import Any
import unittest
from unittest.mock import patch
import zipfile

import ci_main_coverage
import ci_tree_receipt

REPOSITORY: str = 'owner/gui_forms'
TREE: str = 'a' * 40
HEAD: str = 'b' * 40
MERGE: str = 'c' * 40
KIND: str = 'deployment-linux-x64'
JOB: str = 'deployment-linux-x64 / deployment (ubuntu-24.04, linux-x64, LINUX, bash)'
NEEDED: str = 'gui-deployment-objects-linux-x64'
WORKFLOWS: Path = Path(__file__).resolve().parents[1] / '.github' / 'workflows'
STEP_START: re.Pattern[str] = re.compile(r'^      - (?:name|uses):', re.MULTILINE)
STATUS_IN_CONDITION: re.Pattern[str] = re.compile(r'\b(?:always|success|failure|cancelled)\(\)')


def zipped(receipt: dict[str, Any]) -> bytes:
    stream: io.BytesIO = io.BytesIO()
    archive: zipfile.ZipFile
    with zipfile.ZipFile(stream, 'w') as archive:
        archive.writestr(ci_tree_receipt.RECEIPT_NAME, json.dumps(receipt))
    data: bytes = stream.getvalue()
    return data


class FakeGitHub(ci_main_coverage.GitHub):
    """One pull request run (id 10) that built the tree in its test merge commit; each test changes a field."""

    def __init__(self) -> None:
        super().__init__(REPOSITORY)
        self.receipt: dict[str, Any] = ci_tree_receipt.receipt_for(KIND, TREE, MERGE, '10', 'everything')
        self.run_record: dict[str, Any] = {
            'path': ci_tree_receipt.native_workflow(), 'event': 'pull_request', 'head_sha': HEAD,
            'status': 'completed', 'conclusion': 'success',
            'repository': {'full_name': REPOSITORY}, 'head_repository': {'full_name': REPOSITORY}}
        self.job_records: list[dict[str, Any]] = [{'name': JOB, 'conclusion': 'success'},
                                                  {'name': 'house-style', 'conclusion': 'success'}]
        # The pull request's head has an older tree; its test merge commit has main's.
        self.trees: dict[str, str] = {HEAD: 'e' * 40, MERGE: TREE}
        self.parents: dict[str, list[str]] = {MERGE: ['f' * 40, HEAD]}
        self.held: dict[str, bool] = {NEEDED: False}
        self.producer: int = 10

    def sealed(self) -> tuple[bytes, str]:
        data: bytes = zipped(self.receipt)
        digest: str = 'sha256:' + hashlib.sha256(data).hexdigest()
        return data, digest

    def artifacts(self, name: str) -> list[dict[str, Any]]:
        data: bytes
        digest: str
        data, digest = self.sealed()
        artifact: dict[str, Any] = {'id': 7, 'name': name, 'expired': False, 'size_in_bytes': len(data),
                                    'digest': digest, 'workflow_run': {'id': self.producer}}
        return [artifact]

    def run(self, run_id: int) -> dict[str, Any]:
        return self.run_record

    def jobs(self, run_id: int) -> list[dict[str, Any]]:
        return self.job_records

    def commit(self, revision: str) -> dict[str, Any]:
        parents: list[dict[str, str]] = []
        parent: str
        for parent in self.parents.get(revision, []):
            parents.append({'sha': parent})
        commit: dict[str, Any] = {'tree': {'sha': self.trees.get(revision, 'd' * 40)}, 'parents': parents}
        return commit

    def download(self, artifact_id: int) -> bytes:
        data: bytes = self.sealed()[0]
        return data

    def run_artifacts(self, run_id: int, name: str) -> list[dict[str, Any]]:
        if name not in self.held:
            return []
        artifact: dict[str, Any] = {'name': name, 'expired': self.held[name]}
        return [artifact]


def covered(github: FakeGitHub, needed: list[str] | None = None) -> int | None:
    wanted: list[str] = [NEEDED] if needed is None else needed
    receipt: dict[str, Any] | None = ci_main_coverage.covering_receipt(github, KIND, JOB, TREE, 20, wanted)
    if receipt is None:
        return None
    producer: int = int(receipt['run_id'])
    return producer


class CoveringReceiptTests(unittest.TestCase):
    def test_takes_the_merged_pull_requests_successful_run_of_this_tree(self) -> None:
        self.assertEqual(covered(FakeGitHub()), 10)

    def test_takes_a_merge_group_run_whose_head_is_this_tree(self) -> None:
        github: FakeGitHub = FakeGitHub()
        github.run_record['event'] = 'merge_group'
        github.trees[HEAD] = TREE
        github.receipt['revision'] = HEAD
        self.assertEqual(covered(github), 10)

    def test_never_takes_a_cancelled_run_even_when_its_job_had_passed(self) -> None:
        # #500: merged while its run was going; cancel-closed-pull-requests.yml
        # cancelled the run after this platform's job had already passed.
        github: FakeGitHub = FakeGitHub()
        github.run_record['conclusion'] = 'cancelled'
        self.assertIsNone(covered(github))

    def test_never_takes_a_failed_skipped_or_unfinished_run(self) -> None:
        conclusion: str
        for conclusion in ('failure', 'timed_out', 'skipped', 'neutral', 'action_required', 'stale'):
            github: FakeGitHub = FakeGitHub()
            github.run_record['conclusion'] = conclusion
            self.assertIsNone(covered(github), conclusion)
        going: FakeGitHub = FakeGitHub()
        going.run_record['status'] = 'in_progress'
        going.run_record['conclusion'] = None
        self.assertIsNone(covered(going))

    def test_never_takes_a_push_schedule_or_dispatch_run(self) -> None:
        event: str
        for event in ('push', 'schedule', 'workflow_dispatch', 'pull_request_target'):
            github: FakeGitHub = FakeGitHub()
            github.run_record['event'] = event
            self.assertIsNone(covered(github), event)

    def test_never_takes_a_fork_or_another_workflow(self) -> None:
        fork: FakeGitHub = FakeGitHub()
        fork.run_record['head_repository'] = {'full_name': 'someone/gui_forms'}
        self.assertIsNone(covered(fork))
        other: FakeGitHub = FakeGitHub()
        other.run_record['path'] = '.github/workflows/release.yml'
        self.assertIsNone(covered(other))

    def test_takes_only_the_named_producer_workflow(self) -> None:
        # A job of another workflow (web.yml) names it; a run of the native
        # workflow then covers nothing, and that workflow's run covers it.
        web: str = '.github/workflows/web.yml'
        github: FakeGitHub = FakeGitHub()
        self.assertIsNone(ci_main_coverage.covering_receipt(github, KIND, JOB, TREE, 20, [NEEDED], web))
        github.run_record['path'] = web
        receipt: dict[str, Any] | None = ci_main_coverage.covering_receipt(github, KIND, JOB, TREE, 20, [NEEDED], web)
        self.assertIsNotNone(receipt)

    def test_never_takes_this_run_or_a_newer_one(self) -> None:
        github: FakeGitHub = FakeGitHub()
        github.producer = 20
        github.receipt['run_id'] = '20'
        self.assertIsNone(covered(github))

    def test_needs_the_named_job_to_have_succeeded(self) -> None:
        failed: FakeGitHub = FakeGitHub()
        failed.job_records[0]['conclusion'] = 'failure'
        self.assertIsNone(covered(failed))
        missing: FakeGitHub = FakeGitHub()
        missing.job_records = [{'name': 'house-style', 'conclusion': 'success'}]
        self.assertIsNone(covered(missing))

    def test_needs_this_tree_checked_out(self) -> None:
        # The test merge commit was made on an older main: another tree.
        github: FakeGitHub = FakeGitHub()
        github.trees[MERGE] = 'd' * 40
        self.assertIsNone(covered(github))
        # A commit with this tree that does not merge the run's head.
        stranger: FakeGitHub = FakeGitHub()
        stranger.parents[MERGE] = ['f' * 40]
        self.assertIsNone(covered(stranger))

    def test_needs_a_full_receipt_of_its_own_work(self) -> None:
        partial: FakeGitHub = FakeGitHub()
        partial.receipt['coverage'] = 'selected'
        self.assertIsNone(covered(partial))
        carried: FakeGitHub = FakeGitHub()
        carried.receipt['carried_from'] = '5'
        self.assertIsNone(covered(carried))
        other_kind: FakeGitHub = FakeGitHub()
        other_kind.receipt['kind'] = 'deployment-windows-x64'
        self.assertIsNone(covered(other_kind))

    def test_needs_every_named_artifact_unexpired(self) -> None:
        expired: FakeGitHub = FakeGitHub()
        expired.held[NEEDED] = True
        self.assertIsNone(covered(expired))
        absent: FakeGitHub = FakeGitHub()
        absent.held = {}
        self.assertIsNone(covered(absent))
        self.assertEqual(covered(FakeGitHub(), []), 10)


class MainTests(unittest.TestCase):
    def outputs(self, event: str, ref: str) -> dict[str, str]:
        with tempfile.TemporaryDirectory() as directory:
            output: Path = Path(directory) / 'output'
            environment: dict[str, str] = {'GITHUB_EVENT_NAME': event, 'GITHUB_REF': ref,
                                           'GITHUB_OUTPUT': str(output), 'GITHUB_RUN_ID': '20',
                                           'GITHUB_REPOSITORY': REPOSITORY}
            with patch.dict(os.environ, environment):
                with patch.object(ci_main_coverage, 'covering_receipt',
                                  return_value=ci_tree_receipt.receipt_for(KIND, TREE, MERGE, '10', 'everything')):
                    with patch.object(ci_tree_receipt, 'git_field', return_value=TREE):
                        ci_main_coverage.main(['lookup', '--kind', KIND, '--job', JOB])
            pairs: dict[str, str] = {}
            line: str
            for line in output.read_text(encoding='utf-8').splitlines():
                name: str
                value: str
                name, _, value = line.partition('=')
                pairs[name] = value
        return pairs

    def test_a_push_to_main_takes_the_covering_run(self) -> None:
        self.assertEqual(self.outputs('push', 'refs/heads/main'), {'covered': 'true', 'producer-run': '10'})

    def test_nothing_else_is_ever_covered(self) -> None:
        event: str
        ref: str
        for event, ref in (('pull_request', 'refs/pull/5/merge'), ('merge_group', 'refs/heads/main'),
                           ('schedule', 'refs/heads/main'), ('workflow_dispatch', 'refs/heads/main'),
                           ('push', 'refs/heads/checkpoint/2026-11-30')):
            self.assertEqual(self.outputs(event, ref), {'covered': 'false', 'producer-run': ''}, event + ' ' + ref)

    def test_a_failed_lookup_runs_the_job(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            output: Path = Path(directory) / 'output'
            environment: dict[str, str] = {'GITHUB_EVENT_NAME': 'push', 'GITHUB_REF': 'refs/heads/main',
                                           'GITHUB_OUTPUT': str(output), 'GITHUB_RUN_ID': '20',
                                           'GITHUB_REPOSITORY': REPOSITORY}
            with patch.dict(os.environ, environment):
                with patch.object(ci_tree_receipt, 'git_field', side_effect=ValueError('no tree')):
                    self.assertEqual(ci_main_coverage.main(['lookup', '--kind', KIND, '--job', JOB]), 0)
            self.assertIn('covered=false', output.read_text(encoding='utf-8'))


def job_text(workflow: str, name: str) -> str:
    """The text of the top-level job `name` in workflow."""
    start: int = workflow.index('\n  ' + name + ':\n')
    following: re.Match[str] | None = re.compile(r'^  [A-Za-z0-9_-]+:\s*$', re.MULTILINE).search(workflow, start + 2)
    end: int = following.start() if following is not None else len(workflow)
    return workflow[start:end]


def steps_after(job: str, marker: str) -> list[str]:
    """The steps of job after the one whose text holds marker."""
    starts: list[int] = [match.start() for match in STEP_START.finditer(job)]
    starts.append(len(job))
    found: list[str] = []
    seen: bool = False
    index: int
    for index in range(len(starts) - 1):
        step: str = job[starts[index]:starts[index + 1]]
        if seen:
            found.append(step)
        elif marker in step:
            seen = True
    return found


def first_line(step: str) -> str:
    line: str = step.strip().splitlines()[0]
    return line


class WorkflowTests(unittest.TestCase):
    def test_every_deployment_build_step_waits_for_the_decision(self) -> None:
        # release.yml's deployment job: after the decision, a step runs on a
        # covered push to main only when it is one of the covered path's own
        # steps; every other step names the decision in its condition.
        job: str = job_text((WORKFLOWS / 'release.yml').read_text(encoding='utf-8'), 'deployment')
        covered_path: tuple[str, ...] = (
            "steps.decide.outputs.skip == 'true'",        # the covered path's own steps
            'name: Publish the deployment test cache',    # publishes either path's archive
            'name: Package the source SDK',               # packages the tree, no build needed
            'name: gui-forms-release-${{ matrix.platform }}',  # and its upload
            'id: dependencies',                           # the pinned sources the SDK reads
        )
        following: list[str] = steps_after(job, 'id: decide')
        self.assertGreater(len(following), 20)
        step: str
        for step in following:
            if any(fragment in step for fragment in covered_path):
                continue
            self.assertIn("steps.decide.outputs.skip != 'true'", step, first_line(step))

    def test_the_deployment_lookup_runs_only_on_a_push_to_main(self) -> None:
        job: str = job_text((WORKFLOWS / 'release.yml').read_text(encoding='utf-8'), 'deployment')
        self.assertIn("ci_main_coverage.py lookup --kind \"deployment-${{ matrix.platform }}\"", job)
        lookup: str = job[job.index('id: covered'):]
        self.assertIn("github.event_name == 'push' && github.ref == 'refs/heads/main'", lookup.splitlines()[1])

    def test_pull_requests_record_what_main_takes(self) -> None:
        release: str = (WORKFLOWS / 'release.yml').read_text(encoding='utf-8')
        self.assertIn('ci_tree_receipt.py write --kind "deployment-${{ matrix.platform }}"', release)
        platform: str = (WORKFLOWS / 'native-platform.yml').read_text(encoding='utf-8')
        self.assertIn('ci_tree_receipt.py write --kind "native-${{ inputs.platform }}"', platform)
        native: str = (WORKFLOWS / 'native.yml').read_text(encoding='utf-8')
        self.assertIn('ci_tree_receipt.py write --kind house-style', native)
        self.assertIn('ci_tree_receipt.py write --kind source-gates', native)
        web: str = (WORKFLOWS / 'web.yml').read_text(encoding='utf-8')
        self.assertIn('ci_tree_receipt.py write --kind web ', web)
        self.assertIn('ci_tree_receipt.py write --kind stxlib-web ', web)
        graph: str = (WORKFLOWS / 'exception-graph.yml').read_text(encoding='utf-8')
        self.assertIn('ci_tree_receipt.py write --kind exception-graph ', job_text(graph, 'exception-graph'))
        machines: str = (WORKFLOWS / 'state-machines.yml').read_text(encoding='utf-8')
        self.assertIn('ci_tree_receipt.py write --kind state-machines ', job_text(machines, 'state-machines'))

    def test_every_web_and_source_gate_step_waits_for_the_lookup(self) -> None:
        # Each job that looks up its receipt on main skips every later step
        # when covered; its receipt steps run only where it did the work. The
        # web job follows host-tools' decision (it names the web job's receipt).
        web: str = (WORKFLOWS / 'web.yml').read_text(encoding='utf-8')
        native: str = (WORKFLOWS / 'native.yml').read_text(encoding='utf-8')
        jobs: list[tuple[str, str, str]] = [
            (web, 'host-tools', "steps.covered.outputs.covered != 'true'"),
            (web, 'stxlib-web', "steps.covered.outputs.covered != 'true'"),
            (native, 'source-gate-shards-linux-x64', "steps.covered.outputs.covered != 'true'"),
            (native, 'source-gates-linux-x64', "steps.covered.outputs.covered != 'true'")]
        workflow: str
        name: str
        condition: str
        for workflow, name, condition in jobs:
            job: str = job_text(workflow, name)
            following: list[str] = steps_after(job, 'id: covered')
            self.assertGreater(len(following), 2, name)
            step: str
            for step in following:
                if 'steps.record.outcome' in step:
                    continue
                self.assertIn(condition, step, name + ': ' + first_line(step))
        web_job: str = job_text(web, 'web')
        build: str = web_job[web_job.index('steps:'):web_job.index('name: Build the browser host')]
        self.assertIn("needs.host-tools.outputs.covered != 'true'", build)

    def test_web_and_source_gate_lookups_run_only_on_a_push_to_main(self) -> None:
        web: str = (WORKFLOWS / 'web.yml').read_text(encoding='utf-8')
        native: str = (WORKFLOWS / 'native.yml').read_text(encoding='utf-8')
        self.assertIn('lookup --workflow .github/workflows/web.yml --kind web --job "Browser host (Emscripten)"', web)
        self.assertIn('lookup --workflow .github/workflows/web.yml --kind stxlib-web --job "STXlib web tests (Node)"', web)
        self.assertIn('lookup --kind source-gates --job "source-gates (linux-x64)"', native)
        texts: list[str] = [web, job_text(native, 'source-gate-shards-linux-x64'),
                            job_text(native, 'source-gates-linux-x64')]
        text: str
        for text in texts:
            for match in re.finditer(r'id: covered\n        if: (.*)\n', text):
                self.assertEqual(match.group(1), "github.event_name == 'push' && github.ref == 'refs/heads/main'")

    def test_every_house_style_check_waits_for_the_lookup(self) -> None:
        job: str = job_text((WORKFLOWS / 'native.yml').read_text(encoding='utf-8'), 'house-style')
        following: list[str] = steps_after(job, 'id: covered')
        self.assertGreater(len(following), 4)
        step: str
        for step in following:
            self.assertIn("steps.covered.outputs.covered != 'true'", step, first_line(step))

    def test_graph_and_state_machine_lookups_name_their_final_jobs(self) -> None:
        # The lookup runs in tools-shards on a push to main only, and names
        # the job that writes the receipt by the name its run reports.
        cases: list[tuple[str, str, str, str]] = [
            ('exception-graph.yml', 'exception-graph', 'exception-graph', 'exception-graph'),
            ('state-machines.yml', 'state-machines', 'state-machines', 'state-machine-gate')]
        file: str
        final: str
        kind: str
        job_name: str
        for file, final, kind, job_name in cases:
            workflow: str = (WORKFLOWS / file).read_text(encoding='utf-8')
            shards: str = job_text(workflow, 'tools-shards')
            self.assertIn('lookup --workflow .github/workflows/' + file + ' --kind ' + kind + ' --job ' + job_name + '\n',
                          shards)
            self.assertIn('\n    name: ' + job_name + '\n', job_text(workflow, final), file)
            matches: list[str] = re.findall(r'id: covered\n        if: (.*)\n', workflow)
            self.assertEqual(matches, ["github.event_name == 'push' && github.ref == 'refs/heads/main'"], file)
            record: str = job_text(workflow, final)[job_text(workflow, final).index('id: record'):]
            self.assertIn("(github.event_name == 'pull_request' || github.event_name == 'merge_group')",
                          record.splitlines()[1], file)
            self.assertNotRegex(record.splitlines()[1], STATUS_IN_CONDITION, file)

    def test_a_covered_graph_or_state_machine_push_skips_every_job(self) -> None:
        # Covered sets each job's scope to none, and every step after the
        # scope (but the scope-none message and the receipt's upload) and
        # every later job waits for a scope other than none.
        graph: str = (WORKFLOWS / 'exception-graph.yml').read_text(encoding='utf-8')
        machines: str = (WORKFLOWS / 'state-machines.yml').read_text(encoding='utf-8')
        scoped: list[tuple[str, str, str, str]] = [
            (graph, 'tools-shards', 'steps.covered.outputs.covered', "steps.scope.outputs.scope != 'none'"),
            (graph, 'prepare', 'needs.tools-shards.outputs.covered', "steps.scope.outputs.scope != 'none'"),
            (machines, 'tools-shards', 'steps.covered.outputs.covered', "steps.scope.outputs.scope != 'none'"),
            (machines, 'state-machines', 'needs.tools-shards.outputs.covered',
             "steps.scope.outputs.scope != 'none'")]
        workflow: str
        name: str
        source: str
        condition: str
        for workflow, name, source, condition in scoped:
            job: str = job_text(workflow, name)
            scope: str = job[job.index('id: scope'):]
            self.assertIn('COVERED: ${{ ' + source + ' }}', scope, name)
            self.assertIn('if [ "$COVERED" = true ]; then\n            scope=none\n', scope, name)
            following: list[str] = steps_after(job, 'id: scope')
            self.assertGreater(len(following), 10, name)
            step: str
            for step in following:
                if "scope == 'none'" in step or 'steps.record.outcome' in step:
                    continue
                self.assertIn(condition, step, name + ': ' + first_line(step))
        shards: str
        for shards in (job_text(graph, 'tools-shards'), job_text(machines, 'tools-shards')):
            self.assertIn('covered: ${{ steps.covered.outputs.covered }}', shards)
        self.assertIn("if: needs.prepare.outputs.scope != 'none'\n", job_text(graph, 'facts'))
        final: str = job_text(graph, 'exception-graph')
        self.assertIn('covered: ${{ steps.scope.outputs.covered }}', job_text(graph, 'prepare'))
        # Every step of the final job; the optimisation lint's follow a
        # scoped step's output.
        starts: list[int] = [match.start() for match in STEP_START.finditer(final)] + [len(final)]
        steps: list[str] = [final[starts[index]:starts[index + 1]] for index in range(len(starts) - 1)]
        self.assertGreater(len(steps), 8)
        for step in steps:
            if ("scope == 'none'" in step or 'steps.record.outcome' in step
                    or "steps.opt-lint-facts.outputs.written == 'true'" in step):
                continue
            self.assertIn("needs.prepare.outputs.scope != 'none'", step, 'exception-graph: ' + first_line(step))


if __name__ == '__main__':
    unittest.main()
