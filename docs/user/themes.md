# GUI.Forms themes

A program chooses a theme; a form names what each control is for. Colors,
relief, fonts and transitions live in the theme, so a second program gets the
same treatment from the same controls. In WPF terms a theme is a merged
`ResourceDictionary` of control templates and visual states, except that it
never names a control class and ships no compiled code. See
[the theme language](theme-language.md) for the sheet syntax and
[user themes](user-themes.md) for application policy.

## GUI.Theme

GUI.Forms ships two themes for current programs: GUI.Theme (`gui-theme`) and
[Classic](#classic) (`classic`). GUI.Theme is the default for a bare window and
the base every package compiles onto. It draws the stock controls of the
Gui.Prototype base on a flat structure with GUI.Forms' depth model: lit faces,
sunk wells and dithered light fields in place of uniform gradients.

| | Depth | Color |
|---|---|---|
| Palette | fixed blue and gold | one accent family from a chart |
| System accent | ignored | followed when `follows_host` is true |
| Latched tool | gold plate | accent shade |
| Pointer over a row | dithered field under the letters | accent outline |
| Schemes | light and night | light and night |

Build either treatment with `build_gui_theme`:

```cpp
#include <gui_forms/gui_forms.hpp>

void choose_color(gui_forms::Application& application) {
    const gui_forms::GuiThemeSeed choice{
        .accent = gui_forms::Color::rgba(220, 55, 106),
        .follows_host = false,
        .mode = gui_forms::GuiThemeMode::color};
    const gui_forms::PerceptualThemeBuild built = gui_forms::build_gui_theme(choice);
    if (built.build.diagnostics.empty() && built.build.theme) {
        (*application.resources()).set_theme(built.build.theme);
    }
}
```

`build_gui_theme({})` is Depth and ignores the system accent, including later
changes. In Color, `follows_host` rebuilds the theme on
`system_colour_hints_changed`; the [color chart](theme-values.md#system-colors)
maps a hint to an authored hue family, and each surface takes its own
lightness within that family.

A chooser lists `built_in_themes()`: show each `title` and save its `id`,
never a row number. A project without its own floor inherits
`ThemeBase::gui_theme`; the Gallery's project sheet keeps the ID `gallery`.
`ThemeBase::gui_forms` and `ThemeBase::windows_professional` are
chosen by explicit request.

## Which color belongs where

- **Feature.** The application owns colors that carry identity or content:
  a painting, its palette wells, a game emblem, a warning symbol. They keep
  their meaning when the accent changes. For an interactive label on a
  feature surface, name its foreground and background as a pair and give a
  forced-color fallback.
- **Accent.** In Color one input chooses a family. A check mark, a filled
  meter, a selected row and a default action each take a different
  lightness within it. The label on the default action must read at the
  lightest point of its face.
- **Chrome.** Set the backdrop and the highlights separately. A trough
  belongs to the backdrop; its thumb catches light. Only the thumb and the
  hovered end target rise above the track. A stronger accent never tints
  the whole window.

## Selection and pointer feedback

A chosen item stays chosen until the user changes it, so it keeps a steady
background while another row is under the pointer (`selection-field:
persistent` in the floor, the default). The keyboard position has its own
cue; forced colors keep the system focus treatment.

| Part | Depth | Color |
|---|---|---|
| Selected list row | blue ground and stronger label | accent shade and a short leading inset |
| Another row under the pointer | [dithered field](theme-fills.md#dithered-plates) below the letters | accent outline |
| Menu command | the field follows the pointer | the outline follows the pointer |
| Selected characters | continuous blue band | continuous band in the accent family |

A menu command has no selection to leave behind; a check beside it still
records a setting. A popup owns its outer shadow once.

## Ribbon

The open tab meets the command plane at its light edge. A closed tab takes a
shallow shade under its top line, and its sloping side casts the shadow; the
outline and the shadow share one curve, also when the tab starts between
device pixels. Commands keep their raised hover on the plane. In Depth a
latched tool on the blue ribbon is gold and stays gold after release; a
stand-alone ribbon gallery selects in blue.

For contextual help, set `Ribbon::help_button_visible` and handle
`help_button_clicked()`. Tab reaches Help after the last visible tab and
before the commands; Enter or Space requests help for the selected tab, and
Shift+Tab walks back along the same path. The stock key is
`ribbon::part(help-button)` with `ribbon::part(help-label)`; a program that
already has its own button there gives it the `ribbon-help` class.

## Compound controls

A drop-down editor is a well and an arrow key. Its value stays on the paper
while the key lights. Style the key by its role so a date field, a lookup and
a combo box respond alike, and set corners on the named part that owns the
edge. Here the two arrow keys of a date editor meet at a square seam and only
the outer corners round:

```css
date-time-picker::part(drop-down)       { border-radius: 0 4px 4px 0; }
date-time-picker::part(increment-arrow) { border-radius: 0 4px 0 0; }
date-time-picker::part(decrement-arrow) { border-radius: 0 0 4px 0; }
```

In Depth the keys take a blue reflection in light. In Color the face stays
neutral and the operating edge takes the accent. A change of illumination
never changes layout or target size. In the night scheme the buttons, editor
arrows, scroll bar thumbs and the Help key share one capsule reflection,
lit across each thumb's short axis, over a dark tray so the thumb's position
stays legible.

The devkit's [Gallery theme review](https://github.com/malkuth-software/gui_forms_devkit/blob/main/docs/building-the-programs.md#pages-that-exercise-the-theme)
lists the Gallery pages that exercise these treatments together.

## Classic

Classic (`classic`) is the Windows 2000 look: the standard scheme's system
colors on #d4d0c8, buttons bevelled by four inner lines, and a dotted focus
rectangle, after Windows 2000's frame controls. It is light only; a dark color
scheme resolves its light records, and high contrast is derived from the role
model as for every theme. A program applies it as any built-in theme:

```cpp
#include <gui_forms/gui_forms.hpp>

void choose_classic(gui_forms::Application& application) {
    (*application.resources()).set_theme(gui_forms::built_in_theme("classic"));
}
```

## Compatibility themes

The IDs below are deprecated and absent from `built_in_themes()`.
`built_in_theme_named(id)` and `built_in_theme(id)` resolve them for saved
settings and existing programs, and `build_candy_theme` and
`build_perceptual_theme` build Candy and Lodestone. GUI.Forms does its best not
to make breaking changes, it is moving toward a stable ABI, and there have been
few changes since 1.0.

| ID | Look | Reference | Color schemes |
|---|---|---|---|
| `gui-forms` | Gui.Prototype, also `gui-prototype` | none | light and derived dark |
| `modern-flat` | flat, with unmistakable boundaries, hover and focus | none | light |
| `xp-style` | Luna-like plates with navy frames | XP.css | light |
| `windows7-style` | Aero-like; opaque (no window glass) | 7.css | light |
| `macos-style` | translucent plates with round corners; AppKit's accent default button, checked wells and drop button | Puppertino, AppKit | light and dark |
| `windows-professional` | the Windows-familiar stock theme: raised buttons, sunken fields, blue-silver strips, Selawik at 12 px | Windows 2000, Office 2003 and 2007, Windows 10 | light and dark |
| `glossy-messenger` | the lavender instant-messenger look of the late 2000s: warm off-white stock, a glass menu bar in the caption's purple, lilac rows and tabs | screenshots of a 2009 desktop messenger, sampled pixel by pixel; no names, logos or icons | light |

## A theme package

A package is a directory with a manifest and a sheet:

```text
themes/my_app/
  theme.json
  my_app.theme.css
```

```json
{
  "format": "gui-forms-theme/2",
  "name": "my_app",
  "version": "1.0.0",
  "engine": ">=0.3",
  "sheet": {"path": "my_app.theme.css", "sha256": "<the sheet's SHA-256>"}
}
```

A manifest may also give `title`, the name a program shows for the theme;
`order`, a whole number below 10^9; `accent`, the `#rrggbb` color the
theme is written in; `deprecated`, `true` for a theme kept only for
saved settings; and `base`, the base the package compiles onto, a
registered theme's ID or `none`, with `base-variant` for a variant of it
(`color` for GUI.Theme Color), as
[theme compilation](theme-compilation.md#bases) describes. The themes GUI.Forms ships are the folders in
`assets/themes` and, for the themes written in C++, one file each in
`src/core/theme/built_in_themes`, whose registration sets `.deprecated`.
The build registers what it finds. `built_in_themes()` lists every
registration not marked deprecated, by `order` and then by ID;
`built_in_theme_named` resolves every registration. No list of IDs is kept
in code.

The sheet styles the roles your forms name and adjusts the base:

```text
/* The palette: color roles, never literal text colors, so that forced
   high contrast can replace each one by its meaning. */
:root {
  ink-on-paper: #182d42 on #ffffff;
  muted-ink-on-paper: #5b6b79 on #ffffff;
}

.heading { color: role(ink-on-paper); font-family: content; font-size: 18px; font-weight: 700; }
.muted { color: role(muted-ink-on-paper); }

/* A part of a control, in a state. */
button.default-action::part(face):hover { scale: 1.02; transition: scale 90ms ease; }

/* Every accent button, whatever control draws it. */
:family(accent-button) { border-radius: 6px; }

/* Ancestors: the descendant and child combinators. */
#settings\.root > button::part(face) { border-radius: 4px; }
```

### Selectors

A selector names one part of one control:

- **Type, ID, class.** A control type (`button`, `track-bar`), a stable ID
  (`#settings\.ok`, with the dots escaped) or a class (`.heading`).
- **Parts.** A part (`::part(face)`) or a part role (`::role(face)`).
- **States.** A state (`:hover`, `:checked`, `:disabled`,
  `:state(drag-proximate)`), or a custom state the control type declares
  for itself (`button::part(face):state(danger)`,
  `indicator-lamp::part(lens):state(on)`). See
  [Theme language](theme-language.md) for the custom states.
- **Ancestors.** Up to eight ancestors, joined by whitespace or `>`. An
  ancestor names only a type, an ID and classes.
- **Grouping.** `:is()`, `:where()` and `:not()`.

`:family(<name>)` selects a **control visual family**: the parts any control
draws in that family ([the families](theme-language.md#selectors)). A family rule
reaches every control that draws the family, including your own controls and
the parts of compound controls. That is how the built-in themes are written.
A font property in a family rule is dropped with a warning, because fonts are
resolved per control.

Specificity and origins follow CSS; the table and what is refused are on
[The theme language](theme-language.md#selectors).

### Building the package in

`gui_forms_add_theme` embeds the package in the program and checks it against
your forms:

```cmake
gui_forms_add_theme(my_app themes/my_app FUNCTION my_app_theme NAMESPACE my_app
                    FORMS forms/main.form forms/settings.form)
```

The build fails when the manifest's hash does not match the sheet, or when a
stable-ID selector names no object of the listed forms: a rule that names
nothing styles nothing. The generated header declares
`gui_forms::ThemePackage my_app::my_app_theme()`.

### Checking it at build time

Add `CHECK` to `gui_forms_add_theme`, or call `gui_forms_add_theme_check`
yourself, to compile the theme while the program builds. A bad sheet then
fails the build with its diagnostics, before `Application::create` would
refuse it at run time:

```cmake
gui_forms_add_theme(my_app themes/my_app CHECK FUNCTION my_app_theme NAMESPACE my_app
                    FORMS forms/main.form)
# or, for several packages compiled as one cascade, in order:
gui_forms_add_theme_check(my_app themes/base themes/my_app
                          [BASE gui-theme|gui-forms|windows-professional] [WARNINGS_AS_ERRORS])
```

The check runs `GUIForms::theme_check` (built and installed with
`GUI_FORMS_BUILD_FORM_COMPILER`). It compiles the packages onto the base, with
the stock control types and the built-in effects, the same way the
application will. It prints each finding as
`<file>:<line>:<column>: error E406 keyword_unknown: ...` and reruns only
when a package changes. Warnings are printed and pass unless you add
`WARNINGS_AS_ERRORS`.

A package that imports another (`@import "gost-paints";`) finds it among the
installed packages, the `ThemeLibrary` your program fills
(`ApplicationThemeConfig::library`), not among the packages of the cascade.
Name those packages with `LIBRARY`; the check installs them and compiles
each only where it is imported:

```cmake
gui_forms_add_theme(my_app themes/industrial CHECK LIBRARY themes/gost_paints
                    FUNCTION industrial_theme NAMESPACE my_app)
```

On the command line the same is `--library <package directory>`, once per
package:

```sh
gui_forms_theme_check --library themes/gost_paints themes/industrial
```

Without it the import is refused with `E603 import_not_installed`, and the
check says which option supplies it.

A package that names your own control types, their registered style
properties or your own primitives needs their declarations: name a control
declarations file with `CONTROLS` (`--controls <file>` on the command
line). The check compiles with your types beside the stock ones and your
primitives beside the built-in ones
([Custom controls](custom-controls.md#declarations-tools-can-read)):

```cmake
gui_forms_add_theme_check(my_app themes/plant CONTROLS my_app.controls)
```

A test checks a package with the same compiler, without a window or an
application:

```cpp
const std::array<gf::ThemePackage, 1> packages{my_app::my_app_theme()};
gf::ThemeCompileOptions options{};
options.controls = gf::stock_control_anatomies();
options.effects = &gf::built_in_effect_registry();
const gf::ThemeValidation validation =
    gf::validate_theme_packages(packages, gf::ThemeLibrary{}, options);
for (const gf::ThemeCompileDiagnostic& finding : validation.diagnostics) {
    std::cerr << gf::format_theme_diagnostic(finding) << '\n';
}
// validation.valid is false when the theme would be refused.
```

### Compiling it

The application compiles its theme once, when it is created: the base, then
your packages in order. A later package overrides an earlier one and can read
its color roles.

```cpp
gf::ApplicationConfig config{};
config.theme.base = gf::ThemeBase::gui_forms;
config.theme.packages.push_back(my_app::my_app_theme());
gf::ApplicationCreateResult created = gf::Application::create(std::move(config));
if (!created) {
    // created.error is theme_refused: created.findings hold each diagnostic
    // (code, file, line, column, rule and property).
}
```

- An **error** refuses the whole theme, and nothing of it is installed.
- A **warning** drops one declaration or one rule. The rest applies, and
  `findings` lists each warning.

A project compiled on GUI.Theme inherits the authored Night palette.
Use `@media (prefers-color-scheme: dark)` for feature pairs whose background
changes in the dark. The base and the project can each declare 32 roles.
Use distinct names for the two sets.

A package compiled explicitly onto `gui-forms` writes its colors in light terms only.
Its dark variant is derived by the same rule as the base's.

Without an application, as in a test, compile against a window's resources
and select the result:

```cpp
gf::ThemeCompileOptions options{};
options.controls = gf::stock_control_anatomies();
gf::ThemeCompileResult compiled =
    (*window.resources()).compile_theme_package(my_app::my_app_theme(), gf::ThemeLibrary{}, options);
if (compiled.succeeded()) window.set_theme(compiled.theme());
```

## User color overrides

`ThemeOverrides` writes a user's color choices as typed values, at two levels:

- **Roles.** `set_role_colour(ColourRole, foreground, background)` redefines one color
  role. Every slot drawn from the role follows it, including the hover, focus, pressed,
  dragged and disabled slots, which follow the theme's one state rule
  ([State colors from one rule](theme-compilation.md#state-colors-from-one-rule)).
- **Slots.** A `ThemeOverrideTarget` with `family` set addresses one family, part and
  state, as the theme language writes `:family(button)::part(face):active`. A slot that
  is set is used as set, a state slot included. Every unset slot follows the rule.

`package(name)` gives the overrides as the last of the program's packages
(`compile_theme_packages`), one cascade with the theme, so a role reaches every family
that reads it. `user_theme_files(name)` gives them as a user theme for
`ApplicationResources::compile_user_theme` and `set_user_theme`. A layered user theme's
slots stand over the program's, but its roles reach only its own rules, because a layered
user theme reads none of the program's values. Under `replaces_program_sheet` it is the
program theme, roles included. `Control::set_theme_overrides` applies the same entries
to one control's subtree. WPF and WinUI give the same reach only by
replacing a control's template brushes key by key. Here a role reaches every family that
reads it, and a slot reaches only itself.

## Which theme a control uses

A control uses the first theme it finds in this order:

1. its own override (`Control::set_theme_override`);
2. its window's (`SurfaceRoot::set_theme`);
3. the application's resources (`ApplicationResources::set_theme`);
4. the built-in default, GUI.Theme in Depth (`gui-theme`).

A user theme the program allows replaces or extends the program's theme in
the resources ([User themes](user-themes.md)).
