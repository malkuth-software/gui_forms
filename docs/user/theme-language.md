# The theme language

A GUI.Forms theme is written in a subset of CSS. The same language styles a
whole program (a theme package) and one control (an inline style). This page
describes what the language admits, how a sheet is compiled and what
happens when it is wrong. The conformance corpus,
`tests/theme_language/conformance/` in the
`malkuth-software/gui_forms_tests`
repository, holds one compiled example of every
form below, with its expected result; its coverage table,
`COVERAGE.tsv`, lists each form and its example.

## How a theme is compiled

A theme package is a manifest (`theme.json`) naming its sheet, its image
resources and the themes it imports, each with its SHA-256 hash.
`compile_theme_package` verifies the package, compiles its sheet with the
sheets it imports (imported sheets first, as in CSS) and returns either a
`Theme` with any warnings or a refusal with its diagnostics.

A package can carry a whole theme (runtime themes, owner 2026-11-29: a
theme that cannot be loaded at run time is a design fault). Its manifest's
`floor` (and optionally `floor-dark`) names its floor sheet, checked by its
hash as `sheet` is. The floor is evaluated into the base recipes per family,
over windows-professional's structural definition, with the floor's
`@structure` (focus ring, pressed offset, scroll arrows, compatibility
colours); a dark floor that compiles makes the theme light and dark, its
records the authored dark ones. The package's `sheet` (and the content parts'
rules) then compile over that floor, as a familiar theme's parts sheet does.
So the familiar themes are packages of files, which a program loads, and
loads again, at run time:

```json
{"format": "gui-forms-theme/1", "name": "candy", "version": "1.0.0", "engine": ">=0.3",
 "floor": {"path": "floor.css", "sha256": "..."},
 "sheet": {"path": "parts.css", "sha256": "..."}}
```

Without a floor, the sheets compile onto a built-in theme, whose recipes stand wherever they
set nothing: `ThemeCompileOptions::base`, which defaults to
`default_theme_base`, GUI.Forms' own theme `gui-forms`; or
`ThemeBase::windows_professional`, the stock Windows-familiar theme
`windows-professional`, whose floor recipes (light and an authored dark) and
parts sheet (`windows-professional/parts.css` in diagnostics) come first in
the cascade, so the package's sheets override them. Onto GUI.Forms' own theme (`gui-forms`), its
light sheet comes first in the cascade, so the package's rules override it
and may read its colour roles, and its dark variant is derived by rule: the
package's colours are written in light terms and darken by the same rule in
a dark window, so a package on `gui-forms` writes no dark values of its own.

