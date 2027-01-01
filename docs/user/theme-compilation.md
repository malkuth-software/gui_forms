(theme-compilation)=
# Theme compilation

A GUI.Forms theme is compiled once, from a base and an ordered list of packages, into a
`Theme` that windows show. Compilation is all or nothing: an error refuses the whole
theme and the theme in use stays, a warning drops one declaration or rule. A theme is
loaded at run time, so a program can load and reload any package, the familiar themes
included. A program that shows one fixed theme can instead have it compiled at build
time and leave the compiler out ([Themes compiled at build time](#themes-compiled-at-build-time)). Windows Forms has no theme to compile: each property write takes effect on its
own. GUI.Forms checks every rule before a window shows any of them. Writing and
building a package is in [GUI.Forms themes](themes.md); the language is in
[GUI.Forms theme language](theme-language.md).

## Packages

A theme package is a manifest (`theme.json`) naming its sheet, its image resources and
the themes it imports, each with its SHA-256 hash. `compile_theme_package` verifies the
package, compiles its sheet with the sheets it imports (imported sheets first, as in
CSS) and returns either a `Theme` with any warnings or a refusal with its diagnostics.

```json
{"format": "gui-forms-theme/2", "name": "gui-theme", "version": "1.0.0", "engine": ">=0.3",
 "floor": {"path": "floor.css", "sha256": "..."},
 "floor-dark": {"path": "floor-dark.css", "sha256": "..."},
 "sheet": {"path": "parts.css", "sha256": "..."},
 "variants": {"color": {"path": "color.css", "sha256": "..."}}}
```

The format is `gui-forms-theme/2`; a `gui-forms-theme/1` manifest also reads, and cannot
name `variants`.

## Variants

`variants` names up to eight further sheets, each with its path and SHA-256 as `sheet`
has. Every variant is verified with the package, and a file the manifest does not list
refuses it. A compile layers the variant it asks for over the package's sheet, under
the same limits, parser and cascade: `ThemeAccentSeeding::mode` `GuiThemeMode::color`
asks for `color`, and Depth asks for none. GUI.Theme's Color treatment is its `color`
variant, so loading the `assets/themes/gui-theme` folder (`--theme`) gives Depth and
Color as the built-in does. `gui_forms_add_theme` checks a variant's hash as it checks
the sheet's.

## Floors

A package can carry a whole theme. Its manifest's `floor`, and optionally `floor-dark`,
names its floor sheet, checked by its hash as `sheet` is. The floor is evaluated into the
base recipes per control family, over `windows-professional`'s structural definition,
with the floor's `@structure` (below). A dark floor that compiles makes the theme light
and dark, its records the authored dark ones. The package's `sheet`, and the content
parts' rules, then compile over that floor. GUI.Theme is a package of this
kind ([GUI.Forms themes: GUI.Theme](themes.md#guitheme)).

`@structure { ... }` declares what a floor's recipes cannot say:

| Descriptor | Meaning |
|---|---|
| `focus: dotted \| solid <width>` | the focus ring, 0 to 8px |
| `focus-ring: <width> <offset>` | the window's focus ring in logical lengths, a width above 0 and an offset from 0, each up to 16px, `3px 2px` by default ([GUI.Forms input and focus: the focus ring](input-and-focus.md#the-focus-ring)) |
| `pressed-offset: <x> <y>` | how far pressed content moves, -8 to 8px each |
| `scroll-arrows: auto \| none` | whether scroll bars draw arrows |
| `selection-field: persistent \| follow-pointer` | In a single-choice list or tree, `follow-pointer` lends the selected row's background to the candidate while preserving the selected label and value. The default is `persistent`. |
| `show-diagnostics: on \| off` | Draw a faint line inside each control's allocated bounds. Default off. A present `PresentationOverrides::show_diagnostics` masks the sheet in either direction. Forced colors suppress the lines. |
| `splitter-grip-reach: <length>` | how near the pointer comes before a split seam's dotted grip shows, 0 to 256px, 40px by default; 0 keeps it hidden |
| `state-layers: <hover> <focus> <pressed> <dragged> <disabled-content> <disabled-ground>` | the state derivation's table, six fractions or percentages from 0 to 1, `8% 10% 12% 16% 38% 50%` by default; see [State colors from one rule](#state-colors-from-one-rule) |
| compatibility colors | `face`, `face-light`, `paper`, `border`, `dark-border`, `text`, `disabled-text`, `accent`, `accent-light`, `link`, `visited-link`, read by controls outside the role model |

Another descriptor is a warning; a value of the wrong kind refuses the sheet.

### State colors from one rule

A sheet writes a part's colors at rest. Its interaction states follow from them by one
rule, which `StateLayerTable` (`gui_forms/theme/state_layers`) holds:

- hover, focus (a visible focus), pressed and dragged lay the part's text color over its
  ground at the state's strength. Dragging outranks pressing, pressing outranks focus,
  and focus outranks hover. Only the families a pointer or key acts on take a layer:
  `button`, `accent-button`, `command-button`, `choice`, `editor`, `menu-item` and
  `selection`. A hovered panel does not tint;
- the strength is capped at the contrast floor. Where the table's strength would take the
  part's text or muted text below 4.5:1 over the layered ground (7:1 in GUI.Forms' high
  contrast), the layer takes the highest strength at which both still reach it. The cap
  is measured from the part's own colors, so each theme keeps its authored layer
  wherever that already holds the floor, and the text colors never change. A ground
  already below the floor at rest is the theme's own; the layer never lowers it further.
  A disabled part's text is exempt, as WCAG 2 exempts inactive components;
- disabled keeps `disabled-content` of the alpha of the text, muted text, glyph and border
  colors, and `disabled-ground` of the alpha of the fills. The surfaces other parts draw
  over (`window`, `panel`, `card`, `popup`, `tool-tip`, `notice`) keep their colors,
  because their children show the disabled look.

The rule fills only unset slots. A slot is set when the rule that wins it names a state
the rule derives: `:hover`, `:active`, `:focus`, `:focus-visible`, `:disabled`, or the
captured or unavailable states. Such a slot is used as written. A theme adjusts the table
only as a whole, through `state-layers`, never per family or control. Material's state
layers work the same way. WinUI writes each state's brush per control instead.

The lamp and lit-key effects keep their own language; only the derivation of state
colors is shared. The rule is applied when a recipe resolves (the floor's records, the
cascade's materials and the resolver's text), never per frame.

## Bases

Without a floor, the sheets compile onto a built-in theme, whose recipes stand wherever
the sheets set nothing. `ThemeCompileOptions::base` names it:

- `ThemeBase::gui_theme` is the default. A project inherits the same floor
  and part rules as a bare GUI.Theme window, including the authored Night
  values. Set `ThemeCompileOptions::accent_seeding` to the `gui_theme`
  derivation and `GuiThemeMode::color` to use Color under project styles.
  Set `system_colours.accent` to the input hint. When tracking system
  changes, rebuild the project's own packages on `system_colour_hints_changed`.
- `ThemeBase::gui_forms` is the Gui.Prototype base (`gui-forms`). Its
  light sheet comes first in the cascade, so the package's rules override it and can
  read its color roles. Its dark variant is derived by rule: the package's colors are
  written in light terms and darken by the same rule in a dark window, so a package on
  `gui-forms` writes no dark values of its own.
- `ThemeBase::windows_professional`, the stock Windows-familiar theme. Its floor recipes
  (light and an authored dark) and its parts sheet (`windows-professional/parts.css` in
  diagnostics) come first in the cascade, so the package's sheets override them.

`gui-forms` draws its control families from a floor sheet (`gui_forms_floor_sheet()`) of
`:family()` blocks, read once into its recipes when the theme is first built. Use `familiar_theme(FamiliarTheme)` for an explicit window or application override.

Two more choices stand in place of `base`:

- `ThemeCompileOptions::base_theme` names a registered theme by its id: any id
  `built_in_theme_named` resolves, so every theme `built_in_themes()` lists, `classic`
  among them, and the deprecated ones. The theme's build (`built_in_theme_build`)
  supplies the recipes, and its sheet comes first in the cascade under the theme's id, so
  the package's sheets override it. `gui-theme` is the same base as
  `ThemeBase::gui_theme`, Color included under `accent_seeding`. An id the registry does
  not hold refuses the package with E608.
- `ThemeCompileOptions::bare_base` puts no built-in theme under the sheets. The recipes
  start from a default `ThemeDefinition`, and no base sheet comes before the package's,
  so every rule of the compiled theme is the package's own: its provenance names the
  package's sheets and nothing else. Setting both `bare_base` and `base_theme` refuses
  the package with E608.

A package with its own floor stands on its floor whichever base is chosen; an unknown
`base_theme` refuses it all the same.

A package can also name its base in its manifest (format 2), and then compiles on that
base whatever the options choose:

```json
{"format": "gui-forms-theme/2", "name": "my_app", "version": "1.0.0", "engine": ">=0.3",
 "base": "gui-theme", "base-variant": "color",
 "sheet": {"path": "my_app.theme.css", "sha256": "..."}}
```

- `base` is a registered theme's ID, as `base_theme` takes, or `none`, as `bare_base`
  chooses. An ID the registry does not hold refuses the package with E608.
- `base-variant` names a variant of the base and needs a `base`. GUI.Theme's one variant
  is `color`, for Color; without it the base is Depth. Another variant, or a variant of
  any other base, refuses the package with E608.
- A manifest without `base` compiles on the base the options choose, as before.

The base is the last package's, for a program theme; a user theme names none.

```cpp
#include <gui_forms/gui_forms.hpp>

gui_forms::ThemeCompileResult onto_classic(gui_forms::ApplicationResources& resources,
                                           const gui_forms::ThemePackage& package) {
    gui_forms::ThemeCompileOptions options{};
    options.controls = gui_forms::stock_control_anatomies();
    options.base_theme = "classic";
    const gui_forms::ThemeLibrary library{};
    return resources.compile_theme_package(package, library, options);
}
```

## The cascade of an application

An application's theme is the base and its packages in order.
`compile_theme_packages`, and `ApplicationResources::compile_theme_packages`, compile
`ThemeCompileOptions::base`, then each package with its imports, as one cascade, so a
later package overrides an earlier one and can read its color roles. The theme is named
after the last package; with no packages it is the base alone. While no application is
current, windows show the process default, `default_compiled_theme()`, the base
`default_theme_base` names, built once. Which theme a control uses is in
[GUI.Forms themes: which theme a control uses](themes.md#which-theme-a-control-uses).

## Errors and warnings

- An **error** refuses the whole theme. Nothing of it is installed, the theme in use
  stays in use, and the images the refused compilation loaded are released.
- A **warning** drops one declaration or one rule; the rest applies.

Every diagnostic has a code (`E409 variable_undefined`), the file, the line and column
(counted in Unicode scalar values), the rule and property where there is one, and one
detail argument.

## Provenance

Every compiled rule keeps where it was written (`ThemeRule::provenance`):

- its layer (`ThemeLayer`): built-in, library pack, project theme, user theme or inline
  code;
- the pack that wrote it: its name and the SHA-256 of its manifest;
- the file, line and column of its first token in its own sheet.

GUI.Forms' base sheet and the packages a program's packages import are library packs;
the program's packages are the project theme. An editor asks where each resolved field
came from with `CompiledThemeRules::resolve_provenance` (a part's primitive parameters,
material fields and recipe fields) or `Theme::provenance` (a control's recipe). The
answer is the winning rule's layer, cascade level, selector, specificity, source and
color origin, or the built-in recipe where no rule set the field. In forced high
contrast, the fields the high-contrast pass draws are its own. Paint never computes
provenance.

## Themes compiled at build time

A program that never compiles a theme at run time can declare `FIXED_THEME` with its
themes. The build compiles each theme with `GUIForms::theme_check --bake` and embeds the
result, which the program reads with no theme language: the program carries no theme
compiler and no theme sheets. Its own theme packages are compiled the same way.

```cmake
gui_forms_theme_bakes(my_app THEMES gui-theme FIXED_THEME)
gui_forms_add_inline_styles(my_app NAMESPACE my_app::styles
  STYLES field_box text_box styles/field.css)
```

- Each theme in `THEMES` must be a package in `assets/themes`. GUI.Theme is baked in
  Depth mode, and in Color mode as well when the program's sources name
  `GuiThemeMode::color`.
- A baked theme keeps the accent it was baked with. It does not follow the host's
  accent.
- The build reads the program's own sources and refuses, naming the file, any call that
  needs the compiler at run time: `compile_theme_package`, `compile_theme_packages`,
  `compile_user_theme`, `compile_installed_theme`, `validate_theme_packages`,
  `set_theme_sheet`, `set_theme_overrides`, an inline style set from a string literal, and
  `follows_host = true`. It also refuses a program theme package added with
  `gui_forms_add_theme` without `BASE`.
- A program theme package added with `BASE` is compiled onto that base when the program
  is built, with the control types its `CONTROLS` files declare, and carried under its
  name (theme.json's `name`). With `BASE gui-theme`, `MODE color` compiles it over
  GUI.Theme's Color, as `ApplicationThemeConfig::mode` does at run time; the default is
  Depth. `gui_forms::read_program_theme_bake("<name>")` makes the theme from it, as
  compiling the package at run time would. The program applies it to a
  window or, with `Control::set_theme_override`, to a subtree.

```cmake
gui_forms_add_theme(my_app themes/my_app FUNCTION my_app_theme NAMESPACE my_app
  BASE windows-professional CONTROLS themes/my_app/controls.decl)
gui_forms_theme_bakes(my_app THEMES gui-theme FIXED_THEME)
```

```cpp
const std::shared_ptr<const gui_forms::Theme> theme = gui_forms::read_program_theme_bake("my-app");
(*panel).set_theme_override(theme);
```
- A compile the build cannot see, such as a style read from a variable or a user theme
  named on the command line, is refused at run time with `E990
  theme_compiler_left_out`, naming the declaration. A bake written by another engine
  version is reported and not read.

`gui_forms_add_inline_styles` compiles inline styles at build time. Each `STYLES` entry
is a function name, a stock control type's id and a CSS file. The file is compiled for
that control type against `THEME` (gui-theme unless named) in `MODE` (depth unless
color). The generated header `<namespace>_inline_styles.hpp`, with `::` written `_`,
declares one function for each style, which returns a `CompiledInlineStyle`.
`Control::set_inline_style` takes it as it takes text. When the theme changes, the
style's baked rules are lowered again for the new theme. Any program can use compiled
inline styles, with or without `FIXED_THEME`.

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| A program-wide look | Set properties on each control, or subclass | A package compiled onto a base |
| Find where a color came from | Read the designer code | `Theme::provenance`, `CompiledThemeRules::resolve_provenance` |
| A bad style value | Exception or silent default at run time | A diagnostic with file, line and column; an error refuses the theme |

## Where it lives

- {src}`include/gui_forms/theme/familiar_themes/familiar_themes.hpp`: `FamiliarTheme` and
  the floor sheets.
- {src}`src/core/theme_language/compiler/`: the compiler.
- {src}`src/core/theme/theme_bake/`: themes and inline styles compiled at build time.
- {src}`cmake/GUIFormsThemeBakes.cmake`: `gui_forms_theme_bakes` and
  `gui_forms_add_inline_styles`.
- {src}`assets/themes/`: the packaged themes.

## See also

- [GUI.Forms themes](themes.md)
- [GUI.Forms theme language](theme-language.md)
- [User themes](user-themes.md)
