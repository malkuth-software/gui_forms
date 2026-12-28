#!/usr/bin/env python3
"""Class tests of the language compilers, run on this commit's built tools.

The form, control and theme languages are checked by two shipped tools: the form compiler
(gui_forms_form_compiler, which also compiles .control documents) and the theme check
(gui_forms_theme_check). Each test here hunts one class of defect the language references
found (2026-12-28), through the tool a project's build runs, and each carries a negative
control: a document the check must find wrong, so a check that has gone blind fails too.

Classes:
- stable_ids: every stable ID that valid_stable_id refuses is refused when the form
  compiles (E807), not by the C++ compiler later; a valid one passes.
- generated_members: every name a generated class declares or calls itself is refused as
  a stable ID (E812), and every name a generated header declares at class scope is in
  that list (form_generator.cpp generated_member_names).
- alias_kinds: an alias property's generated accessors have its target's kind.
- run_calls: a set, toggle or step of an undeclared property in a command's run is
  refused (E999), as the action element's is.
- semantic_states: every SemanticState word is admitted in <semantics states> (no E905).
- control_lock: a .control document is checked against its committed lock (E923).
- composite_commands: every command property of every demo composite is bound from a
  form, and the generated code binds it.
- schema_bindings: the form schema lists each property's binding direction and flags.
- media_labels: a diagnostic of an @media block names the block, not the rule before it.
- surface_primitive: `primitive` on a window or popup rule is refused (W107).
- part_roles: a primitive selected on a ::part() whose role it does not paint is E402.
- named_colours: the band colours take a named color, as every color position does.
- primitive_parameters: a selected primitive's border and corner-radius are its own
  parameters, read with its kinds, not the material's properties.

Usage:
  python3 -B tools/test_language_compilers.py --form-compiler PATH --theme-check PATH
      [--scratch DIR]

Exits 1 when a class is found broken or a negative control is not found. Standard
library only.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from typing import Callable

CHECKOUT: Path = Path(__file__).resolve().parents[1]

FORM_DIAGNOSTIC: re.Pattern[str] = re.compile(r': (?:error|warning): ([EW]\d{3}) (\w+):')
THEME_DIAGNOSTIC: re.Pattern[str] = re.compile(r'(?:error|warning) ([EW]\d{3})\b')

FORM_HEAD: str = '<?xml version="1.0" encoding="UTF-8"?>\n'
CONTROL_HEAD: str = ('<?xml version="1.0" encoding="UTF-8"?>\n'
                     '<control xmlns="urn:gui-forms:control:1" name="{name}" version="1.0" '
                     'base="user-control" family="card">\n')


class Tools:
    """The built tools and a scratch directory."""

    def __init__(self, form_compiler: Path, theme_check: Path, scratch: Path) -> None:
        self.form_compiler: Path = form_compiler
        self.theme_check: Path = theme_check
        self.scratch: Path = scratch
        self.count: int = 0

    def path(self, name: str) -> Path:
        self.count += 1
        folder: Path = self.scratch / f'case-{self.count}'
        folder.mkdir(parents=True, exist_ok=True)
        return folder / name


class Run:
    """One tool run: its exit status, standard error and output file, if any."""

    def __init__(self, status: int, errors: str, output: str) -> None:
        self.status: int = status
        self.errors: str = errors
        self.output: str = output

    def codes(self) -> list[str]:
        found: list[str] = FORM_DIAGNOSTIC.findall(self.errors)
        form_codes: list[str] = [code for code, name in found]
        theme_codes: list[str] = THEME_DIAGNOSTIC.findall(self.errors)
        return form_codes + theme_codes


def run_tool(arguments: list[str], output: Path | None) -> Run:
    done: subprocess.CompletedProcess[str] = subprocess.run(arguments, capture_output=True, text=True,
                                                            check=False)
    text: str = ''
    if output is not None and output.exists():
        text = output.read_text(encoding='utf-8', errors='replace')
    return Run(done.returncode, done.stderr, text)


def compile_form(tools: Tools, text: str, extra: list[str] | None = None) -> Run:
    document: Path = tools.path('probe.form')
    document.write_text(text, encoding='utf-8')
    output: Path = document.with_suffix('.hpp')
    arguments: list[str] = [str(tools.form_compiler), str(document), '--class', 'Probe', '--output', str(output)]
    return run_tool(arguments + (extra or []), output)


def compile_control(tools: Tools, text: str, lock: str | None = None) -> Run:
    document: Path = tools.path('probe.control')
    document.write_text(text, encoding='utf-8')
    if lock is not None:
        Path(str(document) + '.lock').write_text(lock, encoding='utf-8')
    output: Path = document.with_suffix('.hpp')
    arguments: list[str] = [str(tools.form_compiler), str(document), '--control', '--class', 'Probe',
                            '--output', str(output)]
    return run_tool(arguments, output)


def check_theme(tools: Tools, sheet: str) -> tuple[Run, bytes]:
    package: Path = tools.path('package')
    package.mkdir(exist_ok=True)
    (package / 'probe.theme.css').write_text(sheet, encoding='utf-8')
    digest: str = hashlib.sha256(sheet.encode('utf-8')).hexdigest()
    manifest: dict[str, object] = {
        'format': 'gui-forms-theme/1', 'name': 'probe', 'version': '1.0.0', 'engine': '>=0.3',
        'sheet': {'path': 'probe.theme.css', 'sha256': digest},
    }
    (package / 'theme.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    run: Run = run_tool([str(tools.theme_check), str(package)], None)
    return run, b''


def probe_form(identity: str) -> str:
    return (FORM_HEAD + '<form xmlns="urn:gui-forms:form:1" id="probe.window" text="Probe">\n'
            '  <flex-panel id="probe.root">\n'
            f'    <button id="{identity}" text="A"/>\n'
            '  </flex-panel>\n'
            '</form>\n')


# --- stable_ids ----------------------------------------------------------------

REFUSED_IDS: tuple[str, ...] = ('Name_Label', 'name_label', 'Name', '-name', 'name-', 'name--label', 'a..b',
                                '.a', 'a.', 'a b')
ADMITTED_IDS: tuple[str, ...] = ('name-label', 'a.b-c', 'x1.y2')


def stable_ids(tools: Tools, refused: tuple[str, ...], admitted: tuple[str, ...]) -> list[str]:
    findings: list[str] = []
    for identity in refused:
        run: Run = compile_form(tools, probe_form(identity), ['--check'])
        if 'E807' not in run.codes():
            findings.append(f'stable ID {identity!r} is not refused (E807): {run.errors.strip()}')
    for identity in admitted:
        run = compile_form(tools, probe_form(identity))
        if run.status != 0:
            findings.append(f'stable ID {identity!r} is refused: {run.errors.strip()}')
    return findings


# --- generated_members ---------------------------------------------------------

def reserved_member_names() -> list[str]:
    source: str = (CHECKOUT / 'src/core/form_language/form_generator/form_generator.cpp').read_text(encoding='utf-8')
    table: re.Match[str] | None = re.search(r'generated_member_names\{\{(.*?)\}\};', source, re.S)
    if table is None:
        raise RuntimeError('form_generator.cpp has no generated_member_names table')
    return re.findall(r'"(\w+)"', table.group(1))


CLASS_SCOPE: re.Pattern[str] = re.compile(
    r'^    (?![ /~])(?:\[\[nodiscard\]\] )?(?:static |constexpr |explicit |inline )*[\w:<>,&* ]*?\b(\w+)\s*(?:\(|=)',
    re.M)


def declared_at_class_scope(header: str, objects: set[str]) -> set[str]:
    names: set[str] = set(CLASS_SCOPE.findall(header))
    kept: set[str] = set()
    for name in names:
        private: bool = name.endswith('_')
        if name in objects or private or name in ('Probe', 'operator', 'static_cast'):
            continue
        kept.add(name)
    return kept


def generated_members(tools: Tools, reserved: list[str]) -> list[str]:
    findings: list[str] = []
    for name in reserved:
        identity: str = name.replace('_', '-')
        run: Run = compile_form(tools, probe_form(identity), ['--check'])
        if 'E812' not in run.codes():
            findings.append(f'stable ID {identity!r} spells the generated member {name} and is not E812')
    for extra in ([], ['--derived']):
        run = compile_form(tools, probe_form('go'), extra)
        if run.status != 0:
            findings.append(f'the probe form does not compile {extra}: {run.errors.strip()}')
            continue
        unlisted: set[str] = declared_at_class_scope(run.output, {'go', 'probe_root'}) - set(reserved)
        if unlisted:
            findings.append(f'a generated header {extra} declares {sorted(unlisted)}, not in generated_member_names')
    return findings


# --- alias_kinds ---------------------------------------------------------------

def alias_control(kind_of_text_alias: str) -> str:
    return (CONTROL_HEAD.format(name='alias-probe') +
            '  <property name="ticked" alias="@box.checked"/>\n'
            f'  <property name="caption" alias="@box.{kind_of_text_alias}"/>\n'
            '  <children>\n'
            '    <check-box id="@box" text="Box" dock="fill"/>\n'
            '  </children>\n'
            '</control>\n')


def alias_kinds(tools: Tools, text_target: str, expected: dict[str, str]) -> list[str]:
    run: Run = compile_control(tools, alias_control(text_target))
    if run.status != 0:
        return [f'the alias probe does not compile: {run.errors.strip()}']
    findings: list[str] = []
    for accessor, kind in expected.items():
        if not re.search(rf'\b{re.escape(kind)} read_{accessor}\(\)', run.output):
            findings.append(f'read_{accessor} is not {kind}')
    return findings


# --- run_calls -----------------------------------------------------------------

def run_control(call: str) -> str:
    return (CONTROL_HEAD.format(name='run-probe') +
            '  <property name="flag" kind="boolean" default="false"/>\n'
            f'  <command name="flip" run="{call}"/>\n'
            '</control>\n')


def run_calls(tools: Tools, refused: tuple[str, ...], admitted: tuple[str, ...]) -> list[str]:
    findings: list[str] = []
    for call in refused:
        run: Run = compile_control(tools, run_control(call))
        if 'E999' not in run.codes():
            findings.append(f'run="{call}" writes a property the composite does not declare and is not E999')
    for call in admitted:
        run = compile_control(tools, run_control(call))
        if run.status != 0:
            findings.append(f'run="{call}" is refused: {run.errors.strip()}')
    return findings


# --- semantic_states -----------------------------------------------------------

def semantic_state_words() -> list[str]:
    source: str = (CHECKOUT / 'include/gui_forms/semantics/types/semantic_types.hpp').read_text(encoding='utf-8')
    table: re.Match[str] | None = re.search(r'semantic_states\[\]\s*=\s*\{(.*?)\};', source, re.S)
    if table is None:
        raise RuntimeError('semantic_types.hpp has no semantic_states table')
    return [name.replace('_', '-') for name in re.findall(r'SemanticState::(\w+)', table.group(1))]


def semantics_control(words: list[str]) -> str:
    states: str = ' '.join(f'{word}(property(flag))' for word in words)
    return (CONTROL_HEAD.format(name='state-probe') +
            '  <property name="flag" kind="boolean" default="false"/>\n'
            f'  <semantics role="group" states="{states}"/>\n'
            '</control>\n')


def semantic_states(tools: Tools, words: list[str]) -> list[str]:
    run: Run = compile_control(tools, semantics_control(words))
    if 'E905' in run.codes() or run.status != 0:
        return [f'<semantics states> refuses a semantic state: {run.errors.strip()}']
    return []


# --- control_lock --------------------------------------------------------------

LOCKED_CONTROL: str = (CONTROL_HEAD.format(name='lock-probe') +
                       '  <property name="title" kind="text" default=""/>\n'
                       '</control>\n')


def control_lock(tools: Tools, lock: str) -> list[str]:
    run: Run = compile_control(tools, LOCKED_CONTROL, lock)
    if 'E923' in run.codes() or run.status != 0:
        return [f'the document breaks its lock: {run.errors.strip()}']
    return []


# --- composite_commands --------------------------------------------------------

def command_properties(document: str) -> list[str]:
    return re.findall(r'<property name="([a-z0-9-]+)"[^>]*\bkind="command"', document)


def composite_form(element: str, bound: str) -> str:
    return (FORM_HEAD + '<form xmlns="urn:gui-forms:form:1" id="probe.window" text="Probe">\n'
            '  <flex-panel id="probe.root">\n'
            f'    <{element} id="card"><bind property="{bound}" to="save"/></{element}>\n'
            '  </flex-panel>\n'
            '</form>\n')


def composite_commands(tools: Tools, extra_property: str | None) -> list[str]:
    findings: list[str] = []
    composites: list[Path] = sorted((CHECKOUT / 'demo/composites').glob('*.control'))
    checked: int = 0
    for path in composites:
        document: str = path.read_text(encoding='utf-8')
        names: list[str] = command_properties(document)
        if extra_property is not None and names:
            names = [extra_property]
        element: re.Match[str] | None = re.search(r'<control [^>]*\bname="([a-z0-9-]+)"', document)
        if element is None:
            continue
        description: str = f'{path},probe::Composite,probe/composite.hpp'
        for name in names:
            run: Run = compile_form(tools, composite_form(element.group(1), name), ['--composite', description])
            checked += 1
            registered: str = name.replace('-', '_')
            if run.status != 0 or f'.bind_command("{registered}", &' not in run.output:
                findings.append(f'{path.name}: {name} is not bound from a form: {run.errors.strip()}')
    if checked == 0:
        findings.append('no demo composite has a command property (the coverage guard)')
    return findings


# --- schema_bindings -----------------------------------------------------------

def schema_bindings(tools: Tools, two_way: tuple[str, str], one_way: tuple[str, str]) -> list[str]:
    output: Path = tools.path('schema.json')
    run: Run = run_tool([str(tools.form_compiler), '--schema', '--output', str(output)], output)
    if run.status != 0:
        return [f'--schema fails: {run.errors.strip()}']
    schema: dict[str, object] = json.loads(run.output)
    findings: list[str] = []
    directions: dict[tuple[str, str], str] = {}
    for entry in schema.get('types', []):
        for property_entry in entry.get('properties', []):
            if 'binding' not in property_entry or not isinstance(property_entry.get('flags'), bool):
                findings.append(f"{entry['name']}.{property_entry['name']} lists no binding or flags")
                continue
            directions[(entry['name'], property_entry['name'])] = property_entry['binding']
    if directions.get(two_way) != 'two_way':
        findings.append(f'{two_way} is not listed two_way')
    if directions.get(one_way) != 'one_way':
        findings.append(f'{one_way} is not listed one_way')
    return findings


# --- theme classes -------------------------------------------------------------

def media_labels(tools: Tools, sheet: str, block_label: str) -> list[str]:
    run, ignored = check_theme(tools, sheet)
    lines: list[str] = [line for line in run.errors.splitlines() if 'W105' in line]
    if not lines:
        return ['the unknown media feature is not reported (W105)']
    if not all(f'(in {block_label}' in line for line in lines):
        return [f'an @media finding does not name its block: {lines}']
    return []


def surface_primitive(tools: Tools, sheet: str) -> list[str]:
    run, ignored = check_theme(tools, sheet)
    if not any('W107' in line and 'primitive' in line for line in run.errors.splitlines()):
        return [f'`primitive` on a window is admitted: {run.errors.strip()}']
    return []


def part_roles(tools: Tools, sheet: str) -> list[str]:
    run, ignored = check_theme(tools, sheet)
    if 'E402' not in run.codes():
        return [f'a primitive on a part whose role it does not paint is admitted: {run.errors.strip()}']
    return []


def named_colours(tools: Tools, sheet: str) -> list[str]:
    run, ignored = check_theme(tools, sheet)
    if run.status != 0 or 'E402' in run.codes():
        return [f'a band color refuses a named color: {run.errors.strip()}']
    return []


PARAMETER_PRIMITIVES: tuple[tuple[str, str], ...] = (
    ('pill-plate', 'button::part(face)'),
    ('gold-plate', 'button::part(face)'),
    ('inset-well', 'text-box::part(well)'),
)


def primitive_parameters(tools: Tools, select: bool) -> list[str]:
    """A selected primitive's `border` is its colour parameter, so a material shorthand is
    refused there; the material reads it when no primitive is selected (the control)."""
    findings: list[str] = []
    for primitive, selector in PARAMETER_PRIMITIVES:
        chosen: str = f'primitive: {primitive}; ' if select else ''
        run, ignored = check_theme(tools, f'{selector} {{ {chosen}border: 1px solid red; }}\n')
        if run.status == 0:
            findings.append(f'{primitive}: border is not read as the primitive\'s colour parameter')
        run, ignored = check_theme(tools, f'{selector} {{ {chosen}border: red; corner-radius: 7; }}\n')
        if select and run.status != 0:
            findings.append(f'{primitive}: its border and corner-radius parameters are refused: {run.errors.strip()}')
    return findings


# --- running them --------------------------------------------------------------

def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--form-compiler', type=Path, required=True)
    parser.add_argument('--theme-check', type=Path, required=True)
    parser.add_argument('--scratch', type=Path, default=None)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='language-classes-') as temporary:
        scratch: Path = options.scratch or Path(temporary)
        tools = Tools(options.form_compiler, options.theme_check, scratch)
        failures: list[str] = []

        def expect_clean(name: str, check: Callable[[], list[str]]) -> None:
            found: list[str] = check()
            status: str = 'ok' if not found else 'FAILED'
            print(f'{status}: {name}', flush=True)
            failures.extend(f'{name}: {finding}' for finding in found)

        def expect_found(name: str, check: Callable[[], list[str]]) -> None:
            found: list[str] = check()
            status: str = 'ok' if found else 'FAILED'
            print(f'{status}: {name} (negative control)', flush=True)
            if not found:
                failures.append(f'{name}: the negative control was not found: the check is blind')

        reserved: list[str] = reserved_member_names()
        words: list[str] = semantic_state_words()
        lock: str = 'control lock-probe 1.0\nproperty title text\n'
        expect_clean('stable_ids', lambda: stable_ids(tools, REFUSED_IDS, ADMITTED_IDS))
        expect_found('stable_ids', lambda: stable_ids(tools, ('name-label',), ()))
        expect_clean('generated_members', lambda: generated_members(tools, reserved))
        expect_found('generated_members', lambda: generated_members(tools, reserved[:1] + ['save_button']))
        expect_clean('alias_kinds', lambda: alias_kinds(tools, 'text', {'ticked': 'bool', 'caption': 'std::string'}))
        expect_found('alias_kinds', lambda: alias_kinds(tools, 'text', {'caption': 'bool'}))
        expect_clean('run_calls', lambda: run_calls(tools, ('toggle(enabled)', 'set(visible, false)'),
                                                    ('toggle(flag)', 'set(flag, true)')))
        expect_found('run_calls', lambda: run_calls(tools, ('toggle(flag)',), ()))
        expect_clean('semantic_states', lambda: semantic_states(tools, words))
        expect_found('semantic_states', lambda: semantic_states(tools, words + ['no-such-state']))
        expect_clean('control_lock', lambda: control_lock(tools, lock))
        expect_found('control_lock', lambda: control_lock(tools, lock.replace('title', 'heading')))
        expect_clean('composite_commands', lambda: composite_commands(tools, None))
        expect_found('composite_commands', lambda: composite_commands(tools, 'no-such-command'))
        expect_clean('schema_bindings', lambda: schema_bindings(tools, ('check_box', 'checked'),
                                                                ('check_box', 'text')))
        expect_found('schema_bindings', lambda: schema_bindings(tools, ('check_box', 'text'),
                                                                ('check_box', 'text')))
        media: str = 'button { color: red; }\n@media (no-such-feature: 1) { button { color: blue; } }\n'
        expect_clean('media_labels', lambda: media_labels(tools, media, '@media'))
        expect_found('media_labels', lambda: media_labels(tools, media, 'button'))
        expect_clean('surface_primitive', lambda: surface_primitive(tools, 'window { primitive: material; }\n'))
        expect_found('surface_primitive', lambda: surface_primitive(tools, 'window { band-color: red; }\n'))
        expect_clean('part_roles', lambda: part_roles(tools, 'button::part(label) { primitive: pill-plate; }\n'))
        expect_found('part_roles', lambda: part_roles(tools, 'button::part(face) { primitive: pill-plate; }\n'))
        expect_clean('named_colours', lambda: named_colours(tools, 'window { band-color: red; band-lit-color: navy; }\n'))
        expect_found('named_colours', lambda: named_colours(tools, 'window { band-color: 12px; }\n'))
        expect_clean('primitive_parameters', lambda: primitive_parameters(tools, True))
        expect_found('primitive_parameters', lambda: primitive_parameters(tools, False))
        for failure in failures:
            print(failure, file=sys.stderr)
        return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
