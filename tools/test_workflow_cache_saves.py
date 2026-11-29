#!/usr/bin/env python3
"""Tests that a failed build can never become the cache the next run restores.

Owner, 2026-11-01 (remote split design, step 0, cache safety): object and
dependency caches are saved only when the build and its tests passed. A
restore picks the newest entry of a key family, and `ci_cache.py prune`
keeps that newest entry and deletes the older ones, so a cache saved by a
failed run used to replace the last good one.

The rules, checked over every workflow without a YAML library (the steps are
found by their `- name:` / `- uses:` lines, as test_workflow_pipelines.py
does):

- a cache save step has no status function other than success(): no
  always(), !cancelled(), cancelled() or failure() (a condition without a
  status function means success());
- an object (.ccache), dependency (third_party) or stx package
  (.ci/stx-package) save comes after every
  test step of its job (a step named "Test..." or "Build and test...");
- the cache-prune job runs only when none of the jobs it follows failed.

Admitted exceptions (owner, 2026-11-16, the check efficiency audit's
fixes), each a save that cannot replace a good entry with a bad one, listed
in ADMITTED_FAILURE_SAVES with the condition and key fragments it must carry:

- the state-machine gate's unit store (.ci/state-machine-units.json): the
  findings are recomputed from it on every run, and a unit that failed to
  compile is never stored.
- a pull request's own objects (.ccache, key ...-pr<number>-<tree>): saved
  only on pull_request, into a family no other ref restores; the pull
  request's next push restores it before main's.
- the stx package (.ci/stx-package) whenever its stamp exists:
  cmake/Stx.cmake writes the stamp only after a complete build and install,
  and the package depends only on its key's inputs, never on the tests.
"""
from __future__ import annotations
from pathlib import Path
import re
import unittest

WORKFLOWS: Path = Path(__file__).resolve().parents[1] / ".github" / "workflows"
JOB_START: re.Pattern[str] = re.compile(r"^  [A-Za-z0-9_-]+:\s*$", re.MULTILINE)
STEP_START: re.Pattern[str] = re.compile(r"^\s*- (?:name|uses):", re.MULTILINE)
CACHE_SAVE: re.Pattern[str] = re.compile(r"uses:\s*actions/cache/save@")
STEP_IF: re.Pattern[str] = re.compile(r"^\s{8}if:\s*(.*)$", re.MULTILINE)
STATUS_FUNCTIONS: re.Pattern[str] = re.compile(r"\b(always|cancelled|failure)\(\)")
TEST_STEP: re.Pattern[str] = re.compile(r"^\s*- name:\s*(Test\b|Build and test\b)")
GUARDED_PATHS: tuple[str, ...] = (".ccache", "third_party/", ".ci/stx-package")
# (path, condition fragments, key fragment): a save of that path may run after a
# failure only when its `if:` holds every condition fragment and its key holds the
# key fragment ("" for none).
ADMITTED_FAILURE_SAVES: tuple[tuple[str, tuple[str, ...], str], ...] = (
    (".ci/state-machine-units.json", ("hashFiles('.ci/state-machine-units.json') != ''",), ""),
    (".ccache", ("github.event_name == 'pull_request'",), "-pr${{ github.event.pull_request.number }}-"),
    (".ci/stx-package", ("hashFiles('.ci/stx-package/gui-forms-stx-package.stamp') != ''",
                         "steps.stx-package.outputs.cache-hit != 'true'"), ""),
)


def jobs(workflow: str) -> list[str]:
    """The text of each job under `jobs:` (an empty list without one)."""
    marker: int = workflow.find("\njobs:\n")
    if marker < 0:
        return []
    body: str = workflow[marker:]
    starts: list[int] = [match.start() for match in JOB_START.finditer(body)]
    starts.append(len(body))
    result: list[str] = []
    index: int
    for index in range(len(starts) - 1):
        result.append(body[starts[index]:starts[index + 1]])
    return result


def steps(job: str) -> list[str]:
    starts: list[int] = [match.start() for match in STEP_START.finditer(job)]
    starts.append(len(job))
    result: list[str] = []
    index: int
    for index in range(len(starts) - 1):
        result.append(job[starts[index]:starts[index + 1]])
    return result


