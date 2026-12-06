# Code map

The map below shows every C, C++ and Objective-C++ file of GUI.Forms and of
the stx and STXlib commits it builds with, in one display. Each file is a
rectangle whose area is its line count; directories are outlined blocks
named in their top band, and each repository is a top-level block. Colour
gives the file's kind (C or C++ header or source, Objective-C++, or an
included fragment).

Hover a file, or tap it on a touch screen, to draw curves to every file it
includes; hold Shift, or turn on "Whole closure", to follow includes of
includes. The search field finds a file by name; Ctrl or Command with the
scroll wheel zooms, and dragging pans a zoomed map. The hover card lists the includes that are not drawn: system and
toolchain headers, and headers generated at build time.

```{raw} html
<div data-one-display></div>
<script src="../_static/code_map/one-display.js"></script>
```

The map is one script with its data inside; it makes no network request and
follows the site's light or dark theme. [Code map
statistics](code-map-statistics.md) gives the same scan as tables: files,
lines and include edges per repository and per area, the largest files, and
a comparison with the tree before the restructure.

## How it is made

`tools/one_display/one_display.py` reads the three repositories from their
git trees, with no build: GUI.Forms at its HEAD, stx at the commit
`stx.lock` pins and STXlib at the commit stx's `stxlib.lock` pins. It
resolves each `#include` the way the compilers would find it: beside the
including file, then the include directories the CMake files name, then
every directory named `include`, then `src/`, then the same roots of the
other repositories. The script's opening comment gives every rule.

To rebuild the map's data and the statistics page, from a GUI.Forms checkout
with stx and STXlib clones beside it:

```sh
python3 -B tools/one_display/one_display.py --docs docs --locked \
    gui_forms=. stx=../stx stxlib=../stxlib
```

`--output DIRECTORY` writes the same map as a page of its own
(`index.html`) and as a script to embed (`one-display.js`).
