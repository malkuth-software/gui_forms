#!/usr/bin/env python3
"""pack_source_tree.py keeps a tree's sources and leaves out what it compiled."""
from __future__ import annotations

from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pack_source_tree  # noqa: E402


class PackSourceTreeTests(unittest.TestCase):
    def test_objects_archives_and_programs_are_left_out(self) -> None:
        with tempfile.TemporaryDirectory() as name:
            root: Path = Path(name)
            tree: Path = root / 'tree'
            (tree / 'gen').mkdir(parents=True)
            (tree / 'stx-package-build').mkdir()
            kept: dict[str, bytes] = {'compile_commands.json': b'[]', '.ninja_deps': b'# ninjadeps\n',
                                      'gen/form.hpp': b'#pragma once\n', 'build.ninja': b'rule cc\n',
                                      'gen/module.pcm': b'CPCH'}
            dropped: dict[str, bytes] = {'a.o': b'x', 'libgui.a': b'!<arch>\n', 'libz.so.1': b'x',
                                         'gui_forms_tests': b'\x7fELF\x02\x01', 'tool': b'\xcf\xfa\xed\xfe',
                                         'program.exe': b'MZ', 'stx-package-build/x.cpp': b'int x;'}
            relative: str
            data: bytes
            for relative, data in {**kept, **dropped}.items():
                (tree / relative).write_bytes(data)
            found: list[Path] = pack_source_tree.members([tree], [tree / 'stx-package-build'])
            self.assertEqual(sorted(path.relative_to(tree).as_posix() for path in found), sorted(kept))


if __name__ == '__main__':
    unittest.main()
