#!/usr/bin/env python3
"""Tests of the plan's swap script (membrane/swap_internal_containers.py):
internal spellings move to the Library forms, public definition heads and
marked edges keep std, and a header changes only its private members.

    python3 -B -m unittest discover -s tools -p test_swap_internal_containers.py
"""
from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from membrane import swap_internal_containers as swap  # noqa: E402

SOURCE: str = '''#include "gui_forms/menu.hpp"
namespace gui_forms {
std::vector<MenuItem> Menu::items(const std::string& filter) const {
    std::vector<int> picked;
    std::map<int, std::string> names;
    // membrane: Menu::items returns it
    std::vector<MenuItem> result;
    const std::string label = std::to_string(4);
    std::string_view view;
    return result;
}
}'''

HEADER: str = '''#pragma once
#include <vector>
namespace gui_forms {
class Menu {
public:
    std::vector<MenuItem> items(const std::string& filter) const;
private:
    std::vector<int> cache_;
    std::string title_{};
};
}'''


class Swap(unittest.TestCase):

    def swapped(self, name: str, text: str, internal: bool) -> list[str]:
        with tempfile.TemporaryDirectory() as directory:
            path: Path = Path(directory) / name
            path.write_text(text, encoding='utf-8')
            swap.swap_file(path, internal, {'gui_forms::Menu::items'}, False)
            lines: list[str] = path.read_text(encoding='utf-8').split('\n')
        return lines

    def test_internal_source(self) -> None:
        lines: list[str] = self.swapped('menu.cpp', SOURCE, True)
        self.assertEqual(lines[1], swap.CONTAINERS)
        self.assertEqual(lines[3], 'std::vector<MenuItem> Menu::items(const std::string& filter) const {')
        self.assertEqual(lines[4], '    LibraryVector<int> picked;')
        self.assertEqual(lines[5], '    LibraryMap<int, LibraryString> names;')
        self.assertEqual(lines[7], '    std::vector<MenuItem> result;')
        self.assertEqual(lines[8], '    const LibraryString label = detail::library_to_string(4);')
        self.assertEqual(lines[9], '    std::string_view view;')

    def test_public_header_members_only(self) -> None:
        lines: list[str] = self.swapped('menu.hpp', HEADER, False)
        self.assertIn('    std::vector<MenuItem> items(const std::string& filter) const;', lines)
        self.assertIn('    LibraryVector<int> cache_;', lines)
        self.assertIn('    LibraryString title_{};', lines)
        self.assertIn(swap.CONTAINERS, lines)


if __name__ == '__main__':
    unittest.main()
