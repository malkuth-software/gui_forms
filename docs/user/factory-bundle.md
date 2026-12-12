# The GUI.Forms font collection

You can ship a desktop application with **39 freely redistributable
font faces in 5.79 MiB**. That includes the type for its controls,
documents and code, the scripts it needs when a user switches
languages, and emoji. The 30 principal faces alone take **2.48 MiB**
of compressed data, about a quarter of their original size. Every
font comes back byte for byte.

That changes what you can promise someone opening a document on
another computer. You can supply the familiar widths of Calibri,
Arial, Times New Roman and Courier New even where Office has never
been installed. A column heading that just fits on one desktop
has the same room on another. Your application can also have a
recognizable face of its own in Portsmouth.

The first label opens just the interface group. Its 15 faces share
1.05 MiB of packed data. The rest stay compressed until needed.
A Japanese name can bring in the Japanese fallback without loading
the Korean face or the document families. The [font pack](font-pack.md)
explains how to choose these groups for a different application.

Stock controls, menus, dialogs and tooltips use the collection through
`FontContext::factory_bundle`. Composites and sub-surfaces can also
load [application fonts](app-fonts.md).

![The same text and digits in the eight principal families, from Portsmouth Rapids through Tinos. The outlines come directly from the bundled fonts.](diagrams/gf-type.svg)

## Which face fits the job?

| Use | Supplied family | Design or compatibility |
|---|---|---|
| Controls, captions and menus | Portsmouth Rapids | Compact spacing for the interface |
| Labels and general lettering | Portsmouth | Proportional with a regular rhythm |
| Code and instruments | Portsmouth Mono, Cousine | Fixed cells. Cousine is metric-compatible with Courier New. |
| Forms and editable content | Carlito | Metric-compatible with Calibri |
| Familiar desktop controls | Selawik | Similar appearance to Segoe UI |
| Sans serif documents | Arimo | Metric-compatible with Arial |
| Serif documents | Tinos | Metric-compatible with Times New Roman |

Metric compatibility helps preserve line lengths when opening a
document. The resulting pagination also depends on shaping, the text
present, fallback and the application's layout rules.

## Portsmouth

Portsmouth was developed under the project founder’s direction with Astra and Claude, principally Astra 6.0. It began with five very different alphabets. Annotation Mono,
Comic Shanns Mono and Routed Gothic supply common forms. Syne Mono
contributes to capitals and Bedstead to lowercase letters. A typical
capital or lowercase letter therefore draws equally on four designs.

The construction brings the sources to a common baseline, x-height and
cap height while preserving their horizontal proportions. An Eikonal
distance field describes how far each interior point lies from the edge
of a stroke. Its medial structure gives the designer a way to reason
about stroke position, width and junctions. The final outlines use
corresponding points on matched contours. Averaging outlines permits
a shoulder on a letter such as *m* to survive where an average of filled
distance fields can smooth it away.

The result retains much of the rhythm of a fixed-pitch face while
leaving room for individual letters to vary in width. Rapids tightens
the fit for controls. Mono gives every character an equal advance.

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
