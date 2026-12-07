(svg)=
# SVG

GUI.Forms reads SVG with stx_svg, its own reader, into a flat drawing that
draws with no further parse. `VectorDrawing::read` takes an SVG file's bytes
and reports what it skipped (text, images, filters, patterns, markers,
masks), so a program can drop and record them or refuse the file; a drawing
paints through a `Painter`, rasterises into a buffer, or bakes into an image
at a device scale. `VectorPack` holds many named drawings, written at build
time and opened with no SVG parse. SVG appears in themes in three places.

## SVG path data in themes

A theme can clip a material to an outline written as SVG path data, with
the `clip-path` property's `path()` function, for example:

```text
clip-path: path(evenodd, "M 0 8 A 8 8 0 0 1 16 8 L 16 24 L 0 24 Z");
```

`path()` takes every SVG path command (`M`, `L`, `H`, `V`, `C`, `S`, `Q`,
`T`, `A`, `Z`), absolute or relative, in pixels from the box's top-left
corner, up to 8192 points after lowering (two a byte of a theme string's
4096), with the `nonzero` or `evenodd`
fill rule. `path(box 24 24, "...")` draws it on a 24 by 24 grid
stretched over the box instead. `S` and `T` reflect the previous control point as SVG does, and
an arc becomes one to four cubic curves by SVG's own conversion to a centre
and sweep. [The theme language](theme-language.md) gives the full rules.

## Stock icons from Heroicons SVG

GUI.Forms' stock icons are Heroicons, whose SVG files are kept in the
repository under `assets/icons/heroicons/`. They are not read at run time:
at build time, the stock icon generator reads them with stx_svg into one
drawing pack, embedded in the library and baked to rasters at launch. A
file that does not read, or reads with anything skipped, stops the build,
naming the file.

## SVG files in themes

A theme's SVG resource is read the way the property naming it uses it. An
image property draws it in its own colours; `@stock-icons` replaces a stock
icon variant with its geometry, recoloured as the stock icon would be. See
[the theme language](theme-language.md).

## Reading SVG yourself

STXlib's XML reader has a lenient mode for documents written by other
programs, SVG among them: one DOCTYPE with internal entities, processing
instructions, CDATA and mixed content, each bounded. Plan Paint reads and
rewrites SVG with it. See [Built on STXlib](built-on-stxlib.md) and STXlib's
[XML reader and writer](https://github.com/malkuth-software/stxlib/blob/main/docs/modules/xml.md).
