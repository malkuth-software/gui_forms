# GUI.Forms factory bundle

The factory bundle is the set of fonts GUI.Forms ships inside every
program: eight families in 30 faces and nine fallback faces, checked before they ship and compiled
into the library. Stock controls, themes and GUI.Forms' own interface (the
window manager, dialogs, menus, tooltips, help) draw only these faces
(`FontContext::factory_bundle`). Your composites and sub-surfaces may load
fonts of their own ([Application font families](app-fonts)), and they may
also use the factory bundle, with the benefits below.

## What is in it

| Family | Faces | License | Characters |
|---|---|---|---|
| Portsmouth Rapids | regular, light, italic, bold, bold italic | MIT | 349 |
| Portsmouth | regular, light, italic, bold, bold italic | MIT | 349 |
| Portsmouth Mono | regular (fixed pitch) | MIT | 349 |
| Carlito | four styles; metric-compatible with Calibri | SIL OFL 1.1 | 2,117 |
| Cousine | four styles; metric-compatible with Courier New | SIL OFL 1.1 | 2,282 |
| Selawik | regular, semibold, bold; nearest to Segoe UI | SIL OFL 1.1 | 348 |
| Arimo | four styles; metric-compatible with Arial | SIL OFL 1.1 | 3,010 |
| Tinos | four styles; metric-compatible with Times New Roman | SIL OFL 1.1 | 3,011 |

Portsmouth Rapids is the interface face: titles, buttons, labels and menus
(`FontRole::control`). Carlito is the content face (editable text, lists,
fields) and Cousine the monospace face. Portsmouth, Portsmouth Rapids and
Portsmouth Mono are GUI.Forms' own typeface, licensed under MIT
({src}`assets/fonts/LICENSE-PortsmouthRapids.txt`); the other families are
unmodified upstream files under the SIL Open Font License 1.1, each with its
license beside it (`assets/fonts/OFL-*.txt`, such as
{src}`assets/fonts/OFL-Carlito.txt`). The "Characters" column counts
the Unicode characters the family's regular face maps to a glyph.

What the text faces cover:

- **Portsmouth** (all three families): Basic Latin, Latin-1 and Latin
  Extended-A, so Western and Central European languages, plus 12 characters
  of Latin Extended-B and the arrows the controls draw.
- **Carlito, Arimo, Tinos, Cousine**: the Latin blocks above, Latin
  Extended-B and Latin Extended Additional (Vietnamese among others), Greek
  (127 to 135 characters) and Cyrillic (254 to 256). Arimo, Tinos and
  Cousine also cover the Hebrew block (87).
- **Selawik**: Basic Latin, Latin-1 and most of Latin Extended-A.

### Fallback faces

Nine Noto faces draw what the text faces lack. Fallback is chosen per
grapheme cluster, so a Japanese word in a Latin label takes the CJK face for
that word only; a Han character both CJK faces hold draws in its Japanese
form. Their coverage is generated from the faces themselves
({src}`src/core/resources/fonts/bundled_font_coverage.inc`).

| Face | Scripts | Characters |
|---|---|---|
| Noto Sans CJK JP (subset) | Hiragana, Katakana and the JIS X 0208 kanji (6,356 unified ideographs), Japanese forms | 7,025 |
| Noto Sans CJK KR (subset) | Hangul (11,172 syllables) and the jamo, the KS X 1001 hanja (4,620), Korean forms | 17,421 |
| Noto Sans CJK SC (minimal) | The common simplified hanzi the two faces above lack | 1,346 |
| Noto Sans Arabic (minimal) | Arabic: basic letters, digits and punctuation, drawn without contextual shaping | 85 |
| Noto Sans Devanagari (minimal) | Devanagari (Hindi, Marathi, Nepali): basic letters, digits and punctuation | 132 |
| Noto Sans Bengali (minimal) | Bengali: basic letters, digits and punctuation | 102 |
| Noto Sans Gurmukhi (minimal) | Gurmukhi (Punjabi): basic letters, digits and punctuation | 86 |
| Noto Sans Hebrew | Hebrew | 145 |
| Noto Emoji | Monochrome emoji and symbols | 887 |

