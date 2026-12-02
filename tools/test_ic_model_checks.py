"""tools/ic/model_checks.toml against what it discharges (no model checker runs here).

Properties:
  M1  every check's id is an obligation of its declaration, spelled as the
      generated obligations file spells it (the merge matches ids exactly,
      so a check under another spelling would never discharge);
  M2  every check's declaration and sources exist;
  M3  every GenMC run passes --disable-estimation among GenMC's own options
      (before "--"), and the spec's inline tables each stay on one line;
  M4  the project file names the model_checks record the merge reads.
"""
from __future__ import annotations

import json
from pathlib import Path
import tomllib
import unittest

ROOT: Path = Path(__file__).resolve().parents[1]
SPEC: Path = ROOT / 'tools' / 'ic' / 'model_checks.toml'
PROJECT: Path = ROOT / 'tools' / 'ic' / 'project.toml'


def obligation_ids(declaration: str, obligations: str) -> set[str]:
    """The obligation ids the generated file for this declaration lists."""
    name: str = Path(declaration).name.removesuffix('.ic.toml')
    document: dict[str, object] = json.loads((ROOT / obligations / (name + '.obligations.json'))
                                             .read_text(encoding='utf-8'))
    items: object = document.get('obligations', [])
    assert isinstance(items, list)
    found: set[str] = {str(item.get('id')) for item in items if isinstance(item, dict)}
    return found


class ModelCheckSpecTests(unittest.TestCase):
    def setUp(self) -> None:
        self.spec: dict[str, object] = tomllib.loads(SPEC.read_text(encoding='utf-8'))
        self.project: dict[str, object] = tomllib.loads(PROJECT.read_text(encoding='utf-8'))
        checks: object = self.spec.get('check', [])
        assert isinstance(checks, list)
        self.checks: list[dict[str, object]] = checks

    def test_m1_ids_are_obligations(self) -> None:
        self.assertTrue(self.checks)
        check: dict[str, object]
        for check in self.checks:
            ids: set[str] = obligation_ids(str(check['declaration']), str(self.project['obligations']))
            self.assertIn(str(check['id']), ids, 'not an obligation id: ' + str(check['id']))

    def test_m2_files_exist(self) -> None:
        check: dict[str, object]
        for check in self.checks:
            self.assertTrue((ROOT / str(check['declaration'])).is_file(), str(check['declaration']))
            sources: object = check.get('sources', [])
            assert isinstance(sources, list)
            source: object
            for source in sources:
                self.assertTrue((ROOT / str(source)).is_file(), str(source))

    def test_m3_genmc_options(self) -> None:
        check: dict[str, object]
        for check in self.checks:
            runs: object = check.get('runs', [])
            assert isinstance(runs, list)
            run: object
            for run in runs:
                assert isinstance(run, dict)
                command: list[str] = [str(part) for part in run['command']]
                if command[0] != 'genmc':
                    continue
                self.assertIn('--', command, ' '.join(command))
                self.assertIn('--disable-estimation', command[:command.index('--')], ' '.join(command))
        line: str
        for line in SPEC.read_text(encoding='utf-8').splitlines():
            if line.lstrip().startswith('{'):
                self.assertTrue(line.rstrip().endswith(('},', '}')), 'a split inline table: ' + line)

    def test_m4_project_names_the_record(self) -> None:
        self.assertEqual(self.project.get('model_checks'), 'proofs/ic/model_checks.json')


if __name__ == '__main__':
    unittest.main()
