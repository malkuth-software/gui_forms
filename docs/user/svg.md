(svg)=
# GUI.Forms and SVG

GUI.Forms reads SVG with stx_svg, its own reader, into a flat drawing that
draws with no further parse. `VectorDrawing::read` takes an SVG file's bytes
and reports what it skipped (including unsupported text, images,
filters, patterns and markers), so a program can drop and record them or refuse the file; a drawing
paints through a `Painter`, rasterizes into a buffer, or bakes into an image
at a device scale. `VectorPack` holds many named drawings, written at build
time and opened with no SVG parse. Windows Forms has no SVG reader; a
Windows Forms program draws icons from bitmaps or icon resources.


## A drawing or one item

`VectorDrawing::read(bytes, element, options)` reads the whole file
(`element` empty) or one item of it: an id without the leading hash, or an
element path from the root such as `/svg/g[2]/path` (XPath's child steps:
an element name and its 1-based position among siblings of that name). The
item keeps the file's viewport and the transforms, styles, clips and masks
of the elements holding it. Nothing else in the file changes the item's
drawing: an edit elsewhere gives the same bytes (`same_picture`). An
unknown element returns `missing_element`.

`content_bounds()` is the box a drawing paints, in its intrinsic units,
widened to whole units. For an item read alone, it is the item's own
geometry in its file. The box includes fill curves, stroke outlines with
joins, caps and dashes, and the clips over them.

`VectorDocument` keeps a file's source and its whole drawing so that items
can be read on request with the document's options. GUI.Forms `SvgItem`
shows one item. Its natural size is the item's box, and it paints the item
exactly as the file shows it:

```cpp
#include "gui_forms/controls/svg_item.hpp"

// bytes is a std::span<const std::byte> over the SVG file.
const gui_forms::VectorDocumentResult opened = gui_forms::VectorDocument::open(bytes);
if (opened.document) {
    const std::shared_ptr<gui_forms::SvgItem> seal =
        gui_forms::make_control<gui_forms::SvgItem>(
            gui_forms::StableId("trail.seal"), opened.document, "seal");
    (*seal).accessible_name = "North Fork Trail";
    parent.add_child(seal);
}
```

`SvgItem` is retained. `set_document`, `set_item` and `set_drawing` record
the source and request layout. The next measure reads the item and compares
it with the picture shown. The control repaints only when the picture or
its box changed. Another document whose item reads the same causes no
repaint. `item_error()` gives the refusal of an item that shows nothing. A
client rectangle of another size scales the item uniformly and centers it.

`set_drawing` shows a whole drawing, such as a pack's two-tone icon, at
its own viewport, fitted to the client rectangle. `set_colours` sets this
control's color slots and requests paint. Several controls can share one
immutable drawing or document.

## Text in drawings

On import, GUI.Forms shapes Unicode text with STXlib and converts the
unhinted outlines into paths. Painting, baking and role coverage use
those paths. They need neither the original font nor the XML. Text in a
drawing is graphical content. Set the item's accessible name explicitly.

`VectorReadOptions::text` names the font input:

| `VectorText` | Outlines from |
|---|---|
| `skipped` | none; text is counted in `skipped_summary()` |
| `bundled` | GUI.Forms' bundled faces, chosen by family, weight and style |
| `supplied` | the one face in `VectorReadOptions::font`, for every run |

The same bytes and options give the same drawing in every process state.
`bundled` takes a face from the active host's font set when the set holds
it, and from the embedded pack otherwise. Both sources hold the same
manifest-checked faces. `read(bytes)` uses `bundled`. An icon read,
`read(bytes, true)`, skips text, as the theme compiler and stock icons
read. `read_item(bytes, element, font)` uses `supplied` when given a font.

GUI.Forms SVG text covers SVG 1.1 and SVG Tiny 1.2 text:

