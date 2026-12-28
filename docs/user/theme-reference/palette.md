(theme-reference-palette)=
# GUI.Forms theme palette

A theme's palette gives each color role its colors. Rules read a role with `role()`, and
forced high contrast replaces a role's color by what the role means, so a theme written
in roles stays readable in every scheme. The palette is written in `:root` blocks. The
notation is defined in [GUI.Forms theme reference](index.md#notation). The roles are
declared in {src}`include/gui_forms/theme/theme_rules/theme_rules.hpp` and read by
{src}`src/core/theme_language/compiler/theme_compiler.cpp`.

## Grammar

```text
palette-block  = ":root" "{" { palette-entry } "}" ;
palette-entry  = pair-role ":" color "on" color [ layer ] ";"
               | single-role ":" color [ layer ] ";"
               | "--" name ":" { token } ";"
               | "color-scheme" ":" ( "light" | "dark" | "light" "dark" | "dark" "light" ) ";"
               | "color-roles" ":" app-role "from" built-in-role { "," app-role "from" built-in-role } ";"
               | "reserved" ":" ident ( color | "role(" role [ "foreground" | "background" ] ")" ) ";" ;
layer          = "layer(" ( "back" | "surface" | "raised" | "overlay" | "ink" | "accent" ) ")" ;
```

- A palette block's selector is `:root` and nothing else. `:root` in any other selector
  (`:root.dark`, `:root, button`) is an unknown name, W106.
- `:root` blocks stand at the top level or inside `@media`; a sheet may hold any number.
- A pair role (`ink-on-paper`) takes a foreground, `on`, and a background. A single role
  (`chrome`) takes one color. Any other shape is E402 `<color> on <color>` or
  `one color`.
- A role's color is any [color form](values.md#colors) but `role()`, which is E405
  `role() in a palette`, and `currentcolor`, which is E402 `one color`. `var()` reads custom properties; one that varies by selector is
  E416 there.
- `layer(...)` comes last and tags the role with its layer of depth
  ([Theme depth checks](../theme-depth-checks.md#layers)); anywhere else it is E402
  `<colors> layer(<layer>), last`, and an unknown layer E406. Only unconditional
  declarations record a layer.
- `!important` on any palette declaration but a custom property is E405
  `!important in the palette`.
- Any other property in a palette block is W107 `<name> in the palette`, and dropped.
  A name that is no role (`paper`) is such a property.
- The base sheet declares every built-in role. A package's declaration of a role
  replaces the base's, because the package's text follows it.

## The built-in roles

The first 17 are pairs, a foreground on a background; the other 9 are single colors: the
relief ramp, the lines, and focus, which stands on any surface. Each role belongs to one
high-contrast class. The last column is the pair the role gives an application role
read in code under forced high contrast (background, then foreground for a pair).

| Role | Pair | High-contrast class | High-contrast pair (an application role) |
|---|---|---|---|
| `ink-on-paper` | yes | ink | WindowText on Window |
| `muted-ink-on-paper` | yes | ink | WindowText on Window |
| `ink-on-soft-paper` | yes | ink | WindowText on Window |
| `ink-on-chrome` | yes | ink | ButtonText on ButtonFace |
| `ink-on-chrome-low` | yes | ink | ButtonText on ButtonFace |
| `ink-on-near-white-stock` | yes | ink | WindowText on Window |
| `selection-ink-on-selection` | yes | inverse | HighlightText on Highlight |
| `ink-on-gold` | yes | ink | WindowText on Window |
| `on-accent-on-accent` | yes | inverse | HighlightText on Highlight |
| `signal-on-paper` | yes | ink | WindowText on Window |
| `success-on-paper` | yes | ink | WindowText on Window |
| `pending-ink-on-tint` | yes | ink | WindowText on Window |
| `invalid-ink-on-tint` | yes | invalid | the invalid color on Window |
| `disabled-ink-on-chrome` | yes | disabled | GrayText on ButtonFace |
| `disabled-ink-on-paper` | yes | disabled | GrayText on Window |
| `phosphor-on-instrument-black` | yes | ink | WindowText on Window |
| `command-link-ink-on-paper` | yes | ink | WindowText on Window |
| `chrome-highlight` | no | plate | ButtonFace |
| `chrome` | no | plate | ButtonFace |
| `chrome-middle` | no | plate | ButtonFace |
| `chrome-low` | no | plate | ButtonFace |
| `ordinary-line` | no | line | WindowText |
| `dark-line` | no | line | WindowText |
| `shadow` | no | plate | ButtonFace |
| `selection-line` | no | cue | HotLight |
| `focus` | no | cue | HotLight |

A `role()` read in a rule takes the part's state palette instead, so that a pressed or
selected part inverts:

- **ink** pairs: the foreground is the state's text, or its edge in an edge position;
  the background is the state's plate (ButtonFace at rest, Highlight when selected or
  pressed);
- **line**: the state's edge (WindowText; HotLight when hot or pending; the invalid color;
  the disabled edge);
- **plate** (the chrome ramp and `shadow`): the state's plate;
- **cue**: `focus` is the state's focus color; `selection-line` is HotLight;
- **disabled**: GrayText on the plate;
- **invalid**: the invalid color on the plate;
- **inverse** (the selection and on-accent pairs): HighlightText on Highlight.

An application role read in code uses the sheet's `(forced-colors: active)` variant where
the sheet has one.

A palette declaring every built-in role:

```css
:root {
  ink-on-paper: #1b1b1b on #ffffff;
  muted-ink-on-paper: #5c5c5c on #ffffff;
  ink-on-soft-paper: #1b1b1b on #f9f9f9;
  ink-on-chrome: #1b1b1b on #f3f3f3;
  ink-on-chrome-low: #1b1b1b on #e5e5e5;
  ink-on-near-white-stock: #1b1b1b on #fbfbfb;
  selection-ink-on-selection: #ffffff on #0067c0;
  ink-on-gold: #1b1b1b on #f2c94c;
  on-accent-on-accent: #ffffff on #0067c0;
  signal-on-paper: #c42b1c on #ffffff;
  success-on-paper: #0f7b0f on #ffffff;
  pending-ink-on-tint: #5c3c00 on #fff4ce;
  invalid-ink-on-tint: #8a1c12 on #fde7e9;
  disabled-ink-on-chrome: #a0a0a0 on #f3f3f3;
  disabled-ink-on-paper: #a0a0a0 on #ffffff;
  phosphor-on-instrument-black: #39ff14 on #050805;
  command-link-ink-on-paper: #003e92 on #ffffff;
  chrome-highlight: #ffffff;
  chrome: #f3f3f3;
  chrome-middle: #e0e0e0;
  chrome-low: #c8c8c8;
  ordinary-line: #d1d1d1;
  dark-line: #8a8a8a;
  shadow: #00000040;
  selection-line: #0067c0;
  focus: #000000;
}
```

## Application roles

```text
color-roles = "color-roles" ":" app-role "from" built-in-role { "," app-role "from" built-in-role } ;
app-role    = a lowercase letter, then lowercase letters, digits and "-", at most 64 characters ;
```

`color-roles` declares roles of the application's own, each falling back to a built-in
role. An application role is a pair when its fallback is, carries its fallback's meaning
(forced high contrast replaces it as it replaces the fallback), and is declared and read
as a built-in role is. One without an unconditional declaration of its own starts from its
fallback's colors.

| Rule | Code |
|---|---|
| in an unconditional `:root` block only | E405 `color-roles under @media` |
| a name that is not lowercase letters, digits and `-`, or a built-in role's name | E405 |
| a fallback that is no built-in role | E406 |
| a name declared twice | E405 `an application role declared twice` |
| at most 48 application roles (the base sheet has its own 48) | E405 |
| not `<name> from <role>`, comma separated | E401 `color-roles: <name> from <role>, ...` |

```css
:root {
  color-roles: danger-legend from on-accent-on-accent, brand-ink from ink-on-paper;
  danger-legend: #fff7e8 on #9c3128;
  brand-ink: #003a70 on #e8f1fb;
}
button::part(label):state(danger) {
  color: role(danger-legend foreground);
}
label::part(label) {
  color: role(brand-ink);
}
```

```css
:root {
  color-roles: chrome from chrome;
}
```

```text
sheet.theme.css:2:16: error E405 value_form_not_admitted: an application role name: lowercase letters, digits and '-', not a built-in role's (in :root, color-roles)
```

## Reading a role

```text
role = "role(" role-name [ "foreground" | "background" ] ")" ;
```

| Written | Gives | Refused |
|---|---|---|
| `role(chrome)` | a single role's color | `role(chrome foreground)`: E405 `a side of a single color role` |
| `role(ink-on-paper foreground)`, `role(ink-on-paper background)` | a pair's side | another side word: E406 |
| `role(ink-on-paper)` in `color` | the pair's foreground | |
| `role(ink-on-paper)` in `background` and `background-color` | the pair's background | |
| `role(ink-on-paper)` anywhere else | — | E405 `role() of a pair without its side` |
| `role(paper)` | — | no such role: E406 |
| a role the palette in effect does not declare | — | E415 |
| `role()` in the palette | — | E405 `role() in a palette` |

A color read from a role keeps the role: forced high contrast replaces it by the role's
meaning, and a literal color in a text or edge position (W201) is avoided.

```css
button::part(label) { color: role(ink-on-paper); }
button::part(face) {
  background-color: role(chrome);
  border-color: role(ink-on-paper background);
}
```

Refused: a pair without its side where the property names none.

```css
button::part(face) {
  border-color: role(ink-on-paper);
}
```

```text
sheet.theme.css:2:17: error E405 value_form_not_admitted: role() of a pair without its side (in button::part(face), border-color)
```

Refused: a role the palette in effect does not declare (compiled onto the
`windows-professional` base, whose palette has no `chrome-middle`):

```css
/* check: --base windows-professional */
button::part(face) {
  background-color: role(chrome-middle);
}
```

```text
sheet.theme.css:3:26: error E415 colour_role_undefined: chrome-middle (in button::part(face), background-color)
```

## Conditional palettes

A `:root` block inside `@media` gives its roles colors that hold where the query holds.
For each role the declarations are taken in sheet order from its last unconditional one:
an unconditional declaration replaces the role's earlier ones; a conditional one adds a
variant. A rule that reads a role with variants is lowered once for each variant, each
copy holding under its condition.

### Color schemes

`color-scheme` declares the schemes the theme has a variant for: `light`, `dark`, or both,
each once, in any order.

| Rule | Code |
|---|---|
| in an unconditional `:root` block only | E405 `color-scheme under @media` |
| a word other than `light` and `dark`, or one written twice (`normal`, `only`) | E406 |
| no word | E401 |
| outside `:root` | W107 `color-scheme outside :root`, dropped |
| `@media (prefers-color-scheme: dark)` rules in a theme whose `color-scheme` lacks `dark` | W402, once: a window in the dark scheme shows GUI.Forms' own dark theme instead, so those rules apply nowhere |

At run time a window in a scheme its theme has no variant for shows GUI.Forms' own theme in
that scheme and reports W403 once ([Theme color schemes](../theme-color-schemes.md)).

### A palette with a dark variant

```css
:root {
  color-scheme: light dark;
  ink-on-paper: #1b1b1b on #ffffff;
  chrome: #f3f3f3 layer(surface);
  focus: #0067c0;
  --accent-tint: #cfe3f7;
  color-roles: brand-ink from ink-on-paper;
  brand-ink: #003a70 on #e8f1fb;
  reserved: danger #c42b1c;
}
@media (prefers-color-scheme: dark) {
  :root {
    ink-on-paper: #f0f0f0 on #1f1f1f;
    chrome: #2b2b2b;
    brand-ink: #9cc8f5 on #12263a;
  }
}
button::part(label) {
  color: role(ink-on-paper);
}
button::part(face) {
  background-color: role(chrome);
}
```

Warned: dark rules in a theme that declares no dark variant.

```css
:root { color-scheme: light; }
@media (prefers-color-scheme: dark) {
  button::part(face) { opacity: 0.9; }
}
```

```text
sheet.theme.css: warning W402 scheme_rules_without_variant: color-scheme: light dark
```

## Reserved colors

```text
reserved = "reserved" ":" ident ( color | "role(" role [ "foreground" | "background" ] ")" ) ;
```

A reserved color is a color the theme keeps for one meaning, which `distinct()` relations
hold every layer apart from ([@relations](syntax.md#relations)). Written with `role()`,
it takes the role's color in each scheme. Under `@media (prefers-color-scheme: dark)` a
`reserved` declaration sets the dark color alone; a later one of the same name replaces
the earlier. A side on a single role is E405, an unknown role E406, a role without an
unconditional declaration E415, and any other shape E402.

```css
:root {
  reserved: danger role(signal-on-paper foreground);
  reserved: brand #0067c0;
}
```

## What else is refused

```css
:root {
  ink-on-paper: #1b1b1b;
}
```

```text
sheet.theme.css:2:17: error E402 value_wrong_kind: <color> on <color> (in :root, ink-on-paper)
```

```css
:root {
  chrome: #f3f3f3 !important;
}
```

```text
sheet.theme.css:2:3: error E405 value_form_not_admitted: !important in the palette (in :root, chrome)
```

```css
:root {
  chrome: #f3f3f3;
  chrome-low: role(chrome);
}
```

```text
sheet.theme.css:3:15: error E405 value_form_not_admitted: role() in a palette (in :root, chrome-low)
```

Dropped: a property that is no role.

```css
:root {
  background-color: #f3f3f3;
  chrome: #f3f3f3;
}
```

```text
sheet.theme.css:2:3: warning W107 property_not_admitted: background-color in the palette (in :root, background-color)
```

## See also

- [GUI.Forms theme color schemes and media queries](../theme-color-schemes.md)
- [GUI.Forms theme depth checks](../theme-depth-checks.md)
- [GUI.Forms theme values: colors](values.md#colors)
