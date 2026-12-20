#!/usr/bin/env python3
"""Self-test of tools/opt_lint/opt_lint.py on recorded objdump text.

Run: python3 -B tools/opt_lint/test_opt_lint.py
"""

from __future__ import annotations

import os
import re
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import opt_lint  # noqa: E402

FIXTURES = os.path.join(HERE, 'fixtures')


def fixture(name: str) -> str:
    with open(os.path.join(FIXTURES, name), encoding='utf-8') as stream:
        return stream.read()


def by_function(findings: list[dict], pass_name: str) -> dict:
    out: dict = {}
    for finding in findings:
        if finding['pass'] == pass_name:
            out.setdefault(finding['mangled'], []).append(finding)
    return out


class SpillPass(unittest.TestCase):
    def setUp(self) -> None:
        self.findings, _eh, self.stats = opt_lint.analyse_text(fixture('spill.objdump'))
        self.spills = by_function(self.findings, 'spill')

    def test_spill_in_innermost_loop_is_found(self) -> None:
        found = self.spills['__Z10spill_loopPii']
        self.assertEqual(len(found), 1)
        self.assertEqual(found[0]['count'], 2)
        self.assertEqual((found[0]['loads'], found[0]['stores']), (1, 1))
        self.assertIn('18: str w9, [sp, #0xc]', found[0]['instructions'])
        self.assertIn('1c: ldur w10, [x29, #-0x14]', found[0]['instructions'])

    def test_spill_outside_a_loop_is_not_flagged(self) -> None:
        self.assertNotIn('__Z13no_loop_spillv', self.spills)

    def test_prologue_and_epilogue_are_not_flagged(self) -> None:
        # The prologue stores and epilogue loads of spill_loop are absent, and
        # an epilogue placed inside a loop region is excluded too.
        for line in self.spills['__Z10spill_loopPii'][0]['instructions']:
            self.assertNotIn('stp', line)
            self.assertNotIn('ldp', line)
        self.assertNotIn('__Z15epilogue_insidePi', self.spills)

    def test_outer_loop_spill_is_not_innermost(self) -> None:
        self.assertNotIn('__Z10outer_onlyPii', self.spills)
        self.assertGreaterEqual(self.stats['outer'], 1)

    def test_irreducible_loop_is_skipped_and_counted(self) -> None:
        self.assertNotIn('__Z11irreduciblei', self.spills)
        self.assertEqual(self.stats['irreducible'], 1)

    def test_loop_with_a_call_is_counted_not_reported(self) -> None:
        self.assertNotIn('__Z9call_loopPi', self.spills)
        self.assertEqual(self.stats['spill_loops_with_call'], 1)

    def test_paired_byte_slot_is_not_a_spill(self) -> None:
        self.assertNotIn('__Z10byte_slotsPc', self.spills)
        self.assertEqual(self.stats['spill_loops_byte_slots_only'], 1)
        found = self.spills['__Z15byte_slot_spillPc'][0]
        self.assertEqual(found['instructions'], ['118: ldr x9, [sp, #0x8]'])

    def test_refilter_applies_the_filters_to_an_old_result(self) -> None:
        line = '18: str w9, [sp, #0xc]'
        old = {'stats': {}, 'findings': [
            {'pass': 'spill', 'file': 'localizable_plugin/build/x.cpp.o', 'loop_has_call': False,
             'instructions': [line]},
            {'pass': 'spill', 'file': 'CMakeFiles/a.cpp.o', 'loop_has_call': True, 'instructions': [line]},
            {'pass': 'spill', 'file': 'CMakeFiles/b.cpp.o', 'loop_has_call': False,
             'instructions': ['f0: strb w10, [sp, #0x17]', 'f4: ldrsb x8, [sp, #0x17]']},
            {'pass': 'spill', 'file': 'CMakeFiles/c.cpp.o', 'loop_has_call': False,
             'instructions': ['f0: strb w10, [sp, #0x17]', 'f4: ldrsb x8, [sp, #0x17]', line]},
            {'pass': 'reload', 'file': 'CMakeFiles/d.cpp.o'}]}
        opt_lint.refilter_spills(old)
        self.assertEqual(old['stats'], {'spill_loops_excluded_objects': 1, 'spill_loops_with_call': 1,
                                        'spill_loops_byte_slots_only': 1})
        self.assertEqual([f['file'] for f in old['findings']], ['CMakeFiles/c.cpp.o', 'CMakeFiles/d.cpp.o'])
        self.assertEqual((old['findings'][0]['instructions'], old['findings'][0]['stores']), ([line], 1))

    def test_plugin_objects_are_excluded_by_default(self) -> None:
        self.assertTrue(any(re.search(p, '/build/localizable_plugin/build/CMakeFiles/a.cpp.o')
                            for p in opt_lint.DEFAULT_EXCLUDES))

    def test_x29_counts_only_as_frame_base(self) -> None:
        function = opt_lint.Function('f', 0)
        function.insns = [opt_lint.Insn(0, 'ldr', 'w8, [x29, #0x8]')]
        self.assertTrue(opt_lint.stack_access(function.insns[0], True))
        self.assertFalse(opt_lint.stack_access(function.insns[0], False))


