# GUI.Forms themes

A program chooses a theme. A form describes the job of each control.
Put colors, relief, fonts and transitions in the theme so a second program
can use the same controls without recreating the treatment. See
[the theme language](theme-language.md) for the sheet syntax and
[user themes](user-themes.md) for application policy.

## The built-in themes

Use `built_in_themes()` to populate a chooser. Display each `title` and save
the corresponding `id`. A row number can change between releases.

| Title | Stable ID | How to use it |
|---|---|---|
| GUI.Theme | `gui-theme` | The default for bare windows and project sheets. Depth and Color both support Light and Night. |

A project without its own floor inherits `ThemeBase::gui_theme`. The Gallery's
project sheet keeps the ID `gallery`. A project can use its own name and
feature roles without giving up the standard controls. The older bases
`ThemeBase::gui_forms` and `ThemeBase::windows_professional` remain available
by explicit request.

## Which colour belongs where?

- **Feature.** The application owns colours that convey identity or content.
  A painting, its palette wells, a game emblem and a warning symbol keep
  their meaning when you change the accent. Keep the colours of a document
  literal. For an interactive label on a feature surface, name its foreground
  and background as a pair and provide a forced-colour fallback.
- **Accent.** In Color, one input chooses a family. Give a checkmark, a
  filled meter, a selected row and a default action different lightnesses
  within that family. The label on the default action still needs to read
  at the lightest point in its face.
- **Chrome.** Set the backdrop and the highlights separately. A trough
  belongs to the backdrop. Its thumb catches light. Only the thumb and the
  hovered end target rise above the track. A stronger accent never implies
  a direct tint across the entire window.

## Selection and pointer feedback

A chosen item stays in effect until the user changes it. Give it a
steady background, even while another row is under the pointer.
Use `selection-field: persistent` in the floor. The pointer can move
or leave the control without changing the choice. The keyboard cursor
has its own cue. In forced colors, retain the system focus treatment.

