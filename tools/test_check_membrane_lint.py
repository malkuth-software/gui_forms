#!/usr/bin/env python3
"""Class tests of the source lint (check_membrane_lint.py): an internal
allocation spelled off STXlib's allocator is flagged in sources and in
private members of public headers; the Library forms, a marked membrane
edge, comments and public declarations are not.

    python3 -B -m unittest discover -s tools -p test_check_membrane_lint.py
"""
from __future__ import annotations

import re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_membrane_lint as lint  # noqa: E402

SOURCE: str = '''#include <vector>
// std::vector<int> in a comment is fine
namespace gui_forms {
void fill() {
    std::vector<int> values;
    LibraryVector<int> kept;
    std::vector<int, LibraryAllocator<int>> spelled;
    std::string name = "std::string in a literal";
    std::string_view view;
    // membrane: gui_forms::Menu::text
    std::string crossing;
    int* raw = new int(4);
    Holder* placed = new (block) Holder();
    void* block = malloc(8);
    auto text = std::to_string(4);
}
}
'''

HEADER: str = '''#pragma once
namespace gui_forms {
class Menu {
public:
    std::vector<MenuItem> items() const;
    std::string title;
private:
    std::vector<int> cache_;
    LibraryVector<int> kept_;
    std::map<int, int> index_{};
};
}
'''


class Lint(unittest.TestCase):

    def flagged(self, relative: str, text: str) -> list[int]:
        with tempfile.TemporaryDirectory() as directory:
            path: Path = Path(directory) / relative
            path.parent.mkdir(parents=True)
            path.write_text(text, encoding='utf-8')
            lines: list[int] = [int(re.search(r':(\d+): ', line).group(1)) for line in lint.findings_in(path)]
        return lines

    def test_sources(self) -> None:
        self.assertEqual(self.flagged('src/core/fill.cpp', SOURCE), [5, 8, 12, 14, 15])

    def test_private_members_of_public_headers(self) -> None:
        self.assertEqual(self.flagged('include/gui_forms/menu.hpp', HEADER), [8, 10])


if __name__ == '__main__':
    unittest.main()
