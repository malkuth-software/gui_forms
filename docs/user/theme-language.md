(theme-language)=
# GUI.Forms theme language

A GUI.Forms theme is written in a subset of CSS. The same language styles a whole
program (a theme package) and one control (an inline style). A selector names one part
of one control, a value is folded when the sheet is compiled unless it reads a per-frame
input, and a structural error refuses the whole sheet. Windows Forms styles a control
through its properties (`BackColor`, `FlatStyle`) and WPF through `Style` and
`ControlTemplate` in XAML; a GUI.Forms control keeps its properties, and its look comes
from the theme. This page covers sheets, selectors, custom properties, motion and inline
styles. The rest of the language:

- [Theme compilation](theme-compilation.md): packages, floors, bases, diagnostics and
  provenance;
- [Theme values](theme-values.md): units, colors, expressions and images;
- [Theme color schemes and media queries](theme-color-schemes.md);
- [Theme properties](theme-properties.md), with its detail pages;
- [Perceptual depth checks](theme-depth-checks.md);
- [User themes](user-themes.md).

The [theme reference](theme-reference/index.md) is the exact catalog: one entry for each
at-rule, selector, value form, palette role, property, primitive and diagnostic, with
compiled examples.

The conformance corpus, `tests/theme_language/conformance/` in the
`malkuth-software/gui_forms_tests` repository, holds compiled examples of these pages' forms with their expected results; its coverage
table, `COVERAGE.tsv`, lists each form it covers and its example.

## Sheets

The source is UTF-8 (a leading byte order mark is kept and ignored), at most 1 MiB, with
LF, CRLF or CR line breaks. A sheet holds style rules, `@import`, `@media`,
`@keyframes` and the GUI.Forms at-rules (`@filter`, `@relations`, `@structure`, `@seed`,
`@stock-icons`, `@theme`):

```css
@import "palette";
@media (prefers-color-scheme: dark) { button { opacity: 0.9 } }
@keyframes pulse { from { opacity: 0.5 } to { opacity: 1 } }
button::part(face):hover { scale: 1.04; transition: scale 90ms ease }
```

CSS's error recovery is not used: a structural defect (a missing `}`, a declaration
outside a rule, a stray token) is an error. Style rules do not nest. A sheet holds at
most 10,000 rules (counting the rules that selector lists, `:is()` and media query lists
expand into), 64 declarations per rule, 32 levels of nesting and strings of 4 KiB.

## Selectors

A selector is a compound selector naming one part of one control, after at most eight
ancestor compounds joined by the descendant combinator (whitespace) or the child
combinator (`>`): `#settings .row > button`. An ancestor compound names only a control
type, a stable ID and classes (or `*`), so a rule changes only when an ancestor's type,
ID or classes change, or a control moves; the control's subtree is then resolved again.
Ancestors more than 256 levels up are not matched.

| Form | Example |
|---|---|
| control type | `button`, `track-bar` (the registered id, in kebab case) |
| any control | `*`, or no type |
| stable ID | `#player-play` |
| class | `.primary` |
| part | `::part(scroll-thumb)` |
| part role | `::role(face)` |
| state | `:hover` `:active` `:focus` `:focus-visible` `:checked` `:indeterminate` `:disabled` `:enabled` `:read-only` `:invalid` `:open` `:default`, and every other published state as `:state(drag-proximate)` |
| relation fact | `:within(well)`, `:depth(1)` to `:depth(4)` (4 or deeper), `:edge(top, joined)` (a side, then `free`, `seam`, `well` or `joined`), `:on(shelf)`, `:near(fold)`: where a geometry panel's layout put the control (layout.md, Geometry); paint only, like a state |
| geometry object | `well`, `seam`, `fold`, `shelf`, `relief` as subjects, with `#name` and classes: `flex-panel seam.between` |
| custom state | `button::part(face):state(danger)`: a state the control type declares (below) |
| either of | `button:is(:hover, :focus-visible)::part(face)`, at most 32 arguments |
| either of, counting nothing | `button:where(.primary, #save)` |
| none of | `button:not(.primary, :hover)`: compounds of types, stable IDs, classes, states and families, not nested |
| family | `:family(accent-button)`: the parts a control draws for that visual family |
| item | `:item(#n42)`, `:item(.socket-float)`, `:item(#n42.warning)`: one item of an item-drawing control by its stable ID and classes, written with no spaces between them |
| selector list | `button, check-box { ... }` |
| surface | `window`, `popup`, with the surface root's classes and stable ID: `window#settings`, `popup.alert` |

