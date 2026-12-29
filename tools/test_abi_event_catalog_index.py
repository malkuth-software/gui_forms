"""The ABI event catalog's definition index finds what the full search found.

resolve reads, for a type it meets, only the headers definition_index lists
for the type's last name, in the headers' order. These checks pin that the
index lists every header struct_body, enum_body or class_accessors would
match (exported, final and one-line structs, enumerations, accessor payload
classes), keeps the first defining header first, and that the real catalog
resolves every struct, accessor payload and enumeration from the header a
search of all headers names.

Run: ``python3 -B -m unittest discover -s tools -p test_abi_event_catalog_index.py``.
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

ROOT: Path = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))

import abi_event_catalog  # noqa: E402

HEADERS: dict[str, str] = {
    'a/first.hpp': '\n'.join([
        'namespace gui_forms {',
        'struct GUI_FORMS_API Exported final {',
        '    int value{};',
        '};',
        'struct OneLine { bool cancel{}; };',
        'enum class Choice : std::uint8_t { one, two };',
        'class GUI_FORMS_API Accessor final {',
        'public:',
        '    [[nodiscard]] int count() const noexcept { return count_; }',
        '',
        'private:',
        '    int count_{};',
        '};',
        '}',
    ]),
    'b/second.hpp': '\n'.join([
        'namespace gui_forms {',
        'struct OneLine { int other{}; };',
        '// struct Commented { int no{}; };',
        '    struct Indented { int no{}; };',
        '}',
    ]),
}


def first_by_search(headers: dict[str, str], name: str) -> str | None:
    """The header resolve's former loop chose: the first whose text holds a
    struct, an enumeration or an accessor payload class of that name, the
    three searches resolve makes of each header in turn."""
    header: str
    text: str
    for header, text in headers.items():
        # Either search needs the name's text; a header without it is skipped
        # (a substring test, so the real catalog's check stays fast).
        if name not in text:
            continue
        if abi_event_catalog.struct_body(text, name) is not None:
            return header
        if abi_event_catalog.enum_body(text, name) is not None:
            return header
        if abi_event_catalog.class_accessors(text, name) is not None:
            return header
    return None


class DefinitionIndexTests(unittest.TestCase):
    def test_index_lists_each_definition_in_header_order(self) -> None:
        index: dict[str, list[str]] = abi_event_catalog.definition_index(HEADERS)
        self.assertEqual(index['Exported'], ['a/first.hpp'])
        self.assertEqual(index['OneLine'], ['a/first.hpp', 'b/second.hpp'])
        self.assertEqual(index['Choice'], ['a/first.hpp'])
        self.assertEqual(index['Accessor'], ['a/first.hpp'])
        # Neither search matches a commented or an indented definition.
        self.assertNotIn('Commented', index)
        self.assertNotIn('Indented', index)

    def test_index_agrees_with_the_full_search(self) -> None:
        index: dict[str, list[str]] = abi_event_catalog.definition_index(HEADERS)
        name: str
        for name in ('Exported', 'OneLine', 'Choice', 'Accessor', 'Commented', 'Indented', 'Absent'):
            listed: list[str] = index.get(name, [])
            expected: str | None = first_by_search(HEADERS, name)
            self.assertEqual(listed[0] if listed else None, expected, name)

    def test_resolve_reads_the_first_defining_header(self) -> None:
        catalog: abi_event_catalog.Catalog = abi_event_catalog.Catalog()
        catalog.definitions = abi_event_catalog.definition_index(HEADERS)
        abi_event_catalog.resolve(catalog, HEADERS, 'OneLine', True, 'test.one_line')
        abi_event_catalog.resolve(catalog, HEADERS, 'Choice', False, 'test.choice')
        self.assertEqual(catalog.structs['OneLine'].header, 'a/first.hpp')
        self.assertEqual(catalog.structs['OneLine'].members, [('bool', 'cancel')])
        self.assertEqual(catalog.enums['Choice'].choices, ['one', 'two'])
        abi_event_catalog.resolve(catalog, HEADERS, 'Accessor', False, 'test.accessor')
        self.assertEqual(catalog.structs['Accessor'].header, 'a/first.hpp')
        self.assertEqual(catalog.structs['Accessor'].members, [('int', 'count')])
        self.assertTrue(catalog.structs['Accessor'].accessors)

    def test_real_catalog_matches_the_full_search(self) -> None:
        catalog: abi_event_catalog.Catalog = abi_event_catalog.build()
        headers: dict[str, str] = abi_event_catalog.read_headers()
        spelling: str
        for spelling, item in list(catalog.structs.items()) + list(catalog.enums.items()):
            bare: str = spelling.split('::')[-1]
            self.assertEqual(item.header, first_by_search(headers, bare), spelling)


if __name__ == '__main__':
    unittest.main()
