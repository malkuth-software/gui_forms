#!/usr/bin/env python3
"""Self-test of `opt_lint check`, the shrink-only gate, on synthetic findings.

Run: python3 -B tools/opt_lint/test_opt_lint_check.py
"""

from __future__ import annotations

import contextlib
import copy
import gzip
import io
import json
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import opt_lint  # noqa: E402

OBJECT = 'CMakeFiles/gui_forms_core.dir/src/core/a.cpp.o'
OTHER = 'CMakeFiles/gui_forms_controls.dir/src/controls/b.cpp.o'


def spill(header: int, mangled: str = '__Z4fillv', path: str = OBJECT) -> dict:
    return {'pass': 'spill', 'file': path, 'mangled': mangled, 'function': 'fill()',
            'loop': '%x<-%x' % (header, header + 0x20), 'loop_has_call': False, 'loads': 1, 'stores': 1, 'count': 2,
            'instructions': ['%x: str w9, [sp, #0xc]' % (header + 4), '%x: ldr w10, [sp, #0xc]' % (header + 8)]}


def reload(load: int, offset: str = '#0x18', mangled: str = '__Z4copyPiS_', path: str = OBJECT) -> dict:
    load_line = '%x: ldr x8, [x19, %s]' % (load, offset)
    store_line = '%x: str w9, [x14, #0x4]' % (load + 8)
    return {'pass': 'reload', 'file': path, 'mangled': mangled, 'function': 'copy(int*, int*)',
            'loop': '%x<-%x' % (load - 4, load + 12), 'load': load_line, 'load_base': 'x19',
            'store': store_line, 'store_base': 'x14', 'other_stores': 0, 'instructions': [load_line, store_line]}


def unwind(cls: str, mangled: str = '__Z4gatev', path: str = OBJECT) -> dict:
    return {'pass': 'unwind', 'file': path, 'mangled': mangled, 'function': 'gate()', 'class': cls,
            'kinds': {}, 'lsda': 'ltmp1', 'instructions': []}


def result(findings: list[dict], objects: list[str] | None = None, facts: str | None = None) -> dict:
    out = {'meta': {'facts': facts, 'seconds': 1.0}, 'stats': {}, 'findings': findings}
    if objects is not None:
        out['objects'] = objects
    return out


def shifted(findings: list[dict], delta: int) -> list[dict]:
    """The same findings with every address moved, as a codegen change
    elsewhere in the object would move them."""
    def move(line: str) -> str:
        address, rest = line.split(': ', 1)
        return '%x: %s' % (int(address, 16) + delta, rest)
    out = copy.deepcopy(findings)
    for finding in out:
        finding['instructions'] = [move(line) for line in finding['instructions']]
        if 'loop' in finding:
            header, latch = finding['loop'].split('<-')
            finding['loop'] = '%x<-%x' % (int(header, 16) + delta, int(latch, 16) + delta)
        for name in ('load', 'store'):
            if name in finding:
                finding[name] = move(finding[name])
    return out


def keys_of(findings: list[dict]) -> list[tuple]:
    return [key for key, _finding in opt_lint.finding_keys(findings)]


PASSES = {'spill', 'reload'}


class Keys(unittest.TestCase):
    def test_keys_name_pass_object_symbol_and_site(self) -> None:
        self.assertEqual(keys_of([spill(0x100)]), [('spill', OBJECT, '__Z4fillv', 'loop')])
        self.assertEqual(keys_of([reload(0x200)]), [('reload', OBJECT, '__Z4copyPiS_', 'ldr #0x18')])
        self.assertEqual(keys_of([unwind('contained')]), [('unwind', OBJECT, '__Z4gatev', 'contained')])

    def test_keys_stay_stable_across_shifted_addresses(self) -> None:
        findings = [spill(0x100), spill(0x400), reload(0x200), reload(0x300, '#0x20'), unwind('escape')]
        for delta in (0x4, 0x1000, -0x40):
            self.assertEqual(keys_of(shifted(findings, delta)), keys_of(findings), delta)

    def test_equal_sites_are_numbered_in_address_order(self) -> None:
        self.assertEqual([key[3] for key in keys_of([spill(0x400), spill(0x100)])], ['loop', 'loop #2'])
        self.assertEqual([key[3] for key in keys_of([reload(0x300), reload(0x200)])], ['ldr #0x18', 'ldr #0x18 #2'])

    def test_a_load_without_offset_is_offset_zero(self) -> None:
        finding = reload(0x200)
        finding['load'] = '200: ldr x8, [x19]'
        self.assertEqual(keys_of([finding])[0][3], 'ldr #0')

    def test_registers_do_not_enter_the_key(self) -> None:
        other = reload(0x200)
        other['load'] = '200: ldr x9, [x21, #0x18]'
        self.assertEqual(keys_of([other]), keys_of([reload(0x200)]))