| Feature | Handling |
|---|---|
| `text`, `tspan`, `a` in text | runs in document order, one pen per `text` |
| `x`, `y`, `dx`, `dy`, `rotate` | lists per character across nested elements, the nearest list first; the last `rotate` value repeats |
| text chunks, `text-anchor` | a chunk at each absolute position, anchored as a whole |
| `textLength`, `lengthAdjust` | over all runs of the element, `spacing` or `spacingAndGlyphs` |
| `textPath` | runs and `tspan`s along one contour, `startOffset` in units or percent, anchors; vertical text runs along the path with its glyphs upright to it |
| `textArea`, `tbreak` | lines broken at UAX #14 opportunities, greedy fill, `text-align`, `display-align`, `line-increment`, overflow hidden; in vertical writing modes the lines are columns from the right edge |
| `baseline-shift`, `dominant-baseline`, `alignment-baseline` | from the primary face's ascent, descent and x-height |
| `letter-spacing`, `word-spacing`, `text-decoration` | spacing after every character; decoration lines drawn with the run's paint |
| `font` and its parts | the shorthand, keywords, `bolder` and `lighter` |
| `xml:space` | `default` and `preserve` (SVG 1.1 10.15) |
| `direction`, `unicode-bidi` | UAX #9 over each chunk and each `textArea`; runs of one level in visual order across elements; `embed`, `bidi-override`, `isolate`, `isolate-override`, `plaintext` |
| `writing-mode`, `glyph-orientation-vertical`, `glyph-orientation-horizontal` | `tb` and `tb-rl` run down, anchored along y; `auto` keeps full-width and ideographic characters upright and turns the rest 90 degrees; `rl-tb` is right to left |
| `kerning` | `auto` keeps the face's kerning; a length turns it off and adds to the spacing |
| `xml:lang`, `lang` | the shaper's language system; fallback tries the faces drawn for the language first (Korean Han from the Korean face) |
| `font`, `glyph`, `missing-glyph`, `hkern`, `vkern` | SVG fonts, used when the family list names one before a generic family: first glyph match in document order, `orientation`, `lang`, kerning by `u1`/`u2` and `g1`/`g2`; glyph orientations, vertical text and `textPath` as for the bundled faces |
| `arabic-form` | from the Unicode joining types over U+0600 to U+06FF, U+0750 to U+077F and U+08A0 to U+08FF (marks transparent, ZWJ and tatweel join-causing), across element boundaries within a text chunk; presentation forms U+FB50 to U+FDFF and U+FE70 to U+FEFF are already shaped and do not join |
| text after `textPath` | a chunk of its own, starting at the end of the path |

The reader resolves positions, chunks, lines and visual order. The
outliner gives each chunk's bidi levels and shapes each run as the
GUI.Forms text engine shapes a line: a run of one level in its direction,
then runs of one face shaped by STXlib's shaper. A character takes the
primary face when it maps it and otherwise the first bundled fallback
face that covers it, the faces drawn for the text's language first, then
the text engine's fallback order. A character no face covers draws the
primary face's missing glyph. A `supplied` face has no fallback. For
paths, distances use chords within 1/64 of a user unit; SVG font runs,
which the reader draws itself, use 16 chords for each curve.

Refused: downloadable fonts. A drawing never fetches from the network,
so `font-face-src`, `font-face-uri` and `@font-face` sources are not
read; their text takes the next family in the list, or the bundled
faces.
Diagnostics report unsupported elements and failed shaping. They cannot
certify that all CSS declarations in the original file had an effect.

## SVG path data in themes

A theme can clip a material to an outline written as SVG path data, with
the `clip-path` property's `path()` function, for example:

```text
clip-path: path(evenodd, "M 0 8 A 8 8 0 0 1 16 8 L 16 24 L 0 24 Z");
```

The commands, limits, fill rules and the `box` grid form are on
[Theme filters, masks and shapes](theme-filters-and-masks.md#clip-path), under the `clip-path` property.

## Stock icons from Heroicons SVG

GUI.Forms' stock icons are Heroicons, whose SVG files are kept in the
repository under {src}`assets/icons/heroicons`. They are not read at run
time: at build time, the stock icon generator reads them with stx_svg into
one drawing pack, embedded in the library and baked to rasters at launch. A
file that does not read, or reads with anything skipped, stops the build,
naming the file.

## SVG files in themes

A theme's SVG resource is read the way the property naming it uses it. An
image property draws it in its own colors; `@stock-icons` replaces a stock
icon variant with its geometry, recolored as the stock icon would be. See
[User themes](user-themes.md#svg-files-and-stock-icons).

## Reading SVG yourself

STXlib's XML reader has a lenient mode for documents written by other
programs, SVG among them: one DOCTYPE with internal entities, processing
instructions, CDATA and mixed content, each bounded. Plan Paint reads and
rewrites SVG with it. See [Built on STXlib](built-on-stxlib.md) and STXlib's
[XML reader and writer](https://github.com/malkuth-software/stxlib/blob/main/docs/modules/xml.md).
