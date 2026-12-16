#!/usr/bin/env python3
"""Class tests of the internal-allocation gate (check_internal_allocations.py,
internal_allocations/): each fixture is one shape of the class "an internal
allocation reaches the program's allocator" or one of its allowances, as
LLVM IR text, so the tests need no compiler and no LLVM tools.

    python3 -B -m unittest discover -s tools -p test_check_internal_allocations.py
"""
from __future__ import annotations

import io
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_internal_allocations as gate  # noqa: E402
from internal_allocations import ir  # noqa: E402
from internal_allocations import membrane  # noqa: E402
from internal_allocations import rules  # noqa: E402
from internal_allocations import trace_report  # noqa: E402


def module(source: str, text: str) -> ir.Module:
    """One IR module from fixture text."""
    parsed: ir.Module = ir.parse_lines([f'source_filename = "{source}"'] + text.strip().splitlines())
    return parsed


def config() -> rules.Config:
    """The shipped configuration, with fixture membrane lists."""
    loaded: rules.Config = rules.load_config(rules.HERE, Path('/nonexistent/types'), Path('/nonexistent/functions'))
    loaded.membrane_types = {rules.loose_type('std::vector<gui_forms::MenuItem>'), rules.loose_type('std::string')}
    loaded.membrane_functions = {rules.function_key('gui_forms::Menu::items')}
    loaded.os_contracts = [(re.compile(r'^gui_forms::win::name\('), re.compile(r'^CoTaskMemAlloc$'))]
    return loaded


def run(*modules: ir.Module) -> list[str]:
    """The violations' functions and vias of the given modules."""
    graph: gate.Graph = gate.Graph()
    index: int
    each: ir.Module
    for index, each in enumerate(modules):
        graph.add('lib', index, each)
    names: list[str] = sorted({gate.bare(key) for key in graph.edges} | graph.declared)
    identity: dict[str, str] = {name: name for name in names}
    found: list[rules.Violation] = gate.violations(graph, config(), identity)
    lines: list[str] = [f'{rules.qualified_name(violation.function)} via {violation.via}' for violation in found]
    return lines


PUSH_BACK: str = '''
define linkonce_odr void @"std::__1::vector<int, std::__1::allocator<int>>::push_back(int&&)"() {
  %1 = call ptr @_Znwm(i64 4)
  ret void
}
declare ptr @_Znwm(i64)
'''