class ReloadPass(unittest.TestCase):
    def setUp(self) -> None:
        self.findings, _eh, self.stats = opt_lint.analyse_text(fixture('reload.objdump'))
        self.reloads = by_function(self.findings, 'reload')

    def test_reload_with_aliasing_store_is_found(self) -> None:
        found = self.reloads['__Z12reload_aliasPcPKim']
        self.assertEqual(len(found), 1)
        self.assertEqual((found[0]['load_base'], found[0]['store_base']), ('x1', 'x0'))
        self.assertEqual(found[0]['load'], '4: ldr w8, [x1, #0x8]')
        self.assertEqual(found[0]['store'], '8: strb w8, [x0], #0x1')

    def test_load_of_an_address_the_loop_stores_is_not_flagged(self) -> None:
        self.assertNotIn('__Z10sink_countP4Sinkd', self.reloads)
        self.assertEqual(self.stats['reload_same_address_stored'], 1)

    def test_reload_without_a_store_is_not_flagged(self) -> None:
        self.assertNotIn('__Z14reload_nostorePKim', self.reloads)

    def test_loop_with_a_call_is_skipped(self) -> None:
        self.assertNotIn('__Z11reload_callPcPKim', self.reloads)
        self.assertEqual(self.stats['reload_loops_with_call'], 1)

    def test_written_base_register_offset_and_ordered_loads_are_not_flagged(self) -> None:
        self.assertNotIn('__Z11chase_chainPPvS_', self.reloads)

    def test_register_writes(self) -> None:
        def w(mnem: str, ops: str) -> set:
            return opt_lint.writes(opt_lint.Insn(0, mnem, ops))
        self.assertEqual(w('ldp', 'x8, x9, [x10], #0x10'), {'x8', 'x9', 'x10'})
        self.assertEqual(w('str', 'w8, [x0, #0x4]'), set())
        self.assertEqual(w('stlxr', 'w9, x8, [x0]'), {'x9'})
        self.assertEqual(w('ldadd', 'w1, w2, [x0]'), {'x2'})
        self.assertEqual(w('cmp', 'x0, x1'), set())
        self.assertIn('x0', w('bl', '<L0>'))
        self.assertNotIn('x19', w('bl', '<L0>'))
        # A lane index is not a memory operand: the post-indexed base is.
        self.assertEqual(w('st1.s', '{ v5 }[0], [x16], #4'), {'x16'})
        self.assertEqual(w('ld1.s', '{ v5 }[1], [x8]'), set())


DEMANGLED = {
    '__Z9safe_stopv': 'safe_stop()',
    '__Z10throws_nowv': 'throws_now()',
    '__Z9may_throwv': 'may_throw()',
    '__Z7catcherv': 'catcher()',
}


