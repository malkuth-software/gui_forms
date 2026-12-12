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


## A drawing or one named element

Use `VectorDrawing::read_item(bytes, {})` for the complete document.
For an element or group supply its XML id without the leading hash.
The rest of the document still supplies definitions and inherited style.
The item keeps the drawing's viewport. For example, the seal in
{src}`tools/host_audit/trail.svg` stays on the left when drawn alone.

```cpp
#include "gui_forms/controls/svg_item.hpp"

// bytes is a std::span<const std::byte> over the SVG file.
const gui_forms::VectorReadResult result =
    gui_forms::VectorDrawing::read_item(bytes, "seal");
if (result.drawing && !(*result.drawing).skipped_content()) {
    const std::shared_ptr<gui_forms::SvgItem> seal =
        gui_forms::make_control<gui_forms::SvgItem>(
            gui_forms::StableId("trail.seal"), result.drawing);
    (*seal).accessible_name = "North Fork Trail";
    (*seal).set_bounds({0, 0, 800, 300});
    parent.add_child(seal);
}
```

An unknown id returns `missing_element`. Check `result.error` when the
drawing is empty. Use `skipped_summary()` to inspect omissions. The item
takes its natural size from the SVG unless given an explicit size.
`set_drawing` replaces the drawing and requests layout if its size changed.
`set_colours` changes colour slots for this item and requests paint.
Several controls can share the same immutable drawing.

## Text in drawings

On import, GUI.Forms shapes Unicode text with STXlib and converts the
unhinted outlines into paths. Painting, baking and role coverage use
those paths. They need neither the original font nor the XML. Text in a
drawing is graphical content. Set the item's accessible name explicitly.

`read_item` uses the active host's bundled fonts, or the embedded pack
before host startup. Pass a font file's bytes as its third argument to
select one face for the whole import. Keep both inputs alive until the
call returns. The older `read` entry uses an active font set when one is
available and counts text as skipped when there is none.

The reader handles mixed text and `tspan`, inherited font properties,
letter and word spacing, anchors, position offsets, fill, stroke and
transforms. A single run supports numeric rotation and position lists,
`textLength` with either adjustment, and a `textPath` over a single
contour. For paths, distances use chords within 1/64 of a user unit.
The reader supports a start offset in units or as a percentage.

For exact imports, check the selected fonts and the supported SVG
features. A run uses one face and direction. Automatic bidirectional
paragraph layout, vertical layout, mixed spans on a path, downloadable
fonts and arbitrary filter effects are outside this profile. Diagnostics
report unsupported elements and failed shaping. They cannot certify that
all CSS declarations in the original file had an effect.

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
