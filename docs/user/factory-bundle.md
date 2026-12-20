# GUI.Forms factory bundle

The factory bundle is the set of typefaces compiled into every GUI.Forms program: 39
faces in 6,072,618 bytes (5.79 MiB) of packed data. It covers the interface, documents,
code, the scripts a user reaches by switching language, and monochrome emoji. Stock
controls, menus, dialogs and tooltips draw only these faces, through
`FontContext::factory_bundle`; no host font reaches them. Windows Forms takes its default
font from the system (`Control.DefaultFont`, Segoe UI 9 pt in .NET) and draws any
installed family by name, so a form's metrics depend on the machine. A GUI.Forms form has
the same faces, and so the same line widths, on every host. How the faces are grouped,
compressed and decoded is on [GUI.Forms font pack](font-pack.md); a program's own faces
are [Application font families](app-fonts.md).

The figure sets the same text and digits in each principal family, one family a line.

![The same text and digits in the eight principal families, from Portsmouth Rapids through Tinos. The outlines come directly from the bundled fonts.](diagrams/gf-type.svg)

## Families and uses

`FontSpec::family` and a theme's `font-family` name a family from the registry
({src}`include/gui_forms/typography/font_families/font_families.hpp`). Three families are
the faces of the three font roles; the others have faces of their own.

| Family | Role or use | Faces the family draws | Compatibility |
|---|---|---|---|
| Portsmouth Rapids | `FontRole::control`: titles, buttons, labels, menus | regular, bold | GUI.Forms' own interface face |
| Carlito | `FontRole::content`: editable text, lists, fields | regular, bold, italic, bold italic | metric-compatible with Calibri |
| Cousine | `FontRole::monospace` | regular, bold, italic, bold italic | metric-compatible with Courier New |
| Selawik | the family GUI.Theme names for buttons and group boxes | regular, semibold, bold; no italic | nearest to Segoe UI |
| Selawik Semibold | the substitution table's family for Segoe UI Semibold | Selawik's semibold as regular, its bold as bold | |
| Arimo | sans-serif documents | four styles | metric-compatible with Arial |
| Tinos | serif documents; the `serif` generic | four styles | metric-compatible with Times New Roman |
| Portsmouth Mono | code and instruments | one face for every weight and slant | the substitution table's nearest face to Consolas |

Faces are never synthesized: an italic request to Selawik or Portsmouth Rapids draws the
upright face. Metric compatibility keeps a line's length when a document moves between
machines; pagination also depends on shaping, fallback and the program's layout rules.
The pack also carries Portsmouth Rapids light, italic and bold italic and the five
Portsmouth faces (regular, light, italic, bold, bold italic), which no registry family
names.

## What is in it

| Typeface | Faces in the pack | License | Characters |
|---|---|---|---|
| Portsmouth Rapids | regular, light, italic, bold, bold italic | MIT | 349 |
| Portsmouth | regular, light, italic, bold, bold italic | MIT | 349 |
| Portsmouth Mono | regular (fixed pitch) | MIT | 349 |
| Carlito | four styles | SIL OFL 1.1 | 2,117 |
| Cousine | four styles | SIL OFL 1.1 | 2,282 |
| Selawik | regular, semibold, bold | SIL OFL 1.1 | 348 |
| Arimo | four styles | SIL OFL 1.1 | 3,010 |
| Tinos | four styles | SIL OFL 1.1 | 3,011 |

"Characters" counts the Unicode characters the regular face maps to a glyph. The
Portsmouth typefaces are GUI.Forms' own, under MIT
({src}`assets/fonts/LICENSE-PortsmouthRapids.txt`). The other families are unmodified
upstream files under the SIL Open Font License 1.1, each with its license beside it
(`assets/fonts/OFL-*.txt`, such as {src}`assets/fonts/OFL-Carlito.txt`).

| Typeface | Coverage |
|---|---|
| Portsmouth, Portsmouth Rapids, Portsmouth Mono | Basic Latin, Latin-1 and Latin Extended-A (Western and Central European languages), 12 characters of Latin Extended-B, and the arrows the controls draw |
| Carlito, Arimo, Tinos, Cousine | the blocks above, Latin Extended-B and Latin Extended Additional (Vietnamese among others), Greek (127 to 135 characters) and Cyrillic (254 to 256); Arimo, Tinos and Cousine also the Hebrew block (87) |
| Selawik | Basic Latin, Latin-1 and most of Latin Extended-A |