class UnwindPass(unittest.TestCase):
    def setUp(self) -> None:
        _findings, self.eh, self.stats = opt_lint.analyse_text(
            fixture('unwind.objdump'), fixture('unwind.symbols'), fixture('unwind.unwind'))
        self.noexcept = opt_lint.NoexceptMap(opt_lint.load_facts(FIXTURES))
        self.counts: dict = {}
        found = opt_lint.unwind_findings({'unwind.o': self.eh}, DEMANGLED, self.noexcept, self.counts)
        self.found = {f['mangled']: f for f in found}

    def test_symbol_table_names_the_function_at_ltmp0(self) -> None:
        self.assertIn('__Z9safe_stopv', self.eh)
        self.assertNotIn('ltmp0', self.eh)
        self.assertNotIn('___clang_call_terminate', self.eh)

    def test_implicit_terminate_pad_is_expected(self) -> None:
        finding = self.found['__Z9safe_stopv']
        self.assertEqual(finding['class'], 'terminate')
        self.assertEqual(finding['lsda'], 'GCC_except_table0')

    def test_real_throw_in_noexcept_is_found(self) -> None:
        finding = self.found['__Z10throws_nowv']
        self.assertEqual(finding['class'], 'escape')
        self.assertEqual(finding['kinds'], {'throw': 2, 'terminate': 1})

    def test_catch_in_noexcept_is_real(self) -> None:
        finding = self.found['__Z7catcherv']
        self.assertEqual((finding['class'], finding['kinds']), ('contained', {'catch': 2}))

    def test_throwing_function_is_not_checked(self) -> None:
        self.assertNotIn('__Z9may_throwv', self.found)
        self.assertEqual(self.counts, {'unwind_escape': 1, 'unwind_contained': 1, 'unwind_terminate': 1})

    def test_guard_abort_before_terminate_is_the_terminate_pad(self) -> None:
        calls = [('resume', '89c: bl <L16> -> ___cxa_guard_abort'),
                 ('terminate', '8a4: bl <L17> -> ___clang_call_terminate')]
        self.assertEqual(opt_lint.classify(opt_lint.terminate_paths(calls))[0], 'terminate')
        self.assertEqual(opt_lint.classify([('resume', '10: bl <L1> -> __Unwind_Resume')])[0], 'escape')

    def test_reclassify_rewrites_an_old_result(self) -> None:
        old = {'stats': {'unwind_real': 1},
               'findings': [{'pass': 'unwind', 'class': 'real', 'kinds': {},
                             'instructions': ['resume: 89c: bl <L16> -> ___cxa_guard_abort',
                                              'terminate: 8a4: bl <L17> -> ___clang_call_terminate']}]}
        opt_lint.reclassify(old)
        self.assertEqual(old['stats'], {'unwind_terminate': 1})
        self.assertEqual(old['findings'][0]['class'], 'terminate')

    def test_mixed_overload_set_is_ambiguous(self) -> None:
        self.assertEqual(self.noexcept.lookup('ns::over(int)'), 'ambiguous')
        self.assertEqual(self.noexcept.lookup('nowhere::f()'), 'unmapped')

    def test_a_copy_member_takes_only_its_own_overloads_fact(self) -> None:
        # gui_forms #501: the implicit move members are noexcept, the copies
        # (string members) are not; by name the copies read as escapes.
        facts = {
            'c:@N@g@S@Node@F@operator=#&&$@N@g@S@Node#': ('1', 'node.hpp', 'g::Node::operator='),
            'c:@N@g@S@Request@F@Request#': ('1', 'request.hpp', 'g::Request::Request'),
            'c:@N@g@S@Request@F@Request#&&$@N@g@S@Request#': ('1', 'request.hpp', 'g::Request::Request'),
            'c:@N@g@S@Pair@F@Pair#&1$@N@g@S@Pair#': ('0', 'pair.hpp', 'g::Pair::Pair'),
            'c:@N@g@S@Pair@F@Pair#&&$@N@g@S@Pair#': ('1', 'pair.hpp', 'g::Pair::Pair'),
        }
        noexcept = opt_lint.NoexceptMap(facts)
        self.assertEqual(noexcept.lookup('g::Node::operator=(g::Node const&)'), 'unmapped')
        self.assertEqual(noexcept.lookup('g::Node::operator=(g::Node&&)'), 'noexcept')
        self.assertEqual(noexcept.lookup('g::Request::Request(g::Request const&)'), 'unmapped')
        self.assertEqual(noexcept.lookup('g::Request::Request(g::Request&&)'), 'noexcept')
        self.assertEqual(noexcept.lookup('g::Request::Request()'), 'noexcept')
        self.assertEqual(noexcept.lookup('g::Pair::Pair(g::Pair const&)'), 'throwing')
        self.assertEqual(noexcept.lookup('g::Pair::Pair(g::Pair&&)'), 'noexcept')

    def test_special_members_are_told_from_their_usrs_and_names(self) -> None:
        self.assertEqual(opt_lint.usr_special_member('c:@N@g@S@T@F@operator=#&1$@N@g@S@T#'), 'copy')
        self.assertEqual(opt_lint.usr_special_member('c:@N@g@S@T@F@T#&&$@N@g@S@T#'), 'move')
        self.assertIsNone(opt_lint.usr_special_member('c:@N@g@S@T@F@T#&1$@N@g@S@T#I#'))
        self.assertIsNone(opt_lint.usr_special_member('c:@N@g@S@T@F@T#'))
        self.assertIsNone(opt_lint.usr_special_member('c:@N@g@S@T@F@T#&1$@N@g@S@U#'))
        self.assertEqual(opt_lint.special_member('g::T::operator=(g::T const&)', 'g::T::operator='), 'copy')
        self.assertEqual(opt_lint.special_member('g::T::T(g::T&&)', 'g::T::T'), 'move')
        self.assertIsNone(opt_lint.special_member('g::T::T(g::T const&, int)', 'g::T::T'))
        self.assertIsNone(opt_lint.special_member('g::T::assign(g::T const&)', 'g::T::assign'))

    def test_coverage_counts_mapped_noexcept_facts(self) -> None:
        cov = self.noexcept.coverage('/src/')
        self.assertEqual(cov['noexcept_facts'], 4)
        self.assertEqual(cov['noexcept_mapped'], 3)


