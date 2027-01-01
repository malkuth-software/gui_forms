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
- run_calls: a set, toggle or step in a command's run reaches a declared property or one
  of the base's (`enabled`, `visible`); a name that is neither is refused (E918), as the
  action element's is.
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

The language limits fixed on 2026-12-29 (each a feature the checker admitted and the
compiler or the run time left out, or a refusal with no detail):
- expression_units: a number in an expression takes no letters (E924, `a number takes
  no unit`).
- function_arity: every function takes its Functions table's argument counts; another
  count is E924 (`<function> takes <counts> arguments`).
- engine_inputs: an engine input word is E909 in every expression place, an action
  list and a condition alike.
- alias_targets: an alias of a child's object or collection property is E922.
- raise_payloads: raising an event that declares a payload is E922.
- overlay_targets: <open> and <close> take a child whose type opens as an overlay; any
  other child is E918.
- child_interactions: a trigger names an interaction of a child's type
  (`committed(@field)`); a name no type raises is refused.
- drag_grids: a drag's grid is one positive number (E922 otherwise).
- localizable_text: a localizable text property's generated write carries
  GUI_FORMS_LOCALIZABLE.
- layout_styles: a style or item-style a CSS layout panel refuses is E831 when the form
  compiles, each reader diagnostic with its code and place.