class StaticLeg(unittest.TestCase):

    def test_internal_std_vector_fails(self) -> None:
        found: list[str] = run(module('src/core/a.cpp', '''
define void @"gui_forms::detail::fill()"() {
  call void @"std::__1::vector<int, std::__1::allocator<int>>::push_back(int&&)"()
  ret void
}
''' + PUSH_BACK))
        self.assertEqual(found, ['gui_forms::detail::fill via std::vector<int>'])

    def test_library_vector_passes(self) -> None:
        found: list[str] = run(module('src/core/a.cpp', '''
define void @"gui_forms::detail::fill()"() {
  call void @"std::__1::vector<int, gui_forms::LibraryAllocator<int>>::push_back(int&&)"()
  ret void
}
define linkonce_odr void @"std::__1::vector<int, gui_forms::LibraryAllocator<int>>::push_back(int&&)"() {
  %1 = call ptr @"gui_forms::LibraryAllocator<int>::allocate(unsigned long)"(i64 1)
  ret void
}
define linkonce_odr ptr @"gui_forms::LibraryAllocator<int>::allocate(unsigned long)"(i64 %0) {
  %2 = call ptr @"gui_forms::detail::library_allocate(unsigned long, unsigned long)"(i64 4, i64 4)
  ret ptr %2
}
declare ptr @"gui_forms::detail::library_allocate(unsigned long, unsigned long)"(i64, i64)
'''))
        self.assertEqual(found, [])

    def test_public_value_of_the_membrane_passes(self) -> None:
        found: list[str] = run(module('src/controls/menu.cpp', '''
define void @"gui_forms::Menu::items() const"() {
  call void @"std::__1::vector<gui_forms::MenuItem, std::__1::allocator<gui_forms::MenuItem>>::push_back(gui_forms::MenuItem&&)"()
  %1 = call ptr @_Znwm(i64 8)
  ret void
}
define linkonce_odr void @"std::__1::vector<gui_forms::MenuItem, std::__1::allocator<gui_forms::MenuItem>>::push_back(gui_forms::MenuItem&&)"() {
  %1 = call ptr @_Znwm(i64 4)
  ret void
}
declare ptr @_Znwm(i64)
'''))
        self.assertEqual(found, [])

    def test_public_function_with_an_internal_container_fails(self) -> None:
        found: list[str] = run(module('src/controls/menu.cpp', '''
define void @"gui_forms::Menu::items() const"() {
  call void @"std::__1::map<int, int, std::__1::less<int>, std::__1::allocator<std::__1::pair<const int, int>>>::operator[](int const&)"()
  ret void
}
define linkonce_odr void @"std::__1::map<int, int, std::__1::less<int>, std::__1::allocator<std::__1::pair<const int, int>>>::operator[](int const&)"() {
  %1 = call ptr @_Znwm(i64 4)
  ret void
}
declare ptr @_Znwm(i64)
'''))
        self.assertEqual(found, ['gui_forms::Menu::items via std::map<int, int>'])

    def test_std_function_reached_through_its_vtable_fails(self) -> None:
        found: list[str] = run(module('src/core/b.cpp', '''
@"vtable for std::__1::__function::__func<Handler, void ()>" = linkonce_odr constant { [3 x ptr] } { [3 x ptr] [ptr null, ptr @"std::__1::__function::__func<Handler, void ()>::__clone() const", ptr null] }
define void @"gui_forms::detail::store()"() {
  call void @"std::__1::function<void ()>::function<Handler>(Handler)"()
  ret void
}
define linkonce_odr void @"std::__1::function<void ()>::function<Handler>(Handler)"() {
  store ptr @"vtable for std::__1::__function::__func<Handler, void ()>", ptr %0
  ret void
}
define linkonce_odr ptr @"std::__1::__function::__func<Handler, void ()>::__clone() const"() {
  %1 = call ptr @_Znwm(i64 16)
  ret ptr %1
}
declare ptr @_Znwm(i64)
'''))
        self.assertEqual(found, ['gui_forms::detail::store via std::function<void ()>'])

    def test_std_string_through_an_extern_template_fails(self) -> None:
        found: list[str] = run(module('src/core/c.cpp', '''
define void @"gui_forms::detail::name()"() {
  call void @"std::__1::basic_string<char, std::__1::char_traits<char>, std::__1::allocator<char>>::__init(char const*, unsigned long)"()
  ret void
}
declare void @"std::__1::basic_string<char, std::__1::char_traits<char>, std::__1::allocator<char>>::__init(char const*, unsigned long)"()
'''))
        self.assertEqual(found, ['gui_forms::detail::name via std::string'])

    def test_plain_new_fails_and_class_operators_pass(self) -> None:
        found: list[str] = run(module('src/core/d.cpp', '''
define void @"gui_forms::detail::plain()"() {
  %1 = call ptr @_Znwm(i64 16)
  ret void
}
define void @"gui_forms::detail::owned()"() {
  %1 = call ptr @"gui_forms::LibraryAllocated::operator new(unsigned long)"(i64 16)
  ret void
}
define void @"gui_forms::detail::made()"() {
  call void @"std::__1::unique_ptr<gui_forms::Owned> std::__1::make_unique<gui_forms::Owned>()"()
  ret void
}
define linkonce_odr void @"std::__1::unique_ptr<gui_forms::Owned> std::__1::make_unique<gui_forms::Owned>()"() {
  %1 = call ptr @"gui_forms::LibraryAllocated::operator new(unsigned long)"(i64 16)
  ret void
}
define linkonce_odr ptr @"gui_forms::LibraryAllocated::operator new(unsigned long)"(i64 %0) {
  %2 = call ptr @"gui_forms::detail::library_allocate(unsigned long, unsigned long)"(i64 %0, i64 16)
  ret ptr %2
}
declare ptr @"gui_forms::detail::library_allocate(unsigned long, unsigned long)"(i64, i64)
declare ptr @_Znwm(i64)
'''))
        self.assertEqual(found, ['gui_forms::detail::plain via direct'])

    def test_make_unique_of_a_plain_class_fails(self) -> None:
        found: list[str] = run(module('src/core/e.cpp', '''
define void @"gui_forms::detail::made()"() {
  call void @"std::__1::unique_ptr<gui_forms::Plain> std::__1::make_unique<gui_forms::Plain>()"()
  ret void
}
define linkonce_odr void @"std::__1::unique_ptr<gui_forms::Plain> std::__1::make_unique<gui_forms::Plain>()"() {
  %1 = call ptr @_Znwm(i64 16)
  ret void
}
declare ptr @_Znwm(i64)
'''))
        self.assertEqual(found, ['gui_forms::detail::made via std::make_unique<gui_forms::Plain>'])

    def test_malloc_fails(self) -> None:
        found: list[str] = run(module('stx_vorbis/src/c_adapter.cpp', '''
define void @stb_vorbis_open() {
  %1 = call ptr @malloc(i64 16)
  ret void
}
declare ptr @malloc(i64)
'''))
        self.assertEqual(found, ['stb_vorbis_open via direct'])

    def test_our_runtime_passes(self) -> None:
        found: list[str] = run(module('src/core/f.cpp', '''
define void @"gui_forms::detail::check(unsigned long)"() {
  call void @"std::__1::__throw_length_error(char const*)"()
  ret void
}
define linkonce_odr void @"std::__1::__throw_length_error(char const*)"() {
  %1 = call ptr @__cxa_allocate_exception(i64 16)
  %2 = call ptr @_Znwm(i64 16)
  ret void
}
declare ptr @__cxa_allocate_exception(i64)
declare ptr @_Znwm(i64)
'''), module('/build/_deps/stxlib-src/src/hosted/windows/libc/memory.cpp', '''
define ptr @stxlib_libc_strdup(ptr %0) {
  %2 = call ptr @malloc(i64 16)
  ret ptr %2
}
declare ptr @malloc(i64)
'''))
        self.assertEqual(found, [])

    def test_os_contract_only_where_named(self) -> None:
        found: list[str] = run(module('src/surface/windows/a.cpp', '''
define void @"gui_forms::win::name(void*)"() {
  %1 = call ptr @CoTaskMemAlloc(i64 16)
  ret void
}
define void @"gui_forms::win::other(void*)"() {
  %1 = call ptr @CoTaskMemAlloc(i64 16)
  ret void
}
declare ptr @CoTaskMemAlloc(i64)
'''))
        self.assertEqual(found, ['gui_forms::win::other via direct'])

    def test_a_cycle_of_foreign_nodes_still_reaches(self) -> None:
        found: list[str] = run(module('src/core/g.cpp', '''
define void @"gui_forms::detail::walk()"() {
  call void @"std::__1::__tree<int>::a()"()
  ret void
}
define linkonce_odr void @"std::__1::__tree<int>::a()"() {
  call void @"std::__1::__tree<int>::b()"()
  ret void
}
define linkonce_odr void @"std::__1::__tree<int>::b()"() {
  call void @"std::__1::__tree<int>::a()"()
  %1 = call ptr @_Znwm(i64 16)
  ret void
}
declare ptr @_Znwm(i64)
'''))
        self.assertEqual(found, ['gui_forms::detail::walk via std::__tree<int>'])

    def test_internal_symbols_of_two_modules_stay_apart(self) -> None:
        found: list[str] = run(module('src/core/h.cpp', '''
define internal void @helper() {
  %1 = call ptr @_Znwm(i64 16)
  ret void
}
declare ptr @_Znwm(i64)
'''), module('src/core/i.cpp', '''
define internal void @helper() {
  ret void
}
'''))
        self.assertEqual(found, ['helper via direct'])


