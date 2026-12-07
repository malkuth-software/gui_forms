# Message packs tool

`tools/message_packs.py` moves a program from translation files keyed by its
English text (flat JSON, gettext-style catalogs) to GUI.Forms message packs:
the `<terms>` of the locale XML, keyed by message name
([Locale and languages](locale-and-languages.md)). It also keeps the moved
program honest afterwards. Where a Windows Forms program is moved from
hand-made string tables to `.resx` resources by giving every string a
resource name, this tool gives every message a name at the place the source
declares it, and reports what it cannot name instead of guessing.

It scans source trees, so it runs where the build runs (the M4, CI), not on
a laptop that only edits.

## Commands

| Command | Reads | Writes |
| --- | --- | --- |
| `assign` | sources; the old packs | sources: `tr("Open…")` becomes `tr("open-ellipsis", "Open…")`; a declarations file of the texts that arrive as values |
| `convert` | sources, declarations file, the old JSON packs | `locales-<tag>.xml` per pack; the source pack `locales-<built-in>.xml` |
| `template` | sources, declarations file | the source pack, after messages are added or their text edited |
| `check` | sources, declarations file, form files, the XML packs | nothing; exits 1 on any disagreement |
| `reverse` | sources, declarations file, the XML packs | JSON keyed by text (the round trip) |

Every command takes `--source` (repeatable), `--call` (the functions that
declare a message; `tr` and `tr_format` by default) and `--base` (report
paths are relative to it). `assign`, `convert` and `template` take
`--check`: write nothing, exit 1 when a file would change. Same inputs give
the same bytes.

```sh
python3 tools/message_packs.py assign --source src --packs languages \
    --value-file forms/about.form --declarations-out src/declared_messages.inc --report assign.json
python3 tools/message_packs.py convert --source src --declarations src/declared_messages.inc \
    --packs languages --output languages --built-in en-us --built-in-name "English (built in)" --report convert.json
python3 tools/message_packs.py check --source src --declarations src/declared_messages.inc \
    --value-file forms/about.form --packs languages --built-in en-us
```

## What it reads as a declaration

- `CALL("name", "text" ...)` for each `--call` name: the message's name and
  its built-in text at the call that shows it.
- `Message{"name", "text"}`, with any qualifier (`gf::Message`), named or not.
- `{"name", "text"}` lines in a `--declarations` file: messages whose text
  reaches the program as a value, which the program declares to its catalog
  (`MessageCatalog::declare`) and translates with `text_for`.

Comments and raw strings are masked. Adjacent literals are joined. A literal
whose meaning differs between C++ and Python (`\x` with three or more hex
digits) is left to the compiler and reported.

## Naming

`assign` names a text by its first six words, ASCII, lower case, at most 48
bytes ("Recover unfinished artwork…" is `recover-unfinished-artwork`).
Placeholders become words (`saved-name`). A text without letters or digits
is named by its hash (`text-1a2b3c4d`). Texts that share a name are told
apart by their shape, then numbered:

| Shape | Suffix | Example |
| --- | --- | --- |
| ends in an ellipsis (a command that asks more) | `-ellipsis` | `open-ellipsis` = "Open…" |
| ends in a colon (a label) | `-label` | `size-fragment-label` = "Size: " |
| edge spaces or a leading separator (a sentence piece) | `-fragment` | `color-fragment` = " color " |
| a percent sign, a degree sign | `-percent`, `-degrees` | `opacity-percent` |
| a line break inside | `-lines` | `edit-colors-lines` |
| every word capitalised | `-title` | `edit-colors-title` |

A name the source already declares for a text is kept, so `assign` runs
again without changing anything. Numbered names (`-2`) are listed in the
report; rename them by hand.

## What it will not guess

`convert` leaves an entry out, and lists it, when its English:

- has no declaration (`no_declaration`): the text left the program, or it is
  built at run time and was never a message;
- is declared under two names (`ambiguous_texts`): which name the old
  translation meant is unknown;
- belongs to a name declared with two texts (`conflicting_names`): the
  source contradicts itself.

A translation holding a character XML 1.0 cannot carry (C0 controls) is
listed under `unwritable_translations`.

## What check proves

`check` is the class test for a moved program; run it in the program's test
suite (Plan Paint: `paint-language-catalogs`):

- every declared message is in the source pack with its built-in text, and
  the source pack names nothing undeclared;
- every pack is well formed: `xml:lang` matches the file name, a `name`, a
  known `direction`, no repeated or invalid term names, no unread forms;
- every pack's terms name declared messages with the same placeholders, and
  none is empty;
- no name is declared with two texts, and no value text under two names;
- every value declaration's text still appears in the source or a form file,
  so editing a table's English cannot silently cut it from its translation.

## What a conversion finds

Plan Paint's conversion (22 JSON packs of 1,022 entries each) is the worked
example; the numbers show what to expect from any program that kept its
packs keyed by English.

- **Most messages have a call site, many do not.** 1,142 `tr("…")` calls
  carried 745 distinct texts. Another 237 pack keys reached controls as
  values: tables of names shared with code that does not translate (brush,
  pattern and shape names, spirograph guides), help topic tables, form file
  labels and exception texts. A text-keyed catalog hides this; a name-keyed
  one needs them declared. 389 messages went into the declarations file
  (some texts are both called and passed as values).
- **Names from text collide.** 34 slugs were shared by two or three texts.
  Nearly all differ by shape: the noun and the command that opens a dialog
  ("Print", "Print…"), the word and its label ("Size", "Size: "), the word
  and a sentence piece ("Color", " color "). Four pairs needed numbers: long
  texts whose first six words agree.
- **Sentence pieces are a smell the names expose.** Messages such as
  " · Add: ", " failed. " and " pixels" are translated separately and joined
  at run time, so word order is fixed by the English. The `-fragment` names
  find them; the fix is one message with placeholders ("{count} pixels").
- **Text-keyed packs keep dead entries forever.** 40 entries matched no text
  anywhere in the source: features renamed or removed. Nothing checked
  unused keys, so every pack carried them. They were left out.
- **One English, one meaning, so far.** No text was declared under two
  names, because one translation per English was all a text-keyed pack could
  hold. After the move, a program can split such a text ("Open" the command,
  "Open" the state) by giving each use its own name.
- **Value text drifts.** A value message's English is written twice: in its
  table and in its declaration. `check` refuses a declaration whose text no
  longer appears in the source, which is the failure a text-keyed lookup
  showed only as an untranslated word.
- **XML keeps what JSON kept.** Term text keeps leading, trailing and inner
  white space and line breaks; `&`, `<` and `>` are the only characters
  written as entities in text. Keyed by names instead of the English, the
  largest pack shrank from 169 KB to 151 KB.
