# Application font families

GUI.Forms draws its own interface with the fonts it bundles, the
[factory bundle](factory-bundle). A program can
also load its own font bytes as a family of its own, for the text it draws
inside its composite controls and its sub-surfaces
({src}`include/gui_forms/typography/app_fonts/app_fonts.hpp`). Stock controls, themes applied to them and GUI.Forms' own
interface (the window manager, the capsule control, dialogs, the business
card, the overlay, help and tooltips) never draw one. Windows Forms loads a
private face with `PrivateFontCollection.AddMemoryFont` and lets any control
draw it; a GUI.Forms application family is checked before it registers,
reaches only the controls listed below, and is quarantined if it fails.

## Loading

```cpp
std::shared_ptr<const std::vector<std::byte>> bytes = read_my_font();
const std::array<gui_forms::AppFontFace, 1> faces{{{bytes, 400, false}}};
gui_forms::AppFontLoad loaded = gui_forms::load_app_font_family("Brand Sans", faces);
if (loaded.validation.status != gui_forms::AppFontStatus::loaded) {
    // loaded.face_index and loaded.validation.table say what was refused.
}
gui_forms::AppFontFamily brand = std::move(loaded.family);
```

A family holds 1 to 4 faces, each a TrueType or OpenType (CFF) face of at
most 64 MiB with a weight from 1 to 1000. Every face is checked before
anything is registered (`validate_app_font` lists the checks: the sfnt
header, the table directory, the required tables and their consistency);
a collection (`.ttc`) is refused. The name is 1 to 64 bytes without
control characters, quotes, commas or semicolons, and is not the name of a bundled family,
a CSS generic or a loaded family.

The family gets a number from 256 up (`AppFontFamily::id`), which
`FontSpec::family` carries like a bundled family's number.

## Where it draws

| Where | Application family |
|-------|--------------------|
| A composite's `<look>` and the parts and children it styles | drawn; the look names it in `font-family` |
| A control inside a sub-surface | drawn |
| A stock control, a theme, GUI.Forms' interface | dropped, with one warning line per family |

A look resolves the name when the composite's definition is compiled, so
load the family before loading the `.control` document. A theme sheet that
names an application family gets the unavailable-family warning (W113),
as for any family GUI.Forms does not have. A dropped family leaves the
font's role to draw (a stack that lists an application family is dropped
whole), and `app_font_statistics().refused_uses` counts each drop.

Glyphs a family lacks are drawn by the font's stack, its role's faces and
the bundled fallback faces.

## Quarantine

If the text engine cannot open, shape or rasterize a face, GUI.Forms
quarantines the family for the rest of the process. Bundled faces take
over. To diagnose the fallback, check `app_font_family_state` for
`quarantined` and search the log for `gui-forms-app-font=quarantined`.

## Unloading

Destroying the `AppFontFamily` handle (or calling `unload`) stops text
shaped afterwards from resolving the family. Text engines that already opened the
family keep its bytes, so text they shaped stays drawable; the bytes are
freed when the last such engine goes (`AppFontUnload::deferred`, state
`unloading`, then `released`). A family number is never reused.

The name is free to load again as soon as `unload` returns, even while the
release is deferred: the second load is a separate family with a number of its own, and
text already shaped with the first keeps its bytes until its engines go.
A program can load a family once per session and unload it in its own
teardown, and a later session loads the same name again.

## C ABI and C#

The fonts table's `load_family` and `unload_family`
take `gf_app_font_face` records and copy the bytes; C# wraps
them as `GuiForms.Interop.AppFontFamily`, disposed to unload.