class Compare(unittest.TestCase):
    def baseline(self, findings: list[dict], reason: str = 'reviewed') -> dict:
        return {key: reason for key in keys_of(findings)}

    def test_a_matching_finding_passes(self) -> None:
        findings = [spill(0x100), reload(0x200)]
        verdict = opt_lint.compare(result(findings, [OBJECT]), self.baseline(findings), PASSES)
        self.assertEqual((verdict['new'], verdict['stale'], verdict['unreviewed']), ([], [], []))
        self.assertEqual(verdict['matched'], 2)

    def test_a_shifted_finding_still_matches(self) -> None:
        findings = [spill(0x100), reload(0x200)]
        verdict = opt_lint.compare(result(shifted(findings, 0x88), [OBJECT]), self.baseline(findings), PASSES)
        self.assertEqual((verdict['new'], verdict['stale']), ([], []))

    def test_a_new_finding_fails(self) -> None:
        verdict = opt_lint.compare(result([spill(0x100), reload(0x200)], [OBJECT]),
                                   self.baseline([spill(0x100)]), PASSES)
        self.assertEqual(verdict['new'], [('reload', OBJECT, '__Z4copyPiS_', 'ldr #0x18')])

    def test_an_entry_that_no_longer_fires_is_stale(self) -> None:
        verdict = opt_lint.compare(result([spill(0x100)], [OBJECT]),
                                   self.baseline([spill(0x100), reload(0x200)]), PASSES)
        self.assertEqual(verdict['stale'], [('reload', OBJECT, '__Z4copyPiS_', 'ldr #0x18')])

    def test_todo_and_empty_reasons_fail_as_unreviewed(self) -> None:
        findings = [spill(0x100)]
        for reason in ('TODO', ''):
            verdict = opt_lint.compare(result(findings, [OBJECT]), self.baseline(findings, reason), PASSES)
            self.assertEqual(len(verdict['unreviewed']), 1, reason)

    def test_lines_of_unread_objects_and_unchecked_passes_are_out_of_scope(self) -> None:
        baseline = self.baseline([spill(0x100, path=OTHER), unwind('contained')])
        verdict = opt_lint.compare(result([], [OBJECT]), baseline, PASSES)
        self.assertEqual((verdict['stale'], verdict['out_of_scope']), ([], 2))

    def test_without_an_object_list_every_object_is_in_scope(self) -> None:
        verdict = opt_lint.compare(result([]), self.baseline([spill(0x100, path=OTHER)]), PASSES)
        self.assertEqual(len(verdict['stale']), 1)

    def test_the_terminate_pad_is_not_gated(self) -> None:
        findings = [unwind('terminate'), unwind('contained', '__Z5otherv')]
        verdict = opt_lint.compare(result(findings, [OBJECT], 'facts'), {}, PASSES | {'unwind'})
        self.assertEqual(verdict['new'], [('unwind', OBJECT, '__Z5otherv', 'contained')])
        self.assertEqual(verdict['terminate'], 1)

    def test_a_declared_gate_instance_is_not_gated(self) -> None:
        gate = unwind('gate', '__Z4gatev')
        verdict = opt_lint.compare(result([gate, unwind('contained', '__Z5otherv')], [OBJECT], 'facts'), {},
                                   PASSES | {'unwind'})
        self.assertEqual(verdict['new'], [('unwind', OBJECT, '__Z5otherv', 'contained')])
        self.assertEqual(verdict['gate'], 1)

    def test_a_contained_finding_turning_into_an_escape_is_new(self) -> None:
        verdict = opt_lint.compare(result([unwind('escape')], [OBJECT], 'facts'),
                                   self.baseline([unwind('contained')]), {'unwind'})
        self.assertEqual(len(verdict['new']), 1)
        self.assertEqual(len(verdict['stale']), 1)

    def test_rewrite_drops_stale_lines_keeps_reasons_and_adds_new_ones(self) -> None:
        baseline = self.baseline([spill(0x100), reload(0x200)], 'kept reason')
        verdict = opt_lint.compare(result([spill(0x100), spill(0x100, '__Z3newv')], [OBJECT]), baseline, PASSES)
        rewritten = opt_lint.rewrite_baseline(baseline, verdict, None)
        self.assertEqual(rewritten, {('spill', OBJECT, '__Z4fillv', 'loop'): 'kept reason',
                                     ('spill', OBJECT, '__Z3newv', 'loop'): 'TODO'})
        self.assertEqual(opt_lint.rewrite_baseline(baseline, verdict, 'seeded')[
            ('spill', OBJECT, '__Z3newv', 'loop')], 'seeded')


