#!/usr/bin/env python3
"""Tests of the exception gates (tools/check_exception_edges.py) and their
lexical reader (tools/exception_scan.py)."""
from __future__ import annotations

import contextlib
import gzip
import io
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_exception_edges  # noqa: E402
import exception_scan  # noqa: E402

ROOT: Path = Path(__file__).resolve().parent.parent

EDGES = '''
[exclude]
paths = ["third_party/**"]

[endings]
patterns = ['\\bfail_fast\\s*\\(', '\\breturn\\b[^;]*\\b(?:false|failed)\\b', '\\bthrow\\s*;']

[[edge]]
path = "*"
function = "main"
kind = "program_entry"

[[edge]]
path = "src/worker.cpp"
function = "thread_main|Loop::run"
kind = "thread"

[[edge]]
path = "src/abi/**"
function = ".*"
signature = '\\bGF_CALL\\b'
kind = "c_abi"

[[boundary]]
path = "src/abi/registry.hpp"
function = "call_slot"
kind = "c_abi"

[[exempt]]
path = "src/host/**"
function = ".*"
reason = "host surface"
'''


def names(text: str) -> list[str]:
    return [function.name for function in exception_scan.scan(text).functions]


class ScanTests(unittest.TestCase):
    def test_functions_and_qualifiers(self) -> None:
        text = '''
namespace gui_forms {
class GUI_FORMS_API Owner final : public Base {
public:
    Owner(int value) : value_(value), list_{1, 2} {}
    void inline_member() const noexcept { if (value_) { work(); } }
    ~Owner() { }
private:
    int value_{};
};
void Owner::out_of_line(int a) { for (int i = 0; i < a; ++i) { step(i); } }
auto lambda_holder() -> int { auto call = [this](int a) { return a; }; return call(1); }
}
'''
        found = exception_scan.scan(text).functions
        self.assertEqual([f.name for f in found],
                         ['Owner::Owner', 'Owner::inline_member', 'Owner::~Owner', 'Owner::out_of_line',
                          'lambda_holder'])
        by_name = {f.name: f for f in found}
        self.assertTrue(by_name['Owner::inline_member'].noexcept)
        self.assertTrue(by_name['Owner::~Owner'].noexcept)
        self.assertFalse(by_name['Owner::out_of_line'].noexcept)

    def test_handlers_belong_to_their_function(self) -> None:
        text = '''
int run() {
    try { work(); } catch (const std::exception& error) { return 1; } catch (...) { }
    auto inner = [] { try { more(); } catch (...) { throw; } };
    return 0;
}
'''
        scan = exception_scan.scan(text)
        self.assertEqual([(h.function.name, h.catch_all) for h in scan.handlers],
                         [('run', False), ('run', True), ('run', True)])
        self.assertEqual(scan.handlers[0].caught, 'const std::exception& error')

    def test_comments_and_strings_are_not_code(self) -> None:
        text = '''
// void fake() { try {} catch (...) {} }
const char* text = "catch (...) { }";
void real() { /* catch (...) */ }
'''
        scan = exception_scan.scan(text)
        self.assertEqual([f.name for f in scan.functions], ['real'])
        self.assertEqual(scan.handlers, [])

    def test_constructor_initialiser_ending_in_a_call(self) -> None:
        self.assertEqual(names('Atlas::Atlas(int a) : first_(a), ledger_(make(a)) { try { x(); } catch (...) {} }'),
                         ['Atlas::Atlas'])