Together the regular faces and the fallback faces map 25,206 distinct
characters. The fallback faces are optional: a build configured with
`GUI_FORMS_INSTALL_FALLBACK_FONTS=OFF` leaves them out
([Fallback fonts](../building/index.md#fallback-fonts)). Color emoji are not
included.

## What it guarantees

- **Checked before it ships.** Every face is pinned by SHA-256 in
  {src}`assets/fonts/bundled-fonts.sha256`, the list the pack is built from, and
  a development build that reads faces from a directory refuses one that
  does not match. The packer loads its own output and compares every face
  with its file before it writes the pack, and
  `gui_forms_font_pack_round_trip` checks the built pack again. At run time
  each face is checked against the CRC-32C the pack stores for it.
- **Never quarantined.** Quarantine is for application fonts that fail to
  open, shape or rasterize. A factory-bundle face cannot be quarantined, so
  stock controls never lose their text partway through a session.
- **The same pixels on every host.** One shaper, one rasterizer and one
  blending rule draw the same faces on macOS, Windows and Linux
  ([Text engine](text-engine)). `gui_forms_text_identity_raster_tests`
  (in gui_forms_tests) compares a fixed corpus against checked-in hashes on
  every CI platform.
- **Never host fonts.** Stock controls do not enumerate or load system
  fonts, so a machine's installed fonts cannot change what they draw.
- **Application fonts stay out of stock controls.** A family your program
  loads draws only inside composites and sub-surfaces. Anywhere else it is
  dropped and counted (`app_font_statistics().refused_uses`).

## How small it is

The faces are packed into one font pack and compiled into the library as a
byte array, so a program ships no font files, only the licenses.

| Pack group | Loaded | Faces | Font bytes | Packed bytes | Packed share |
|---|---|---:|---:|---:|---:|
| interface (Portsmouth, Carlito) | at first use of any face | 15 | 4,681,212 | 1,104,298 | 23.59% |
| monospace (Cousine) | when text needs it | 4 | 1,210,076 | 334,559 | 27.65% |
| families (Selawik, Arimo, Tinos) | when text needs it | 11 | 4,371,368 | 1,163,901 | 26.63% |
| japanese (Noto Sans CJK JP) | when text needs it | 1 | 1,820,048 | | |
| korean (Noto Sans CJK KR) | when text needs it | 1 | 3,027,444 | | |
| minimal (Noto Sans CJK SC, Arabic, Hebrew, Devanagari, Bengali, Gurmukhi) | when text needs it | 6 | 468,896 | | |
| emoji | when text needs it | 1 | 418,804 | 243,364 | 58.11% |
| **Whole pack** | | 39 | 15,997,848 | | |

- Without the fallback groups the faces are 10,262,656 bytes, and their
  packed groups 2,602,758 bytes (25.36%).
- The license and attribution files are 10 files, 50,042 bytes.

How these are computed: font bytes are the files in `assets/fonts`,
grouped by {src}`assets/fonts/font-pack.manifest`. Packed bytes are each
group's coded size, read from the header of a built pack (a macOS arm64
build); a blank cell is a group whose packed size is read only with
`--pack`, below. Packing is deterministic, so every build of the same faces
and manifest writes the same pack. {src}`tools/factory_bundle_sizes.py` prints every figure on this
page from the tree; with
`--pack <build>/generated/bundled_fonts/bundled_fonts.fpk` it reads the
packed sizes of every group, and of the whole pack, from a pack you built.

## How fast it is

**Unpacking the interface group.** Decoding the interface group's 15 faces
from pack bytes in memory to font bytes in memory, including the CRC-32C
check, with the pack format and codec `stx_fontpack` uses (stx's
`stx_fontpack/PROVENANCE.md`), on a Mac mini M4 (10 hardware threads,
clang 22.1.8, `-O2`), median of 25 rounds in one process: 20.06 ms on 1
thread, 6.03 ms on 4 threads, 4.19 ms on 10 threads. In 20 fresh processes
it took 4.5 ms at the median and 6.7 ms at the slowest. stx's
`stx_fontpack/tools/bench_loader.py` runs the same workload on the loader.

A program pays for the interface group once, at the first request for any
face. It pays for each other group only when text first needs one of that
group's faces, so a program that never shows Japanese never decodes the
japanese group.

**Glyph start-up, STXlib's glyph face.** Measured on the same machine
beside FreeType 2.14.2, least of 15 runs:

- Opening a face takes 0.2 to 0.6 µs, against FreeType's 2 to 7 µs.
- From font bytes to the first hinted glyph's mask takes 43 to 68 µs for
  the Latin faces (FreeType: 52 to 92 µs). Noto Sans CJK takes 912 µs
  (FreeType: 388 µs), so CJK is not at parity.
- The first draw of the 95 ASCII characters takes 158 to 279 µs (FreeType:
  151 to 212 µs). Drawing them again at another subpixel position takes 37
  to 65 µs (FreeType: 122 to 219 µs).

## Using it in your own composites and content

Stock controls use the factory bundle without being asked. A composite's
look names factory-bundle families in `font-family`, or a role (`control`,
`content`, `monospace`), as a theme does
([Theme properties](theme-properties.md#fonts)); in code, `FontSpec::family` takes a
bundled family's fixed number, such as `carlito_font_family`
({src}`include/gui_forms/typography/font_families/font_families.hpp`).
Controls in a sub-surface draw the factory bundle unless the program gives
them a font of its own. Text in these faces matches the stock controls
around it, adds no bytes to the program, is covered by the license files
the SDK installs in `share/GUIForms/fonts/` ([Install](install)), and draws
the same on every host. How a family of your own is loaded, where it may
draw and when it is quarantined is
[Application font families](app-fonts).
