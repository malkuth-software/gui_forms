"""Unit tests of check_downstream_forms.py without a form compiler: how a run's diagnostics
are judged, which files are read, and the negative control's document. The check's own run
in CI (native-platform.yml, linux-x64) compiles that control and requires E822."""
from __future__ import annotations
from pathlib import Path
import tempfile
import unittest

import check_downstream_forms


E822_LINE: str = ('forms/main.form:12:5: error: E822 form_bounds_in_flow: form bounds: '
                  'a child of a CSS layout panel takes no bounds')
E802_LINE: str = 'forms/main.form:4:3: error: E802 form_type_unknown: form type: note_card'
E812_LINE: str = 'forms/main.form:1:1: error: E812 form_generation_refused: form: a binding without MODEL'
E816_LINE: str = ('forms/main.form:9:5: error: E816 form_handler_removed: form.save on-click: '
                  'a form names no program code: attach the behavior from program logic')


class DiagnosticTests(unittest.TestCase):
    def test_a_language_refusal_is_a_finding(self) -> None:
        findings = check_downstream_forms.diagnostic_findings('a.form', 1, E822_LINE + '\n')
        self.assertEqual([finding.code for finding in findings], ['E822'])

    def test_refusals_the_project_options_settle_are_not(self) -> None:
        findings = check_downstream_forms.diagnostic_findings('a.form', 1, E802_LINE + '\n' + E812_LINE + '\n')
        self.assertEqual(findings, [])

    def test_a_language_refusal_beside_project_ones_is_still_found(self) -> None:
        errors: str = '\n'.join([E802_LINE, E822_LINE, E812_LINE]) + '\n'
        findings = check_downstream_forms.diagnostic_findings('a.form', 1, errors)
        self.assertEqual([finding.code for finding in findings], ['E822'])

    def test_a_handler_is_a_finding_in_a_program_form_only(self) -> None:
        program = check_downstream_forms.diagnostic_findings('a.form', 1, E816_LINE + '\n')
        self.assertEqual([finding.code for finding in program], ['E816'])
        mockup = check_downstream_forms.diagnostic_findings('a.form', 1, E816_LINE + '\n' + E822_LINE + '\n',
                                                            mockup=True)
        self.assertEqual([finding.code for finding in mockup], ['E822'])

    def test_a_warning_is_not_a_finding(self) -> None:
        line: str = E822_LINE.replace(': error: ', ': warning: ')
        self.assertEqual(check_downstream_forms.diagnostic_findings('a.form', 0, line), [])

    def test_a_failure_without_a_diagnostic_is_a_finding(self) -> None:
        findings = check_downstream_forms.diagnostic_findings('a.form', 2, 'a.form: cannot be read\n')
        self.assertEqual([finding.code for finding in findings], ['status'])
        crashed = check_downstream_forms.diagnostic_findings('a.form', -11, '')
        self.assertEqual([finding.code for finding in crashed], ['status'])


class FormsTests(unittest.TestCase):
    def test_forms_outside_build_and_vendored_trees_are_read(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            root: Path = Path(scratch)
            for relative in ('forms/main.form', 'app/forms/b.form', 'build/gen.form', 'third_party/x/y.form',
                             '.git/z.form', 'forms/main.control'):
                path: Path = root / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('', encoding='utf-8')
            found: list[str] = [path.relative_to(root).as_posix()
                                for path in check_downstream_forms.project_forms(root)]
        self.assertEqual(found, ['app/forms/b.form', 'forms/main.form'])


    def test_a_mockup_is_a_form_beside_its_fixture_or_in_mockups(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            root: Path = Path(scratch)
            for relative in ('previews/claim.form', 'previews/claim.fixture', 'mockups/plain.form',
                             'forms/main.form', 'forms/other.fixture'):
                path: Path = root / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('', encoding='utf-8')
            judged: dict[str, bool] = {relative: check_downstream_forms.is_mockup(root / relative)
                                       for relative in ('previews/claim.form', 'mockups/plain.form',
                                                        'forms/main.form')}
        self.assertEqual(judged, {'previews/claim.form': True, 'mockups/plain.form': True,
                                  'forms/main.form': False})


class ControlTests(unittest.TestCase):
    def test_the_control_puts_bounds_on_a_flex_panel_child(self) -> None:
        source: str = check_downstream_forms.CONTROL_SOURCE.read_text(encoding='utf-8')
        control: str = check_downstream_forms.control_form_text(source)
        panel: int = control.index('<flex-panel')
        bounds: int = control.index('bounds="10 10 100 30"')
        closing: int = control.index('</flex-panel>')
        self.assertLess(panel, bounds)
        self.assertLess(bounds, closing)
        self.assertNotIn('bounds=', source)

    def test_every_pinning_project_has_a_distinct_name(self) -> None:
        names: list[str] = [name for name, repository in check_downstream_forms.PINNING_PROJECTS]
        self.assertEqual(len(names), len(set(names)))


if __name__ == '__main__':
    unittest.main()
