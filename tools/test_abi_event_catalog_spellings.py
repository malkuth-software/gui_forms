"""The ABI event catalog reads both optional vocabularies alike (D15 sweep).

The Optional sweep (tools/refactor/optional_rewrite) spells converted text
fields ``stxlib::Optional<gui_forms::String>``; the C ABI carries them as the
same ``text optional`` field as ``std::optional<std::string>``, so the
generated catalog must not change. These checks pin that, on the real
catalog and on the spelling rule itself.

Run: ``python3 -B -m unittest discover -s tools -p test_abi_event_catalog_spellings.py``.
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

ROOT: Path = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))

import abi_event_catalog  # noqa: E402


class SpellingTests(unittest.TestCase):
    def test_plain_spelling(self) -> None:
        plain = abi_event_catalog.plain_spelling
        self.assertEqual(plain('const stxlib::Optional<gui_forms::String>'), 'stxlib::Optional<String>')
        self.assertEqual(plain('gui_forms::plots::Plot3DHit'), 'plots::Plot3DHit')
        self.assertEqual(plain('std::optional<std::string>'), 'std::optional<std::string>')
        # Only the library's own namespace at a name's start goes.
        self.assertEqual(plain('other::gui_forms::String'), 'other::gui_forms::String')

    def test_both_optional_texts_are_one_field(self) -> None:
        catalog = abi_event_catalog.build()
        spelling: str
        for spelling in ('std::optional<std::string>', 'stxlib::Optional<gui_forms::String>',
                         'stxlib::Optional<String>'):
            self.assertEqual(abi_event_catalog.field_entries(catalog, spelling, 'format', True),
                             ['format: text optional'], spelling)

    def test_cell_style_format_is_listed(self) -> None:
        catalog = abi_event_catalog.build()
        members = dict((name, kind) for kind, name in catalog.structs['DataGridViewCellStyle'].members)
        self.assertIn('format', members)
        self.assertEqual(abi_event_catalog.field_entries(catalog, members['format'], 'cell_style.format', True),
                         ['cell_style.format: text optional'])


if __name__ == '__main__':
    unittest.main()
