"""Unit tests for message_packs.py: naming messages in the source, and moving text-keyed packs to the locale XML.

The classes hunted: a conversion never guesses (a key without one declared
name is reported and left out); JSON -> XML -> JSON gives back every mapped
entry exactly; every run is repeatable; and the check refuses every way a pack
and the source can disagree.
"""
from __future__ import annotations

import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import message_packs  # noqa: E402

SOURCE = '''#include "localization.hpp"
// tr("Commented") is not a message.
void build() {
    label(tr("Open…"));
    label(tr("Open"));
    label(tr("Saved {name}"));
    label(tr("Two "
             "lines\\n"));
    label(tr("  color "));
    label(tr("·"));
    const char* raw = R"(tr("Raw"))";
    for (const char* name : names) label(tr_value(name));
}
const char* names[] = {"Round", "Square"};
'''

PACK = {
    '@language': 'fr-fr',
    '@name': 'Français',
    '@direction': 'ltr',
    'Open…': 'Ouvrir…',
    'Open': 'Ouvrir',
    'Saved {name}': '{name} enregistré',
    'Two lines\n': 'Deux lignes\n',
    '  color ': '  couleur ',
    '·': '·',
    'Round': 'Rond',
    'Square': 'Carré & <net>',
    'Stale': 'Périmé',
}


def run(*argv: str) -> int:
    with contextlib.redirect_stdout(io.StringIO()):
        return message_packs.main(list(argv))


