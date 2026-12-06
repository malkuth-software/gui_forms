# Heroicons provenance

GUI.Forms' stock icons (`include/gui_forms/resources/stock_icons/`) are the
Heroicons vectors. The SVG files here are converted at build time into the
library's own path records; no SVG file ships in the SDK and nothing parses
SVG at run time.

- Project: Heroicons, by Tailwind Labs (https://github.com/tailwindlabs/heroicons)
- Version: tag v2.2.0, commit `ca7b62e`
- Archive: `heroicons-v2.2.0.tar.gz`, SHA-256
  `c02ffbf2ab304e6b927209083541a9e13a99d76339da480ad0a8eb5ef0fcba6c`
- Licence: MIT (`LICENSE`, copied unchanged from the archive)
- Files: the archive's `optimized/24/outline` (324 icons),
  `optimized/24/solid` (324), `optimized/20/solid` (324) and
  `optimized/16/solid` (316), 1,288 SVG files copied byte for byte into
  `24/outline`, `24/solid`, `20/solid` and `16/solid` here, keeping
  upstream's layout. Each size is its own drawing; GUI.Forms picks the
  nearest authored size and never scales one size to stand for another.

## Conversion

`tools/stock_icon_generator/` reads every file with stx_svg (the in-house
SVG reader, under its icon limits) and packs the drawings into one stx_svg
pack, each named `<grid>/<style>/<name>` (`24/outline/academic-cap`). A
file that does not read, or reads with anything skipped, stops the build,
naming the file. Arcs and rounded corners become cubic curves; coordinates
keep the reader's single precision.

The build compiles it for the host and runs it (a custom command in
`CMakeLists.txt`), writing `<build>/generated/stock_icons/stock_icon_data.inc`,
which `src/core/resources/stock_icons/stock_icons.cpp` compiles in and
opens as a pack. The output is not committed, and building needs no Python.
