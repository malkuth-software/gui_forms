# GUI.Forms themes

A theme decides how every control looks: its faces, borders, colors, fonts
and motion. Themes are written in a subset of CSS. The program chooses its
theme. A form never does: a form names roles with `classes`, and the theme
gives each role its look. This page is the task guide. [The theme
language](theme-language.md) is the reference for everything a sheet may say.

There are three ways to give a program its look, and they combine:

1. Use a **built-in theme** as it is: GUI.Forms' own (`gui-forms`, the
   default), the Windows-familiar `windows-professional`, or one of the
   familiar themes.
2. Write a **theme package**: a sheet compiled onto a base, for the program's
   own roles and adjustments.
3. Let the user pick a **user theme**, which the program allows and checks
   ([User themes](user-themes.md)).

## The built-in themes

`gui-forms` is GUI.Forms' own theme, light and dark, and the default: a
window shows it until the program chooses another, and packages compile onto
it unless the base (`ApplicationConfig::theme.base`,
`ThemeCompileOptions::base`, or `GF_THEME_BASE_WINDOWS_PROFESSIONAL` in the
C ABI) names `windows-professional`, the stock Windows-familiar theme, light
and dark. Both are written in the theme language: their control families
come from a floor sheet of `:family()` blocks, read once into the theme's
recipes when it is first built, and the parts the GUI.Forms theme engine paints (strips,
tabs, the ribbon, scroll bars, headers, docking captions) from a parts sheet
that is the first sheet of every package compiled onto them.

`windows-professional` blends Windows 2000 (raised push buttons and sunken
fields, softened), Office 2003 (blue-silver tool strips and menu bars,
orange-gold command highlights, gradient title strips on headers and
docking captions) and Office 2007 (light blue ribbon tabs and command plane,
a restrained split gloss, rounded highlights), touched toward Windows 10:
crisp one-unit borders, low saturation, flat large surfaces and a solid
focus rectangle, with depth kept in gentle gradients and shadows. Its text
is Selawik, the bundled Segoe UI-like face, at 12 px (`font-family: Selawik`).

The **familiar themes** recreate looks that Windows and macOS users
recognize. They are written in the theme language, and none of them uses a
vendor's bitmaps:

| ID | Look | Reference | Color schemes |
|---|---|---|---|
| `classic` | Windows 2000 bevels on #d4d0c8 | Windows 2000's standard scheme and frame controls | light |
| `modern-flat` | flat, with unmistakable boundaries, hover and focus | none | light |
| `xp-style` | Luna-like plates with navy frames | XP.css | light |
| `windows7-style` | Aero-like; opaque (no window glass) | 7.css | light |
| `macos-style` | translucent plates with round corners; AppKit's accent default button, checked wells and drop button | Puppertino, AppKit | light and dark |
| `windows-professional` | the stock Windows-familiar theme (above) | Windows 2000, Office 2003 and 2007, Windows 10 | light and dark |
| `glossy-messenger` | the lavender instant-messenger look of the late 2000s: warm off-white stock, a glass menu bar in the caption's purple, lilac rows and tabs | screenshots of a 2009 desktop messenger, sampled pixel by pixel; no names, logos or icons | light |
| `lodestone` | self-adjusting: layers, states, text and accent derived from one color by the perceptual depth rules; `build_perceptual_theme` builds it from any color | none | light and dark |
| `candy` | one dye washed over white paper, every surface the accent at a strength; `build_candy_theme` builds any dye, and as a program theme it follows the host's accent | a 2009 desktop messenger's lavender chrome | light |
| `gui-material` | one near-neutral plane with a faint blue-green bias, shelves sunk into it, and illuminated keys lit by a soft green lamp; `build_gui_material_theme` builds it from a seed | none | light and dark |
| `nacre` | a creased pearl-and-paper sheet over its keys: one matte paper ground, satin keys seated above it, blue-slate ink and a sea-teal accent | the Nacre material study (Pocket Reference, Mockups) | light |
| `euclid` | a chalk construction on a school slate: one dusted green board, keys and wells drawn in chalk, sky blue, yellow and rose accents | the Euclid material study (Pocket Reference, Mockups) | light and dark (one board) |

The reference systems' faces are not bundled: each of these themes
draws its controls in the bundled body face at the reference size (11 px for
Tahoma 8 pt in `classic`, `xp-style` and `glossy-messenger`, 12 px for Segoe UI 9 pt in
`windows7-style`, 13 px for the macOS system face).

```cpp
#include <gui_forms/gui_forms.hpp>

namespace gf = gui_forms;

void show_classic(gf::Application& application) {
    const std::shared_ptr<const gf::Theme> classic = gf::familiar_theme(gf::FamiliarTheme::classic);
    (*application.resources()).set_theme(classic);   // every window sharing the resources
}
```

- `familiar_theme_named("xp-style")` finds a theme by its ID, and
  `familiar_theme_id` gives the ID back.
- Each theme is built on first use and kept for the life of the program.
  `familiar_theme_build` also returns the build's diagnostics and its measured
  work.
- A light-only theme shows its light records in a dark color scheme. High
  contrast is derived for every theme from its color roles.
- Where a reference color would put an enabled control below the contrast
  gate (4.5:1 for text, 3:1 for boundaries, glyphs and focus), the color is
  changed to meet it, and the sheet's comment names each change. Disabled
  controls keep the reference's colors, as WCAG exempts inactive
  components.
- A familiar theme is a theme a window shows, not a base a package compiles
  onto. To show one in a single window, call `window.set_theme(theme)`.

## A theme package

A package is a directory with a manifest and a sheet:

```text
themes/my_app/
  theme.json
  my_app.theme.css
```

```json
{
  "format": "gui-forms-theme/1",
  "name": "my_app",
  "version": "1.0.0",
  "engine": ">=0.3",
  "sheet": {"path": "my_app.theme.css", "sha256": "<the sheet's SHA-256>"}
}
```

A manifest may also give `title`, the name a program shows for the theme;
`order`, a whole number below 10^9; and `accent`, the `#rrggbb` colour the
theme is written in. The themes GUI.Forms ships are the folders in
`assets/themes` and, for the themes written in C++, one file each in
`src/core/theme/built_in_themes`. The build registers every one it finds
(`built_in_themes()`), listed by `order` and then by name, so adding or
removing a folder or a file is the whole change.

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
draws in that family. The families are `window`, `panel`, `card`, `button`,
`accent-button`, `command-button`, `choice`, `editor`, `menu-item`,
`selection`, `progress`, `tool-tip`, `link` and `visited-link`. A family rule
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
                          [BASE gui-forms|windows-professional] [WARNINGS_AS_ERRORS])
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
your packages in order. A later package overrides an earlier one and may read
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

A package compiled onto `gui-forms` writes its colors in light terms only.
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

## User colour overrides

`ThemeOverrides` writes a user's colour choices as typed values, at two levels:

- **Roles.** `set_role_colour(ColourRole, foreground, background)` redefines one colour
  role. Every slot drawn from the role follows it, including the hover, focus, pressed,
  dragged and disabled slots, which follow the theme's one state rule
  ([State colours from one rule](theme-compilation.md#state-colours-from-one-rule)).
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
4. the built-in default theme, GUI.Forms' own (`gui-forms`).

A user theme the program allows replaces or extends the program's theme in
the resources ([User themes](user-themes.md)).
