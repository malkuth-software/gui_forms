#!/usr/bin/env python3
"""Class tests of the source lint (check_membrane_lint.py): an internal
allocation spelled off STXlib's allocator is flagged in sources and in
private members of public headers, and so is a public getter that lends a
member by const std::string& or const std::vector<T>&; the Library forms,
a view getter, a deleted rvalue overload, a marked membrane edge, comments
and public declarations are not.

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
    [[nodiscard]] const std::string& name() const& noexcept { return name_; }
    const std::string& name() const&& = delete;
    [[nodiscard]] std::string_view label() const& noexcept { return label_; }
    [[nodiscard]] const std::vector<int>& row(std::size_t index) const;
    [[nodiscard]] std::span<const int> rows() const& noexcept { return kept_; }
private:
    std::vector<int> cache_;
    LibraryVector<int> kept_;
    std::map<int, int> index_{};
    // membrane: the elements are what rows() lends
    LibraryVector<std::string> names_;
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
        self.assertEqual(self.flagged('include/gui_forms/menu.hpp', HEADER), [7, 10, 13, 15])


if __name__ == '__main__':
    unittest.main()
