#!/usr/bin/env python3
"""Tests for check_iteration_appends.py (the iteration-append gate, audit H1's
class): a loop over a member list whose body reaches, through the class's
own methods, a change to that list."""

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_iteration_appends  # noqa: E402


def findings(text):
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "x.cpp"
        path.write_text(text, encoding="utf-8")
        return [(method, member) for _, method, member, _ in check_iteration_appends.scan([path])]


H1 = """
void Root::mark(int slot) { pending_.push_back(slot); }
void Root::damage_readers() { for (int reader : readers_) mark(reader); }
void Root::add_damage(int area) { if (area > 0) damage_readers(); }
void Root::settle() {
    for (const int pending : pending_) {
        add_damage(pending);
    }
    pending_.clear();
}
"""


class Loops(unittest.TestCase):
    def test_reentrant_append_is_found(self):
        self.assertEqual(findings(H1), [("Root::settle", "pending_")])

    def test_direct_change_is_found(self):
        text = "void A::f() { for (auto it = items_.begin(); it != items_.end(); ++it) items_.erase(it); }\n"
        self.assertEqual(findings(text), [("A::f", "items_")])

    def test_walk_by_position_passes(self):
        text = H1.replace("for (const int pending : pending_) {\n        add_damage(pending);",
                          "for (std::size_t i = 0; i < pending_.size(); ++i) {\n"
                          "        const int pending = pending_[i];\n        add_damage(pending);")
        self.assertEqual(findings(text), [])

    def test_other_class_and_const_methods_pass(self):
        text = ("void B::mark(int slot) { pending_.push_back(slot); }\n"
                "int A::count() const { int n = 0; for (int p : pending_) n += p; return n; }\n"
                "void A::settle() { for (int p : pending_) { other_.mark(p); } }\n")
        self.assertEqual(findings(text), [])


class Tree(unittest.TestCase):
    def test_the_tree_passes(self):
        root = Path(__file__).resolve().parent.parent
        files = sorted((root / "src").rglob("*.cpp"))
        known = check_iteration_appends.read_baseline(root / "manifests" / "iteration_append_baseline.txt")
        fresh = [f for f in check_iteration_appends.scan(files)
                 if (str(Path(f[0]).relative_to(root)), f[1], f[2]) not in known]
        self.assertEqual(fresh, [])


if __name__ == "__main__":
    unittest.main()