class Command(unittest.TestCase):
    """`check` end to end on files: exit status and the baseline it writes."""

    def setUp(self) -> None:
        self.directory = tempfile.TemporaryDirectory()
        self.json = os.path.join(self.directory.name, 'opt_lint.json')
        self.baseline = os.path.join(self.directory.name, 'baseline.txt')

    def tearDown(self) -> None:
        self.directory.cleanup()

    def write(self, data: dict) -> None:
        with open(self.json, 'w', encoding='utf-8') as stream:
            json.dump(data, stream)

    def check(self, *extra: str) -> tuple[int, str]:
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            status = opt_lint.main(['check', '--json', self.json, '--baseline', self.baseline, *extra])
        return status, out.getvalue()

    def test_write_then_check_round_trip(self) -> None:
        self.write(result([spill(0x100), reload(0x200)], [OBJECT]))
        status, output = self.check()
        self.assertEqual(status, 1)
        self.assertEqual(output.count('NEW '), 2)
        status, _output = self.check('--write-baseline')
        self.assertEqual(status, 1)  # TODO lines still fail
        status, output = self.check('--write-baseline', '--reason', 'reviewed: hot path measured')
        self.assertEqual(status, 1)  # existing TODO lines are not overwritten
        with open(self.baseline, encoding='utf-8') as stream:
            text = stream.read().replace('| TODO', '| reviewed')
        with open(self.baseline, 'w', encoding='utf-8') as stream:
            stream.write(text)
        self.assertTrue(text.startswith('# opt_lint baseline'))
        status, output = self.check()
        self.assertEqual(status, 0, output)
        self.write(result(shifted([spill(0x100), reload(0x200)], 0x30), [OBJECT]))
        self.assertEqual(self.check()[0], 0)
        self.write(result([spill(0x100)], [OBJECT]))
        status, output = self.check()
        self.assertEqual(status, 1)
        self.assertIn('STALE reload | %s | __Z4copyPiS_ | ldr #0x18' % OBJECT, output)

    def test_a_malformed_line_is_a_usage_error(self) -> None:
        self.write(result([], [OBJECT]))
        with open(self.baseline, 'w', encoding='utf-8') as stream:
            stream.write('spill | %s | missing fields\n' % OBJECT)
        self.assertEqual(self.check()[0], 2)

    def test_the_unwind_pass_needs_facts(self) -> None:
        self.write(result([], [OBJECT]))
        self.assertEqual(self.check('--passes', 'unwind')[0], 2)
        self.assertEqual(self.check('--passes', 'spill,bogus')[0], 2)

    def test_facts_recompute_unwind_findings_from_the_stored_evidence(self) -> None:
        data = result([spill(0x100)], [OBJECT])
        data['unwind_evidence'] = {OBJECT: {
            '__Z4gatev': {'calls': [['catch', '10: bl <L1> -> ___cxa_begin_catch']], 'lsda': 'ltmp1'},
            '__Z5thrownv': {'calls': [['throw', '20: bl <L2> -> ___cxa_throw']]},
            '__Z3padv': {'calls': [['terminate', '30: bl <L3> -> ___clang_call_terminate']]}}}
        data['demangled'] = {'__Z4gatev': 'gate()', '__Z5thrownv': 'thrown()', '__Z3padv': 'pad()'}
        self.write(data)
        facts = os.path.join(self.directory.name, 'noexcept.facts.gz')
        with gzip.open(facts, 'wt', encoding='utf-8') as stream:
            stream.write('N\tc:@F@gate#\t1\tsrc/a.cpp\tx\tgate\n')
            stream.write('N\tc:@F@thrown#\t0\tsrc/a.cpp\tx\tthrown\n')
            stream.write('N\tc:@F@pad#\t1\tsrc/a.cpp\tx\tpad\n')
        with open(self.baseline, 'w', encoding='utf-8') as stream:
            stream.write('spill | %s | __Z4fillv | loop | reviewed\n' % OBJECT)
        status, output = self.check('--passes', 'unwind', '--facts', facts)
        self.assertEqual(status, 1)
        self.assertIn('NEW unwind | %s | __Z4gatev | contained' % OBJECT, output)
        self.assertNotIn('thrown', output)  # not noexcept
        self.assertNotIn('__Z3padv', output)  # terminate pad only
        self.assertIn('1 baseline lines out of scope', output)