The built-in themes are themselves sheets. `gui-forms` draws its control
families from a floor sheet (`gui_forms_floor_sheet()`) of `:family()`
blocks, read once into its recipes when the theme is first built. The
familiar themes are made the same way: `familiar_theme(FamiliarTheme)`
returns `classic` (Windows 2000 bevels), `modern-flat`, `xp-style` (Luna-like),
`windows7-style` (Aero-like, opaque until glass arrives), each light only,
or `macos-style` (macOS-like, light and dark: its dark colour scheme
resolves a second floor sheet, `familiar_theme_dark_floor_sheet()`, as an
authored dark variant), or `glossy-messenger` (the lavender
instant-messenger look of the late 2000s, matched to screenshots, light
only), with high contrast derived as for every theme.
Each follows its visual reference wherever the engine can express it:
7.css (https://khang-nd.github.io/7.css/) for `windows7-style`, XP.css
(https://botoxparty.github.io/XP.css/) for `xp-style`, Windows 2000's
standard colour scheme and frame controls for `classic`, and Puppertino (https://puppertino.com/) for
`macos-style`. A reference value that an enabled control would
draw below the contrast gate is changed to meet it, and each sheet's
comment names it. Disabled text and disabled controls' boundaries are
exempt from the gate, as WCAG exempts inactive components, so every theme
keeps its disabled colours. They are themes a window may
show (`SurfaceRoot::set_theme`, or `ApplicationResources::set_theme` for every window), not bases a package compiles onto.

An application's theme is the base and its packages in order:
`compile_theme_packages` (and `ApplicationResources::compile_theme_packages`)
compiles `ThemeCompileOptions::base`, then each package with its imports, as
one cascade, so a later package overrides an earlier one and may read its
colour roles. The theme is named after the last package; with no packages it
is the base alone. While no application is current, windows show the process
default, `default_compiled_theme()`, the base `default_theme_base` names,
built once.

- An **error** refuses the whole theme. Nothing of it is installed; the theme
  in use stays in use, and the images the refused compilation loaded are
  released.
- A **warning** drops one declaration or one rule; the rest applies.

Every diagnostic has a code (`E409 variable_undefined`), the file, the line
and column (counted in Unicode scalar values), the rule and property where
there is one, and one detail argument.

The theme in effect for a control is its own override
(`Control::set_theme_override`), else its window's, else the program's
(`ApplicationResources::set_theme`), else the built-in default theme
(GUI.Forms' own, `gui-forms`).

Every compiled rule keeps where it was written (`ThemeRule::provenance`):
its layer (`ThemeLayer`: built-in, library pack, project theme, user
theme, inline code), the pack that wrote it (its name and the SHA-256 of
its manifest) and the file, line and column of its first token in its own
sheet. GUI.Forms' base sheet and the packages a program's packages import
are library packs; the program's packages are the project theme. An editor
asks where each resolved field came from with
`CompiledThemeRules::resolve_provenance` (a part's primitive parameters,
material fields and recipe fields) or `Theme::provenance` (a control's
recipe): the winning rule's layer, cascade level, selector, specificity,
source and colour origin, or the built-in recipe where no rule set the
field; in forced high contrast the fields the engine's pass draws are its
own. Paint never computes provenance.

## Sheets

The source is UTF-8 (a leading byte order mark is kept and ignored), at most
1 MiB, with LF, CRLF or CR line breaks. A sheet holds style rules,
`@import`, `@media` and `@keyframes`:

```css
@import "palette";
@media (prefers-color-scheme: dark) { button { opacity: 0.9 } }
@keyframes pulse { from { opacity: 0.5 } to { opacity: 1 } }
button::part(face):hover { scale: 1.04; transition: scale 90ms ease }
```

CSS's error recovery is not used: a structural defect (a missing `}`, a
declaration outside a rule, a stray token) is an error. Nesting style rules
inside style rules is not admitted. At most 10,000 rules (counting the rules
selector lists, `:is()` and media query lists expand into), 64 declarations
per rule, 32 levels of nesting and 4 KiB strings.

## Selectors

A selector is a compound selector naming one part of one control, after
at most eight ancestor compounds joined by the descendant combinator
(whitespace) or the child combinator (`>`): `#settings .row > button`. An
ancestor compound names only a control type, a stable ID and classes (or
`*`), so a rule changes only when an ancestor's type, ID or classes do, or
a control moves; the control's subtree is then resolved again. Ancestors
more than 256 levels up are not matched.

| Form | Example |
|---|---|
| control type | `button`, `track-bar` (the registered id, in kebab case) |
| any control | `*`, or no type |
| stable ID | `#player-play` |
| class | `.primary` |
| part | `::part(scroll-thumb)` |
| part role | `::role(face)` |
| state | `:hover` `:active` `:focus` `:focus-visible` `:checked` `:indeterminate` `:disabled` `:enabled` `:read-only` `:invalid` `:open` `:default`, and every other published state as `:state(drag-proximate)` |
| custom state | `button::part(face):state(danger)`, `indicator-lamp::part(lens):state(on)`: a state the control type declares for itself (below) |
| either of | `button:is(:hover, :focus-visible)::part(face)` (at most 32 arguments) |
| either of, counting nothing | `button:where(.primary, #save)` |
| none of | `button:not(.primary, :hover)`: compounds of types, stable IDs, classes, states and families, not nested |
| family | `:family(accent-button)`, a control visual family: the parts a control draws for that family (`window`, `panel`, `card`, `button`, `accent-button`, `command-button`, `choice`, `editor`, `menu-item`, `selection`, `progress`, `tool-tip`, `link`, `visited-link`) |
| item | `:item(#n42)`, `:item(.socket-float)`, `:item(#n42.warning)`: one item of an item-drawing control (a node canvas's node, port or link) by its stable ID and classes, written together with no spaces between them; never a control's own part |
| selector list | `button, check-box { ... }` |
| surface | `window`, `popup`, with the surface root's classes and stable ID: `window#settings`, `popup.alert` |

`:has()`, `:nth-*()`, attribute selectors, the sibling combinators `+`
and `~`, a combinator inside a group, and `&` are errors, as are a
`:not()` inside a `:not()` and a part, role, surface or `:item()` in one; an
`:item()` takes at most one stable ID, and an ancestor compound none. An unknown control type, state or pseudo-class is a
warning (W106) that drops the rule. A part the selector's control type lacks
is a warning too, but, as CSS's `::part()` matches nothing for a part the
element lacks, it leaves out only its own selector: in
`user-control::part(lid), panel::part(face)` the panel rule still applies. Specificity is CSS's: stable IDs, then
classes and states (pseudo-classes) together, then control types and parts
(the part's name and role, as pseudo-elements). An `:item()`'s stable
ID counts as a stable ID and each of its classes as a class. `:family()`
counts as a pseudo-class, `:is()` and `:not()` as their most specific argument and
`:where()` as nothing. So `button:hover` beats `.primary`, as in CSS.
A control's fonts are resolved for no family, so a font property in a
`:family()` rule is a warning that drops it.

`:state(name)` reads a standard state first: every published state has a
registered name (`drag-proximate`, `pending`), and that state wins. A name
that is not a standard state is a custom state of the selector's control
type: one the type's anatomy declares in its `custom_states` (a button's
`danger`, an indicator lamp's `on` and `error`), or, when the selector's
part is an item part, one the item system declaring that part declares (a
document tab's `modified` and `pinned`). A custom state counts as a
pseudo-class. Because a custom state belongs to its control type, a
selector that names no control type (`::part(face):state(danger)`,
`:family(button):state(danger)`) cannot name one, and a custom state its
type does not declare (`check-box:state(danger)`) is a warning (W106)
naming the type checked; either leaves out only its own selector, as an
unknown part does. Inside `:not()` a custom state is read against the
argument's own control type, or the selector's when it names none. A
control type may not declare a custom state named as a standard one:
`validate_control_anatomy` refuses it
(`custom_state_shadows_standard_state`), and two custom states of one
type may not share a name. A control's inline style cannot name custom
states yet, since its selectors name no control type.

A package compiled onto the GUI.Forms base (`ThemeBase::gui_forms`) sits
above the base sheet as CSS's author origin sits above the user-agent
origin: every rule of the package beats every rule of the base, whatever
the specificity, and the base's `!important` declarations lose to the
package's. The base alone is the program's own sheet.

`window` and `popup` select a surface, not a control: a top-level window,
an owned window or a floating panel in its own window is a `window`; a
native popup window (an alert-like owned window, such as a task dialog's or
a font dialog's panel) is a `popup`. Menus, drop-downs and tooltips are
their owner's controls, painted by the owner whether they show as overlays
or in Popup and Splash windows, so ordinary control rules style them and
they take no backdrop. Their classes and stable ID
are the surface root control's. A surface selector takes no control type,
part, role or state, and a surface rule holds `backdrop` alone (any other
property is a warning). A surface selector counts as a control type in
specificity.

## Values

- **Units:** plain numbers; `px` (logical units); `%` where CSS defines
  percentages; `em`, relative to the part's text size; `ms` and `s`;
  `deg`, `rad`, `turn`; `dppx` and `x` in `@media (resolution)`. Every other
  unit is an error.
- **Colours:** colour roles first: `role(ink-on-paper)` gives the pair's
  foreground in `color` and its background in `background`, and
  `role(<pair> foreground)` or `role(<pair> background)` picks one side. A
  theme's palette is a `:root` block of role declarations
  (`:root { ink-on-paper: #1b2733 on #ffffff }`); a role the palette does
  not define is an error. Literals: `#rgb`, `#rgba`, `#rrggbb`,
  `#rrggbbaa`, `rgb()`, `rgba()`, `hsl()`, `hsla()` (comma and space
  forms), `transparent`, `color-mix(in srgb, ...)` and
  `color-mix(in oklab, ...)` (perceptual), `oklch(<l> <c> <h> [/ <alpha>])`
  and every CSS named colour.
- **Computed colours** (runtime themes, owner 2026-11-29): a colour can be
  derived from another, so a theme follows the accent by itself.
  `oklch(from <colour> <l> <c> <h> [/ <alpha>])` keeps or replaces each
  OKLCH channel of `<colour>`: a channel is a number (lightness and alpha 0
  to 1, chroma; a percentage reads lightness and alpha from 0% to 100% and
  chroma to 0.4), `calc()` of numbers, or the source's own `l`, `c`, `h` or
  `alpha` (`oklch(from var(--dye) calc(1 - 0.058) 0.022 h)`: the dye's hue
  at a set lightness and chroma). `contrast-hold(<colour>, <ratio>,
  <ground>, ...)` (up to six grounds) moves `<colour>` in lightness, away
  from the grounds (darker where it is darker than the first, lighter where
  lighter), until it holds `<ratio>` (1 to 21) against every one; a colour
  that holds already is unchanged. `text-on(<ground> [, <ratio>])` is the
  text colour a ground takes by the polarity rule: dark text on a ground
  brighter than the polarity luminance (0.179, where dark and light text
  reach the same contrast), light text on a darker one, in the ground's hue
  at a third of its chroma, at `<ratio>` against it (4.5 where none is
  written); a theme that draws text over a ground of its own (a key's cap)
  derives the text from that ground with it. All fold when the sheet is compiled, as
  every colour function does, after custom properties are substituted and
  `env()` is read, so a theme compiled again with a new accent derives
  again. A colour derived from a role keeps the role, as a mix of roles
  does (`oklch(from role(ordinary-line) l c h / 0.5)`,
  `contrast-hold(role(ink-on-paper), 7, ...)`), so a theme can shade its
  roles and forced high contrast still replaces each by what it means; a
  derivation of a literal is a literal. A literal colour in a text or edge
  position (`color`, borders, outlines) is a warning (W201): forced high
  contrast can only replace it by its position. The built-in packages
  (assets/themes) declare a `:root` palette and draw their text and edges
  in its roles.
- **Application colour roles:** a theme package may declare roles of its
  own beside the built-in ones, for colours its program means, in an
  unconditional `:root` block:
  `:root { color-roles: syntax-keyword from ink-on-paper, find-mark from signal-on-paper }`.
  Each names the built-in role it falls back to, which gives its shape (a
  pair or a single colour) and the colour forced high contrast shows for
  it. Its colours are declared like a built-in role's, in `:root` and
  under `@media (prefers-color-scheme: dark)` or `(forced-colors: active)`
  (`syntax-keyword: #0000c0 on #fffff0`); without an unconditional
  declaration of its own it starts from its fallback's. Rules read it with
  `role(syntax-keyword)`; program code reads it with
  `Control::theme_role_colours("syntax-keyword")` (or
  `Theme::application_role(name, facts)`), so a program's colours follow
  the light, dark and high-contrast variants instead of being hard-coded.
  Names are lowercase letters, digits and `-`, a letter first, at most 64
  characters and none a built-in role's; at most 32 per theme. A built-in
  role name, a repeated name, a fallback that is not a built-in role
  (E406), a missing `from` (E401) and `color-roles` under `@media` are
  errors; reading a role that has no colours is E415.
- **System colours:** `env(system-accent, <colour>)` and
  `env(system-highlight, <colour>)` read the host's accent and
  text-selection colours as hints, in any colour position. The fallback
  colour is required, and is read where the host reports none or the
  theme is compiled without hints. A hint is read when the theme is
  compiled (`ThemeCompileOptions::system_colours`;
  `ApplicationResources::compile_theme_package` passes the hints its
  windows last reported). GUI.Forms' own theme reads neither.
- **Expressions:** `calc()`, `clamp()`, `min()`, `max()`, and the engine's
  `mix()`, `smoothstep()`, `choose()`, `less()`, `less-equal()`,
  `greater()`, `greater-equal()`, `equal()`, `not-equal()`, `state()` and
  `param()`. A value reading an engine input (`--pointer-x`, `--pointer-y`,
  `--time-in-state`, `--display-scale`, `--text-scale`) or an application's
  published value is evaluated by the engine per frame; any other is folded
  when the theme is compiled. At most 64 instructions and a stack of 16.
- **Images:** `url("resource:<name>")`, a resource the manifest lists, or
  `url("bundle:<name>")`, an image that ships with GUI.Forms itself. A
  bundled image needs no manifest entry and is open to every theme: the
  built-in themes, packaged themes, user themes and inline styles alike.
  The bundled images are the PNG files of `assets/theme_bundles`, compiled
  into the library, so nothing is looked up on disk at run time. A file
  named `<name>@<n>x.png` is drawn at n pixels per logical pixel, so its
  natural size, `cover`, `contain` and positions work in logical units:
  `window-light@2x.png`, 1720 by 1080 pixels, is the bundle `window-light`
  at 860 by 540. A `resource:` image is always drawn at one pixel per
  logical pixel. A name of either kind that names no image is an error
  (`E413`, `resource_unknown`; for a bundle the detail is `bundle:<name>`).
  For example,
  `overlay-image: url("bundle:window-light") right bottom / 520px screen`
  (one length: the height follows the image's proportions), or the same
  image as a fill layer,
  `background: url("bundle:window-light") right bottom / 520px no-repeat`. An image drawn
  once (`no-repeat`) at a corner or an edge, at a fixed size, lets a large
  material part still be baked from a short slice reference; `cover`, a
  repeated image or a position between the edges makes it bake whole.
  The bundled images:
  - `window-light`: a baked window light, white light whose alpha is its
    strength (perceptually encoded), 860 by 540 logical pixels.
- **Keywords:** a keyword the running engine does not have is an error,
  unless the sheet declares a newer engine, when it is a warning.

## Custom properties

`--name: <tokens>` defines a custom property and `var(--name)` or
`var(--name, fallback)` reads it. Definitions cascade per part like any
property, `!important` included: `button.loud { --lift: 0.8 }` holds for
loud buttons only. A `var()` of a name no rule defines, without a fallback,
is an error, and so is a cycle. Engine inputs are reserved names; defining
one is an error. At most 1,024 custom properties per sheet, a substitution
of at most 4,096 tokens, and at most 128 copies of one rule for the
combinations of definitions it reads.

### Registered custom properties

A control type may register custom properties with a kind
(`StylePropertyDeclaration` in its anatomy; [Custom
controls](custom-controls.md#style-properties-of-your-own)), as CSS's
`@property` registers a syntax; no sheet registers one. A definition of a
registered name in a rule whose subject is that type (and the registered
part) is checked against the kind after `var()` substitution: `number`,
`integer` (whole) and `length` (`px`, `em`) and `angle` (`deg`, `rad`,
`turn`) within the registered range, `colour` in any colour form, `choice`
one of its keywords, `boolean` `true` or `false`. A wrong kind is `E402`,
out of range `E403`, a unit the kind does not take `E404`, an unknown
keyword `E406`, more than one value `E401`, and `inherit`, `unset` or
`revert` `E405`; `initial` defines the registered initial value. A
registered colour keeps the role it was written with, and under forced
colours is the palette's, as a primitive's colour parameter is (a literal
takes the state's plate). `transition: --name <time> <easing>` moves a
property registered `animatable` when its value changes, on the rule of
the state entered; a transition naming one the rule's type does not
register for the part, or not as animatable, is `E405`. A
property registered for `arrangement` in a rule naming a state is dropped
(`W107`), as a font is. The same name in a rule naming no type, or
another type, is an untyped custom property as before; `var()` reads a
registered name as any custom property. The control reads the per-part
winner, which cascades as every property does (levels, `!important`,
specificity, `@media`, user themes, inline styles and looks).

## Properties

Property names are CSS's where CSS has the property, and engine-named
otherwise (`shape`, `surface-finish`, `glow`, `reflection`). `primitive: <name>` selects a
drawing primitive for the part and its parameters are then properties by
their registered names (`primitive: bulge; amplitude: 0.5`); a rule declaring
only material fields selects the `material` primitive.

`primitive: light-map` draws a part from a baked light map the library
ships: the room's light, the lamps' and the key's coverage, baked without
colour, so the lamp colour is chosen when the part is drawn. `bake` is
one of:

- `dialog-ok` (clear over a frosted back) or `dialog-cancel` (white
  plastic over red lamps), each baked up and down with its OK or CANCEL
  legend;
- `key`: the same lit acrylic key as `dialog-ok` (its body, bezel and
  internal lamp) with no legend, so the control draws its own text over
  it; baked up and down;
- `bezel`: edge lighting alone: a clear edge-lit acrylic slab whose loop
  lamp runs round inside its rim, brightest at the rim and falling off
  inward. It carries no room light, so where its lamp's light does not
  reach it is black: it is meant for `over-material: 1`, where its light
  is added to the part's own face (screened: light only adds). Baked up
  only, so `press` does not move it;
- `slot`: a lit recess (the scroll thumb's glint, owner 2026-11-29: "an
  illuminated 'tiny spyglass' ... an inset that lights up when you bring the
  mouse over it, and even more so when you click and drag it"): a long narrow
  well, a clear lens below its lip crowned across its width, and one fine
  lamp along the floor under it. Only the well's opening is its coverage,
  and it sits down the middle of a frame the proportions of a scroll thumb,
  so it is laid over a part's own face with `over-material: 1` and
  `inlay: 1`. Baked up only.
- `candy`: candy's key body: the same lit acrylic key as `key` at half
  its profile height, so less of its front sidewall shows; made to carry a
  `cap` (below) as its top, its walls lit. Baked up and down.

`lamp-colour` is the lamps'
colour (its alpha scales their power), `lamp-power` their power from 0 to
2 (1 as baked, 0 by default), `press` how far the key is down from 0 to 1,
mixing the up bake toward the down one, and `room` the room light's gain
from 0 to 2 (1 by default), and `filter-colour` the body's own colour
(white by default, the bake's clear or white medium): the room's light
crosses the body twice, in and out, and a lamp's once, so a coloured
filter makes a pigmented key whose lamp's light shows through it. `cap`
lays a surface into the key's flat top, under the control's text, keeping
the bake's chamfers and sidewalls with their lamp light: `none` (the
default) leaves the bake's own top; `glass-cloud` (candy's top, owner
2026-11-29) is a glass key's two bands, the upper falling to a midline step
and the lower rising, in `cap-colour`, clouded through by `cap-cloud` (0 to
1, 1 by default) and glossed over its upper half by `cap-gloss` (0 to 1,
0.6 by default). `press` sinks the cap with the key, its bands turning over
and its gloss dimming. `cap-lamp` (0 to 1, 0 by default) is the share of
the lamps' light that shows through the cap, screened over it (light only
adds): at 0 the cap keeps its own surface and the key's walls alone are
lit; raised, the top glows with them. `key` and `candy` declare a top for a
cap; on another bake `cap` draws nothing. The cap's own look is the
theme's to set: `cap-bands` the strength of its glass bands (0 none, 1 as
measured, to 2), `cap-gloss-height` how far down it the gloss reaches (a
share of its height, 0.46 by default), `cap-cloud-scale` the cloud's
coarsest cell in logical units (28 by default) and `cap-press-shade` how
far a pressed cap darkens and its bands turn over (1 fully, 0 not at all).
`inlay: 1` (with `over-material: 1`) lays the bake over the face by its own
coverage, as an object set into it, dark where it is dark, where the default
screens it (light only). `turn: 1` lays the bake turned a quarter, its
length down the part, so one bake serves a vertical and a horizontal scroll
thumb; a turned bake carries no cap. The light map draws faces, wells,
regions, actuators and thumbs.
`travel` is how far a key's top moves down as it is pressed, in logical
units, beyond the bake's own sinking (0 by default, to 8): at `press` 1 the
key is laid that much lower in its box, its foot kept. The
bake's coverage is the part's alpha. The
dialog keys stretch over the part whole. `key`, `bezel` and `candy` are laid in
nine slices, so they fit buttons of any proportions: their corners keep
their shape (scaled alike both ways, to the largest size at which the
whole bake fits the part), their top and bottom edges stretch across
only, their sides stretch down only, and the centre stretches both ways.
None of these is animated, so a change of
state switches the look at once. A parameter cascades among the rules
that select the same primitive, so each rule names it. A pressable lit
key, its lamps put out by a class:

```css
.lit-ok::part(face) { primitive: light-map; bake: dialog-ok; lamp-colour: #6fff89; lamp-power: 1; }
.lit-ok.lamp-off::part(face) { primitive: light-map; lamp-power: 0; }
.lit-ok:active::part(face) { primitive: light-map; press: 1; }
```

The legend-free bakes take the same parameters:

```css
.lit-button::part(face) { primitive: light-map; bake: key; lamp-colour: #ffb347; lamp-power: 1; }
.edge-lit::part(face) { primitive: light-map; bake: bezel; lamp-colour: #7fd8ff; lamp-power: 1; }
```

A part draws one primitive, so a bake cannot be layered over a material
primitive's face. `over-material: 1` (0 by default) draws that face first
instead: the part's own material, as `primitive: material` would draw it
for the part's family (its fills, `surface-finish`, shadows, glows,
border and keylines), with the bake screened over it: light only adds,
so where the bake is dark the material shows unchanged and where it is
lit the face brightens toward the lamp's light. With the bezel, whose
light falls off from the rim inward, the edge light lies round the border
and fades across the face. The material's fields come from
the rules that set them for the control, as for `primitive: material`.
The light map's raster reaches 8 units past the part on every side, as
the material's does, for the material's outer shadows and glows; with
`over-material: 0` that margin is clear. The material's bake and the
light map's count together against the one bake budget: a part past it
is drawn by the built-in recipe. Glossy keys with lit edges:

```css
:family(button) { background: linear-gradient(to bottom, #fbfbff, #e4e2f0); border-radius: 4px; surface-finish: 0.55; }
button:family(button)::part(face) { primitive: light-map; bake: bezel; over-material: 1; lamp-colour: #48aa32; lamp-power: 0.35; }
button:family(button):hover::part(face) { primitive: light-map; lamp-power: 0.9; }
```

A primitive can be a texture generator (owner, 2026-11-30): it evaluates
every device pixel of a part (a background, or a layer above it) from the
pixel's position, the window's exact display scale and its parameters,
straight into the part's raster, which is then composited as any part and
its shadows are. The control painting the part supplies only what the
theme cannot know (`PartPaint::generator`: a few numbers it moves, a colour
the application chose, the content it shows); the window keeps the raster
until a parameter, the size, the scale or those inputs change, never per
frame. A generator's noise is a hash of the pixel's position, or of the
cell of a lattice set in logical units that the pixel covers, never a
repeating tile, so nothing repeats however large the part, and a grain set
in logical units keeps its size on every display. A control whose inputs
fix the raster marks them shareable, and at rest every part of an
identical request then shares one raster. The LCD controls are drawn this
way, their settings in four generators: `lcd-film` (the backing and its
lamp; `grain-size` in logical units), `lcd-ink` (the lattice, the dots'
shadow and the dots, or a gauge's scale), `lcd-needle` and `lcd-glass`.
Each part's rule sets its generator's numbers, but a pane is drawn in one
raster (the film draws the ink and the glass over itself, by their parts'
settings) and a gauge in two (that face, and the needle as a small sprite
under the glass), so the controls hold a raster each and alike ones share
it:

```css
lcd-pane::part(backing), lcd-gauge::part(face) { primitive: lcd-film; grain: 0.05; grain-size: 0.5; lamp-colour: #6bdbd6; }
lcd-pane::part(dots), lcd-gauge::part(scale) { primitive: lcd-ink; pitch: 2; ghost: 0.03; }
lcd-gauge::part(needle) { primitive: lcd-needle; sweep: 58; }
lcd-pane::part(glass) { primitive: lcd-glass; style: window; }
```

A theme that selects no `lcd-film` and `lcd-ink` (and, for the gauge,
`lcd-needle`) for them leaves the LCD controls drawn plainly; gui.material
sets every one of their numbers.

| Area | Properties |
|---|---|
| fills | `background-color`, `background-image` (linear, radial and conic gradients and their `repeating-` and `reflecting-` forms, images, `pattern()`, `finish()`), `background` (up to 8 layers), `background-blend-mode`, `background-size`, `background-repeat` (`repeat`, `no-repeat`, and the GUI.Forms additions `mirror` and `extend`), `background-position`, `gradient-dither` (`none`, `ordered`, `blue-noise`), `overlay-image` (one image composited over the finished face) |
| borders | `border`, `border-<edge>`, `border-width`, `border-color`, `border-style` (`solid`, `dashed`, `dotted`, `double`, `groove`, `ridge`), `border-radius` (1 to 4 values), `border-image`, `outline`, `outline-style` (`auto`, `solid`, `dotted`, `none`), `outline-offset`, `default-outline: <width> <colour>` (the default button's second perimeter, on a control), `keylines` (`none`, or one or two comma-separated rings of one to four colours in box order: lines one unit wide, the first ring one unit inside the border and the second inside it), `shape` |
| shadows and light | `box-shadow` (up to 4, `inset` admitted), `seat`, `text-shadow` (on a control), `glow`, `glow-placement`, `surface-finish`, `reflection`, `rim-relief`, `rim-shade`, `rim-light` |
| filters and blending | `filter` (`brightness()`, `contrast()`, `saturate()`, `grayscale()`, `sepia()`, `invert()`, `hue-rotate()`, `blur()`, `drop-shadow()`, and the GUI.Forms additions `fill()`, `duotone()` and `tritone()`), `mix-blend-mode` and `background-blend-mode` (`normal`, `multiply`, `screen`, `overlay`, `darken`, `lighten`, `color-dodge`, `color-burn`, `hard-light`, `soft-light`, `difference`, `exclusion`), `isolation`, `mask-image` (up to 4 layers), `mask-mode`, `mask-composite`, `mask-size`, `mask-position`, `mask-repeat` |
| presentation | `opacity`, `scale`, `translate` |
| shape | `transform` (`rotate()`, `scale()`) and `clip-path` (`polygon()`, `path()`), on a material |
| effects | `effect: <name>`, a registered effect program in kebab case (such as `progress-woven-stripes`), or `none`; given the effect registry (`ThemeCompileOptions::effects`, `ApplicationThemeConfig::effects`, usually `built_in_effect_registry()`), a name it does not hold refuses the theme with E417 at the name; a user theme the process is started with (`--theme`, `GUI_FORMS_THEME_SHEET`) is checked against the process's installed registry (`install_built_in_effect_registry()`, called by a program using the stock controls while it sets up) and refused the same way, the program's own theme staying; with none installed the names' form only is checked and the request's report says so; the control also checks the effect when it attaches it, and a refused one leaves the part to its primitive; `effect-primary`, `effect-secondary`: the effect's colours, each one colour role (`role(<name>)`, never a literal), so effects follow the palette in each colour scheme and under forced high contrast |
| text | `color`, `muted-color`, `glyph-color` and `fill-text-color` (the recipe's secondary text and glyph colours, and its text's colour where it lies over a fill such as a value bar's, on a control or a named part, such as `group-box::part(caption)`; not on a role), `font: <role>` (`ui`, `field`, `caption`, `heading`, `title`, `monospace`) |
| dials and overlays | `stroke-width` (0 to 32px: an `arc` part's thickness and a `needle` part's width at its hub), `needle-shape` (`line`, `tapered`, `dot`), `scrim-color` (the colour, with its alpha as the opacity, a `scrim` part dims what lies behind with), `ring-style` (`dots`, the default, or `arc`: a progress ring whose own `ring_style` is `theme` draws one continuous arc, its `arc-track` part the full circle and its `value-arc` part trimmed to the value, instead of forty dots); each on a control or a named part, such as `radial-gauge::part(value-arc)`; not on a role |
| progress stripes | the marching stripes over a progress bar's fill, on `progress-bar::part(fill)` only: `stripe-pitch` (`auto`, the fill's thickness, or 4px to 64px), `stripe-ratio` (0.1 to 0.9: the pale band's share of the pitch; default 0.4), `stripe-angle` (15deg to 75deg; default 45deg), `stripe-lean` (`backward`, the default, leans each band back from the leading edge; `forward`), `stripe-direction` (`forward`, the default, travels toward the leading edge, the way the fill grows; `backward`), `stripe-speed` (0 to 3 pitches a second on the motion clock; default 0.8), `stripe-color` (the pale band), `stripe-ground` (an opaque colour painted under the bands; none by default, so the fill shows between them), `stripe-gloss` (`auto`: a gloss over a painted ground; `none`), `stripe-reduced-motion` (`still`, the default, holds the bands; `none` hides them); the bands are clipped to the fill inside its rim and follow its direction |
| node canvas | on a named part of `node-canvas` (part fields; refused on a control): `fill-color` and `stroke-color` (an area's fill and its line), `stroke-width` (0 to 32px), `stroke-dash` (`none`, or a dash and a gap, each up to 64px; a dash of 0 is refused, a gap of 0 is solid), `halo` (`none`, or a width of 0 to 16px and a colour in either order: a wider stroke drawn under a link), `corner-radius` (0 to 64px), `grid-spacing` (the minor grid's spacing in world units at zoom 1, 2px to 512px; default 16px), `grid-band` (the smallest minor spacing on screen, 2px to 128px; the band runs to 4 times it, default 6px, so minor lines show fully at zoom 1), `background-texture` (`none`, or one to three comma-separated layers, bottom first, each `procedural(<kind>, <seed>, <tile>, <strength>) multiply <percentage>` or `finish(...) multiply <percentage>`: a baked surface, never an image, under the grid, anchored to the canvas's world coordinates; a procedural kind is `felt`, `wood-grain`, `paper-fibre`, `pinstripe`, `brushed-metal`, `carbon-fibre`, `checker` or a hatch (`hatch-horizontal`, `hatch-vertical`, `hatch-forward-diagonal`, `hatch-backward-diagonal`, `hatch-cross`, `hatch-diagonal-cross`, whose seed is not read), its seed a whole number from 0 to 4294967295, its tile 2px to 96px, its strength 0 to 1, and the canvas chooses its colours; a finish is written as in a fill (`finish(orange-peel, #ffffff, #c8c8c8, 5)`), any finish but a glint, in the colours written, evaluated at the canvas's world coordinates so it is continuous everywhere and pans and zooms with the canvas; the contrast is 0% to 3%; anything outside refuses the theme), `flow` (`none`, `dots`, `dashes`: marks moving along a link at rest), `flow-speed` (0 to 512 world units a second; default 48), `flow-spacing` (4px to 128px; default 16px); the parts are listed under "The node canvas" below |
| fonts | `font-family` (bundled families, `Portsmouth Rapids`, `Carlito`, `Cousine`, `Selawik`, in a list ended by `control`, `content` or `monospace`), `font-size` (4px to 96px, or em of the control's own size), `font-weight` (`normal`, `bold`, 100 to 900), `font-style` (`normal`, `italic`), `letter-spacing` (`normal`, px or em) |

Gradients interpolate in linear light, not on the sRGB-encoded values CSS
uses by default. Between two colour stops, both are decoded from sRGB to
linear light, mixed premultiplied there, and the mixture encoded back to an
sRGB colour: a gradient from red to blue passes through a brighter purple
(188, 0, 188 at the middle) than CSS draws (128, 0, 128), and a black to
white gradient is 188 grey at its middle. Alpha mixes as it is, and a stop
fading to transparent fades the other stop's colour. The conversions are
tables in integers, so a gradient has the same bytes on every host. This
holds for every gradient the engine makes: material layers, the painter's
gradient fills, GUI.Drawing brushes and the `duotone()` and `tritone()`
tables. Hard stops, solid fills and `color-mix(in srgb, ...)` are unchanged.

A gradient may name the space it mixes in, as CSS Color 4 writes it, at
the start or the end of its first argument:
`linear-gradient(to bottom in srgb, #c4cbd7, #1d2538)`,
`radial-gradient(in srgb, red, blue)`. `in srgb` mixes premultiplied on the
sRGB-encoded values, as CSS does by default; `in srgb-linear` is linear
light, the default, and changes nothing. Any other space refuses the theme.
The layer keeps the space and its own stops, and the engine's material
kernel mixes them in it, exactly: each bake builds the layer's ramp once in
that space, and every pixel mixes its two neighbouring stops as CSS does,
to the byte (or between bytes, for a dithered material). Two routes draw a
material's layers with a painter's gradient fills, which mix in linear
light: a large part's wash, which an `in srgb` gradient leaves in the bake,
and a minimal painter (one that neither records nor bakes), which draws an
`in srgb` gradient with stops added between its own until its linear-light
ramp is within a step of the sRGB ramp, within 32 stops.
The ColorPicker's saturation and value field and its hue strip are not
gradients: a picker must show the exact colour under the pointer, so they
are drawn pixel by pixel from HSV.

`gradient-dither: none | ordered | blue-noise` sets how the engine's
material kernel quantizes a part's finished pixels to 8 bits. `none`
rounds, as before. `ordered` adds an 8 x 8 Bayer threshold and `blue-noise`
a 64 x 64 blue-noise threshold to each device pixel, so a smooth,
low-contrast gradient over a large face shows no bands. It covers the whole
material: gradients, a finish or pattern under them, shadows and edges. The
pattern is anchored to the part's first device pixel, so it moves with the
part when it scrolls. It is the same on every host, and any repaint
rectangle gives the bytes of a full repaint. The cost is a fixed amount per
device pixel at quantization. A tall face at a high scale can take more
than the bake budget with a dither, because each slice reference then holds
a whole period of the pattern (8 or 64 pixels). The dither gives way first,
never the material: such a face is drawn with the ordered table in place
of blue noise, or with no dither, whichever fits, and keeps its material.
The `engine_dither_degradations` statistic counts each step. The Gallery's
theme has an opt-in class, `.metallic-fade`, that uses
it: a thin fade with a one-unit edge catch over a panel's or a group's own
colour. Any theme can copy that rule.

`gradient-stucco: none | <length>` draws a part's linear gradients'
transitions as a coarse ordered dither instead of a smooth blend: where
two stops meet, the later stop's colour scatters over the earlier one in
square cells of the given size (logical units, at most 32px), by a 4 x 4
Bayer threshold of each cell's place, so the share of later-stop cells
grows across the transition. It is how a watercolour edge breaks one wash
into another (a dry-brush edge), and how a Watercolor-style title bar
dissolves its light ground under the title into the deeper bar beyond:
place the transition where the content ends, for example
`background: linear-gradient(to right, #e8e4f0, #e8e4f0 40%, #a89cc0 70%);
gradient-stucco: 3px`. The cells are anchored to the part's first device
pixel, the same on every host. Radial and conic gradients stay smooth, and
a stuccoed part is baked whole, never in slices. `none` (or 0) is the
default.

`gradient-stucco` is drawn by the material primitive alone: a rule of the
built-in families draws it only where it also selects it
(`primitive: material`), as a package's own rules do.

`rim-relief: none | <sunk|raised> <length> <strength>` lays a static,
dithered relief round the inside of a part's outline: Plan Paint's cloth
bulge, as a band. The length is the band's width (logical units, above 0
and at most 64px), the strength a number or percentage from 0 to 1. Within
the band, each dot of a lattice (one dot a display pixel or two square in
every cell twice its size) takes a tone that is strongest at the edge and
falls to nothing at the band's inner side, as 1 - (depth / band)^2.2,
turned by how the edge faces a light from the upper left (the edges turned
away take 0.7 of it). A `sunk` rim shades its top and left edges and lights
its bottom and right ones, a well pressed into the face; `raised` is the
reverse, a bevel. The tones are scaled to the part's own strongest, times
the strength, and quantized by a 4 x 4 Bayer threshold onto three steps a
side. `rim-shade: <colour>` is the deepest shaded step and `rim-light:
<colour>` the brightest lit one; the steps between are mixed in OKLab from
the face's first fill colour at a third, two thirds and the whole way.
Without them, the face's colour 12% darker or lighter in OKLab lightness is
used. For example `rim-relief: sunk 6px 0.8; rim-shade: #8a8172;
rim-light: #fffaf0`. Out of range, the band or the strength is E403. The
relief is drawn over the fills and under the inset shadows, borders and
keylines; the dark scheme keeps its shade a shade and its light a
highlight; forced high contrast draws the face flat. It is drawn by the
material primitive alone (`primitive: material`, as `gradient-stucco`), and
however large the part, only its band varies: a panel is baked as a
nine-patch, its corners and edge bands once and the plain middle copied,
so the relief never makes a large panel too dear to bake.

`pattern(<name>, <ground>, <figure> [, <tile>])` is a built-in procedural
pattern in two colours: `checker` (a checkerboard; its default 2px tile is a
50% dither of logical pixels, as a Windows scroll track), `felt`,
`wood-grain`, `paper-fibre`, `pinstripe`, `brushed-metal`, `carbon-fibre` (a
2/2 twill of 4px tows whose tows across catch the light in the figure
colour and whose tows down stay near the ground), and the hatches
`hatch-horizontal`, `hatch-vertical`, `hatch-forward-diagonal`,
`hatch-backward-diagonal`, `hatch-cross` and `hatch-diagonal-cross` (one
cell of 8 by 8 squares per tile, the lines in the figure colour). The tile is
a length from 2px to 256px (by default 2px for the checker, 4px for the
pinstripe, 8px for the hatches, 32px for carbon fibre and 64px for the
rest; carbon fibre rounds its tile to whole 16px twill repeats). The engine generates the pattern for each
display scale in an idle frame and draws the ground until it is ready; a
pattern layer takes no position, size or repetition. For example,
`background: pattern(checker, #d4d0c8, #ffffff)`.

A `radial-gradient()` may name a focus after its centre, `focus
<position>` (a GUI.Forms addition, not CSS): the first stop lies there and
the rings grow from it to the ending shape, so a lens can be lit off centre,
as in `radial-gradient(at 50% 50% focus 30% 40%, white, #4060a0)`. The focus
must lie inside the ending shape (for a box where it does not, the gradient
is drawn about its centre). A `repeating-radial-gradient()` or
`reflecting-radial-gradient()` takes one too: its periods are counted from
the focus, which must lie inside one period's ellipse.

`reflecting-linear-gradient()`, `reflecting-radial-gradient()` and
`reflecting-conic-gradient()` (GUI.Forms additions, not CSS) are written as
the `repeating-` forms and repeat in the same periods, but each period is
the one before it mirrored, so the colours run there and back without a
seam: `reflecting-linear-gradient(90deg, #303030, #a0a0a0 8px)` is a
brushed bar of soft ridges. A reflecting conic gradient whose periods do
not divide the turn into an even count meets unmirrored at its `from`
angle. A reflecting radial gradient takes at most 15 colour stops.

A material's `transform` (`none`, or a list of `rotate(<angle>)` and
`scale(<number> [, <number>])`, a scale factor a number or a percentage)
turns and scales the whole material, shadows and glows included, about
the centre of its box. The list composes as CSS composes it, the last
function first: `transform: rotate(90deg) scale(2)` doubles the face, then
turns it a quarter clockwise. What the material paints and repaints
grows with it: the box and the reach of its shadows and glows, turned and
scaled about the centre, bound both, so a face scaled to 1.5 repaints its
whole scaled box and a turned box its turned corners, nothing cut. (For a
turn the repainted rectangle is a little larger than the turned box: it
is computed so that it never shrinks for a larger box.) A transform's entries are limited to 64 in
size and it must not flatten the face (`scale(0)` refuses the theme).
There is no `transform-origin`: the centre is the only origin.

A material's `clip-path` (`none`, `polygon()` or `path()`) draws only the
inside of an outline: the face, its shadows, glows, filters and
reflection alike. `polygon([nonzero | evenodd,] <x> <y>, ...)` takes three
to 16384 vertices, each a length or a percentage of the box (an em length
refuses the theme, so the outline never follows the font).
`path([nonzero | evenodd,] "<SVG path data>")` takes every SVG path
command (`M`, `L`, `H`, `V`, `C`, `S`, `Q`, `T`, `A`, `Z`), absolute or
relative, in pixels from the box's top-left corner, up to 16384 points
after lowering. Written `path([nonzero | evenodd,] box <w> <h>, "...")`, the
path is drawn on a `w` by `h` grid stretched over the box, so an icon's
outline (`box 24 24`) fits any size. The path data is read by STXlib's
path reader, the one the SVG reader uses. `S` and `T` become a cubic and a quadratic whose first
control point is the previous curve's last one reflected about the
current point, as in SVG. An arc becomes cubic curves by a fixed
subdivision: SVG's conversion to a centre and sweep (radii enlarged when
too small for the endpoints, a zero radius drawn as a line, an arc to its
own start drawn as nothing), then ceil(sweep / 90°) equal pieces (one to
four), each a cubic whose handles are 4/3 tan(piece / 4) of the radius,
ending exactly at the arc's end point. ([SVG](svg.md) says where else
GUI.Forms meets SVG.) The outline lies in the box's own coordinates, so a `transform`
turns it with the face. The reference box is always the part's box: a
box keyword, another basic shape or a `url()` refuses the theme. Both
are drawn by a transform group and a path clip around however the part
is drawn, so a baked face composites under the path's coverage mask, the
same on every host. For example, a tab's slanted face:
`clip-path: polygon(10% 0, 90% 0, 100% 100%, 0 100%)`.

A `filter` list may also use three GUI.Forms colour functions, house
extensions (not CSS).
`fill(<colour>)` paints every covered pixel in the colour and keeps its
coverage: the colour channels become the colour's, and the alpha is the
pixel's times the colour's. `duotone(<dark>, <light>)` (a tint) maps each
pixel's luminance L = 0.2126 R + 0.7152 G + 0.0722 B (on the sRGB-encoded
values) from dark at 0 to light at 1, keeping its alpha; the colours' own
alpha is not read. `tritone(<shadow>, <midtone>, <highlight>)` maps
luminance through the three colours, shadow at 0, midtone at one half and
highlight at 1. Both mix their colours in linear light, as a gradient does.
`fill()` is a colour matrix, composed with the CSS colour functions in
order. `duotone()` and `tritone()` are the luminance matrix followed by a
colour table: each straight channel, rounded to 8 bits once, looked up in a
table of 256 levels made when the theme compiles, the same bytes on every
host. After either, a function that reads only its own channel
(`brightness()`, `contrast()`, `invert()`, `opacity()`) folds into the
table; one that mixes channels (`saturate()`, `grayscale()`, `sepia()`,
`hue-rotate()`, `fill()`), a second `duotone()` or `tritone()`, and either
after `drop-shadow()` refuse the theme. For
example, `filter: tritone(#14213d, #fca311, #e5e5e5)`.

A filter may also be declared once and named. `@filter <id> { ... }`
declares it at the top level of a sheet, and `filter: url(#<id>)` (or
`url("#<id>")`) composes it into a list where it stands, anywhere a colour
function may stand; a rule may name a filter declared after it, and the
last of a name wins. The block holds two declarations, SVG's colour
primitives in CSS form:
- `color-matrix` is feColorMatrix: 20 numbers (the red, green, blue and
  alpha rows, each four factors and an offset, on straight colour from 0
  to 1), or `saturate(<number>)`, `hue-rotate(<angle>)` or
  `luminance-to-alpha`. Several compose in order.
- `component-transfer` is feComponentTransfer: up to four
  `<channel> <function>` pairs, the channel `red`, `green`, `blue` or
  `alpha`, the function `identity`, `table(<n> ...)`, `discrete(<n> ...)`
  (1 to 32 values), `linear(<slope> <intercept>)` or
  `gamma(<amplitude> <exponent> <offset>)`. A channel not named is
  unchanged. At most one, after every `color-matrix`.
A filter lowers to the same colour stages as `tritone()`: the matrix, then
a 256-level table per channel, so a list may hold at most one table (a
`tritone()` or a filter with a `component-transfer`). A name no `@filter`
declares is an error (`E413`). For example,
`@filter warm { color-matrix: saturate(0.6); component-transfer: red linear(0.9 0.1) }`
and `filter: url(#warm) brightness(1.1)`.

A material's mask fades the whole finished part, its shadows and glows
included. `mask-image` is `none` or up to 4 comma-separated layers, the
top layer first as in CSS, each a gradient or an image; at most one of
them may be an image (a house limit; CSS allows any number). `mask-mode` reads each layer's weight: `alpha`, the
layer's alpha (also `match-source`, since every layer is an image or a
gradient); `luminance`, 0.2126 R + 0.7152 G + 0.0722 B of the layer's
premultiplied colour, on its sRGB-encoded values; or the house
extensions `inverse-alpha` and `inverse-luminance` (not CSS), one minus
either.
`mask-composite` joins each layer to the layers beneath it, with w the
layer's weight and c theirs: `add` gives w + c (1 - w), `subtract` w
(1 - c), `intersect` w c and `exclude` w (1 - c) + c (1 - w); the bottom
layer's is not read. `mask-size`, `mask-position` and `mask-repeat` place
an image layer as the matching `background-` properties place an image
(including `mirror` and `extend`); a gradient layer covers the box. Each
of these lists is in CSS's order, the top layer first, and a short list
repeats over the layers. Outside the box each layer carries on at its
edge value, so a shadow fades with the face beside it. The `mask`
shorthand, `mask-clip`, `mask-origin` and `mask-type` are not built. For
example, a face that fades from the top except under a hole:
`mask-image: linear-gradient(black, transparent), radial-gradient(circle 6px, black, transparent); mask-composite: subtract`.

On a rule that names no part, role or item, `filter` and `mask-*` are the
control's content effect, as CSS's `filter` and `mask` apply to an
element with its descendants (owner decision 2026-11-16): the control and
everything drawn inside it, its children included, are drawn into one
group, and the group's image passes the filter's colour stages, then its
blur, then the mask, before it is shown. `button { filter: grayscale(1)
blur(1px); mask-image: linear-gradient(black, transparent) }` greys,
softens and fades a button with its label and glyph together, where
`button::part(face) { ... }` does it to the face alone. The effect takes
the colour functions, `url(#<id>)` and `blur()`; its blur is in logical
units read as `filter_blur` is (the standard deviation is half of it),
at most 16, a named limit (`maximum_paint_group_effect_blur`). Its mask
takes up to 4 gradient layers with `mask-mode` and `mask-composite`. Not
admitted on a control, each naming `::part(face)` in its detail:
`drop-shadow()` and an image mask layer refuse the theme (`E405`); an em
length or `currentcolor` in the effect refuses it too; `mask-size`,
`mask-position` and `mask-repeat`, which place only an image, are warnings
that drop the declaration (`W107`). A damage inside the control spreads by
the effect's reach (1.5 times the blur, rounded up, plus 3 units). Code
sets the same effect with `Control::set_content_effect` (C:
`gf_controls_table.set_content_effect`), which wins over the theme's. Under
forced high contrast the effect's colour stages (the colour functions,
`fill()`, `duotone()`, `tritone()`, the colour matrix and the tables) are
not applied, so the user's contrast colours are not recoloured; its blur
and mask stay, and an effect of colour stages alone draws no group. This
holds for the theme's effect and the one set in code alike.

Migrating a theme written before 2026-11-16, where a rule without a part
gave `filter` and `mask-*` to the control's own material:
- To keep the old look, add the part: `track-bar { mask-image: ... }`
  becomes `track-bar::part(track) { mask-image: ... }`, and `button {
  filter: ... }` becomes `button::part(face) { filter: ... }` (each control
  type's part that its material paints: `face` for a button, `track` for a
  track bar).
- A `drop-shadow()`, an image mask, or `mask-size`, `mask-position` or
  `mask-repeat` on a rule without a part must move to a part; the theme is
  refused (or the declaration dropped) until it does.
- A rule without a part that keeps `filter` or `mask-*` now affects the
  control's children as well: a panel's filter greys everything in it.

An image layer's `background-repeat` may also be `mirror` or `extend`
(GUI.Forms additions, not CSS), written once or twice: `mirror` tiles the
image with every other tile reflected, so its neighbours join without a
seam; `extend` draws the one tile, placed as `no-repeat` places it, with its
edge pixels carried out to the box's edges. For example,
`background: url("resource:grain") mirror`.

`overlay-image: none | url(...) <position> [/ <size>] [<blend-mode>]`
(a GUI.Forms addition, not CSS) composites one image over a part's
finished face: a light, a glare or a stain that lies on the surface rather
than in it, such as candy's baked window light,
`overlay-image: url("bundle:window-light") right bottom / 520px screen`.
The image is a `resource:` or `bundle:` url. Its position and size are a
background layer's (`background-position` and `background-size`): the
position is required, the size is one length (the other side follows the
image's proportions), `cover`, `contain` or `100% 100%`, and without one
the image is drawn at its natural size. The blend mode is one of
`background-blend-mode`'s (`screen` adds light; `normal`, the default,
lays the image over the face). The image is drawn once, never tiled,
inside the part's box and clipped to its rounded outline, and fades with
the part's opacity. Unlike a fill layer it is not baked into the part's
material: the engine draws it as an image after the part's face, so it
costs the material bake nothing and a large panel with it is still baked
(or sliced) as its fills alone allow. It takes no colour, so the dark
scheme draws it as written; forced high contrast leaves it out. It is
not drawn under a material's own `transform` or `clip-path` when the
built-in recipe draws the part. An
image that is not a url, a missing position, an unknown blend mode or a
word after it is an error.

`finish(<name>, <paint>, <second> [, <seed> [, <grain>]])` is a surface
finish: paint or metal lit by one light from the upper left, painted for
each device pixel as the part is baked, with no tile and no seam. The
finishes are `dusty-matte` (flat enamel under settled dust; the second
colour is the dust's), `orange-peel` (satin powder coat), `hammertone`
(hammered enamel with aluminium flake), `wrinkle` (enamel cured into fine
ridges), `bead-blast` (bare peened steel, in its own steel colour),
`sand-cast` (a casting's skin under paint; the second colour is the
dust's), `flat` (the paint as a plain solid) and `cloth-weave` (a plain
weave; the paint is the warp's colour and the second the weft's). The
glints are blasted metal drawn from its facets' glints rather than its
relief: `bead-blast-glint`, `sand-blast-glint`, `iridescent-glint`,
`coarse-grit-glint`, `painted-sand-glint` (the sand blast under a thin
coat of the paint), and the owner's blasted enamel, `blasted-enamel-glint`
and `blasted-enamel-heavy-glint` (the study's process-control dialog: the
sand blast under a thinner and a heavier coat, lit from a lamp above the
part's upper left, so the sheen falls away from that corner whatever the
part's size); for a glint the second colour is the metal's (the fitted
presets used #a3a3a3 to #a6a5a7). A glint costs some eight times a finish;
a part too large to bake with it is painted from the finish's world tiles
instead, anchored at the part's corner. The
seed, a whole number from 0 to 2147483647 (7 by default), chooses the
noise; the grain, a number from 0.5 to 4 (1 by default), scales every
feature. A finish layer, like a pattern, takes no position, size or
repetition. For example,
`background-image: finish(hammertone, #4d676d, #bdb6a8, 11)`.

`seat: none | <height> [<colour>]` seats a part in its panel: the height
it stands above the panel, a length or a percentage of its shorter side,
negative for a part sunk into it (a well), and its shadow's colour
(black at 30% by default). Under the one light from the upper left, a
raised part casts a thin contact shadow half its height down and to the
right and darkens the crevice all round where it meets the panel; a sunk
part's lip shades its upper left inside and its seam darkens. The seat
adds these as shadows after the `box-shadow` ones, while there is room
among the four (the contact shadow first); the height is at most 4 units,
so a share of a long part's side stays a seat. A theme gives each role its
own height: `button::part(face) { seat: 6% }`,
`check-box::part(well) { seat: -10% }`.

Two stock hooks carry the skeudoindustrial lights into every theme. An
indicator lamp's lens is `indicator-lamp::part(lens)`, lit in
`:state(on)` and `:state(error)`; the lamp draws the lit lens over the
dark one at its warm-up's power, clipped to the lens, so whatever a theme
gives the lit lens (a radial heart, an inset glow) lights only the lens.
A button marked `danger` takes `:state(danger)` on its parts; the button
draws its face in that state over the plain face, bounded by the face,
and fades it slowly between 72% and full, steady under reduced motion, so
a theme lights a danger key with a glow placed over its face:
`button::part(face):state(danger) { glow: #e2412c 5px; glow-placement: over }`.

`reflection` mirrors the part's finished face (its fills, borders, glows,
filters and mask; not its text), or with `backplane` the window's backplane
under the part (as glass samples it), about one edge into the space past it:
`reflection: none | <edge> [<gap> [<reach>]] [<start> [<end>]] [backplane]`. The edge is
`above`, `below`, `left` or `right` (as in `-webkit-box-reflect`); the gap
and the reach are lengths (0, and the rest of the 8 units a reflection may
reach, by default), and together at most 8 units; the start and end are the
opacity next to the edge and at the far end, numbers or percentages (0.5 and
0 by default). A unitless 0 is a length until an opacity has been read, so
`below 0 6px 1 0` is a gap of 0. The reflection is drawn beneath what the
face draws past that edge, and is omitted under high contrast and reduced
transparency. A part drawn in the backplane plane reflects no backplane.
For example, `reflection: below 1px 6px 40% 0` or `reflection: below 6px 30% backplane`.

`inherit` is admitted on `color` and `font` only; `initial` means the
built-in recipe's value.

The font properties style a control's own text, the font it holds; its
fixed secondary text keeps its fonts. `font-family` names bundled
families, never a host font: a comma-separated list of families bundled
with every program, quoted or not and in any case, optionally ended by one
of the three roles (`font-family: Selawik`,
`font-family: "Portsmouth Rapids", Carlito`, `font-family: Selawik, monospace`).
The first listed family the program has draws first, with its face nearest
the requested weight and slant (never synthesized: Selawik has no italic,
so italic text draws its upright face); the other families follow in
order, and the role's faces draw whatever no family covers. A role's
family written alone stands for its role (`Portsmouth Rapids` is
`control`, `Carlito` is `content`, `Cousine` is `monospace`); without a
written role, a list beginning with a role's family takes that role, and
any other the content role. CSS generic families, unquoted, may appear
anywhere in the list and draw bundled families. The mapping is GUI.Forms'
choice, not a CSS rule (CSS leaves a generic's face to the browser):
`sans-serif`, `system-ui`, `ui-sans-serif` and `ui-rounded` draw Carlito;
`serif`, `ui-serif`, `cursive`, `fantasy`, `math` and `fangsong` draw
Carlito too, until a serif or display face is bundled; `monospace` and
`ui-monospace` draw Cousine; `emoji` names no family, since the bundled
emoji face already draws emoji in every font. `monospace` as the last entry
is the monospace role, as before. A name no bundled family has that is not
a generic (a host font such as Arial, or a quoted `"serif"`) is passed over
with warning W113 (`font_family_unavailable`), and the next family or the
role draws; when no family in the list is available and no role is written, the
declaration is dropped with that warning. A list holds at most five
families. They belong to rules that match a control:
a rule naming a part, or a state such as `:hover`, may not declare them,
since a font is a layout input and states change without a layout. They
may differ by colour scheme under `@media (prefers-color-scheme: dark)`.
A font set in code (`set_font`) wins over the theme's. A change of the
resolved font measures the control again. `font-variant`, `font-stretch`,
`line-height` and the rest of CSS typography are warnings.

`backdrop` belongs to `window` and `popup` rules: the chain of operations
over what lies beneath the surface, applied in order. It is `none`, or a list
of `blur(<length>)` (a radius, 0 to 32px; at most one), `saturate(<number> |
<percentage>)` (0 to 4, 1 unchanged) and `tint(<colour> [/ <alpha>])` (the
alpha, 0 to 1 or a percentage, scales the colour's own), at most 8
operations. Windows and popups are native, partially transparent windows,
and blurring is the operating system's work: `blur()` asks the compositor for
its blurred backing (the system material), and GUI.Forms never samples other
windows' pixels. A role colour in `tint()` (`tint(role(ink-on-paper) / 0.6)`)
follows the colour scheme and forced high contrast. In any other rule
`backdrop` is warning W110 (`backdrop_not_on_window`) and is dropped; a
second blur, an amount out of range or a ninth operation is an error. For
example, `window { backdrop: blur(12px) saturate(140%) tint(role(ink-on-paper) / 0.6) }`.

`backdrop-filter` is CSS's spelling of the same chain, with the same
functions, rules and warning; the two set one chain, so the later of them in
a rule wins. CSS's other filter functions (`brightness()`, `contrast()`,
`drop-shadow()`, `grayscale()`, `hue-rotate()`, `invert()`, `opacity()`,
`sepia()`) and `url()` are errors (`E405`): no system
material takes them. `tint()` is a GUI.Forms addition in either spelling.
For example, `popup { backdrop-filter: blur(8px) saturate(120%) }`.

The separable blend modes (`mix-blend-mode` on a part, `background-blend-mode`
between a material's fill layers) follow Compositing and Blending Level 1:
each colour channel is s × (1 − αd) + d × (1 − αs) + αs × αd × B(d, s), with
B the mode's function of the straight colours. A part's blend is drawn in
integers on premultiplied 8-bit colour (soft-light's square root an exact
integer one), so it gives the same bytes on every platform; a fill layer's
blend is drawn in the material kernel's precision. `hue`, `saturation`,
`color`, `luminosity`, `plus-lighter` and `plus-darker` are refused.

The winning `window` rule's backdrop, matched against the window's media and
its root control's classes and stable ID, becomes the window's backdrop chain
(`Window::set_backdrop_chain`). It is lowered again when the window shows
another theme, when its presentation settings (scheme, contrast, motion)
change and when its scale changes; changing the root's classes later takes
effect at the next of these. An application that sets its own chain keeps
it. `popup` rules are compiled and held but not yet applied to native popup
windows; a program gives a Popup window its backdrop chain through
`NativePopupOptions::backdrop`.

The window outer band, a thin strip along the edges of a top-level window's
client area that the program declares with `Window::declare_band`, takes its
look from `window` rules. `band-width` is one length (0 to 32px; the
window's own width wins, and the band is snapped to whole device pixels),
`band-color` its rest colour (transparent by default, so a resting band shows
the window's base), `band-lit-color` its lit colour (the window's focus-ring
colour by default) and `band-effect` `none` or `flash` (a lit band flashes,
at most twice a second). Each property comes from the last matching rule
that sets it. A CSS-wide keyword is an error. In any other rule, including
`popup` rules, a band property is warning W111 (`band_not_on_window`) and is
dropped.

A themed TextBox paints its field as one part, `text-box::part(well)`: a
background there is the field's ground, and the control's own colour
(`text-box { color: ... }`) is its text's. Its `face` and `edge` are painted
only while the application overrides the field's look (its background or
style), and its text runs share no part identity, so a surface property on
the face or edge, and a colour or surface property on `::part(content)`, is
warning W112
(`part_not_themed`), saying what to style instead; the declaration is
kept. The containers `scrollable-control`,
`container-control`, `user-control` and `split-container` have a ground,
`::part(face)`, over their whole box, painted only when a rule names that
part (`user-control::part(face) { background: #202020 }`); a rule on the
panel family or the face role alone paints none. Under forced high contrast the band draws the high-contrast
palette's focus colour, solid and unflashing; reduced motion and turned-off
ambient motion still a flash at its lit colour. For example,
`window { band-width: 2px; band-lit-color: #c0392b; band-effect: flash }`.
A theme gives the band a steady colour or the built-in flash; the
program's `Window::set_band_appearance` adds cycling, colour roles, a
frequency and textures ([The window band](window-band.md)). The band never takes a resize-edge role: a frameless window
stays frameless.

`rotate`, `transform-origin` and the other `transform-` longhands, text
decoration and spacing, and layout properties (`width`, `margin`, ...) are
warnings: geometry and layout belong to the engine and to forms.

### The node canvas

A graph canvas (control type `node-canvas`) draws every part from the
theme through `resolve_canvas_look` (`gui_forms/theme/canvas_look`), once
per theme, colour scheme, contrast or class change, never per frame. Its
parts, their states and the properties each reads:

| Part | Role | States | Properties |
|---|---|---|---|
| `region` | region | none | `fill-color` (the canvas), `grid-spacing`, `grid-band`, `background-texture` |
| `grid-minor` | grid_minor | none | `stroke-color`, `stroke-width` (both levels' line width) |
| `grid-major` | grid_major | none | `stroke-color` |
| `node` | node | `:hover`, `:state(selected)`, `:disabled` | `fill-color`, `stroke-color`, `stroke-width`, `corner-radius` |
| `node-header` | header | as `node` | `fill-color`, `stroke-color` (the line under it), `color` (the title), `corner-radius` |
| `node-selection` | selection | none | `stroke-color`, `stroke-width`, `corner-radius` (a ring two units outside the node) |
| `port` | port | `:hover`, `:state(drop-accepted)`, `:state(drop-rejected)` | `fill-color`, `stroke-color`, `stroke-width` |
| `link` | link | `:hover`, `:state(selected)`, `:invalid` | `stroke-color`, `stroke-width`, `stroke-dash`, `halo`, `flow`, `flow-speed`, `flow-spacing` (the flow is read from the link at rest) |
| `dashed-link` | link | as `link` | as `link`; the static form of a flowing link |
| `lamp` | lamp | `:checked` (on), `:invalid` (error); neither is off | `fill-color`, `stroke-color`, `stroke-width` |
| `marquee` | marquee | none | `fill-color`, `stroke-color`, `stroke-width`, `stroke-dash` |
| `port-label` | label | as `port` | `color` (a port's name) |
| `focus` | focus | none | `stroke-color`, `stroke-width` (at least 2px), `corner-radius` (added to the item's): a ring two units outside the keyboard-focused node or port |
| `knife` | marquee | none | `stroke-color`, `stroke-width`, `stroke-dash`: the stroke drawn to cut links |
| `link-preview` | link | `:state(drop-accepted)`, `:state(drop-rejected)`; neither is seeking | as `link`, without the flow: the link being dragged |

A property no rule sets takes the canvas's stock value, coloured from the
theme's basic style. The grid shows the level whose spacing on screen lies
in the band, its minor lines fading in across the band, so zooming never
makes the grid pop. The grid variants are classes on the canvas: the
default theme has `paper` (its default), `blue`, `green` and `grey`, as
`node-canvas.blue::part(region)` and the two grid parts; switching is
`remove_class` and `add_class`. Where a theme derives its dark variant,
every canvas colour is mapped by the dark rule by what it paints (the
canvas as a well, nodes and ports as stock faces, headers as chrome,
lines as lines, the selection as a cue, titles as ink), so a theme writes
its canvas in light terms; the colours that carry state keep their hue
(a lamp on stays green, in error red, off a dim neutral; an accepted drop
green, a rejected drop and an invalid link red), only their lightness
moved for contrast. The default theme's `blue` and `grey` variants also
recolour the links, ports' rims, selection and marquee so they read on
their canvas.

A rule reaches one item with `:item()`: `node-canvas::part(node):item(#n42)`
styles the node whose stable ID is `n42`, and
`node-canvas::part(port):item(.warning)` every port of that class. A
socket's data type is a class on its port and on the links it carries,
by convention `socket-<type>`, so `node-canvas::part(link):item(.socket-float)`
colours float links. The canvas resolves one look per distinct item ID
and class set it shows, on the same triggers as its own. The focus ring
is at least two units wide and drawn two units outside the item, so focus
shows by shape as well as colour; a refused link preview is dotted as well
as red. Forced high contrast draws areas
in the plate and lines in the state's edge, a two-unit focus-coloured halo
on the selected link only, no halo on the knife or a link preview, a
focus ring in the focus colour, no minor grid, no marquee fill and no
texture.

Each texture layer is one of the engine's procedural patterns, generated
per display scale in integer arithmetic (the same bytes on every host) in
an idle frame, never inside a paint, and baked by the theme engine into
the window's part cache; until its pattern is made a layer changes
nothing. It stays at its tile's own size at every zoom, so the grain stays
sharp; each layer is at most 3 % contrast (the design language's texture
rule), clamped again when painted. The canvas chooses the colours: the
pattern darkens toward black, or in dark lightens toward white, by its
strength times its contrast. In dark the layers are screened rather than
multiplied, at the same contrast: multiplied, they would change a
near-black canvas by less than one level. A finish layer is the surface finish
`finish()` paints, in the colours its theme writes (white and a light
grey keep it a grain only), as a property of the canvas's world: each
device pixel is the finish at that world position, at the window's scale
times the zoom, so the finish has no period and no seam, pans with the
canvas and grows as it zooms in. The window paints it in tiles of 128
device pixels in idle frames and keeps them (within a 32 MiB budget,
least recently used first): panning reuses them, a new zoom paints new
ones, and until a tile is painted its place shows no finish. Adjacent
tiles join exactly, since each pixel depends only on its world position.
The glint is refused: its light stands over its surface's centre, which
a world has none of. A theme that wants it in dark declares
`:root { color-scheme: light dark; }`, as any theme with a dark variant
does. The `link_flow` effect draws the flow over the
links that carry data in the canvas's own colour, as beads or moving
breaks; it runs only while some link flows and motion is not reduced, and
a still frame draws the marks at rest.

## Motion

`transition` (shorthand and longhands) animates `opacity`, `scale`,
`translate`, `face`, a primitive's animated parameters, and a control
type's registered `animatable` custom properties between the states its
rules name. Timing functions: `linear`, `ease`, `ease-in`,
`ease-out`, `ease-in-out`, `cubic-bezier()`, `steps(n, jump-start |
jump-end)`, and the engine's `follow(<time>)`, `spring(<time>, <damping>)`
and `decay(<time>)`. Every duration is clamped to the engine's 400 ms
ceiling, and reduced motion is the engine's: a theme cannot opt out of it.

`@keyframes` with `animation` on a state rule play once on entering the
state (at most 4 stops between `from` and `to`). With
`animation-iteration-count: infinite` (or `infinite` in the shorthand) they
loop as an ambient effect, at most 30 frames per second
(`animation-frame-rate`), resting at `animation-rest-pose` when the
animation stops.

## `@media`

`prefers-color-scheme: light | dark`, `forced-colors: active | none`,
`prefers-reduced-motion: reduce | no-preference`, and `resolution` with
`min-` and `max-` in `dppx` or `x`. Conditions join with `and`; a comma list
applies the block for each query. Media types other than `all` and `screen`,
`not`, `only` and `or` are errors; an unknown feature is a warning that
skips the block. The conditions are evaluated per window.

A rule never tests a size. A media feature of width, height, inline or
block size, aspect ratio or orientation (with its `min-` and `max-` forms)
is error E305 `size_test_not_admitted`, and so is `@container`. A control's
look is chosen by its states and facts, never by its size, so that one
resolution serves its layout and its painting.

## Colour schemes

A theme declares the colour schemes it has variants for on `:root`:
`:root { color-scheme: light dark; }`, or `light` or `dark` alone. A theme
that declares nothing is light only. The rules for one scheme are written
under `@media (prefers-color-scheme: dark)` (or `light`); unconditioned
rules hold in both, so a dark variant writes only what differs. Any other
word (`normal`, `only`) and `color-scheme` under `@media` are errors;
`color-scheme` outside `:root` is a warning that drops it, and a sheet with
dark rules but no dark variant is warned (W402
`scheme_rules_without_variant`), since those rules then apply nowhere.

A window whose scheme its theme has no variant for shows GUI.Forms' own
theme (`gui-forms`) in that scheme instead: `Window::theme_fallback()` says
so, the warning W403 `theme_variant_missing` is written once per theme and
scheme, and the colours the application set on its controls (`back_color`,
`fore_color`, authored surfaces and parts' colours) are suspended, since
they were chosen against the other theme. Switching back shows the
application's theme and its colours again; `theme_changed` is raised each
time. High contrast uses GUI.Forms' own high-contrast palette in either
case.

The window's scheme is the application's choice
(`PresentationSettings::colour_scheme`) unless the application turns on
`ApplicationResources::set_automatic_colour_scheme(true)`, when every
window follows the host's light or dark preference (capability
`presentation_preferences`; light where the host reports none).

Colour belongs in the theme: setting `back_color` or `fore_color` on a
control still applies, for compatibility, but writes the warning W404
`inline_colour` once per control and property.

`tools/relocate_colours.py` moves the colours a form document writes
(`fore-color`, `back-color` as literal hexadecimal colours) into a theme
sheet: one rule per control, keyed by its escaped stable ID, with the light
value as written and a dark value under `@media (prefers-color-scheme:
dark)` seeded by the dark colour rule (the `gui_forms_dark_colour` filter
the build makes), a starting point to edit. It declares `:root {
color-scheme: light dark }` when the sheet declares no scheme, removes the
statements from the document, and leaves alone any other colour form and any
control the sheet already selects. It prints a diff unless given `--write`.

## Perceptual depth

A theme can say which layer of depth each family sits on, which colours
it keeps for one meaning, and which relations between its layers and
states must hold; the package compiler then checks the compiled theme
against them (owner, 2026-11-29). A sheet that uses none of this compiles
as before.

**Layers.** The layers are, back to front, `back`, `surface`, `raised`
and `overlay`, with two marks drawn on a layer, `ink` and `accent`. Each
family has a default layer (window: back; panel: surface; card, editor,
button, choice, command-button, notice: raised; menu-item, tool-tip:
overlay; accent-button, selection, progress, link, visited-link, badge:
accent). `layer: <layer>` restates it, in a rule of `:family()`
selectors alone (anywhere else it is W107 and dropped):
`:family(card) { layer: overlay }`. A palette role may name the layer it
paints after its colours, last: `ink-on-chrome: #153765 on #d2e4fb
layer(back)`. The depth report lists both.

**Reserved colours.** `reserved: <name> role(<role> [foreground |
background])` or `reserved: <name> <colour>` on `:root` keeps a colour
for one meaning, as each scheme resolves it (a role's dark variant in
dark; a literal written under `@media (prefers-color-scheme: dark)` for
dark alone). GUI.Forms' theme reserves `active-gold` (`role(ink-on-gold
background)`).

**Relations.** `@relations { <name>: <form>; ... }` holds one named rule
a declaration. "Lightness" is the perceived lightness Y^0.55 (Y the WCAG
relative luminance); a layer's colour is its first family's resting face
over the layers behind it (back over white, surface over back, the rest
over surface).

- `order(<layer>, <layer>, ...)`: each layer lighter than the one before.
  In dark, by at least 0.01; in light, lighter or equal, and an equal one
  carries a shadow (ruling 5).
- `order(<state>, <state>, ...) [within(<family>)]`: each state no
  lighter than the one before (deeper is darker), for the family named or
  else every family a user acts on (button, accent-button,
  command-button, choice, menu-item). The states are `rest`, `hover`,
  `pressed`, `selected` and `disabled`.
- `step(<layer>, <layer>, <least>, <greatest>)`: the lightness step
  between the two layers lies in the bounds.
- `near(<state>, <state>, <least>, <greatest>) [within(<family>)]`: the
  lightness distance between the two states lies in the bounds (a quiet
  hover is noticeable but no jump).
- `distinct(<layer or family>, reserved(<name>), <margin>)`: the OKLab
  distance between the two colours is at least the margin.
- `contrast(ink, <layer, family or every-layer>, <ratio>)`: each
  family's text on its face, at rest, hover, pressed and selected (not
  disabled), at least the WCAG ratio.
- `recede(<layer>, <layer>, ..., <step>)`, back to front: atmospheric
  order. The further back a layer, the greyer its ground: each layer's
  OKLab chroma is below the next one's by at least the step. Recession is
  a property of the layers' flat grounds, never a gradient inside a
  control, so no border cuts across it.

Every relation is checked in light and, where the theme has a dark
variant, in dark. A broken `contrast` relation refuses the theme (E420
`relation_contrast_broken`); any other is a warning (W406
`relation_broken`) and the theme is kept (ruling 4). A rule named again
replaces the earlier one, so a package may restate a base's. A layered
user theme is not checked alone. GUI.Forms' theme states
`text-on-layers: contrast(ink, every-layer, 4.5)`, `quiet-hover:
near(rest, hover, 0, 0.14)` and `accent-apart: distinct(accent,
reserved(active-gold), 0.03)`, which every package compiled onto it
inherits. It states no depth order: its window and panel share one ground,
and in dark a pressed command button or menu item is lighter than at rest.

**Structure.** `@structure { ... }` declares what a floor's recipes cannot
say, for a theme package with its own floor (below): `focus: dotted |
solid <width>` (its focus ring, 0 to 8px), `pressed-offset: <x> <y>`
(whether pressed content moves, -8 to 8px each), `scroll-arrows: auto |
none`, `splitter-grip-reach: <length>` (how near the pointer comes before
a split seam's dotted grip shows, 0 to 256px, 40px by default; 0 keeps it
hidden), and the compatibility colours controls outside the role model read:
`face`, `face-light`, `paper`, `border`, `dark-border`, `text`,
`disabled-text`, `accent`, `accent-light`, `link`, `visited-link`. Another
property is a warning; a value of the wrong kind refuses the sheet.

**Seed.** `@seed { accent: <colour>; elevation-step: <number>; gold:
<colour>; gold-margin: <degrees>; }` derives the theme from one colour, as
the familiar theme `lodestone` is: the sheet is compiled again onto the
theme its seed derives, whose base declares the 26 built-in colour roles
from the seed (light, and dark under `@media (prefers-color-scheme:
dark)`), so `role()` reads the seed's colours, reserves the derived gold
and states lodestone's relations. Everything the sheet writes stands over
what the seed derives. `accent` is required; `elevation-step` (the
lightness step between layers) is 0.005 to 0.12, 0.035 by default; the
layers are tinted toward the accent's hue, least at the back and more on
each layer in front (atmospheric order, `depth-recede`); `gold`
(#ffcf66) is the reserved active gold the accent is kept apart from, by
at least `gold-margin` degrees of hue (30). The seeded theme does not
follow the host's accent.

**The depth report.** `gui_forms_theme_check --depth [<package>...]`
prints, for the packages compiled onto the base (or the base alone), or
`--familiar <id>` for a familiar theme: each layer's family, ground,
lightness, step, chroma, ink and contrast per scheme; every relation row with its
measure, bounds and verdict; the families and roles the sheet placed; and
each reserved colour with the nearest layer ground. The Gallery's
Perceptual depth page draws the window's theme the same way.
`read_theme_depth` and `theme_depth_report`
(`gui_forms/theme/perception/theme_depth.hpp`) are the library's.

## Inline styles

`Control::set_inline_style` takes the same language for one control: its
own declarations, then blocks for its parts and states with the control's
selector implied.

```cpp
const InlineStyleResult result = button.set_inline_style(
    "--lift: 0.6; opacity: 0.9 !important; ::part(face):hover { scale: 1.04 }");
```

Inline declarations win over the theme's, except where only the theme's is
`!important`. A refused style changes nothing: the control keeps its
previous style, and the result holds the diagnostics, which name the file
`inline:<stable ID>`. An inline style's custom properties take part in the
theme's cascade: where the style defines a name the theme's rules read, those
rules read the style's value for that control, and the style's own `var()`
of a name only the theme defines reads the theme's. Such a style is compiled
against the theme in effect, and again when that theme changes; a theme
against which it no longer compiles is refused (`std::invalid_argument`,
naming the first error), the old theme staying in use.

## User themes

A user theme is a sheet a program's user writes: a main file
`themes/<name>.css` and an optional folder `themes/<name>/` beside it. The
main file opens with a header, which makes it a theme:

```css
@theme { version: "1.0.0"; author: "A. User"; engine: ">=0.3"; }
button::part(face) { background-color: #2b3a4a !important }
```

The header is the sheet's first item (`E207` elsewhere); its descriptors
are strings, and `engine` is a bound as a manifest's (`">=0.3"`). The
folder's top-level `.css` files are further sheets of the theme, loaded
before the main file in filename order, or where an `@import "editor.css";`
names one; its top-level `.png` and `.svg` files are images
(`url("resource:wood.png")`); `icons/<identifier>.png` (or `.svg`) overrides
one of the program's icons. An SVG file is read the way the property that
names it uses it, not by the folder it sits in. Named by an image property
(`background-image`, `border-image`, `mask-image`), it is drawn once, in its
own colours, at twice its intrinsic size (at most 1024 pixels a side).
Named in `@stock-icons`, it replaces one stock icon variant, keeps only its
geometry and takes the icon's colours, as the stock icon would, so dark
schemes and high contrast follow:

```css
@stock-icons { outline-24-academic-cap: url("resource:cap.svg"); }
```

Each declaration's name is the variant, `<style>-<grid>-<name>`: `outline`
or `solid`, then 16, 20 or 24, then the icon's name. A variant the stock set
does not hold warns `W501`, and a file that does not read as vectors, or
draws nothing on the grid, warns `W503`; the stock icon stays. One file may
serve both uses. Theme packages write the same at-rule. `@import "<package>"` imports one of the program's own
theme packages. `compile_user_theme` compiles the files a host read.

Under a program's own theme (the layered policy,
`ApplicationResources::set_user_theme_policy`), a user theme's ordinary
declarations apply only where the program declares nothing for that
property of that part, and its `!important` ones over the program's
ordinary declarations, never over the program's own `!important` ones.
Forced high contrast stands over every user declaration, and a user theme's
opacity is at least 0.5, so that no user theme hides a control. A program
may instead let a user theme replace its own, or refuse user themes.

A program's icons are registered with an identifier, segments of lowercase
letters, digits and dashes joined by `.` (`toolbar.save`,
`ApplicationResources::register_icon`), and each may be marked fixed, for
such as a security indicator. A user theme's `icons/toolbar.save.png`
replaces that icon (`ApplicationResources::icon`) when it decodes, is at
most 1024 by 1024 pixels and 1 MiB, and is not fully transparent. Each
other icon file is a warning and is ignored: one naming no program icon
(`W501`), one replacing a fixed icon (`W502`), and one breaking those
rules (`W503`).

A program finds its users' themes at launch with `scan_user_themes`, which
reads the `themes/` folder beside the program and the per-user one
(`per_user_theme_folder`, under the platform's configuration folder; the
per-user theme wins a name). It reads at most 64 themes a folder, and
compiles each into the program's resources
(`ApplicationResources::compile_user_theme`), so a list can show the
themes that compile and the refused ones with their diagnostics. A `.css`
file without the header is no theme, and the scan's log says so.
`read_theme_command_line` reads `--theme <name>`, `--theme built-in` (no
user theme; the way back that needs no reading) and
`--export-themes [folder]`; `select_user_theme` applies the choice before
the first window. `export_user_themes` writes the program's own packages
as user themes, each a verbatim copy that changes nothing until edited,
with the overridable icons and a `README.txt`, and never overwrites a file.

### A theme from the command line, in every program

Every GUI.Forms program, C++ or through the C ABI, takes a theme from the
command line it was started with, with no code of its own:

```text
program --theme built-in          no user theme (the way back)
program --theme harbour           the user theme `harbour`
program --theme my-colours.css    that sheet, read as a user theme
```

A value ending in `.css` (in any case) or holding a path separator is a
sheet's path; `built-in` is no user theme; any other value is a user
theme's name, found in the `themes/` folder beside the program or the
per-user one (the program's name is its executable's file name without
the extension). A sheet needs no `@theme` header: being named makes it a
theme. The environment variable `GUI_FORMS_THEME_SHEET` takes the same
values, for a program started without `--theme`.

The command line wins over the environment, and both win over the
program's own choice (its saved setting, selected with `set_user_theme`)
for that run. The program's `UserThemePolicy` holds over all of them:
under `layered` (the default) the sheet is layered under the program's
own theme, under `replaces_program_sheet` it takes the program sheet's
place, compiled onto the program's base, and under `refused` the request
is ignored with a warning. The request is read when the application is
made and settled when its first window is made, after the program has
chosen its policy (C ABI: `themes.set_user_theme_policy`).

A request that cannot be met is never applied: a sheet that does not
compile, a file that does not read, a name no theme has, or a misformed
command line (`--theme` without a value, or given twice). Its findings go
to stderr as `path:line:column: error code ...`, and the program runs on
its own theme. `ApplicationResources::theme_request_report` (C ABI:
`themes.theme_request`) says what the request did.

The options stay in the process's arguments: the platform hands a program
its argument vector before any library code runs, and GUI.Forms does not
rewrite it. A program that parses its own arguments passes them over with
`program_arguments`. The Gallery's own option for its base is
`--theme-base gui-forms|windows-professional`.

## Not yet built

- A registered custom property whose value reads an engine input or a
  published value (an expression the engine evaluates per frame) is
  refused (`E405`).
- A gradient positioned at the pointer, which the plan lowers to the `sheen`
  primitive, is refused (`E405`).
- Procedural backgrounds are written `pattern(felt, ...)` and the like
  (above); a bare `felt()` or another pattern called as a function of its
  own is an unknown function, warning W103 (`unknown_function`), and is
  dropped.
