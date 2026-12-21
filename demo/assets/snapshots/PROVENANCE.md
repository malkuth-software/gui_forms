# Gallery snapshot pictures

Astra made these twelve pictures for the Gallery (December 2026, per the
owner). They ship under the repository's MIT licence.

| File | Used as |
| --- | --- |
| `shore.png`, `dawn.png`, `dusk.png` | Snapshot Studio content images |
| `shore_small.png`, `dawn_small.png`, `dusk_small.png` | their thumbnails |
| `new.png`, `open.png`, `compare.png`, `export.png`, `print.png`, `preview.png` | Snapshot Studio command images |

`CMakeLists.txt` embeds each file into `gui_forms_gallery_model` through
`cmake/embed_text_file.cmake`; the Gallery loads them from the window's
PNG registry and reads no file at run time. A picture added here needs a
row in this table and its name in that `foreach` list.