class Spelling(unittest.TestCase):

    def test_canonical_types(self) -> None:
        self.assertEqual(rules.canonical_type('std::__1::vector<int, std::__1::allocator<int>>'), 'std::vector<int>')
        self.assertEqual(rules.canonical_type(
            'std::__1::basic_string<char, std::__1::char_traits<char>, std::__1::allocator<char>>'), 'std::string')
        self.assertEqual(rules.canonical_type(
            'std::map<int, float, std::less<int>, std::allocator<std::pair<int const, float>>>'), 'std::map<int, float>')
        self.assertEqual(rules.canonical_type('std::unordered_map<int, int, std::hash<int>, std::equal_to<int>, '
                                              'std::allocator<std::pair<const int, int>>>'), 'std::unordered_map<int, int>')
        self.assertEqual(rules.canonical_type('std::unique_ptr<Foo, std::default_delete<Foo>>'), 'std::unique_ptr<Foo>')
        self.assertEqual(rules.loose_type('std::vector<MenuItem>'),
                         rules.loose_type('std::__1::vector<gui_forms::MenuItem, std::__1::allocator<gui_forms::MenuItem>>'))

    def test_standard_types_in_a_signature(self) -> None:
        found: set[str] = rules.standard_types_in('std::vector<std::string> (const std::map<int, std::string> &)')
        self.assertEqual(found, {'std::vector<std::string>', 'std::string', 'std::map<int, std::string>'})

    def test_names(self) -> None:
        self.assertEqual(rules.qualified_name('void std::__1::vector<int>::push_back(int&&)'),
                         'std::vector<int>::push_back')
        self.assertEqual(rules.qualified_name('gui_forms::Foo::operator()(int) const'), 'gui_forms::Foo::operator()')
        self.assertEqual(rules.qualified_name('bool gui_forms::operator<(gui_forms::A const&, gui_forms::A const&)'),
                         'gui_forms::operator<')
        self.assertEqual(rules.owner_of('std::__1::vector<int>::push_back(int&&)'), 'std::vector<int>')
        self.assertEqual(rules.owner_of('std::__1::to_string(int)'), 'std::to_string')
        self.assertEqual(rules.function_key('gui_forms::Property<int>::set(int)'), 'gui_forms::Property::set')