## Fallback faces

Nine Noto faces draw what the text faces lack. Fallback is chosen per grapheme cluster,
so a Japanese word in a Latin label takes the CJK face for that word only. A Han
character both CJK faces hold draws in its Japanese form, unless the text's language
(`FontSpec::language`) is Korean, which takes it from the Korean face. The coverage
tables are generated from the faces
({src}`src/core/resources/fonts/bundled_font_coverage.inc`).

| Face | Scripts | Characters |
|---|---|---|
| Noto Sans CJK JP (subset) | Hiragana, Katakana and the JIS X 0208 kanji (6,356 unified ideographs), Japanese forms | 7,025 |
| Noto Sans CJK KR (subset) | Hangul (11,172 syllables) and the jamo, the KS X 1001 hanja (4,620), Korean forms | 17,421 |
| Noto Sans CJK SC (minimal) | the common simplified hanzi the two faces above lack | 1,346 |
| Noto Sans Arabic (minimal) | Arabic: basic letters, digits and punctuation, drawn without contextual shaping | 85 |
| Noto Sans Devanagari (minimal) | Devanagari (Hindi, Marathi, Nepali): basic letters, digits and punctuation | 132 |
| Noto Sans Bengali (minimal) | Bengali: basic letters, digits and punctuation | 102 |
| Noto Sans Gurmukhi (minimal) | Gurmukhi (Punjabi): basic letters, digits and punctuation | 86 |
| Noto Sans Hebrew | Hebrew | 145 |
| Noto Emoji | monochrome emoji and symbols | 887 |

The regular and fallback faces together map 25,206 distinct characters. A build
configured with `GUI_FORMS_INSTALL_FALLBACK_FONTS=OFF` leaves the fallback faces out
([Fallback fonts](../building/index.md#fallback-fonts)). The bundle has no color emoji.

## Guarantees

| Guarantee | What enforces it |
|---|---|
| Every face is the reviewed file | Each face is pinned by SHA-256 in {src}`assets/fonts/bundled-fonts.sha256`, the list the pack is built from; a development build that reads faces from a directory refuses one that does not match |
| The pack holds those files, byte for byte | The packer loads its output and compares every face before it writes the pack; `gui_forms_font_pack_round_trip` checks the built pack again; at run time each face is checked against its stored CRC-32C |
| Stock controls never lose their text | A factory-bundle face is never quarantined; quarantine applies only to [application fonts](app-fonts.md) |
| The same pixels on every host | One shaper, one rasterizer and one blending rule on macOS, Windows and Linux ([GUI.Forms text engine](text-engine.md)); `gui_forms_text_identity_raster_tests` in gui_forms_tests compares a fixed corpus with checked-in hashes on every CI platform |
| Host fonts never draw a stock control | Stock controls do not enumerate or load system fonts |
| Application fonts stay out of stock controls | A family a program loads draws only in composites and sub-surfaces; elsewhere it is dropped and counted (`app_font_statistics().refused_uses`) |

## Using it in composites and content

A composite's look names a registry family in `font-family`, or a role (`control`,
`content`, `monospace`), as a theme does ([Theme properties](theme-properties.md#fonts)).
In code, `FontSpec::family` takes a family's fixed number, such as
`carlito_font_family`. Controls in a sub-surface draw the factory bundle unless the
program gives them a font of its own. Text in these faces matches the stock controls
around it and adds no bytes to the program. The SDK installs the license files in
`share/GUIForms/fonts/` ([Install](install)); a program that ships GUI.Forms ships them
with it.

```cpp
gui_forms::FontSpec heading{};
heading.role = gui_forms::FontRole::content;  // draws what Tinos lacks
heading.size = 18.0;
heading.weight = 700;
heading.family = gui_forms::tinos_font_family;
```

## See also

- [GUI.Forms font pack](font-pack.md)
- [GUI.Forms text engine](text-engine.md)
- [Application font families](app-fonts.md)