class QualifiedNames(unittest.TestCase):
    def test_names(self) -> None:
        cases = {
            'void gui_forms::foo<int>(int) const': 'gui_forms::foo',
            'gui_forms::Point::operator<(gui_forms::Point const&) const': 'gui_forms::Point::operator<',
            'gui_forms::Out::operator<<(int)': 'gui_forms::Out::operator<<',
            'gui_forms::Flag::operator bool() const': 'gui_forms::Flag::operator bool',
            '(anonymous namespace)::helper(int)': '(anonymous namespace)::helper',
            'std::__1::basic_string<char>::size[abi:ne220108]() const': 'std::basic_string<char>::size',
            'gui_forms::Box::~Box()': 'gui_forms::Box::~Box',
            'vtable for gui_forms::Box': None,
        }
        for demangled, expected in cases.items():
            self.assertEqual(opt_lint.qualified_name(demangled), expected, demangled)

    def test_template_arguments_drop_for_the_loose_key(self) -> None:
        demangled = ('std::__1::__cxx_atomic_impl<bool, std::__1::__cxx_atomic_base_impl<bool>>'
                     '::__cxx_atomic_impl(bool)')
        loose = opt_lint.drop_templates(opt_lint.qualified_name(demangled))
        self.assertEqual(loose, opt_lint.drop_templates('std::__cxx_atomic_impl<bool>::__cxx_atomic_impl'))
        self.assertEqual(opt_lint.drop_templates('a::operator<<'), 'a::operator<<')


if __name__ == '__main__':
    unittest.main()
