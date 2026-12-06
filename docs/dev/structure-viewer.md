# Structure viewer

The structure viewer draws GUI.Forms, stx and STXlib as layers, lowest first,
the way `manifests/layers.toml` orders them. Each band is a layer; each card
is an area of the code (in the controls layer, a family of areas grouped by
the control manifest's categories) and shows the strongest references
between the parts inside it. Open a card to see its components, classes and
functions laid out the same way: what is mostly named sits above what
mostly names. Click a symbol to see what it names and what names it, and a
line or a row to see the symbol pairs behind a reference. References that go
against the layer order are drawn in orange and listed on the right, with
the manifest's exception when one covers them.

```{raw} html
<p><a href="../_static/structure/index.html">Open the viewer in a window of its own.</a></p>
<div id="sv-app"></div>
<script src="../_static/structure/viewer.js"></script>
```

Drag to pan; Ctrl or Command with the scroll wheel zooms. The search field
finds an area, class or function by name. The first view loads from a small
summary; opening an area, searching and the lists wait the second or so the
whole graph takes to arrive. The viewer makes no network request beyond its
own three files. A symbol's place is given as file and lines, linked to the
file on GitHub for GUI.Forms sources.

## Where the graph comes from

The graph is the symbol database of a source audit: a clang tool reads every
translation unit of one macOS build and records each class, function,
variable and alias, and each call, type use, reference, base, override and
friend between them. The Windows, Linux and web hosts are not in that build,
and a call made through a function pointer is recorded where the function's
name is taken. The pill above the map names the commits the audit read;
[code map statistics](code-map-statistics.md) counts the files at the
current commit.

## Rebuilding it

Two commands, the first where the audit database is, the second in a
GUI.Forms checkout with stx and STXlib clones beside it:

```sh
python3 tools/structure_viewer/audit_export.py --database audit.db \
    --checkout ../gui_forms --output export.json.gz
python3 -B tools/structure_viewer/structure_viewer.py --export export.json.gz \
    --docs docs --stx ../stx --stxlib ../stxlib
```

The second reads the layer manifest, the control registry and the lock files
from git at the commit the export records, and writes the viewer and its two
data files into `docs/_static/structure/`. The data is packed into columns of
varints, compressed and wrapped in a script, so the same files work on this
site, on a web page and from a local folder; the opening comment of
`tools/structure_viewer/structure_viewer.py` describes the format.