class LexicalCheckTests(unittest.TestCase):
    def setUp(self) -> None:
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)
        (self.root / 'tools').mkdir()
        (self.root / 'tools' / 'exception_edges.toml').write_text(EDGES)
        (self.root / 'src' / 'host').mkdir(parents=True)

    def tearDown(self) -> None:
        self.directory.cleanup()

    def write(self, relative: str, text: str) -> None:
        (self.root / relative).parent.mkdir(parents=True, exist_ok=True)
        (self.root / relative).write_text(text)

    def run_check(self, *arguments: str) -> tuple[int, str]:
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            status = check_exception_edges.main([*arguments, '--root', str(self.root)])
        return status, out.getvalue()

    def test_catch_all_outside_an_edge_is_a_finding(self) -> None:
        self.write('src/control.cpp', 'void Control::close() noexcept { try { end(); } catch (...) { } }\n')
        self.write('src/worker.cpp', 'void Loop::run() noexcept { try { body(); } catch (...) { fail_fast("x", "y"); } }\n')
        self.write('src/host/window.cpp', 'void Window::procedure() { try { a(); } catch (...) { } }\n')
        status, out = self.run_check('catch-all', 'src')
        self.assertEqual(status, 1)
        self.assertIn('FINDING catch-all src/control.cpp Control::close: line 1: catch (...) outside a declared edge, '
                      'empty', out)
        self.assertNotIn('worker.cpp', out)
        self.assertNotIn('host', out)

    def test_baseline_allows_known_sites_and_reports_stale_lines(self) -> None:
        self.write('src/control.cpp', 'void Control::close() { try { end(); } catch (...) { } }\n')
        baseline = self.root / 'tools' / 'catch_all_baseline.txt'
        baseline.write_text('src/control.cpp Control::close 1\nsrc/gone.cpp Gone::away 1\n')
        status, out = self.run_check('catch-all', 'src')
        self.assertEqual(status, 1)
        self.assertNotIn('FINDING', out)
        self.assertIn('STALE catch-all src/gone.cpp Gone::away', out)

    def test_a_baseline_line_for_a_file_that_was_not_read_is_not_stale(self) -> None:
        self.write('src/control.cpp', 'void Control::close() { try { end(); } catch (...) { } }\n')
        baseline = self.root / 'tools' / 'catch_all_baseline.txt'
        baseline.write_text('src/control.cpp Control::close 1\nsrc/other.cpp Other::run 1\n')
        status, out = self.run_check('catch-all', 'src/control.cpp')
        self.assertEqual(status, 0, out)
        self.assertNotIn('STALE', out)
        status, out = self.run_check('catch-all', '--write-baseline', 'src')
        self.assertEqual(status, 0)
        self.assertEqual(baseline.read_text().split('\n')[-2], 'src/control.cpp Control::close 1')
        self.write('src/control.cpp', 'void Control::close() { try { end(); } catch (...) { } try {} catch (...) {} }\n')
        status, out = self.run_check('catch-all', 'src')
        self.assertEqual(status, 1)
        self.assertEqual(out.count('FINDING'), 1)

    def test_a_signature_edge_covers_entries_not_their_directory(self) -> None:
        self.write('src/abi/table.cpp', '''
gf_status GF_CALL controls_close(gf_object object) noexcept {
    try { return close_body(object); } catch (...) { return failed(object); }
}
gf_status close_body(gf_object object) { try { end(object); } catch (...) { return 0; } }
// GF_CALL in a comment is not a mark.
gf_status helper() { try { a(); } catch (...) { return 1; } }
''')
        status, out = self.run_check('catch-all', 'src')
        self.assertEqual(status, 1)
        self.assertIn('FINDING catch-all src/abi/table.cpp close_body: line 5', out)
        self.assertIn('FINDING catch-all src/abi/table.cpp helper: line 7', out)
        self.assertNotIn('controls_close', out)
        self.assertEqual(out.count('FINDING'), 2)

    def test_edge_handlers_must_end_in_a_failure(self) -> None:
        self.write('src/worker.cpp', '''
void thread_main() noexcept {
    try { a(); } catch (const std::bad_alloc&) { return false; }
    try { b(); } catch (...) { log("lost"); }
    try { c(); } catch (const Error&) { }
    try { d(); } catch (...) { cleanup(); throw; }
}
int main() { try { return run(); } catch (const std::exception& e) { fail_fast("main", e.what()); } }
''')
        status, out = self.run_check('handlers', 'src')
        self.assertEqual(status, 1)
        self.assertIn('thread_main: line 4: thread edge handler catch (...): no failure result', out)
        self.assertIn('thread_main: line 5: thread edge handler catch (const Error&): empty', out)
        self.assertEqual(out.count('FINDING'), 2)


def facts(directory: Path, name: str, lines: list[str]) -> None:
    with gzip.open(directory / f'{name}.facts.gz', 'wt') as stream:
        stream.write('\n'.join(lines) + '\nEND\n')


