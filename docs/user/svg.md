(svg)=
# SVG

GUI.Forms does not load SVG documents at run time yet: there is no control
or call that reads an `.svg` file and draws it. An SVG reader is planned.
SVG appears in GUI.Forms in two places today.

## SVG path data in themes

A theme can clip a material to an outline written as SVG path data, with
the `clip-path` property's `path()` function, for example:

```text
clip-path: path(evenodd, "M 0 8 A 8 8 0 0 1 16 8 L 16 24 L 0 24 Z");
```

`path()` takes every SVG path command (`M`, `L`, `H`, `V`, `C`, `S`, `Q`,
`T`, `A`, `Z`), absolute or relative, in pixels from the box's top-left
corner, up to 16384 points after lowering, with the `nonzero` or `evenodd`
fill rule. `path(box 24 24, "...")` draws it on a 24 by 24 grid
stretched over the box instead. `S` and `T` reflect the previous control point as SVG does, and
an arc becomes one to four cubic curves by SVG's own conversion to a centre
and sweep. [The theme language](theme-language.md) gives the full rules.

## Stock icons from Heroicons SVG

GUI.Forms' stock icons are Heroicons, whose SVG files are kept in the
repository under `assets/icons/heroicons/`. They are not read at run time:
at build time, the stock icon generator converts them into vector records
in GUI.Forms' own format, embedded in the library and baked to rasters at
launch. {src}`tools/stock_icon_codec.py` is the generator's reference
implementation and test oracle. It admits only the subset of SVG that
Heroicons uses (`svg`, `path` and `rect` elements, path commands `M` `L`
`H` `V` `C` `S` `Q` `T` `A` `Z`, fills and strokes in `currentColor`) and
refuses anything else, naming the file.

## Reading SVG yourself

STXlib's XML reader has a lenient mode for documents written by other
programs, SVG among them: one DOCTYPE with internal entities, processing
instructions, CDATA and mixed content, each bounded. Plan Paint reads and
rewrites SVG with it. See [Built on STXlib](built-on-stxlib.md) and STXlib's
[XML reader and writer](https://github.com/malkuth-software/stxlib/blob/main/docs/modules/xml.md).
