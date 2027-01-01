(user-themes)=
# User themes

A user theme is a sheet a program's user writes, in the same language as the program's
own theme. By default it is layered under the program's theme: it fills in what the
program leaves unset and can override the program's ordinary declarations with
`!important`, but never its `!important` ones, never forced high contrast, and never
below 0.5 opacity. Every GUI.Forms program takes a user theme from its command line with
no code of its own. Windows Forms has no counterpart; a user restyles a Windows Forms
program only through the system's colors.

## Files

A user theme is a main file `themes/<name>.css` and an optional folder `themes/<name>/`
beside it. The main file opens with a header, which makes it a theme:

```css
@theme { version: "1.0.0"; author: "A. User"; engine: ">=0.3"; }
button::part(face) { background-color: #2b3a4a !important }
```

The header is the sheet's first item (`E207` elsewhere). Its descriptors are strings,
and `engine` is a bound, as in a manifest (`">=0.3"`). In the folder:

- top-level `.css` files are further sheets of the theme, loaded before the main file in
  filename order, or where an `@import "editor.css";` names one;
- top-level `.png` and `.svg` files are images (`url("resource:wood.png")`);
- `icons/<identifier>.png` (or `.svg`) overrides one of the program's icons.

`@import "<package>"` imports one of the program's own theme packages.
`compile_user_theme` compiles the files a host read.

## SVG files and stock icons

An SVG file is read the way the property that names it uses it, not by the folder it sits
in. Named by an image property (`background-image`, `border-image`, `mask-image`), it is
drawn once, in its own colors, at twice its intrinsic size, at most 1024 pixels a side.
Named in `@stock-icons`, it replaces one stock icon variant, keeps only its geometry and
takes the icon's colors, as the stock icon would, so dark schemes and high contrast
follow:

```css
@stock-icons { outline-24-academic-cap: url("resource:cap.svg"); }
```

Each declaration's name is the variant, `<style>-<grid>-<name>`: `outline` or `solid`,
then 16, 20 or 24, then the icon's name. A variant the stock set does not hold warns
`W501`, and a file that does not read as vectors, or draws nothing on the grid, warns
`W503`; the stock icon stays. One file may serve both uses. Theme packages write the same
at-rule.

## Program icons

A program's icons are registered with an identifier, segments of lowercase letters,
digits and dashes joined by `.` (`toolbar.save`, `ApplicationResources::register_icon`),
and each may be marked fixed, for an icon such as a security indicator. A user theme's
`icons/toolbar.save.png` replaces that icon (`ApplicationResources::icon`) when it
decodes, is at most 1024 by 1024 pixels and 1 MiB, and is not fully transparent. Any
other icon file is a warning and is ignored: one naming no program icon (`W501`), one
replacing a fixed icon (`W502`), and one breaking those limits (`W503`).

## Policy

`ApplicationResources::set_user_theme_policy` sets the program's `UserThemePolicy`:

| Policy | A user theme |
|---|---|
| `layered` (the default) | applies its ordinary declarations only where the program declares nothing for that property of that part, and its `!important` ones over the program's ordinary declarations, never over the program's own `!important` ones |
| `replaces_program_sheet` | takes the program sheet's place, compiled onto the program's base |
| `refused` | is ignored, with a warning |

Forced high contrast stands over every user declaration, and a user theme's opacity is at
least 0.5, so no user theme hides a control.

## Finding and exporting themes

`scan_user_themes` reads, at launch, the `themes/` folder beside the program and the
per-user one (`per_user_theme_folder`, under the platform's configuration folder); the
per-user theme wins a name. It reads at most 64 themes a folder and compiles each into the
program's resources (`ApplicationResources::compile_user_theme`), so a list can show the
themes that compile and the refused ones with their diagnostics. A `.css` file without
the header is no theme, and the scan's log says so.

`read_theme_command_line` reads `--theme <name>`, `--theme built-in` and
`--export-themes [folder]`; `select_user_theme` applies the choice before the first
window. `export_user_themes` writes the program's own packages as user themes, each a
verbatim copy that changes nothing until edited, with the overridable icons and a
`README.txt`, and never overwrites a file.

## A theme from the command line

Every GUI.Forms program, C++ or through the C ABI, takes a theme from the command line it
was started with:

```text
program --theme built-in          no user theme
program --theme harbour           the user theme `harbour`
program --theme my-colors.css     that sheet, read as a user theme
```

A value ending in `.css` (in any case) or holding a path separator is a sheet's path;
`built-in` is no user theme, a way back that reads no file; any other value is a user
theme's name, found in the `themes/` folder beside the program or the per-user one. The
program's name is its executable's file name without the extension. A sheet named this
way needs no `@theme` header. The environment variable `GUI_FORMS_THEME_SHEET` takes the
same values, for a program started without `--theme`.

The command line wins over the environment. Either is a user theme: it stands for that
run only where the program's `UserThemePolicy` is `replaces_program_sheet`, and then it
replaces the program's own choice (its saved setting, selected with `set_user_theme`).
Under `layered` and `refused` the request is ignored by policy and the log says so,
so a launch option never changes a theme the program or
its user chose against the program's policy. The request is read when the application is
made and settled when its first window is made, after the program has chosen its policy
(C ABI: `themes.set_user_theme_policy`).

A request that cannot be met is never applied: a sheet that does not compile, a file that
does not read, a name no theme has, or a malformed command line (`--theme` without a
value, or given twice). Its findings go to stderr as `path:line:column: error code ...`,
and the program runs on its own theme. `ApplicationResources::theme_request_report` (C
ABI: `themes.theme_request`) says what the request did.

The options stay in the process's arguments: the platform hands a program its argument
vector before any library code runs, and GUI.Forms does not rewrite it. A program that
parses its own arguments takes them without the theme options from `program_arguments`. The Gallery's own option
for its base is `--theme-base gui-theme|gui-forms|windows-professional`; GUI.Theme is the default.

## See also

- [GUI.Forms themes](themes.md)
- [GUI.Forms theme language](theme-language.md)
- [Theme light maps, generators and effects](theme-light-maps.md#effects): how a user
  theme's effects are checked.