The families are `window`, `panel`, `card`, `button`, `accent-button`,
`command-button`, `choice`, `editor`, `menu-item`, `selection`, `progress`, `tool-tip`,
`link`, `visited-link`, `notice`, `badge` and `popup`. `:family(popup)` is the one
surface every popup draws its plate and text from: a menu, a drop-down list, a lookup
list and a date picker's calendar. A theme styles all of them with one rule, as a WinUI
flyout presenter style does, and a `menu-item` or `selection` rule styles the rows on it.
The family says nothing about elevation: stacking is drawn by the overlay shadow alone.
The `popup` surface selector names a native popup window, not this family. An `:item()` selects a node canvas's node, port or link
([Control-specific theme properties](theme-control-parts.md#the-node-canvas)), never a
control's own part.

These are errors: `:has()`, `:nth-*()`, attribute selectors, the sibling combinators `+`
and `~`, a combinator inside a group, `&`, a `:not()` inside a `:not()`, a part, role,
surface or `:item()` inside a `:not()`, more than one stable ID in an `:item()`, and an
`:item()` in an ancestor compound. An unknown control type, state or pseudo-class is a
warning (W106) that drops the rule. A part the selector's control type lacks is a
warning too, but, as CSS's `::part()` matches nothing for a part the element lacks, it
leaves out only its own selector: in `user-control::part(lid), panel::part(face)` the
panel rule still applies.

### Specificity

Specificity is CSS's: stable IDs, then classes and states (pseudo-classes) together, then
control types and parts (the part's name and role, as pseudo-elements). An `:item()`'s
stable ID counts as a stable ID and each of its classes as a class. `:family()` counts as
a pseudo-class, `:is()` and `:not()` as their most specific argument, and `:where()` as
nothing. A surface selector counts as a control type. So `button:hover` beats
`.primary`, as in CSS.

A package compiled onto the GUI.Forms base (`ThemeBase::gui_forms`) sits above the base
sheet as CSS's author origin sits above the user-agent origin: every rule of the package
beats every rule of the base, whatever the specificity, and the base's `!important`
declarations lose to the package's. The base alone is the program's own sheet.

A control's fonts are resolved for no family, so a font property in a `:family()` rule
is a warning that drops it.

### Custom states

`:state(name)` reads a standard state first: every published state has a registered
name (`drag-proximate`, `pending`), and that state wins. A name that is not a standard
state is a custom state of the selector's control type: one the type's anatomy declares
in its `custom_states` (a button's `danger`, an indicator lamp's `on` and `error`), or,
when the selector's part is an item part, one the declaring item system declares (a
document tab's `modified` and `pinned`). A custom state counts as a pseudo-class.

A custom state belongs to its control type, so a selector that names no control type
(`::part(face):state(danger)`, `:family(button):state(danger)`) cannot name one, and a
custom state its type does not declare (`check-box:state(danger)`) is a warning (W106)
naming the type checked. Either leaves out only its own selector, as an unknown part
does. Inside `:not()` a custom state is read against the argument's own control type, or
the selector's when the argument names none. A control's inline style cannot name a
custom state, because its selectors name no control type.

A control type cannot declare a custom state named as a standard one:
`validate_control_anatomy` refuses it (`custom_state_shadows_standard_state`), and two
custom states of one type cannot share a name (`duplicate_custom_state`).

### Surfaces

`window` and `popup` select a surface, not a control. A top-level window, an owned window
or a floating panel in its own window is a `window`; a native popup window (an
alert-like owned window, such as a task dialog's or a font dialog's panel) is a `popup`.
Menus, drop-downs and tooltips are their owner's controls, painted by the owner whether
they show as overlays or in Popup and Splash windows, so ordinary control rules style
them and they take no backdrop. A surface selector takes no control type, part, role or
state. What a surface rule holds is in
[Theme rules for windows and popups](theme-surfaces.md).

## Custom properties

`--name: <tokens>` defines a custom property, and `var(--name)` or
`var(--name, fallback)` reads it. Definitions cascade per part like any property,
`!important` included: `button.loud { --lift: 0.8 }` holds for loud buttons only. A
`var()` of a name no rule defines, without a fallback, is an error, and so is a cycle.
The GUI.Forms theme engine's inputs (`--pointer-x`, `--pointer-y`, `--time-in-state`,
`--display-scale`, `--text-scale`) are reserved names; defining one is an error. A sheet
holds at most 1,024 custom properties; a substitution is at most 4,096 tokens, and a
rule makes at most 128 copies of itself for the combinations of definitions it reads.

### Registered custom properties

A control type may register custom properties with a kind
(`StylePropertyDeclaration` in its anatomy; [Custom
controls](custom-controls.md#style-properties-of-your-own)), as CSS's
`@property` registers a syntax; no sheet registers one. A definition of a
registered name in a rule whose subject is that type (and the registered
part) is checked against the kind after `var()` substitution: `number`,
`integer` (whole) and `length` (`px`, `em`) and `angle` (`deg`, `rad`,
`turn`) within the registered range, `colour` in any color form, `choice`
one of its keywords, `boolean` `true` or `false`. A wrong kind is `E402`,
out of range `E403`, a unit the kind does not take `E404`, an unknown
keyword `E406`, more than one value `E401`, and `inherit`, `unset` or
`revert` `E405`; `initial` defines the registered initial value. A
registered color keeps the role it was written with, and under forced
colors is the palette's, as a primitive's color parameter is (a literal
takes the state's plate). `transition: --name <time> <easing>` moves a
property registered `animatable` when its value changes, on the rule of
the state entered; a transition naming one the rule's type does not
register for the part, or not as animatable, is `E405`. A property
registered for `arrangement` in a rule naming a state is dropped (`W107`),
as a font is. A registered value that reads an engine input or a published
value (an expression evaluated per frame) is refused (`E405`). The same
name in a rule naming no type, or another type, is an untyped custom
property; `var()` reads a registered name as any custom property. The
control reads the per-part winner, which cascades as every property does
(levels, `!important`, specificity, `@media`, user themes, inline styles
and looks).

## Motion

`transition`, as the shorthand and the longhands, animates `opacity`, `scale`,
`translate`, `face`, a primitive's animated parameters and a control type's registered
`animatable` custom properties between the states its rules name. The timing functions are `linear`, `ease`, `ease-in`, `ease-out`, `ease-in-out`,
`cubic-bezier()`, `steps(n, jump-start | jump-end)`, and the GUI.Forms additions
`follow(<time>)`, `spring(<time>, <damping>)` and `decay(<time>)`. Every duration is
clamped to 400 ms. Reduced motion is applied by the GUI.Forms theme engine, and a theme
cannot opt out of it.

`@keyframes` with `animation` on a state rule play once on entering the state, with at
most 4 stops between `from` and `to`. With `animation-iteration-count: infinite` (or
`infinite` in the shorthand) they loop as an ambient effect, at most 30 frames per
second (`animation-frame-rate`), and rest at `animation-rest-pose` when the animation
stops.

## Inline styles

`Control::set_inline_style` takes the same language for one control: its own
declarations, then blocks for its parts and states, with the control's selector implied.

```cpp
const InlineStyleResult result = button.set_inline_style(
    "--lift: 0.6; opacity: 0.9 !important; ::part(face):hover { scale: 1.04 }");
```

Inline declarations win over the theme's, except where only the theme's is
`!important`. A refused style changes nothing: the control keeps its previous style, and
the result holds the diagnostics, which name the file `inline:<stable ID>`.

An inline style's custom properties take part in the theme's cascade. Where the style
defines a name the theme's rules read, those rules read the style's value for that
control, and the style's own `var()` of a name only the theme defines reads the theme's.
Such a style is compiled against the theme in effect, and again when that theme changes.
A theme against which it does not compile is refused (`std::invalid_argument`, naming
the first error), and the previous theme stays in use.

An inline style can also be compiled at build time (`gui_forms_add_inline_styles`) and
passed to `set_inline_style` as a `CompiledInlineStyle`. The program then does not
compile it at run time, and a program declared `FIXED_THEME` keeps its styles. See
[Themes compiled at build time](theme-compilation.md#themes-compiled-at-build-time).

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| Restyle every button | Set `FlatStyle`, `BackColor` on each, or subclass | One rule: `button::part(face) { ... }` |
| Hover and pressed looks | Handle `MouseEnter`, `MouseDown` and repaint | `:hover`, `:active` states, with `transition` |
| Style one control | Its properties | Its properties, or `Control::set_inline_style` |
| Group controls for styling | Shared code or a subclass | `classes` on the control, `.name` in the selector |

## Where it lives

- {src}`src/core/theme_language/`: the parser and compiler.
- {src}`include/gui_forms/theme/`: the public theme types.
- {src}`assets/themes/`: the theme packages that ship with GUI.Forms.

## See also

- [GUI.Forms themes](themes.md): the task guide.
- [Theme compilation](theme-compilation.md)
- [Theme properties](theme-properties.md)
- [Designing a theme](design-language.md): rules for materials, attention and motion

```{toctree}
:caption: Language reference
:maxdepth: 1

theme-compilation
theme-values
theme-color-schemes
theme-properties
theme-fills
theme-filters-and-masks
theme-light-maps
theme-control-parts
theme-surfaces
theme-depth-checks
```