class MessagePacksTests(unittest.TestCase):
    def setUp(self) -> None:
        self.folder = tempfile.TemporaryDirectory()
        self.root = Path(self.folder.name)
        (self.root / 'src').mkdir()
        (self.root / 'packs').mkdir()
        (self.root / 'src' / 'build.cpp').write_text(SOURCE, encoding='utf-8')
        (self.root / 'packs' / 'fr-fr.json').write_text(json.dumps(PACK, ensure_ascii=False), encoding='utf-8')
        self.declarations = self.root / 'src' / 'declared.inc'

    def tearDown(self) -> None:
        self.folder.cleanup()

    def path(self, name: str) -> str:
        return str(self.root / name)

    def assign(self, *extra: str) -> int:
        return run('assign', '--source', self.path('src'), '--packs', self.path('packs'),
                   '--declarations-out', str(self.declarations), '--base', self.path('.'), *extra)

    def sources(self) -> list[str]:
        return ['--source', self.path('src'), '--declarations', str(self.declarations), '--base', self.path('.')]

    def convert(self, *extra: str) -> int:
        return run('convert', *self.sources(), '--packs', self.path('packs'), '--output', self.path('out'),
                   '--built-in', 'en-us', '--built-in-name', 'English', *extra)

    def test_assign_names_every_call_and_value_once(self) -> None:
        self.assertEqual(self.assign(), 0)
        source = (self.root / 'src' / 'build.cpp').read_text(encoding='utf-8')
        self.assertIn('tr("open", "Open")', source)
        self.assertIn('tr("open-ellipsis", "Open…")', source)
        self.assertIn('tr("saved-name", "Saved {name}")', source)
        self.assertIn('tr("two-lines", "Two "', source)
        self.assertIn('tr("color", "  color ")', source)
        self.assertIn('// tr("Commented")', source, 'comments are left alone')
        self.assertIn('R"(tr("Raw"))"', source, 'raw strings are left alone')
        self.assertIn('tr_value(name)', source)
        self.assertRegex(source, r'tr\("text-[0-9a-f]{8}", "·"\)', 'a text without words is named by its hash')
        declared = self.declarations.read_text(encoding='utf-8')
        self.assertEqual(declared, '{"round", "Round"},\n{"square", "Square"},\n',
                         'only pack keys that reach the program as values are declared as values')

    def test_assign_is_repeatable(self) -> None:
        self.assertEqual(self.assign(), 0)
        first = (self.root / 'src' / 'build.cpp').read_text(encoding='utf-8')
        self.assertEqual(self.assign('--check'), 0, 'a second run changes nothing')
        self.assertEqual(self.assign(), 0)
        self.assertEqual((self.root / 'src' / 'build.cpp').read_text(encoding='utf-8'), first)

    def test_convert_never_guesses_and_round_trips(self) -> None:
        self.assertEqual(self.assign(), 0)
        report_path = self.root / 'report.json'
        self.assertEqual(self.convert('--report', str(report_path)), 0)
        report = json.loads(report_path.read_text(encoding='utf-8'))
        self.assertEqual(report['no_declaration'], ['Stale'])
        self.assertEqual(report['ambiguous_texts'], {})
        xml = (self.root / 'out' / 'locales-fr-fr.xml').read_text(encoding='utf-8')
        self.assertIn('<term name="square">Carré &amp; &lt;net&gt;</term>', xml)
        self.assertIn('<term name="color">  couleur </term>', xml)
        self.assertTrue((self.root / 'out' / 'locales-en-us.xml').exists(), 'the source pack is written')
        self.assertEqual(self.convert('--check'), 0, 'a second conversion writes the same bytes')
        self.assertEqual(run('reverse', *self.sources(), '--packs', self.path('out'), '--output', self.path('back'),
                             '--built-in', 'en-us'), 0)
        back = json.loads((self.root / 'back' / 'fr-fr.json').read_text(encoding='utf-8'))
        expected = {key: value for key, value in PACK.items() if key != 'Stale'}
        self.assertEqual(back, expected, 'every mapped entry comes back exactly')

    def test_a_text_under_two_names_is_reported_not_guessed(self) -> None:
        self.assertEqual(self.assign(), 0)
        (self.root / 'src' / 'more.cpp').write_text('const gf::Message shape{"shape-round", "Round"};\n',
                                                    encoding='utf-8')
        report_path = self.root / 'report.json'
        self.assertEqual(self.convert('--report', str(report_path)), 0)
        report = json.loads(report_path.read_text(encoding='utf-8'))
        self.assertEqual(report['ambiguous_texts'], {'Round': ['round', 'shape-round']})
        xml = (self.root / 'out' / 'locales-fr-fr.xml').read_text(encoding='utf-8')
        self.assertNotIn('Rond', xml)

    def test_check_refuses_every_disagreement(self) -> None:
        self.assertEqual(self.assign(), 0)
        self.assertEqual(self.convert(), 0)

        def check() -> int:
            return run('check', *self.sources(), '--packs', self.path('out'), '--built-in', 'en-us')

        self.assertEqual(check(), 0)
        source_pack = self.root / 'out' / 'locales-en-us.xml'
        translation = self.root / 'out' / 'locales-fr-fr.xml'
        original_source = source_pack.read_text(encoding='utf-8')
        original_translation = translation.read_text(encoding='utf-8')
        breaks = [
            (source_pack, original_source.replace('    <term name="open">Open</term>\n', ''), 'a declared message missing'),
            (source_pack, original_source.replace('>Open</term>', '>Open it</term>'), 'another text in the source pack'),
            (translation, original_translation.replace('{name} enregistré', '{nom} enregistré'), 'placeholders'),
            (translation, original_translation.replace('<terms>\n', '<terms>\n    <term name="gone">x</term>\n'),
             'a name declared nowhere'),
            (translation, original_translation.replace('<terms>\n', '<terms>\n    <term name="open">x</term>\n'),
             'a repeated term'),
            (translation, original_translation.replace('xml:lang="fr-fr"', 'xml:lang="de-de"'), 'the wrong language'),
        ]
        for path, text, what in breaks:
            with self.subTest(what):
                path.write_text(text, encoding='utf-8')
                self.assertEqual(check(), 1, what)
                source_pack.write_text(original_source, encoding='utf-8')
                translation.write_text(original_translation, encoding='utf-8')
        (self.root / 'src' / 'more.cpp').write_text('tr("open", "Open again");\n', encoding='utf-8')
        self.assertEqual(check(), 1, 'one name declared with two texts')
        (self.root / 'src' / 'more.cpp').unlink()
        self.assertEqual(check(), 0)
        build = self.root / 'src' / 'build.cpp'
        build.write_text(build.read_text(encoding='utf-8').replace('"Square"', '"Squared"'), encoding='utf-8')
        self.assertEqual(check(), 1, 'a value declaration whose text left the source')

    def test_template_follows_the_source(self) -> None:
        self.assertEqual(self.assign(), 0)
        self.assertEqual(self.convert(), 0)

        def template(*extra: str) -> int:
            return run('template', *self.sources(), '--packs', self.path('out'), '--built-in', 'en-us',
                       '--built-in-name', 'English', *extra)

        self.assertEqual(template('--check'), 0, 'the conversion wrote the same source pack')
        build = self.root / 'src' / 'build.cpp'
        build.write_text(build.read_text(encoding='utf-8') + 'void more() { label(tr("new-one", "New one")); }\n',
                         encoding='utf-8')
        self.assertEqual(template('--check'), 1)
        self.assertEqual(template(), 0)
        self.assertIn('<term name="new-one">New one</term>',
                      (self.root / 'out' / 'locales-en-us.xml').read_text(encoding='utf-8'))

    def test_slugs(self) -> None:
        self.assertEqual(message_packs.slug('Save as…'), 'save-as')
        self.assertEqual(message_packs.slug('{count} of {total_files}'), 'count-of-total-files')
        self.assertEqual(message_packs.slug('Café crème, please now or never ever'), 'cafe-creme-please-now-or-never')
        self.assertEqual(message_packs.slug('···'), '')
        self.assertTrue(message_packs.valid_name('zoom-200'))
        self.assertFalse(message_packs.valid_name('Zoom_200'))


if __name__ == '__main__':
    unittest.main()