def save_condition_violation(step: str) -> str | None:
    """Why a cache save step's condition lets a failed run save, or None."""
    condition: re.Match[str] | None = STEP_IF.search(step)
    if condition is None:
        return None
    status: re.Match[str] | None = STATUS_FUNCTIONS.search(condition.group(1))
    if status is None:
        return None
    return "saves under " + status.group(0)


def admitted_failure_save(step: str) -> bool:
    """Whether a save step is one of ADMITTED_FAILURE_SAVES, with all its fragments."""
    condition: re.Match[str] | None = STEP_IF.search(step)
    if condition is None:
        return False
    path: str
    fragments: tuple[str, ...]
    key: str
    for path, fragments, key in ADMITTED_FAILURE_SAVES:
        if re.search(r"^\s*path:\s*" + re.escape(path) + r"\s*$", step, re.MULTILINE) is None:
            continue
        if all(fragment in condition.group(1) for fragment in fragments) and key in step:
            return True
    return False


def guards_build_output(step: str) -> bool:
    result: bool = any(path in step for path in GUARDED_PATHS)
    return result


def saves_before_tests(job: str) -> list[str]:
    """The first lines of object or dependency saves that precede a test step of `job`."""
    found: list[str] = []
    pending: list[str] = []
    step: str
    for step in steps(job):
        if CACHE_SAVE.search(step) is not None and guards_build_output(step):
            pending.append(step.strip().splitlines()[0])
        if TEST_STEP.search(step) is not None:
            found.extend(pending)
            pending = []
    return found


def prune_condition(workflow: str) -> str | None:
    """The `if:` of the cache-prune job, or None when the workflow has none."""
    job: str
    for job in jobs(workflow):
        if job.lstrip().startswith("cache-prune:"):
            match: re.Match[str] | None = re.search(r"^    if:\s*(.*)$", job, re.MULTILINE)
            return match.group(1) if match is not None else ""
    return None


def prune_waits_for_success(condition: str) -> bool:
    result: bool = ("!contains(needs.*.result, 'failure')" in condition
                    and STATUS_FUNCTIONS.search(condition.replace("!cancelled()", "")) is None)
    return result