| Part | Depth | Color |
|---|---|---|
| Selected list row | Blue ground and stronger label | Accent shade and a short leading inset |
| Another row under the pointer | [Dithered field](theme-fills.md#dithered-plates) below the letters | Accent outline |
| Menu command | The field travels with the pointer | The outline travels with the pointer |
| Selected characters | Continuous blue band | Continuous band in the chosen accent family |

Menu commands have no selection to leave behind. A check beside a menu
command can still record a setting. A popup owns its external shadow once.

## Ribbon lighting

The open tab meets the command plane at its light edge. On a closed tab,
put a shallow shade under the top line and let the sloping side cast the
shadow. The outline and the shadow use one curve, including when the tab
starts between device pixels. The commands retain their raised hover
treatment on the plane.

For contextual help, enable `Ribbon::help_button_visible` and handle
`help_button_clicked()`. Tab reaches Help after the last visible tab and
before the commands. Enter or Space requests help for the selected tab.
Shift+Tab moves back along the same path. The stock key uses `ribbon::part(help-button)`
and `ribbon::part(help-label)`. A program that already owns a separate
button in that position can assign the `ribbon-help` class to that button.
The small key catches a reflection across its middle, which turns inward
on press. Ordinary dialog actions keep their softer faces.

## Compound controls

A drop-down editor has a well and an arrow key. Its value stays on the
paper when the key lights up. Match the key by its role in the theme
so a date field, a lookup and an ordinary combo box can share the same
response. Set the corners on the named part that owns the edge.

For example, these rules shape the right end of a date editor. The two
arrow keys meet at a square seam. Only the outer corners take the radius.

```css
date-time-picker::part(drop-down)       { border-radius: 0 4px 4px 0; }
date-time-picker::part(increment-arrow) { border-radius: 0 4px 0 0; }
date-time-picker::part(decrement-arrow) { border-radius: 0 0 4px 0; }
```

Depth gives the keys a blue reflection in Light. Color keeps the face
neutral and gives the operating edge the accent. Compare a closed editor,
an open list, a press and a disabled value. A change in illumination
should leave the layout and the target size intact.

## Choosing the accent

**Depth** uses a fixed blue and gold palette. The default
`build_gui_theme({})` ignores the system accent, including later changes.
Gold identifies a latched tool on the blue ribbon. It stays on that tool
after release. A stand-alone ribbon gallery uses a blue selection.

At night the buttons, editor arrows, scrollbar thumbs and Help key share
the PlaySuite capsule's reflection. Light crosses the short axis of each
scrollbar. The tray stays dark so the thumb's position remains legible.

**Color** takes an accent hint. An outline follows the pointer while
the chosen row keeps its shaded background. The
[color chart](theme-values.md#system-colors) maps close inputs to an
authored hue family. A custom input belongs to the application. Ordinary
buttons have a flat warm-white face in the light scheme and a charcoal
face in the dark scheme. The primary action, value fill, checked switch,
selection and active tool all follow the same chart. Pressing moves the
label and turns the contact shadow inward.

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

To follow system hints in Color, set `follows_host` to true. In the Gallery
use the command strip or **Theme settings**. Switch treatments on **Playback
desk** with an input selected to check that the mix survives. On **Perceptual
depth** inspect the palette roles read from the running theme. The **Show
layout outlines** switch masks the theme's `show-diagnostics` setting in
this window. It has no effect on layout or hit testing.

## Checking the controls together

A program supplies the control and its state. The theme chooses how to
paint it. Keep visual checks on ordinary controls so that the result
carries to other programs.

| Gallery page | What to try |
|---|---|
| **Control spectrum** | Compare the ordinary button, default action and accent action. The default casts a deeper shadow. Only the button designated as default handles the dialog's Enter action. |
| **Open file** | Hover over the ends of the scrollbar. Each arrow gains a face on approach. Filter by type and check that the selection still reaches across the wide list. |
| **Playback desk** | Select Bass and point to Drums. Bass retains its background while Drums gets the hover treatment. Move out of the list to clear it. |
| **Snapshot studio** | Press Help on Home and on View. Each tab gives a different hint. Change the selected tool. Tab and Shift+Tab follow the available commands with a single focus ring. Click the active tab to fold the ribbon, then press Down to open its temporary command plane. Escape dismisses an open command menu before the plane. |
| **Mail desk** | Change folders while editing a reply. Each conversation retains its own draft. Inspect the inner shade of the text fields. |
| **Picture properties** | Drag the scale marker. Its position changes while its face stays fixed. Toggle Favourite and check that the light cap stays distinct from the blue track. |
| **Guided tasks** | Compare the wizard with the standalone step indicator. A check marks a completed step, the progress fill marks the current number, and the remaining numbers use the unfilled track. Click a completed step on either indicator to go back. |
| **Editor preferences** | Try a larger body size, wrap long lines, then revert. The sample retains the text you typed. |

The blue check on the Gallery toolbar opens the [business card](business-card.md).
For [live redraws](debugging.md#the-counters-card), hold **D** and double-click
the check with the secondary mouse button. Repeat to switch it off.

## Compatibility themes

The earlier IDs below are deprecated for new pickers. Explicit calls to
`built_in_theme_named(id)` and `built_in_theme(id)` still resolve them.
Existing clients can also request the Candy and Lodestone builders directly.

| ID | Look | Reference | Color schemes |
|---|---|---|---|
| `gui-forms` | Gui.Prototype, also available as `gui-prototype` | The earlier Plan Paint base | light and derived dark |
| `classic` | Windows 2000 bevels on #d4d0c8 | Windows 2000's standard scheme and frame controls | light |
| `modern-flat` | flat, with unmistakable boundaries, hover and focus | none | light |
| `xp-style` | Luna-like plates with navy frames | XP.css | light |
| `windows7-style` | Aero-like; opaque (no window glass) | 7.css | light |
| `macos-style` | translucent plates with round corners; AppKit's accent default button, checked wells and drop button | Puppertino, AppKit | light and dark |
| `windows-professional` | the stock Windows-familiar theme (above) | Windows 2000, Office 2003 and 2007, Windows 10 | light and dark |
| `glossy-messenger` | the lavender instant-messenger look of the late 2000s: warm off-white stock, a glass menu bar in the caption's purple, lilac rows and tabs | screenshots of a 2009 desktop messenger, sampled pixel by pixel; no names, logos or icons | light |
| `gui-professional` | Tinted frame, silver tools, blue selected records and gold active commands | Windows professional, glossy messenger and Pocket Reference | light and dark |
| `gui-material` | One softly lit window, exterior contact rims and a calibrated selection marker | Modern flat and the Nacre relief studies | light and dark |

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
`src/core/theme/built_in_themes`. The build registers the packages it finds.
The chooser lists current registrations by `order` and then by ID.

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
4. the built-in default, GUI.Theme in Depth (`gui-theme`).

A user theme the program allows replaces or extends the program's theme in
the resources ([User themes](user-themes.md)).