class Membrane(unittest.TestCase):

    def test_public_declarations_only(self) -> None:
        ast: list[dict] = [{'kind': 'NamespaceDecl', 'name': 'gui_forms', 'loc': {'file': '/x/include/gui_forms/menu.hpp'},
                            'inner': [
            {'kind': 'CXXRecordDecl', 'name': 'Menu', 'tagUsed': 'class', 'inner': [
                {'kind': 'FieldDecl', 'name': 'hidden_', 'type': {'qualType': 'std::map<int, int>'}},
                {'kind': 'AccessSpecDecl', 'access': 'public'},
                {'kind': 'CXXMethodDecl', 'name': 'items',
                 'type': {'qualType': 'std::vector<MenuItem> () const'}},
                {'kind': 'AccessSpecDecl', 'access': 'private'},
                {'kind': 'CXXMethodDecl', 'name': 'rebuild', 'type': {'qualType': 'std::deque<int> ()'}}]},
            {'kind': 'NamespaceDecl', 'name': 'detail', 'inner': [
                {'kind': 'FunctionDecl', 'name': 'secret', 'type': {'qualType': 'std::list<int> ()'}}]},
            {'kind': 'FunctionDecl', 'name': 'make_menu', 'loc': {'file': '/x/src/core/menu.cpp'},
             'type': {'qualType': 'std::set<int> ()'}}]}]
        walker: membrane.Walker = membrane.Walker(re.compile(r'/include/gui_forms/'))
        document: dict
        for document in membrane.documents(''.join(json.dumps(each) for each in ast)):
            walker.walk(document, [], True)
        self.assertEqual(walker.functions, {'gui_forms::Menu::items'})
        self.assertEqual(walker.types, {'std::vector<MenuItem>'})


