(theme-reference-selectors)=
# GUI.Forms theme selectors and cascade

A selector names the parts a rule styles: a control type, its stable ID and classes, a
part or a part role, states and facts, and the controls it sits in. This page gives the
selector grammar, every simple selector, the refused CSS forms, specificity and the
cascade. The notation is defined in [GUI.Forms theme reference](index.md#notation). The
reader is {src}`src/core/theme_language/selector/theme_selector.cpp`; the names come from
the control anatomies listed in {src}`manifests/control-schema.json`.

![A selector, #settings\.root > button.primary::part(face):hover, split into ancestor, type, class, part and state, with the specificity each adds.](../diagrams/theme-selector-anatomy.svg)

## Grammar

```text
selector-list = complex { "," complex } ;
complex       = { ancestor combinator } compound ;
combinator    = whitespace | ">" ;
ancestor      = ( type | "*" | "#" id | "." class ) { "#" id | "." class } ;
compound      = ( type | surface | "*" ) { simple } | simple { simple } ;
simple        = "#" id | "." class | ":" state-pseudo-class
              | "::part(" part ")" | "::role(" role ")"
              | ":state(" state ")" | ":family(" family ")" | ":item(" item ")"
              | ":within(well)" | ":depth(" ( "1" | "2" | "3" | "4" ) ")"
              | ":edge(" side "," code ")" | ":on(shelf)" | ":near(fold)"
              | ":is(" compound-list ")" | ":where(" compound-list ")"
              | ":not(" compound-list ")" ;
compound-list = compound { "," compound } ;
item          = ( "#" id | "." class ) { "#" id | "." class } ;
side          = "top" | "end" | "bottom" | "start" ;
code          = "free" | "seam" | "well" | "joined" ;
```

- The type, the surface or `*` comes first in its compound (E301 `a control type after
  another simple selector`). The other simple selectors may come in any order: a
  compound is a set.
- Whitespace inside a compound or a group is not admitted: `:is(group-box button)` is
  E302 `whitespace inside a group`. `:item()` takes its ID and classes written together:
  `:item(#n42.warning)`.
- A selector list is one rule for each selector it expands into, in written order, and
  each `:is()` or `:where()` argument expands into a selector of its own. They count
  toward the 10,000 rules (E502).
- One compound holds at most one control type, one stable ID, one part, one role, one
  surface, one family and one item ID: `button:is(check-box)` is E301 `two control
  types`. Classes and states repeat freely.
- An expanded selector holds at most 32 simple selectors (E510).

Valid:

```css
button, check-box::part(label), #save-button, .toolbar-key::part(face):hover,
*::role(focus), :family(accent-button)::part(face) {
  opacity: 0.95;
}
group-box button::part(face), tool-strip > button::part(label) {
  opacity: 0.9;
}
```

## Simple selectors

| Form | Selects | Specificity | Refused or dropped |
|---|---|---|---|
| `button` | a control type, in kebab case: a stock type from {src}`manifests/control-schema.json`, a program's own type, or a geometry kind (`well`, `seam`, `fold`, `shelf`, `relief`) | type | unknown or not lowercase kebab case: W106, the rule dropped |
| `*` | every control | none | after another simple selector: E301 |
| `#save-button` | the control whose stable ID is the name, spelled exactly. A dot or other character no name holds is escaped: `#gallery\.heading`. On a geometry kind it names the geometry object. | ID | `#3d`, a hash that is no name: E301 `a stable ID must be a name`; two different IDs: E301 |
| `.toolbar-key` | a control holding the style class. A class name is a lowercase letter, then lowercase letters, digits, `-` and `_`, at most 64 characters. On a geometry kind it names the object's classes. | class | `.Flat`: E301 `not a style class name`; `.` alone: E301 |
| `::part(face)` | the named part, in kebab case. With a control type, a part that type or one of its item systems declares; without one, a part some type declares. | type | a part the type lacks: W106, and only that selector of the list is left out; two parts: E301 |
| `::role(focus)` | every part with that role ([part roles](#part-roles)) | type | unknown role: W106, the rule dropped; two roles: E301 |
| `window`, `popup` | a top-level window's surface, a popup's surface, written where a type would be. Takes only classes and a stable ID, has no ancestors, and holds only `backdrop`, `backdrop-filter` and, on `window`, the `band-*` properties. | type | with a type, part, role, state or item: E301 `a window or popup selector takes only classes and a stable ID`; as an ancestor or after one: E301; any other property: W107 `<property> on a window or popup` |
| `:hover` and the [state pseudo-classes](#state-pseudo-classes) | a standard state | class | |
| `:state(danger)` | a standard state by its name, or else a custom state of the selector's control type (of the item system declaring the part, for an item part) | class | no type to declare it: W106 `no control type to declare <name>`; a type without it: W106 `<type> declares no custom state <name>`; either leaves out only that selector |
| `:family(card)` | a control of a visual [family](#visual-families) | class | unknown family: W106 |
| `:item(#n42.warning)` | an item part for an item with that stable ID and those classes | ID for the ID, class for each class | empty or other tokens: E301 `':item()' takes an item's #id and .classes` |
| `:within(well)` | a control inside a well | class | another word: E301 `':within()' takes well` |
| `:depth(n)` | a control at well depth 1, 2, 3, or 4 and deeper | class | another number: E301 `':depth()' takes 1, 2, 3 or 4 (4 or deeper)` |
| `:edge(top, seam)` | the control's edge on that side meets that neighbor: `free`, a `seam`, a `well` or a `joined` control | class | `left`, `right` or a missing comma: E301 |
| `:on(shelf)` | a control standing on a shelf | class | another word: E301 |
| `:near(fold)` | a control next to a fold | class | another word: E301 |
| `:is(a, b)` | either argument | its most specific argument | see [groups](#is-where-and-not) |
| `:where(a, b)` | either argument | none | |
| `:not(a, b)` | none of the arguments | its most specific argument | |

The relation facts (`:within()`, `:depth()`, `:edge()`, `:on()`, `:near()`) are written by
the geometry container that holds the control, after its layout ([Layout](../layout.md)).
A rule that reads one styles paint only; a font longhand in it is W107
`<property> in a relation-fact rule`.

Valid: custom and standard states, families, items and facts.

```css
button:state(danger)::part(face) { opacity: 0.9; }
:family(card)::part(face) { opacity: 0.95; }
list-box::part(content):item(#n42.warning) { opacity: 0.9; }
button:within(well)::part(face), button:depth(2), button:edge(top, seam),
button:on(shelf), button:near(fold) {
  opacity: 0.9;
}
```

Refused: a physical side.

```css
button:edge(left, seam) { opacity: 0.9; }
```

```text
sheet.theme.css:1:13: error E301 selector_syntax: ':edge()' takes top, end, bottom or start, then free, seam, well or joined (in button:edge(left, seam))
```

Refused: a class name with a capital.

```css
.Flat { opacity: 0.9; }
```

```text
sheet.theme.css:1:2: error E301 selector_syntax: not a style class name (in .Flat)
```

Dropped: a part the type lacks leaves out its own selector; the other stays.

```css
button::part(thumb), check-box::part(indicator) { opacity: 0.5; }
```

```text
sheet.theme.css:1:14: warning W106 unknown_selector_name: thumb (in button::part(thumb), check-box::part(indicator))
```

Dropped: a custom state the type does not declare.

```css
check-box:state(danger) { opacity: 0.9; }
```

```text
sheet.theme.css:1:17: warning W106 unknown_selector_name: check-box declares no custom state danger (in check-box:state(danger))
```

Refused: a surface with a part.

```css
window::part(face) { opacity: 0.9; }
```

```text
sheet.theme.css:1:1: error E301 selector_syntax: a window or popup selector takes only classes and a stable ID (in window::part(face))
```

### State pseudo-classes

| Pseudo-class | State | Note |
|---|---|---|
| `:hover` | `hot` | the pointer is over the control |
| `:active` | `pressed` | |
| `:focus` | `focused` | |
| `:focus-visible` | `focus-visible` | focus shown by the keyboard |
| `:checked` | `checked` | |
| `:indeterminate` | `indeterminate` | |
| `:disabled` | `disabled` | |
| `:enabled` | `enabled` | |
| `:read-only` | `read-only` | |
| `:invalid` | `invalid` | |
| `:open` | `open` | |
| `:default` | `preselect` | the default button's cue |

Every other standard state is written with `:state()`, in kebab case: `normal`, `hot`,
`pressed`, `captured`, `focused`, `focus-visible`, `preselect`, `selected`, `checked`,
`indeterminate`, `current`, `active-tool`, `enabled`, `disabled`, `unavailable`,
`read-only`, `invalid`, `pending`, `open`, `closed`, `expanding`, `collapsing`,
`interrupted`, `drop-accepted`, `drop-rejected`, `key`, `secondary-participating`,
`drag-proximate`, `deactivated`, `high-contrast`, `reduced-motion`, `within-well`,
`depth-1` to `depth-4`, `edge-<side>-<code>` (for each side and code above), `on-shelf`,
`near-fold`, `lead` and `subject`. `lead` and `subject` are written by the container that
holds a `pair` ([GUI.Forms form language](../form-language.md)). A pseudo-class of the same
name (`:lead`, `:pressed`) is not one: it is W106.

A name `:state()` gives is read as a standard state first, so a custom state never
shadows a standard one. The custom states admitted to the stock vocabulary are
`modified`, `pinned` and `attention`, declared by the item systems that use them; a
type's own custom states are listed with its anatomy (`button` declares `danger`,
`check-box` declares `toggle`).

### States and parts

A state may be written before or after `::part()`; the compound is one set, so
`scroll-bar:active::part(thumb)` and `scroll-bar::part(thumb):active` are one selector
with one specificity. A state in a compound with a part tests the part's facts: a part
that takes states of its own (a scroll bar's thumb is pressed while its arrows are not)
is tested on its own states; any other part shares its control's states, or its item's
for an item part. This differs from CSS, where a pseudo-class after `::part()` would test
the part element and one before it the host.

```css
scroll-bar::part(thumb):active, scroll-bar:active::part(thumb) { opacity: 0.9; }
```

### Part roles

`::role()` takes one of: `region`, `shadow`, `face`, `edge`, `keyline`, `perimeter`,
`sheen`, `seam`, `divider`, `caption`, `cap`, `well`, `track`, `fill`, `thumb`,
`actuator`, `indicator`, `activity`, `glyph`, `icon`, `label`, `content`, `caret`,
`disclosure`, `grip`, `chip`, `focus`, `preselect`, `selection`, `validation`, `drop`,
`image`, `plot`, `graticule`, `trace`, `axis`, `tick`, `tick-label`, `grid-major`,
`grid-minor`, `legend`, `legend-entry`, `marker`, `crosshair`, `annotation`,
`color-scale`, `series`, `arc`, `needle`, `beak`, `scrim`, `node`, `header`, `port`,
`link`, `lamp`, `marquee`. A `primitive` selected in a rule naming a role must paint that
role (E402 `the primitive does not paint the role <role>`).

### Visual families

`:family()` takes one of: `window`, `panel`, `card`, `button`, `accent-button`,
`command-button`, `choice`, `editor`, `menu-item`, `selection`, `progress`, `tool-tip`,
`link`, `visited-link`, `notice`, `badge`, `popup`.

### :is(), :where() and :not()

- Each argument is one compound: no combinator and no whitespace inside (E302).
- At most 32 arguments (E509); groups nest at most 32 deep (E504).
- `:is()` and `:where()` multiply their compound: `:is(button, check-box)::part(label)`
  is two selectors.
- `:not()` is one simple selector whose arguments become the selector's exclusions. Its
  arguments hold a type, a stable ID, classes, states, custom states and a family; a
  part, role or surface is E301 `':not()' takes no part, role or surface`. A `:not()`
  inside a `:not()` is E303. `:is()` inside `:not()` is admitted.
- Written without arguments (`:is`), any of them is E301 `':is' takes arguments`.

Valid:

```css
:is(button, check-box, radio-button)::part(label):is(:hover, :focus-visible) { opacity: 0.9; }
:where(button, check-box)::part(label) { opacity: 0.9; }
button:not(:disabled, .flat)::part(face) { opacity: 0.9; }
```

Refused: a negation inside a negation.

```css
button:not(:not(:hover)) { opacity: 0.9; }
```

```text
sheet.theme.css:1:12: error E303 pseudo_class_not_admitted: ':not()' inside ':not()' (in button:not(:not(:hover)))
```

Refused: a combinator inside a group.

```css
:is(group-box button) { opacity: 0.9; }
```

```text
sheet.theme.css:1:15: error E302 combinator_not_admitted: whitespace inside a group (in :is(group-box button))
```

## Refused CSS selectors

Each of these refuses the theme.

| Written | Code |
|---|---|
| `:has()`, `:nth-child()`, `:nth-last-child()`, `:nth-of-type()`, `:nth-last-of-type()`, `:first-child`, `:last-child`, `:only-child`, `:first-of-type`, `:last-of-type`, `:only-of-type`, `:empty`, `:focus-within`, `:read-write`, `:link`, `:visited`, `:any-link`, `:target`, `:scope`, `:host`, `:lang()`, `:dir()`, `:placeholder-shown`, `:required`, `:optional` | E303 |
| `::before`, `::after`, `::first-line`, `::first-letter`, `::marker`, `::placeholder`, `::selection`, `::backdrop`, `::file-selector-button` | E303 |
| `:not()` inside `:not()` | E303 |
| an attribute selector, `[disabled]` | E304 |
| `+`, `~`, nesting `&` | E302 |
| whitespace or `>` inside `:is()`, `:where()`, `:not()` | E302 |

Any other pseudo-class or pseudo-element name (`:pressed`, `:lead`, `::marker2`, and
`:root` anywhere but the palette's own `:root` block) is an unknown name: W106, and the
rule is dropped.

```css
button:nth-child(2) { opacity: 0.5; }
```

```text
sheet.theme.css:1:7: error E303 pseudo_class_not_admitted: nth-child (in button:nth-child(2))
```

```css
button[disabled] { opacity: 0.5; }
```

```text
sheet.theme.css:1:7: error E304 attribute_selector_not_admitted (in button[disabled])
```

```css
label + text-box::part(face) {
  opacity: 0.9;
}
```

```text
sheet.theme.css:1:7: error E302 combinator_not_admitted: + (in label + text-box::part(face))
```

```css
button:pressed { opacity: 0.5; }
button::part(face) { opacity: 0.9; }
```

```text
sheet.theme.css:1:8: warning W106 unknown_selector_name: pressed (in button:pressed)
```

## Combinators

| Combinator | Selects | Where |
|---|---|---|
| whitespace | the compound inside any control the ancestor compound matches | between compounds at the list's level |
| `>` | the compound whose parent control the ancestor compound matches | between compounds at the list's level |

- A selector has at most 8 ancestor compounds (E510 `8 ancestor compounds`).
- An ancestor compound holds only a control type, a stable ID and classes. A state,
  family, part, role, item or relation fact there is E301 `an ancestor compound takes
  only a type, a stable ID and classes`: it would make every hover re-resolve a subtree.
  An `:is()` or `:where()` of more than one argument there is E301 `an ancestor
  compound takes no :is() or :where()`.
- A window or popup has no ancestors and is no control's ancestor (E301).
- Each ancestor compound adds its own specificity.

```css
panel.settings > group-box button.toolbar-key::part(face) { opacity: 0.9; }
```

Refused: a state on an ancestor.

```css
group-box:hover button { opacity: 0.9; }
```

```text
sheet.theme.css:1:11: error E301 selector_syntax: an ancestor compound takes only a type, a stable ID and classes (in group-box:hover button)
```

## Specificity

Specificity is three counts, compared in order: IDs, then classes, then types.

| Counts as | Simple selectors |
|---|---|
| ID | `#id`; `:item()`'s `#id` |
| class | `.class`; every state pseudo-class; `:state()`; the relation facts; `:family()`; `:item()`'s `.class` |
| type | a control type; `window` and `popup`; `::part()`; `::role()` |
| nothing | `*` |
| its most specific argument | `:is()`, `:not()` |
| nothing | `:where()` |

Every compound of a complex selector counts, ancestors included:
`group-box > button::part(face):hover` counts 0 IDs, 1 class, 3 types.

Two differences from CSS: several `:not()` in one compound merge and count once, as their
most specific argument, so `button:not(.a):not(.b)` counts (0,1,1); and a class or state
written twice in one compound counts once.

## The cascade

Every declaration of a theme stands at one cascade level. A declaration at a higher
level wins over every declaration at a lower one. Within a level the more specific
selector wins, and among equals the later rule; within one rule the later declaration
of a property wins. The levels, lowest first, as {src}`manifests/control-schema.json`
lists them (`engine.cascade_levels`):

![The twelve cascade levels, lowest first, with what writes each.](../diagrams/theme-cascade.svg)

| Level | Written by |
|---|---|
| `built_in` | nothing: the built-in recipe a part falls back to where no rule selects a primitive or sets a field |
| `base_sheet` | the GUI.Forms base sheet's ordinary declarations, when a program's packages are compiled onto it |
| `user_theme` | a user theme's ordinary declarations |
| `theme_sheet` | every ordinary declaration of a program's package sheets; the base sheet's when it is compiled alone |
| `class_rule` | rules written as C++ data; no sheet writes this level |
| `stable_id_rule` | rules written as C++ data; no sheet writes this level |
| `inline_style` | an inline style's ordinary declarations |
| `important_base_sheet` | the base sheet's `!important` declarations |
| `important_user_theme` | a user theme's `!important` declarations |
| `important_theme_sheet` | the program's packages' `!important` declarations |
| `forced_high_contrast` | nothing: the engine's own pass over the result while forced high contrast is on |
| `important_inline_style` | an inline style's `!important` declarations |

What follows from the order:

- **Origins.** The base sheet is CSS's user-agent origin: its ordinary declarations lose
  to every user and program declaration, whatever their specificity, so a package
  beats its base. A user theme's ordinary declarations lose to every program
  declaration; its `!important` ones beat the program's ordinary declarations and lose
  to the program's `!important` ones.
- **Packages in one cascade.** A program's packages are one text: the base sheet first,
  then each package with the packages it imports before it, in the order given. All
  stand at `theme_sheet`, so at equal specificity the later package wins.
- **Inline styles.** An important declaration wins whichever side it is on; where
  neither or both are important, the inline style wins.
- **Forced high contrast** sits between `important_theme_sheet` and
  `important_inline_style`. While it is on, only the `important_inline_style`
  declarations that are not colors stand above it, and every color is the
  high-contrast pass's.
- **`!important` on a primitive parameter** is E405 when the rule's `primitive` is
  selected without `!important`.
- **Media conditions** do not change a level. A rule inside `@media` stands with the
  rest and applies in windows whose facts meet its query.

### No implicit inheritance

A part's value comes only from the rules that match that part. No property inherits from
the parent control unless `inherit` is written, and `inherit` is admitted on two
properties:

| Written | Means |
|---|---|
| `color: inherit` | the parent control's text color, resolved at paint |
| `color: currentcolor` | the same as `color: inherit` |
| `font: inherit` | the parent control's text role |

On any other property `inherit` is E402.

```css
button::part(label) { color: inherit; font: inherit; }
```

```css
button::part(face) { background-color: inherit; }
```

```text
sheet.theme.css:1:40: error E402 value_wrong_kind: inherit (in button::part(face), background-color)
```

### initial

`initial` is the built-in recipe's value: a primitive parameter's default, a material or
recipe field's built-in value, 1 for `opacity` and `scale`, 0 for `translate`, `none`
for `effect`. `primitive: initial` and `primitive: built-in` select the built-in recipe.
`unset`, `revert` and `revert-layer` are E405.

```css
button::part(face) { primitive: built-in; opacity: initial; background-color: initial; }
```

```css
button::part(face) { opacity: unset; }
```

```text
sheet.theme.css:1:31: error E405 value_form_not_admitted: unset (in button::part(face), opacity)
```

## See also

- [GUI.Forms theme syntax](syntax.md)
- [GUI.Forms theme palette](palette.md)
- [GUI.Forms theme language](../theme-language.md)
- [GUI.Forms themes: a theme package](../themes.md#a-theme-package)