class GraphTests(unittest.TestCase):
    def setUp(self) -> None:
        self.directory = tempfile.TemporaryDirectory()
        self.facts = Path(self.directory.name)
        config_path = self.facts / 'edges.toml'
        config_path.write_text(EDGES)
        self.config = check_exception_edges.load_config(config_path)

    def tearDown(self) -> None:
        self.directory.cleanup()

    def findings(self) -> list[tuple[str, str, str]]:
        return check_exception_edges.graph_findings(check_exception_edges.read_facts(self.facts), self.config)

    def test_a_throw_reaching_a_noexcept_function_is_a_finding(self) -> None:
        facts(self.facts, '1', [
            'N\tc:@F@helper\t0\tsrc/a.cpp\t3\thelper',
            'T\tc:@F@helper\t0\tstd::__1::length_error',
            'N\tc:@F@close\t1\tsrc/a.cpp\t9\tControl::close',
            'C\tc:@F@close\t0\tc:@F@helper',
            'N\tc:@F@guarded\t1\tsrc/a.cpp\t20\tControl::guarded',
            'K\tc:@F@guarded\t1\t0\tstd::logic_error',
            'C\tc:@F@guarded\t1\tc:@F@helper',
            'N\tc:@F@external\t1\t/usr/include/x.h\t1\tstd::thing',
            'C\tc:@F@external\t0\tc:@F@helper',
        ])
        found = self.findings()
        self.assertEqual([(path, name) for path, name, _ in found], [('src/a.cpp', 'Control::close')])
        self.assertIn('std::length_error may leave this noexcept function', found[0][2])

    def test_a_signature_edge_reads_the_declaration_from_the_source(self) -> None:
        source = self.facts / 'src' / 'abi'
        source.mkdir(parents=True)
        (source / 't.cpp').write_text('gf_status GF_CALL controls_close(gf_object o) noexcept { return body(o); }\n'
                                      'gf_status body(gf_object o) { return inner(o); }\n')
        facts(self.facts, '1', [
            'N\tc:@F@inner\t0\tsrc/abi/t.cpp\t2\tinner',
            'T\tc:@F@inner\t0\tstd::__1::bad_alloc',
            'N\tc:@F@body\t0\tsrc/abi/t.cpp\t2\tgui_forms::abi1::body',
            'C\tc:@F@body\t0\tc:@F@inner',
            'N\tc:@F@close\t0\tsrc/abi/t.cpp\t1\tgui_forms::abi1::controls_close',
            'C\tc:@F@close\t0\tc:@F@body',
        ])
        found = check_exception_edges.graph_findings(check_exception_edges.read_facts(self.facts), self.config,
                                                     self.facts)
        self.assertEqual([(path, name) for path, name, _ in found],
                         [('src/abi/t.cpp', 'gui_forms::abi1::controls_close')])
        self.assertIn('std::bad_alloc may leave this c_abi edge', found[0][2])

    def test_handlers_rethrow_overrides_and_names_taken(self) -> None:
        facts(self.facts, '1', [
            'N\tc:@F@base_paint\t0\tsrc/b.cpp\t1\tBase::paint',
            'N\tc:@F@derived_paint\t0\tsrc/b.cpp\t5\tDerived::paint',
            'T\tc:@F@derived_paint\t0\tParseError',
            'B\tParseError\tstd::runtime_error',
            'O\tc:@F@base_paint\tc:@F@derived_paint',
            'N\tc:@F@paint_all\t1\tsrc/b.cpp\t10\tpaint_all',
            'K\tc:@F@paint_all\t1\t0\tstd::exception',
            'C\tc:@F@paint_all\t1\tc:@F@base_paint',
            'N\tc:@F@cleanup\t1\tsrc/b.cpp\t20\tcleanup',
            'K\tc:@F@cleanup\t1\t0\t...',
            'C\tc:@F@cleanup\t1\tc:@F@base_paint',
            'T\tc:@F@cleanup\t0\t...',
            'N\tc:@F@thread_main\t1\tsrc/worker.cpp\t30\tthread_main',
            'A\tc:@F@thread_main\t0\tc:@F@derived_paint',
            'N\tc:@F@post\t0\tsrc/b.cpp\t40\tpost',
            'I\tc:@F@post\t0\tstd_function',
            'N\tc:@F@guarded_post\t0\tsrc/b.cpp\t50\tguarded_post',
            'K\tc:@F@guarded_post\t1\t0\t...',
            'I\tc:@F@guarded_post\t1\tstd_function',
        ])
        found = {(name, detail.split(': ', 1)[1]) for _, name, detail in self.findings()}
        self.assertEqual(found, {
            ('cleanup', '... may leave this noexcept function'),
            ('thread_main', 'ParseError may leave this thread edge'),
            ('post', 'a std::function call outside a handler that catches everything '
                     '(std::function dispatch is an edge)'),
        })

    def test_the_fail_fast_gate_is_a_declared_boundary(self) -> None:
        # call_failing_fast takes its target by name and calls it behind a
        # catch-everything gate: the repository's toml declares it, so a
        # name passed to it (G) is not followed as a call by the caller.
        config = check_exception_edges.load_config(ROOT / 'tools' / 'exception_edges.toml')
        for name in ('gui_forms::detail::call_failing_fast', 'call_failing_fast'):
            self.assertIsNotNone(check_exception_edges.function_matches(
                config.boundaries, 'src/core/failure/fail_fast.hpp', name))
        self.assertIsNone(check_exception_edges.function_matches(
            config.boundaries, 'src/core/failure/fail_fast.hpp', 'gui_forms::detail::call_object_failing_fast'))

    def test_a_rethrow_in_catch_all_passes_on_what_reached_it(self) -> None:
        # cleanup's catch (...) handler rethrows (^1): what reached region 1,
        # ParseError, not any type. nested's inner region catches
        # std::exception first, so only the bare int-like Stop reaches the
        # outer catch (...) and is rethrown.
        facts(self.facts, '1', [
            'N\tc:@F@paint\t0\tsrc/b.cpp\t1\tpaint',
            'T\tc:@F@paint\t0\tParseError',
            'B\tParseError\tstd::runtime_error',
            'N\tc:@F@cleanup\t1\tsrc/b.cpp\t20\tcleanup',
            'K\tc:@F@cleanup\t1\t0\t...',
            'C\tc:@F@cleanup\t1\tc:@F@paint',
            'T\tc:@F@cleanup\t0\t^1',
            'N\tc:@F@stop\t0\tsrc/b.cpp\t30\tstop',
            'T\tc:@F@stop\t0\tStop',
            'N\tc:@F@nested\t1\tsrc/b.cpp\t40\tnested',
            'K\tc:@F@nested\t1\t0\t...',
            'K\tc:@F@nested\t2\t1\tstd::exception',
            'C\tc:@F@nested\t2\tc:@F@paint',
            'C\tc:@F@nested\t2\tc:@F@stop',
            'T\tc:@F@nested\t0\t^1',
        ])
        found = {(name, detail.split(': ', 1)[1]) for _, name, detail in self.findings()}
        self.assertEqual(found, {
            ('cleanup', 'ParseError may leave this noexcept function'),
            ('nested', 'Stop may leave this noexcept function'),
        })

    def test_a_table_entry_is_called_where_the_pointer_is_called(self) -> None:
        # The table holder (a *_property_entries getter) names the setter in a
        # constant initializer (P): no call from it. A noexcept function that
        # calls through a pointer of that signature (X) reaches the setter;
        # one calling through another signature does not.
        facts(self.facts, '1', [
            'N\tc:@F@set_width\t0\tsrc/a.cpp\t3\tset_width',
            'T\tc:@F@set_width\t0\tstd::__1::length_error',
            'N\tc:@F@entries\t1\tsrc/a.cpp\t9\tbutton_property_entries',
            'P\tc:@F@set_width\tvoid (Control &, int)',
        ])
        facts(self.facts, '2', [
            'N\tc:@F@apply\t1\tsrc/b.cpp\t5\tapply_entry',
            'C\tc:@F@apply\t0\tc:@F@entries',
            'X\tc:@F@apply\t0\tvoid (Control &, int)',
            'N\tc:@F@other\t1\tsrc/b.cpp\t20\tapply_other',
            'X\tc:@F@other\t0\tvoid (Control &, double)',
        ])
        found = self.findings()
        self.assertEqual([(path, name) for path, name, _ in found], [('src/b.cpp', 'apply_entry')])
        self.assertIn('std::length_error may leave this noexcept function', found[0][2])

    def test_a_name_passed_to_a_boundary_is_called_there(self) -> None:
        # A GF_CALL slot hands its body to call_slot (a declared boundary,
        # which calls it behind catch (...)): the body's throw does not reach
        # the slot. The same body passed to an ordinary function (G with a
        # callee that is no boundary) is a name taken, followed as a call.
        source = self.facts / 'src' / 'abi'
        source.mkdir(parents=True)
        (source / 't.cpp').write_text(
            'gf_status GF_CALL controls_close(gf_object o) noexcept { return call_slot(slot, body, o); }\n'
            'gf_status GF_CALL controls_open(gf_object o) noexcept { return call_plain(slot, body, o); }\n'
            'gf_status body(gf_object o) { return inner(o); }\n')
        facts(self.facts, '1', [
            'N\tc:@F@body\t0\tsrc/abi/t.cpp\t3\tgui_forms::abi1::body',
            'T\tc:@F@body\t0\tstd::__1::bad_alloc',
            'N\tc:@F@call_slot<body>\t1\tsrc/abi/registry.hpp\t40\tgui_forms::abi1::call_slot',
            'K\tc:@F@call_slot<body>\t1\t0\t...',
            'X\tc:@F@call_slot<body>\t1\tint (unsigned long long)',
            'N\tc:@F@call_plain<body>\t0\tsrc/abi/other.hpp\t9\tgui_forms::abi1::call_plain',
            'N\tc:@F@close\t1\tsrc/abi/t.cpp\t1\tgui_forms::abi1::controls_close',
            'C\tc:@F@close\t0\tc:@F@call_slot<body>',
            'G\tc:@F@close\t0\tc:@F@body\tc:@F@call_slot<body>',
            'N\tc:@F@open\t1\tsrc/abi/t.cpp\t2\tgui_forms::abi1::controls_open',
            'C\tc:@F@open\t0\tc:@F@call_plain<body>',
            'G\tc:@F@open\t0\tc:@F@body\tc:@F@call_plain<body>',
        ])
        found = check_exception_edges.graph_findings(check_exception_edges.read_facts(self.facts), self.config,
                                                     self.facts)
        self.assertEqual([(path, name) for path, name, _ in found],
                         [('src/abi/t.cpp', 'gui_forms::abi1::controls_open')])
        self.assertIn('std::bad_alloc may leave this c_abi edge', found[0][2])

    def test_a_relayed_std_function_call_is_behind_its_boundary(self) -> None:
        # A named function object holding a std::function (application.cpp's
        # NativeOpenCall) is handed (H) to a gate declared as a boundary
        # (call_slot here, call_object_relaying in the repository): its
        # std::function call is made inside the gate's handler, so it is no
        # finding. The same call operator handed to an ordinary function is
        # still a std::function call outside a catch-all.
        facts(self.facts, '1', [
            'N\tc:@S@Open@F@operator()#1\t0\tsrc/a.cpp\t5\tOpen::operator()',
            'I\tc:@S@Open@F@operator()#1\t0\tstd_function',
            'N\tc:@S@Kept@F@operator()#1\t0\tsrc/a.cpp\t15\tKept::operator()',
            'I\tc:@S@Kept@F@operator()#1\t0\tstd_function',
            'N\tc:@F@call_slot<Open>\t0\tsrc/abi/registry.hpp\t40\tgui_forms::abi1::call_slot',
            'N\tc:@F@keep\t0\tsrc/a.cpp\t30\tkeep',
            'N\tc:@F@open\t0\tsrc/a.cpp\t20\topen',
            'C\tc:@F@open\t0\tc:@F@call_slot<Open>',
            'H\tc:@F@open\t0\tc:@S@Open@F@operator()#1\tc:@F@call_slot<Open>',
            'N\tc:@F@kept\t0\tsrc/a.cpp\t25\tkept',
            'C\tc:@F@kept\t0\tc:@F@keep',
            'H\tc:@F@kept\t0\tc:@S@Kept@F@operator()#1\tc:@F@keep',
        ])
        found = self.findings()
        self.assertEqual([(path, name) for path, name, _ in found], [('src/a.cpp', 'Kept::operator()')])
        self.assertIn('std::function call outside a handler', found[0][2])

    def test_a_unique_callback_call_is_an_edge_of_its_own(self) -> None:
        # STXlib's UniqueCallback (stxlib/unique_callback.hpp) dispatches as
        # std::function does: its call site must be inside a catch-all or a
        # declared edge, and the finding names the callable it went through.
        facts(self.facts, '1', [
            'N\tc:@F@post_owned\t0\tsrc/b.cpp\t40\tpost_owned',
            'I\tc:@F@post_owned\t0\tunique_callback',
            'N\tc:@F@guarded_post_owned\t0\tsrc/b.cpp\t50\tguarded_post_owned',
            'K\tc:@F@guarded_post_owned\t1\t0\t...',
            'I\tc:@F@guarded_post_owned\t1\tunique_callback',
            'N\tc:@F@post\t0\tsrc/b.cpp\t60\tpost',
            'I\tc:@F@post\t0\tstd_function',
        ])
        found = {(name, detail.split(': ', 1)[1]) for _, name, detail in self.findings()}
        self.assertEqual(found, {
            ('post_owned', 'a UniqueCallback call outside a handler that catches everything '
                           '(UniqueCallback dispatch is an edge)'),
            ('post', 'a std::function call outside a handler that catches everything '
                     '(std::function dispatch is an edge)'),
        })

    def test_a_relayed_unique_callback_call_is_behind_its_boundary(self) -> None:
        # A named function object holding a UniqueCallback, handed (H) to a
        # declared boundary, calls it inside the boundary's handler: no
        # finding, as for std::function.
        facts(self.facts, '1', [
            'N\tc:@S@Open@F@operator()#1\t0\tsrc/a.cpp\t5\tOpen::operator()',
            'I\tc:@S@Open@F@operator()#1\t0\tunique_callback',
            'N\tc:@F@call_slot<Open>\t0\tsrc/abi/registry.hpp\t40\tgui_forms::abi1::call_slot',
            'N\tc:@F@open\t0\tsrc/a.cpp\t20\topen',
            'C\tc:@F@open\t0\tc:@F@call_slot<Open>',
            'H\tc:@F@open\t0\tc:@S@Open@F@operator()#1\tc:@F@call_slot<Open>',
        ])
        self.assertEqual(self.findings(), [])

    def test_the_public_gates_are_declared_boundaries(self) -> None:
        # call_object_failing_fast, call_object_delivering and
        # call_object_relaying call their callable object inside catch (...).
        config = check_exception_edges.load_config(ROOT / 'tools' / 'exception_edges.toml')
        for name in ('call_object_failing_fast', 'call_object_delivering', 'gui_forms::detail::call_object_relaying'):
            self.assertIsNotNone(check_exception_edges.function_matches(
                config.boundaries, 'include/gui_forms/detail/fail_fast_gate.hpp', name))
        self.assertIsNone(check_exception_edges.function_matches(
            config.boundaries, 'include/gui_forms/detail/fail_fast_gate.hpp', 'rethrow_delivered'))

    def test_a_boundary_unknown_to_the_facts_is_no_boundary(self) -> None:
        # A G fact whose callee no unit defines cannot be judged: the name is
        # followed as taken by the function passing it.
        facts(self.facts, '1', [
            'N\tc:@F@body\t0\tsrc/a.cpp\t3\tbody',
            'T\tc:@F@body\t0\tstd::__1::bad_alloc',
            'N\tc:@F@close\t1\tsrc/a.cpp\t9\tclose',
            'G\tc:@F@close\t0\tc:@F@body\tc:@F@call_slot<body>',
        ])
        found = self.findings()
        self.assertEqual([(path, name) for path, name, _ in found], [('src/a.cpp', 'close')])

    def test_units_share_header_functions_once(self) -> None:
        line = 'N\tc:@F@inline_helper\t1\tinclude/h.hpp\t2\tinline_helper'
        facts(self.facts, '1', [line, 'T\tc:@F@inline_helper\t0\tstd::bad_alloc'])
        facts(self.facts, '2', [line, 'T\tc:@F@inline_helper\t0\tstd::bad_alloc'])
        graph = check_exception_edges.read_facts(self.facts)
        self.assertEqual(len(graph.sites['c:@F@inline_helper']), 1)
        self.assertEqual(len(self.findings()), 1)


if __name__ == '__main__':
    unittest.main()