- value_ranges: a value outside its property's declared range is E807 (`outside
  <minimum> to <maximum>`).
- base_members: with --derived, a member spelling a public member of the base class is
  E812 (`the member <name> hides <Base>::<name>`).
- schema_content_values: every --schema property lists `content_value`.
- stucco_primitives: gradient-stucco in a rule that selects another primitive than
  material is W107.
- fixture_checks: --fixture --check reports a fixture value its bound property cannot
  take (E819) and writes nothing.
- bind_options: `converter` on a field binding compiles and is passed to the generated
  bind_form_field; without a field it is E818; `image` takes a resource name.
- fixture_elements: an element inside a fixture's value or row is E802 at that element's
  own line (B25); a records element's rows and a value without content still read.
- inline_roles: an inline style compiled against a built-in theme (--familiar) reads
  role() from that theme's palette, its packages' included (B26); a role the palette
  does not declare is still E415. inline_roles_from_bake: the same against the theme
  made from gui-theme's theme bake (--theme-bake), whose palette the bake carries.
- inline_bake_agreement: the same inline role() lowered against the compiled gui-theme and
  against the theme made from its bake gives the same rule sheet, light and dark copies
  alike: the two paths agree.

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
            f'  <command name="flip" run="{call}" semantic-action="press"/>\n'
            '</control>\n')


def run_calls(tools: Tools, refused: tuple[str, ...], admitted: tuple[str, ...]) -> list[str]:
    findings: list[str] = []
    for call in refused:
        run: Run = compile_control(tools, run_control(call))
        if 'E918' not in run.codes():
            findings.append(f'run="{call}" writes a property the composite does not declare and is not E918')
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


# --- the language limits of 2026-12-29 ---------------------------------------------

def command_control(enabled: str, run: str = 'toggle(flag)') -> str:
    return (CONTROL_HEAD.format(name='expression-probe') +
            '  <property name="flag" kind="boolean" default="false"/>\n'
            f'  <command name="flip" enabled="{enabled}" run="{run}" semantic-action="press"/>\n'
            '</control>\n')


def expression_refusals(tools: Tools, refused: tuple[tuple[str, str], ...], admitted: tuple[str, ...],
                        code: str, detail: str) -> list[str]:
    """Each (enabled, run) pair in `refused` is `code` with `detail`; each admitted
    condition compiles."""
    findings: list[str] = []
    for enabled, run_text in refused:
        run: Run = compile_control(tools, command_control(enabled, run_text))
        if code not in run.codes() or detail not in run.errors:
            findings.append(f'enabled="{enabled}" run="{run_text}" is not {code} ({detail}): {run.errors.strip()}')
    for enabled in admitted:
        run = compile_control(tools, command_control(enabled))
        if run.status != 0:
            findings.append(f'enabled="{enabled}" is refused: {run.errors.strip()}')
    return findings


def child_control(declarations: str, children: str) -> str:
    return (CONTROL_HEAD.format(name='child-probe') + declarations +
            '  <children>\n' + children + '  </children>\n'
            '</control>\n')


def control_refusals(tools: Tools, refused: tuple[str, ...], admitted: tuple[str, ...], code: str) -> list[str]:
    """Each control document in `refused` is `code`; each in `admitted` compiles."""
    findings: list[str] = []
    for document in refused:
        run: Run = compile_control(tools, document)
        if code not in run.codes():
            findings.append(f'a document is not {code}: {run.errors.strip()}\n{document}')
    for document in admitted:
        run = compile_control(tools, document)
        if run.status != 0:
            findings.append(f'a document is refused: {run.errors.strip()}\n{document}')
    return findings


def alias_document(target: str) -> str:
    return child_control(f'  <property name="shown" alias="@box.{target}"/>\n',
                         '    <combo-box id="@box" dock="fill"/>\n')


def raise_document(payload: bool) -> str:
    event: str = '<event name="moved" payload="number"/>' if payload else '<event name="moved"/>'
    return child_control(f'  {event}\n  <on trigger="click(@go)"><raise event="moved"/></on>\n',
                         '    <button id="@go" text="Go" dock="fill"/>\n')


def overlay_document(target: str) -> str:
    return child_control(f'  <on trigger="click(@go)"><open target="@{target}"/></on>\n'
                         f'  <on trigger="click(@menu)"><close target="@{target}"/></on>\n',
                         '    <button id="@go" text="Go" dock="top"/>\n'
                         '    <drop-down-button id="@menu" text="Menu" dock="fill"/>\n')


def interaction_document(interaction: str) -> str:
    return child_control('  <property name="commits" kind="number" default="0"/>\n'
                         f'  <on trigger="{interaction}(@field)"><step property="commits" by="1"/></on>\n',
                         '    <text-box id="@field" text="x" dock="fill"/>\n')


def child_interactions(tools: Tools, refused: tuple[str, ...], admitted: tuple[str, ...]) -> list[str]:
    findings: list[str] = []
    for interaction in refused:
        run: Run = compile_control(tools, interaction_document(interaction))
        if run.status == 0:
            findings.append(f'{interaction}(@field) names no interaction of text-box and is admitted')
    for interaction in admitted:
        run = compile_control(tools, interaction_document(interaction))
        if run.status != 0:
            findings.append(f'{interaction}(@field) is refused: {run.errors.strip()}')
    return findings


def drag_document(grid: str) -> str:
    return (CONTROL_HEAD.format(name='drag-probe') +
            '  <property name="level" kind="number" default="0" range="low high"/>\n'
            '  <property name="low" kind="number" default="0"/>\n'
            '  <property name="high" kind="number" default="100"/>\n'
            '  <part name="track" role="track" box="inset(region, 0)"/>\n'
            '  <part name="thumb" role="thumb" box="inset(track, 0) width(10)" hit="box" press="drag">\n'
            '    <drag kind="value" mode="commit" axis="inline" range="start-of(track) end-of(track)"\n'
            f'          maps-to="level" grid="{grid}" keyboard="arrow-right"/>\n'
            '  </part>\n'
            '  <semantics role="slider" name="\'Level\'" value="property(level)" range="low high"/>\n'
            '</control>\n')


def localizable_document(localizable: bool) -> str:
    marked: str = ' localizable="yes"' if localizable else ''
    return (CONTROL_HEAD.format(name='text-probe') +
            f'  <property name="caption" kind="text" default=""{marked}/>\n'
            '</control>\n')


def localizable_text(tools: Tools, localizable: bool) -> list[str]:
    run: Run = compile_control(tools, localizable_document(localizable))
    if run.status != 0:
        return [f'the text probe does not compile: {run.errors.strip()}']
    if 'GUI_FORMS_LOCALIZABLE(caption)' not in run.output:
        return ['write_caption does not carry GUI_FORMS_LOCALIZABLE(caption)']
    return []


def panel_form(style: str, item_style: str) -> str:
    return (FORM_HEAD + '<form xmlns="urn:gui-forms:form:1" id="probe.window" text="Probe">\n'
            f'  <flex-panel id="probe.root" style="{style}">\n'
            f'    <button id="go" text="A" item-style="{item_style}"/>\n'
            '  </flex-panel>\n'
            '</form>\n')


def layout_styles(tools: Tools, refused: tuple[tuple[str, str], ...],
                  admitted: tuple[tuple[str, str], ...]) -> list[str]:
    findings: list[str] = []
    for style, item_style in refused:
        run: Run = compile_form(tools, panel_form(style, item_style), ['--check'])
        if 'E831' not in run.codes():
            findings.append(f'style="{style}" item-style="{item_style}" is not E831: {run.errors.strip()}')
    for style, item_style in admitted:
        run = compile_form(tools, panel_form(style, item_style))
        if run.status != 0:
            findings.append(f'style="{style}" item-style="{item_style}" is refused: {run.errors.strip()}')
    return findings


def range_form(value: str) -> str:
    return (FORM_HEAD + '<form xmlns="urn:gui-forms:form:1" id="probe.window" text="Probe">\n'
            '  <flex-panel id="probe.root">\n'
            f'    <track-bar id="level" minimum="0" maximum="10" value="{value}"/>\n'
            '  </flex-panel>\n'
            '</form>\n')


def value_ranges(tools: Tools, refused: tuple[str, ...], admitted: tuple[str, ...]) -> list[str]:
    findings: list[str] = []
    for value in refused:
        run: Run = compile_form(tools, range_form(value), ['--check'])
        if 'E807' not in run.codes() or 'outside 0 to 10' not in run.errors:
            findings.append(f'value="{value}" outside 0 to 10 is not E807: {run.errors.strip()}')
    for value in admitted:
        run = compile_form(tools, range_form(value))
        if run.status != 0:
            findings.append(f'value="{value}" is refused: {run.errors.strip()}')
    return findings


def base_members(tools: Tools, refused: tuple[str, ...], admitted: tuple[str, ...]) -> list[str]:
    findings: list[str] = []
    for identity in refused:
        run: Run = compile_form(tools, probe_form(identity), ['--derived', '--check'])
        if 'E812' not in run.codes() or 'hides Window::' not in run.errors:
            findings.append(f'stable ID {identity!r} hides a Window member and is not E812: {run.errors.strip()}')
    for identity in admitted:
        run = compile_form(tools, probe_form(identity), ['--derived'])
        if run.status != 0:
            findings.append(f'stable ID {identity!r} is refused with --derived: {run.errors.strip()}')
    return findings


def schema_content_values(tools: Tools, key: str) -> list[str]:
    output: Path = tools.path('schema.json')
    run: Run = run_tool([str(tools.form_compiler), '--schema', '--output', str(output)], output)
    if run.status != 0:
        return [f'--schema fails: {run.errors.strip()}']
    schema: dict[str, object] = json.loads(run.output)
    findings: list[str] = []
    for entry in schema.get('types', []):
        for property_entry in entry.get('properties', []):
            if not isinstance(property_entry.get(key), bool):
                findings.append(f"{entry['name']}.{property_entry['name']} lists no {key}")
    return findings[:5]


def stucco_primitives(tools: Tools, sheet: str) -> list[str]:
    run, ignored = check_theme(tools, sheet)
    if not any('W107' in line and 'gradient-stucco' in line for line in run.errors.splitlines()):
        return [f'gradient-stucco on another primitive is admitted: {run.errors.strip()}']
    return []


FIXTURE_FORM: str = (FORM_HEAD + '<form xmlns="urn:gui-forms:form:1" id="probe.window" text="Probe">\n'
                     '  <flex-panel id="probe.root">\n'
                     '    <check-box id="auto" text="Auto"><bind property="checked" to="autosave"/></check-box>\n'
                     '  </flex-panel>\n'
                     '</form>\n')


def fixture_checks(tools: Tools, value: str, refused: bool) -> list[str]:
    document: Path = tools.path('probe.form')
    document.write_text(FIXTURE_FORM, encoding='utf-8')
    fixture: Path = document.with_suffix('.fixture')
    fixture.write_text('<?xml version="1.0" encoding="UTF-8"?>\n<fixture xmlns="urn:gui-forms:fixture:1">\n'
                       f'  <value name="autosave" value="{value}"/>\n</fixture>\n', encoding='utf-8')
    before: set[str] = {path.name for path in document.parent.iterdir()}
    run: Run = run_tool([str(tools.form_compiler), str(document), '--fixture', str(fixture), '--check'], None)
    after: set[str] = {path.name for path in document.parent.iterdir()}
    findings: list[str] = []
    if after != before:
        findings.append(f'--fixture --check wrote {sorted(after - before)}')
    if refused and 'E819' not in run.codes():
        findings.append(f'the fixture value {value!r} for a boolean is not E819: {run.errors.strip()}')
    if not refused and run.status != 0:
        findings.append(f'the fixture value {value!r} is refused: {run.errors.strip()}')
    return findings


FIXTURE_HEAD: str = '<?xml version="1.0" encoding="UTF-8"?>\n<fixture xmlns="urn:gui-forms:fixture:1">\n'


def fixture_elements(tools: Tools, refused: tuple[tuple[str, int], ...], admitted: tuple[str, ...]) -> list[str]:
    """Each refused fixture body is E802 at the line given (the fixture's line 3 is the
    body's first); each admitted one passes --fixture --check."""
    document: Path = tools.path('probe.form')
    document.write_text(FIXTURE_FORM, encoding='utf-8')
    fixture: Path = document.with_suffix('.fixture')
    findings: list[str] = []
    body: str
    line: int
    for body, line in refused:
        fixture.write_text(FIXTURE_HEAD + body + '</fixture>\n', encoding='utf-8')
        run: Run = run_tool([str(tools.form_compiler), str(document), '--fixture', str(fixture), '--check'], None)
        placed: list[str] = [found for found in run.errors.splitlines() if 'E802' in found]
        if not placed:
            findings.append(f'an element inside a value or row is not E802: {body!r}: {run.errors.strip()}')
        elif not any(f':{line}:' in found for found in placed):
            findings.append(f'E802 is not at the inner element (line {line}): {placed}')
    for body in admitted:
        fixture.write_text(FIXTURE_HEAD + body + '</fixture>\n', encoding='utf-8')
        run = run_tool([str(tools.form_compiler), str(document), '--fixture', str(fixture), '--check'], None)
        if run.status != 0:
            findings.append(f'a valid fixture is refused: {body!r}: {run.errors.strip()}')
    return findings


FIXTURE_VALUE_ELEMENT: str = '  <value name="autosave" value="true">\n    <row/>\n  </value>\n'
FIXTURE_ROW_ELEMENT: str = ('  <records name="claims" columns="claim amount:number">\n'
                            '    <row values="C-1 12">\n      <cell/>\n    </row>\n  </records>\n')
FIXTURE_ROWS: str = ('  <value name="autosave" value="true"/>\n'
                     '  <records name="claims" columns="claim amount:number">\n'
                     '    <row values="C-1 12"/>\n    <row id="late" values="\'C-2 (late)\' 40"/>\n  </records>\n')


def inline_roles(tools: Tools, refused: tuple[str, ...], admitted: tuple[str, ...],
                 from_bake: bool = False) -> list[str]:
    """Each inline style of a button, baked against gui-theme: a refused one is E415, an
    admitted one compiles. With `from_bake`, against the theme a FIXED_THEME program makes
    from gui-theme's theme bake (--theme-bake), the palette read back from the bake."""
    style: Path = tools.path('probe.inline.css')
    bake: Path = tools.path('probe.inline.bake')
    against: list[str] = ['--familiar', 'gui-theme']
    findings: list[str] = []
    if from_bake:
        theme_bake: Path = tools.path('probe.theme.bake')
        made: Run = run_tool([str(tools.theme_check), '--bake', str(theme_bake), '--familiar', 'gui-theme'], None)
        if made.status != 0:
            return [f'gui-theme does not bake: {made.errors.strip()}']
        against = ['--theme-bake', str(theme_bake)]
    text: str
    for text in refused + admitted:
        style.write_text(text, encoding='utf-8')
        run: Run = run_tool([str(tools.theme_check), '--bake', str(bake)] + against +
                            ['--inline-style', str(style), '--control', 'button'], None)
        if text in refused and 'E415' not in run.codes():
            findings.append(f'a role the theme does not declare is not E415: {text!r}: {run.errors.strip()}')
        if text in admitted and (run.status != 0 or 'E415' in run.codes()):
            findings.append(f'an inline role() of the theme in effect is refused: {text!r}: {run.errors.strip()}')
    return findings


def inline_bake_agreement(tools: Tools, pairs: tuple[tuple[str, str], ...]) -> list[str]:
    """For each (compiled, baked) pair of inline styles of a button: the first compiled
    against gui-theme as the theme compiler builds it (--familiar), the second against the
    theme made from gui-theme's theme bake (--theme-bake). Their rule sheet bakes and bound
    flags must be the same bytes: the same rules, so the same colours in the light scheme
    and in the dark one, whose copies the palette's variants make."""
    theme_bake: Path = tools.path('agree.theme.bake')
    made: Run = run_tool([str(tools.theme_check), '--bake', str(theme_bake), '--familiar', 'gui-theme'], None)
    if made.status != 0:
        return [f'gui-theme does not bake: {made.errors.strip()}']
    findings: list[str] = []
    compiled_text: str
    baked_text: str
    for compiled_text, baked_text in pairs:
        outputs: list[bytes] = []
        # One style path and one bake path for both sides: a bake records the
        # inline style's source name.
        style: Path = tools.path('agree.inline.css')
        bake: Path = style.with_name('agree.inline.bake')
        text: str
        against: list[str]
        for text, against in ((compiled_text, ['--familiar', 'gui-theme']),
                              (baked_text, ['--theme-bake', str(theme_bake)])):
            style.write_text(text, encoding='utf-8')
            run: Run = run_tool([str(tools.theme_check), '--bake', str(bake)] + against +
                                ['--inline-style', str(style), '--control', 'button'], None)
            if run.status != 0:
                findings.append(f'{text!r} against {against[0]} is refused: {run.errors.strip()}')
                outputs.append(b'')
                continue
            outputs.append(bake.read_bytes() + b'|' + Path(str(bake) + '.bound').read_bytes())
        if outputs[0] != outputs[1]:
            findings.append(f'the compiled and the baked theme lower {compiled_text!r} / {baked_text!r} '
                            'differently')
    return findings


# The theme-reference example (docs/user/theme-reference/syntax.md, inline styles).
INLINE_ROLE_EXAMPLE: str = ('opacity: 0.95;\n::part(face):hover {\n  background-color: #f0f0f0;\n}\n'
                            ':state(danger)::part(label) {\n  color: role(signal-on-paper foreground);\n}\n')
INLINE_ROLES: tuple[str, ...] = (INLINE_ROLE_EXAMPLE, 'color: role(ink-on-paper);\n',
                                 'color: role(focus);\n', 'background-color: role(chrome);\n')
# gui-theme's palette declares every built-in role but this one.
INLINE_UNDECLARED: str = 'color: role(phosphor-on-instrument-black);\n'


def bind_form(attributes: str) -> str:
    return (FORM_HEAD + '<form xmlns="urn:gui-forms:form:1" id="probe.window" text="Probe">\n'
            '  <flex-panel id="probe.root">\n'
            f'    <text-box id="name"><bind property="text" to="records" {attributes}/></text-box>\n'
            '  </flex-panel>\n'
            '</form>\n')


def bind_options(tools: Tools, with_field: bool) -> list[str]:
    field: str = 'field="name" ' if with_field else ''
    run: Run = compile_form(tools, bind_form(field + 'converter="upper"'), ['--derived', '--model', 'probe::Model'])
    if not with_field:
        return [] if 'E818' in run.codes() else [f'a converter without a field is not E818: {run.errors.strip()}']
    if run.status != 0:
        return [f'a converter on a field binding is refused: {run.errors.strip()}']
    if 'owner.upper' not in run.output and 'upper);' not in run.output:
        return ['the generated bind_form_field does not pass the converter']
    return []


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
        expect_clean('run_calls', lambda: run_calls(tools, ('toggle(no-such-flag)', 'set(no-such-flag, false)'),
                                                    ('toggle(flag)', 'set(flag, true)', 'toggle(enabled)',
                                                     'set(visible, false)')))
        expect_found('run_calls', lambda: run_calls(tools, ('toggle(enabled)',), ()))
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
        no_unit: str = 'a number takes no unit'
        expect_clean('expression_units', lambda: expression_refusals(
            tools, (('less(8px, 9)', 'toggle(flag)'), ('less(1, 2)', 'set(flag, less(2em, 3))')),
            ('less(8, 9)',), 'E924', no_unit))
        expect_found('expression_units', lambda: expression_refusals(
            tools, (('less(8, 9)', 'toggle(flag)'),), (), 'E924', no_unit))
        expect_clean('function_arity', lambda: expression_refusals(
            tools, (('less(1)', 'toggle(flag)'), ('not(flag, flag)', 'toggle(flag)')),
            ('less(1, 2)', 'not(flag)'), 'E924', 'arguments'))
        expect_found('function_arity', lambda: expression_refusals(
            tools, (('less(1, 2)', 'toggle(flag)'),), (), 'E924', 'arguments'))
        engine: str = 'is an engine input'
        expect_clean('engine_inputs', lambda: expression_refusals(
            tools, (('less(pointer-x, 1)', 'toggle(flag)'), ('less(1, 2)', 'set(flag, less(time, 3))')),
            ('less(1, 2)',), 'E909', engine))
        expect_found('engine_inputs', lambda: expression_refusals(
            tools, (('less(1, 2)', 'set(flag, less(1, 3))'),), (), 'E909', engine))
        expect_clean('alias_targets', lambda: control_refusals(
            tools, (alias_document('items'),), (alias_document('text'),), 'E922'))
        expect_found('alias_targets', lambda: control_refusals(tools, (), (alias_document('items'),), 'E922'))
        expect_clean('raise_payloads', lambda: control_refusals(
            tools, (raise_document(True),), (raise_document(False),), 'E922'))
        expect_found('raise_payloads', lambda: control_refusals(tools, (raise_document(False),), (), 'E922'))
        expect_clean('overlay_targets', lambda: control_refusals(
            tools, (overlay_document('go'),), (overlay_document('menu'),), 'E918'))
        expect_found('overlay_targets', lambda: control_refusals(tools, (overlay_document('menu'),), (), 'E918'))
        expect_clean('child_interactions', lambda: child_interactions(
            tools, ('no-such-interaction',), ('committed', 'cancelled')))
        expect_found('child_interactions', lambda: child_interactions(tools, ('committed',), ()))
        expect_clean('drag_grids', lambda: control_refusals(
            tools, (drag_document('0'), drag_document('-5')), (drag_document('5'),), 'E922'))
        expect_found('drag_grids', lambda: control_refusals(tools, (drag_document('5'),), (), 'E922'))
        expect_clean('localizable_text', lambda: localizable_text(tools, True))
        expect_found('localizable_text', lambda: localizable_text(tools, False))
        expect_clean('layout_styles', lambda: layout_styles(
            tools, (('float: left', ''), ('', 'display: grid'), ('flex-direction: sideways', '')),
            (('flex-direction: column', 'flex: 1'),)))
        expect_found('layout_styles', lambda: layout_styles(tools, (('flex-direction: column', ''),), ()))
        expect_clean('value_ranges', lambda: value_ranges(tools, ('11', '-1'), ('0', '10', '5')))
        expect_found('value_ranges', lambda: value_ranges(tools, ('5',), ()))
        expect_clean('base_members', lambda: base_members(tools, ('resize', 'set-scale'), ('go', 'save-button')))
        expect_found('base_members', lambda: base_members(tools, ('save-button',), ()))
        expect_clean('schema_content_values', lambda: schema_content_values(tools, 'content_value'))
        expect_found('schema_content_values', lambda: schema_content_values(tools, 'no_such_key'))
        expect_clean('stucco_primitives', lambda: stucco_primitives(
            tools, 'button::part(face) { primitive: pill-plate; gradient-stucco: 2px; }\n'))
        expect_found('stucco_primitives', lambda: stucco_primitives(
            tools, 'button::part(face) { primitive: material; gradient-stucco: 2px; }\n'))
        expect_clean('fixture_checks', lambda: fixture_checks(tools, 'sometimes', True))
        expect_found('fixture_checks', lambda: fixture_checks(tools, 'true', True))
        expect_clean('fixture_checks_admit', lambda: fixture_checks(tools, 'true', False))
        expect_clean('fixture_elements', lambda: fixture_elements(
            tools, ((FIXTURE_VALUE_ELEMENT, 4), (FIXTURE_ROW_ELEMENT, 5)), (FIXTURE_ROWS,)))
        expect_found('fixture_elements', lambda: fixture_elements(tools, ((FIXTURE_ROWS, 3),), ()))
        expect_clean('inline_roles', lambda: inline_roles(tools, (INLINE_UNDECLARED,), INLINE_ROLES))
        expect_found('inline_roles', lambda: inline_roles(tools, (INLINE_ROLES[1],), ()))
        expect_clean('inline_roles_from_bake', lambda: inline_roles(tools, (INLINE_UNDECLARED,), INLINE_ROLES, True))
        expect_found('inline_roles_from_bake', lambda: inline_roles(tools, (INLINE_ROLES[1],), (), True))
        expect_clean('inline_bake_agreement', lambda: inline_bake_agreement(
            tools, tuple((text, text) for text in INLINE_ROLES)))
        expect_found('inline_bake_agreement', lambda: inline_bake_agreement(
            tools, ((INLINE_ROLES[1], INLINE_ROLES[2]),)))
        expect_clean('bind_options', lambda: bind_options(tools, True))
        expect_clean('bind_options_need_field', lambda: bind_options(tools, False))
        for failure in failures:
            print(failure, file=sys.stderr)
        return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