class Archives(unittest.TestCase):

    @staticmethod
    def member(name: str, body: bytes) -> bytes:
        text: str = f'{name:<16}{0:<12}{0:<6}{0:<6}{644:<8}{len(body):<10}`\n'
        padding: bytes = b'\n' if len(body) % 2 else b''
        return text.encode('ascii') + body + padding

    def test_gnu_and_bsd_members(self) -> None:
        first: bytes = b'BC\xc0\xde one'
        long_name: bytes = b'a_very_long_member_name.o/\n'
        second: bytes = b'BC\xc0\xde two'
        gnu: bytes = (b'!<arch>\n' + self.member('/', b'\0\0\0\0') + self.member('//', long_name) +
                      self.member('short.o/', first) + self.member('/0', second))
        bsd_name: bytes = b'bsd_member.o\0\0\0\0'
        bsd: bytes = b'!<arch>\n' + self.member('#1/16', bsd_name + first)
        with tempfile.TemporaryDirectory() as directory:
            gnu_path: Path = Path(directory) / 'libgnu.a'
            bsd_path: Path = Path(directory) / 'libbsd.a'
            gnu_path.write_bytes(gnu)
            bsd_path.write_bytes(bsd)
            self.assertEqual(ir.archive_members(gnu_path),
                             [('short.o', first), ('a_very_long_member_name.o', second)])
            self.assertEqual(ir.archive_members(bsd_path), [('bsd_member.o', first)])
            self.assertEqual(ir.library_name(gnu_path), 'gnu')


class RuntimeLeg(unittest.TestCase):

    def test_innermost_first_party_frame_decides(self) -> None:
        loaded: rules.Config = config()
        internal: list[str] = [
            'operator new(unsigned long)',
            'std::__1::vector<int, std::__1::allocator<int>>::__push_back_slow_path<int>(int&&)',
            'gui_forms::detail::fill()', 'gui_forms::Window::paint(gui_forms::Painter&)', 'main']
        self.assertEqual(trace_report.judge(loaded, internal), ('gui_forms::detail::fill()', 'std::vector<int>'))
        crossing: list[str] = [
            'operator new(unsigned long)',
            'std::__1::vector<gui_forms::MenuItem>::push_back(gui_forms::MenuItem&&)',
            'gui_forms::Menu::items() const', 'main']
        self.assertIsNone(trace_report.judge(loaded, crossing))
        startup: list[str] = ['operator new(unsigned long)', 'std::__1::ios_base::Init::Init()', 'main']
        self.assertIsNone(trace_report.judge(loaded, startup))
        runtime: list[str] = ['operator new(unsigned long)', '__cxa_allocate_exception', 'gui_forms::detail::fail()']
        self.assertIsNone(trace_report.judge(loaded, runtime))

    def test_trace_file(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            path: Path = Path(directory) / 'trace.txt'
            path.write_text('exe /bin/x\nslide 0x10\nalloc 24 0x20 0x30\ndropped 2\n', encoding='utf-8')
            trace: trace_report.Trace = trace_report.read_trace(path)
        self.assertEqual((trace.program, trace.slide, trace.records, trace.dropped), ('/bin/x', 16, [(24, [32, 48])], 2))


if __name__ == '__main__':
    unittest.main()