class GateTemplates(unittest.TestCase):
    """Only a catching instance of a declared gate is the gate; a name that
    merely resembles one, or an escape through one, is still judged."""

    GATES = (
        'std::__1::__invoke_result_impl<void, gui_forms::detail::RefusingCall<std::__1::function<void (int)>> const&>'
        '::type gui_forms::detail::call_object_failing_fast<gui_forms::detail::RefusingCall<std::__1::function<void '
        '(int)>> const>(gui_forms::GateSite, gui_forms::detail::RefusingCall<std::__1::function<void (int)>> const&)',
        'void gui_forms::detail::call_object_delivering<gui_forms::Delegate<void (bool)>::MemberCall<X> const, bool>'
        '(gui_forms::GateSite, X&, std::exception_ptr&, bool&)',
        'int gui_forms::detail::call_failing_fast<int, gui_forms::A, int>(stxlib::Operation, int (gui_forms::A::*)(int), '
        'gui_forms::A&, int&)',
        'void gui_forms::Delegate<void (int)>::call_gated<gui_forms::Delegate<void (int)>::MemberCall<Y>>('
        'gui_forms::Delegate<void (int)>::MemberCall<Y> const&, std::exception_ptr*, int&)',
        'gui_forms::Event<std::__1::basic_string<char, std::__1::char_traits<char>, std::__1::allocator<char>> const&>'
        '::Slot::invoke(std::exception_ptr*, std::__1::basic_string<char> const&)',
        'gui_forms::Event<int>::MemberSlot<gui_forms::Form>::invoke(std::exception_ptr*, int&)',
    )
    NOT_GATES = (
        'gui_forms::detail::call_failing_fast_report(stxlib::Operation)',
        'gui_forms::Form::invoke(std::exception_ptr*)',
        'gui_forms::Event<int>::emit(int&)',
        'gui_forms::other::call_failing_fast<int>(int)',
        'gui_forms::detail::call_failing_fast<int>::operator()(int)',
        'gd_result gui_forms::ApiGate<&api_x>::call(int)',
    )

    def test_declared_gates_are_recognised_through_return_types_and_nested_templates(self) -> None:
        for name in self.GATES:
            self.assertTrue(opt_lint.is_gate_instance(name), name)

    def test_near_names_are_not_gates(self) -> None:
        for name in self.NOT_GATES:
            self.assertFalse(opt_lint.is_gate_instance(name), name)

    def test_only_a_catching_instance_becomes_the_gate(self) -> None:
        self.assertEqual(opt_lint.gate_class('contained', self.GATES[0]), 'gate')
        self.assertEqual(opt_lint.gate_class('escape', self.GATES[0]), 'escape')
        self.assertEqual(opt_lint.gate_class('terminate', self.GATES[0]), 'terminate')
        self.assertEqual(opt_lint.gate_class('contained', self.NOT_GATES[1]), 'contained')

    def test_reclassify_applies_the_gate_class(self) -> None:
        finding = unwind('contained')
        finding['function'] = self.GATES[5]
        finding['instructions'] = ['catch: 10: bl ___cxa_begin_catch']
        stored = result([finding], [OBJECT], 'facts')
        opt_lint.reclassify(stored)
        self.assertEqual(stored['findings'][0]['class'], 'gate')
        self.assertEqual(stored['stats'], {'unwind_gate': 1})

if __name__ == '__main__':
    unittest.main()
