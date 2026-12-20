(theme-color-schemes)=
# Theme color schemes and media queries

A GUI.Forms theme varies by a window's color scheme, forced colors, reduced motion and
display resolution, never by size. A theme declares the schemes it has variants for; a
window whose scheme its theme lacks shows GUI.Theme (`gui-theme`) in that scheme instead.
Windows Forms paints with `SystemColors`, and .NET 9 adds an experimental dark mode
(`Application.SetColorMode`); GUI.Forms colors come from the theme's roles, in each
scheme the theme declares.

## Media queries

`@media` admits:

- `prefers-color-scheme: light | dark`;
- `forced-colors: active | none`;
- `prefers-reduced-motion: reduce | no-preference`;
- `resolution`, with `min-` and `max-`, in `dppx` or `x`.

Conditions join with `and`; a comma list applies the block for each query. Media types
other than `all` and `screen`, `not`, `only` and `or` are errors; an unknown feature is a
warning that skips the block. The conditions are evaluated per window.

A rule never tests a size. A media feature of width, height, inline or block size,
aspect ratio or orientation, with its `min-` and `max-` forms, is error E305
`size_test_not_admitted`, and so is `@container`. A control's look is chosen by its
states and facts, never by its size, so one resolution serves its layout and its
painting.

## Color schemes

A theme declares the color schemes it has variants for on `:root`:
`:root { color-scheme: light dark; }`, or `light` or `dark` alone. A theme that declares
nothing is light only. The rules for one scheme are written under
`@media (prefers-color-scheme: dark)` (or `light`); unconditioned rules hold in both, so
a dark variant writes only what differs:

```css
:root {
  color-scheme: light dark;
  ink-on-paper: #182d42 on #ffffff;
}
group-box::part(face) { background: #eef1f4; }

@media (prefers-color-scheme: dark) {
  :root { ink-on-paper: #e2e8ef on #161b22; }
  group-box::part(face) { background: #1e252d; }
}
@media (forced-colors: active) {
  group-box::part(face) { box-shadow: none; }
}
@media (prefers-reduced-motion: reduce) {
  button::part(face):hover { transition: none; }
}
```

- Any other word (`normal`, `only`) and `color-scheme` under `@media` are errors.
- `color-scheme` outside `:root` is a warning that drops it.
- A sheet with dark rules but no dark variant is warned (W402
  `scheme_rules_without_variant`), because those rules then apply nowhere.

A window whose scheme its theme has no variant for shows GUI.Theme
(`gui-theme`) in that scheme. `Window::theme_fallback()` says so, the warning W403
`theme_variant_missing` is written once per theme and scheme, and the colors the
application set on its controls (`back_color`, `fore_color`, authored surfaces and parts'
colors) are suspended, because they were chosen against the other theme. Switching back
shows the application's theme and its colors again, and `theme_changed` is raised each
time. High contrast uses the host's high-contrast palette where the host reports one
(Windows), else GUI.Forms' own, in either case.

The window's scheme is the application's choice (`PresentationSettings::colour_scheme`)
unless the application calls `ApplicationResources::set_automatic_colour_scheme(true)`;
every window then follows the host's light or dark preference (capability
`presentation_preferences`; light where the host reports none).

```cpp
(*application.resources()).set_automatic_colour_scheme(true);
```

## Colors set in code

Color belongs in the theme. Setting `back_color` or `fore_color` on a control applies,
for compatibility, but writes the warning W404 `inline_colour` once per control and
property.

{src}`tools/relocate_colours.py` moves the colors a form document writes (`fore-color`,
`back-color` as literal hexadecimal colors) into a theme sheet: one rule per control,
keyed by its escaped stable ID, with the light value as written and a dark value under
`@media (prefers-color-scheme: dark)` seeded by the dark color rule (the
`gui_forms_dark_colour` filter the build makes), as a starting point to edit. It declares
`:root { color-scheme: light dark }` when the sheet declares no scheme, removes the
statements from the document, and leaves alone any other color form and any control the
sheet already selects. It prints a diff unless given `--write`; `--no-dark` writes no
dark rules.

```sh
python3 tools/relocate_colours.py --sheet themes/my_app/my_app.theme.css \
    --dark-tool build/gui_forms_dark_colour forms/main.form forms/settings.form
```

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| A dark mode | `Application.SetColorMode` (.NET 9, experimental), or every color set by hand | `:root { color-scheme: light dark }` and dark rules, or a package on GUI.Theme, whose authored night palette covers the stock controls |
| Follow the system's light or dark setting | `SystemColorMode.System` | `set_automatic_colour_scheme(true)` |
| High contrast | `SystemInformation.HighContrast`, `SystemColors` | `@media (forced-colors: active)`; the high-contrast palette replaces each role |
| Per-control colors | `BackColor`, `ForeColor` | Rules keyed by stable ID; `back_color` applies, with W404 |

## See also

- [Theme values](theme-values.md)
- [GUI.Forms theme language](theme-language.md)
- [GUI.Forms themes](themes.md)