class WorkflowCacheSaveTests(unittest.TestCase):
    def test_no_cache_save_runs_after_a_failure(self) -> None:
        checked: int = 0
        path: Path
        for path in sorted(WORKFLOWS.glob("*.yml")):
            job: str
            for job in jobs(path.read_text(encoding="utf-8")):
                step: str
                for step in steps(job):
                    if CACHE_SAVE.search(step) is None:
                        continue
                    checked += 1
                    if admitted_failure_save(step):
                        continue
                    violation: str | None = save_condition_violation(step)
                    self.assertIsNone(violation, f"{path.name}: {step.strip().splitlines()[0]}: {violation}")
        # native-platform, native and release save several caches each.
        self.assertGreater(checked, 5)

    def test_object_and_dependency_saves_follow_the_tests(self) -> None:
        guarded: int = 0
        path: Path
        for path in sorted(WORKFLOWS.glob("*.yml")):
            job: str
            for job in jobs(path.read_text(encoding="utf-8")):
                guarded += sum(1 for step in steps(job)
                               if CACHE_SAVE.search(step) is not None and guards_build_output(step))
                self.assertEqual(saves_before_tests(job), [], path.name)
        self.assertGreater(guarded, 3)

    def test_the_prune_waits_for_a_passing_push(self) -> None:
        condition: str | None = prune_condition((WORKFLOWS / "native.yml").read_text(encoding="utf-8"))
        self.assertIsNotNone(condition, "native.yml has no cache-prune job")
        self.assertTrue(prune_waits_for_success(condition), condition)

    def test_the_rules_reject_the_old_conditions(self) -> None:
        # The conditions this change replaced (native-platform.yml, release.yml).
        old_objects: str = ("      - uses: actions/cache/save@v4\n"
                            "        if: github.event_name != 'pull_request' && (always() && (steps.reuse.outputs.reused == 'true'))\n"
                            "        with:\n          path: .ccache\n")
        self.assertEqual(save_condition_violation(old_objects), "saves under always()")
        harness: str = ("      - uses: actions/cache/save@v4\n"
                        "        if: ${{ !cancelled() && steps.compiler.outcome == 'success' }}\n")
        self.assertEqual(save_condition_violation(harness), "saves under cancelled()")
        implicit: str = "      - uses: actions/cache/save@v4\n        if: github.event_name == 'push'\n"
        self.assertIsNone(save_condition_violation(implicit))
        early: str = ("jobs:\n  programs:\n    steps:\n"
                      "      - name: Build\n        run: make\n"
                      "      - uses: actions/cache/save@v4\n        if: success()\n        with:\n          path: .ccache\n"
                      "      - name: Test\n        run: ctest\n")
        self.assertEqual(saves_before_tests(jobs("x\n" + early)[0]), ["- uses: actions/cache/save@v4"])
        self.assertFalse(prune_waits_for_success("always() && github.event_name == 'push'"))
        units: str = ("      - uses: actions/cache/save@v4\n"
                      "        if: always() && hashFiles('.ci/state-machine-units.json') != ''\n"
                      "        with:\n          path: .ci/state-machine-units.json\n")
        self.assertTrue(admitted_failure_save(units))
        self.assertFalse(admitted_failure_save(units.replace(" && hashFiles('.ci/state-machine-units.json') != ''", "")))
        self.assertFalse(admitted_failure_save(units.replace("state-machine-units.json\n", "elsewhere.json\n")))
        objects: str = ("      - uses: actions/cache/save@v4\n"
                        "        if: !cancelled() && github.event_name == 'pull_request'\n"
                        "        with:\n          path: .ccache\n"
                        "          key: gui-objects-v2-x-pr${{ github.event.pull_request.number }}-tree\n")
        self.assertTrue(admitted_failure_save(objects))
        self.assertFalse(admitted_failure_save(objects.replace("-pr${{ github.event.pull_request.number }}", "")))
        self.assertFalse(admitted_failure_save(objects.replace(" && github.event_name == 'pull_request'", "")))
        package: str = ("      - uses: actions/cache/save@v4\n"
                        "        if: always() && steps.stx-package.outputs.cache-hit != 'true' && "
                        "hashFiles('.ci/stx-package/gui-forms-stx-package.stamp') != ''\n"
                        "        with:\n          path: .ci/stx-package\n")
        self.assertTrue(admitted_failure_save(package))
        self.assertFalse(admitted_failure_save(package.replace(
            " && hashFiles('.ci/stx-package/gui-forms-stx-package.stamp') != ''", "")))
        self.assertTrue(prune_waits_for_success(
            "${{ !cancelled() && !contains(needs.*.result, 'failure') && github.event_name == 'push' }}"))


def step_with_id(workflow: str, step_id: str) -> str | None:
    """The step whose `id:` is step_id, or None."""
    job: str
    for job in jobs(workflow):
        step: str
        for step in steps(job):
            if re.search(r"^\s*id:\s*" + re.escape(step_id) + r"\s*$", step, re.MULTILINE):
                return step
    return None


class PublishedCacheTests(unittest.TestCase):
    """A build whose compiler cache is published compiles the stx package, so the cache holds its objects.

    bootstrap.py and the devkit's cache proof build the package through ccache
    at configure time; a published cache without its objects missed about
    420 of 1300 compiles (devkit lockstep run 46226858130, 68% on every
    platform against the 98% bar).
    """

    def test_push_and_merge_group_builds_restore_no_stx_package(self) -> None:
        workflow: str = (WORKFLOWS / "native-platform.yml").read_text(encoding="utf-8")
        restore: str | None = step_with_id(workflow, "stx-package")
        self.assertIsNotNone(restore, "native-platform.yml has no stx-package restore step")
        condition: re.Match[str] | None = STEP_IF.search(restore)
        self.assertIsNotNone(condition)
        self.assertIn("github.event_name != 'push'", condition.group(1))
        self.assertIn("github.event_name != 'merge_group'", condition.group(1))

    def test_the_stx_package_save_needs_a_restore_key(self) -> None:
        # Without a restore there is no key to save under.
        workflow: str = (WORKFLOWS / "native-platform.yml").read_text(encoding="utf-8")
        saves: list[str] = [step for job in jobs(workflow) for step in steps(job)
                            if CACHE_SAVE.search(step) is not None and ".ci/stx-package" in step]
        self.assertTrue(saves)
        save: str
        for save in saves:
            condition: re.Match[str] | None = STEP_IF.search(save)
            self.assertIsNotNone(condition)
            self.assertIn("steps.stx-package.outputs.cache-primary-key != ''", condition.group(1))


if __name__ == "__main__":
    unittest.main()
