(theme-reference-syntax)=
# GUI.Forms theme syntax

This page gives the lexical rules of a theme sheet, the structure of a sheet and of an
inline style, every limit, and one entry per at-rule. The notation is defined in
[GUI.Forms theme reference](index.md#notation). The tokenizer is
{src}`src/core/theme_language/tokenizer/theme_tokenizer.cpp`, the parser
{src}`src/core/theme_language/syntax_tree/theme_sheet_parser.cpp`, and the at-rules are
read by {src}`src/core/theme_language/compiler/theme_compiler.cpp`,
{src}`src/core/theme_language/media/theme_media_query.cpp` and
{src}`src/core/theme_language/package/theme_header.cpp`.

## Source text

| Rule | Exact form | Refused as |
|---|---|---|
| Encoding | UTF-8. A leading byte order mark (U+FEFF) is kept and ignored. | ill-formed UTF-8: E101, once per run of bad bytes; a NUL byte: E102 |
| Size | at most 1,048,576 bytes (1 MiB). A package's sheet is compiled after its base's sheet and its imports' sheets, and the whole text must fit too. | E501 |
| Line breaks | LF, CR LF and CR each end a line. A form feed is whitespace and ends no line. | — |
| Positions | Lines and columns count from 1. A column counts Unicode scalar values, not bytes. | — |
| Whitespace | space, tab, LF, CR, form feed | — |
| Comments | `/* ... */` only, anywhere whitespace may stand. They do not nest. | unclosed: E104. `//` is no comment: its `/` is a stray token (E201 in a block). |
| `<!--` and `-->` | not admitted | E107 |
| Strings | `"..."` or `'...'`. A backslash takes the next character literally; a backslash before a line break continues the string. At most 4,096 bytes between the quotes. | an unescaped line break or the end of the text inside a string: E103; longer: E505 |
| Escapes outside strings | Admitted only in the names of a style rule's selector (`#gallery\.heading`): a backslash and one to six hexadecimal digits with one optional whitespace, or a backslash and any one character. | anywhere else: E105 `an escape outside a selector`; an escape of U+0000, of a surrogate or past U+10FFFF: E105 |
| Numbers | `[+-]? ( D+ [ "." D+ ] \| "." D+ ) [ ("e"\|"E") [+-]? D+ ]`, `D` a decimal digit. At most 19 significant digits (leading and trailing zeros not counted). Zero, or a magnitude from 10^-40 up to but not including 10^40. | more digits: E108; outside the magnitudes: E109 |
| `url(` | must be followed, after any whitespace, by a quote or by `#`: `url("resource:a.png")`, `url(#soft)` | anything else: E106 |
| Case | At-rule names, `important`, keywords, units, pseudo-class and pseudo-element names, media features, property names, role names and primitive names match in any ASCII case. Control types, part names, states and families are written in lowercase kebab case. | a control type, part, state or family in another case: W106; a class name in another case: E301 `not a style class name` |

Every lexical error in a sheet is reported; then the sheet is refused. The tokens of a
sheet, whitespace and comments included, give back its bytes exactly, so an editor can
rewrite one declaration and keep the rest of the text.

A valid sheet with comments and an escaped stable ID:

```{code-block} css
:force:

/* The toolbar's keys. */
#gallery\.heading::part(label) {
  font: heading; /* a text role */
}
```

Refused: an escape in a value.

```{code-block} css
:force:

button::part(face) {
  background-color: \72 ed;
}
```

```text
sheet.theme.css:2:21: error E105 escape_not_admitted: an escape outside a selector
```

Refused: a line comment.

```{code-block} css
:force:

button::part(face) {
  // a line comment
  opacity: 0.9;
}
```

```text
sheet.theme.css:2:3: error E201 unexpected_token: delim
```

Refused: an unquoted `url()`.

```css
button::part(face) {
  background-image: url(face.png);
}
```

```text
sheet.theme.css:2:21: error E106 bad_url
```

Refused: too many significant digits.

```css
button::part(face) {
  opacity: 0.123456789012345678901;
}
```

```text
sheet.theme.css:2:12: error E108 number_too_precise: 0.123456789012345678901
```

## Tokens

| Token | Form | Example |
|---|---|---|
| ident | a name: a letter, `_` or a non-ASCII character, or `-` before one of them or before a second `-`; then letters, digits, `_`, `-` and non-ASCII characters | `button`, `--glow`, `ink-on-paper` |
| function | an ident directly followed by `(` | `rgb(`, `is(` |
| at-keyword | `@` and a name | `@media` |
| hash | `#` and name characters. A stable ID selector needs a hash whose name could start an ident: `#save` is one, `#3d` is not. | `#save-button`, `#fff` |
| string | quoted text | `"gost-paints"` |
| number, percentage, dimension | a number; a number and `%`; a number and a unit name | `0.5`, `40%`, `12px` |
| delim | one character that is no other token | `.`, `*`, `!`, `>`, `/` |
| punctuation | `:` `;` `,` `[` `]` `(` `)` `{` `}` | |

## Sheet structure

```text
sheet          = [ BOM ] [ theme-header ] { import } { item } ;
item           = style-rule | media-rule | keyframes-rule | filter-rule
               | relations-rule | seed-rule | structure-rule | stock-icons-rule
               | other-at-rule ;
style-rule     = selector-list "{" declarations "}" ;
declarations   = { ";" | declaration } ;
declaration    = property ":" value [ "!" "important" ] ( ";" | before "}" ) ;
property       = ident ;
value          = component-value { component-value } ;
other-at-rule  = at-keyword { component-value } ( ";" | "{" balanced "}" ) ;
```

Whitespace and comments may stand between any two tokens. The rules:

- **Declarations.** A declaration is a property name, `:`, a value and an optional
  `!important`. `!` and `important` may be separated by whitespace or comments
  (`0.9 ! important`); `important` matches in any case. The last declaration before
  `}` needs no `;`. Empty declarations (`;;`) are admitted. A declaration whose value
  is empty is E401.
- **At most 64 declarations** in one block (E503), counted in every block: a style rule,
  a keyframe block, `@theme`, `@filter`, `@relations`, `@seed`, `@structure`,
  `@stock-icons` and an inline style's leading declarations.
- **No nesting.** A rule inside a rule's block, or an at-rule inside any block, is E206.
  `@media` and `@keyframes` blocks hold only their own kind of rule; the other
  at-rules stand at the top level only.
- **Order.** `@theme` comes first (E207 anywhere else), then the `@import`s (E204 for an
  import after any other item), then everything else in any order.
- **No error recovery.** The first structural error (E2xx) or limit stops the parse
  and refuses the sheet. CSS's rule of skipping a bad declaration and going on applies
  only to the warnings: an unknown property, an unknown selector name, an at-rule the
  language does not know. A refused theme installs nothing, and the theme in use stays.
- **A later declaration of the same property in one rule replaces the earlier one**, as
  in CSS.

Valid: empty declarations and a spaced `!important`.

```css
button::part(face) {
  ;;
  opacity: 0.9 ! important;;
}
```

Refused: a nested rule.

```{code-block} css
:force:

button {
  &:hover { opacity: 0.9; }
}
```

```text
sheet.theme.css:2:3: error E206 nesting_not_admitted: delim
```

Refused: an at-rule inside a block.

```css
@media (forced-colors: active) {
  @media (prefers-color-scheme: dark) {
    button::part(face) { opacity: 0.9; }
  }
}
```

```text
sheet.theme.css:2:3: error E206 nesting_not_admitted: @media
```

Refused: a declaration outside every rule.

```css
background-color: #e8e8e8;
```

```text
sheet.theme.css:1:1: error E203 declaration_outside_rule
```

Refused: a `}` that closes nothing.

```{code-block} css
:force:

button::part(face) {
  opacity: 0.9;
}
}
```

```text
sheet.theme.css:4:1: error E202 unbalanced_block: no opening
```

Refused: a block never closed.

```css
button::part(face) {
  opacity: 0.9;
```

```text
sheet.theme.css:1:20: error E202 unbalanced_block: not closed
```

Refused: an import after a rule.

```css
button::part(face) { opacity: 0.9; }
@import "gost-paints";
```

```text
sheet.theme.css:2:1: error E204 import_after_rules
```

## Limits

Every limit refuses the sheet. The value given is the most admitted.

| Limit | Most | Code |
|---|---|---|
| Sheet size, bytes | 1,048,576 | E501 |
| Rules: style rules and keyframe blocks as written, and the rules selector lists and `:is()` expand into | 10,000 | E502 |
| Declarations in one block | 64 | E503 |
| Open blocks, parentheses, brackets and functions at once | 32 | E504 |
| Bytes in one string | 4,096 | E505 |
| `@import`s in one sheet | 16 | E506 |
| Instructions in one expression; its evaluation stack | 64; 16 | E507 |
| Copies of one rule for the definitions of the varying custom properties it reads; the combinations searched for them | 128; 4,096 | E508 |
| Arguments of one `:is()` or `:where()` | 32 | E509 |
| Simple selectors in one expanded selector; ancestor compounds in one selector | 32; 8 | E510 |
| Distinct custom property names | 1,024 | E511 |
| Tokens in one value once its `var()`s are substituted | 4,096 | E512 |
| Lowered rules and declarations, counted as an estimate of their bytes | 16,777,216 | E513 |
| `@keyframes` rules | 64 | E514 |
| Custom property names some rule's selector redefines and some rule reads | 64 | E515 |
| Lowering work: 192 steps for each byte of the sheet plus 4,096 | 16,777,216 steps | E516 |
| `@relations` rules (named relations, over every block) | 256 | E517 |
| `@filter` rules | 64 | E403 `more than 64 @filter rules` |
| Application color roles (`color-roles`) | 48 | E405 |
| Color stops in one gradient | 30 | E403 |
| Fill layers in one material | 8 | E407 |
| Font families in one `font-family` | 5 | E405 |

The compiler keeps at most 1,000 diagnostic records for one compilation and counts the
rest; a diagnostic's detail is at most 64 bytes of the sheet's text.

## Inline styles

An inline style is the text a program gives one control (`Control::set_inline_style`).
It is the same language with a different structure:

```text
inline-style  = { ";" } [ declaration { declaration | ";" } ] { part-rule } ;
part-rule     = selector-list "{" declarations "}" ;
```

- The leading declarations style the control itself. The last of them may end at the end
  of the text without `;`.
- Each block's selectors name the control's own parts and states, the control implied:
  `::part(face):hover`, `:state(danger)::part(label)`. The names come from that
  control's anatomy alone; a custom state resolves against it.
- A declaration after the first block is E203. Any at-rule is E206: an inline style has
  no `@media`, `@keyframes`, `@import` or other at-rule.
- An inline style has no palette: `:root` there is a selector, and `role()` reads the
  theme in effect's palette.
- Its custom property definitions are compiled against the theme in effect.
- Its declarations stand at the inline levels of the cascade
  ([cascade](selectors.md#the-cascade)).

`gui_forms_theme_check --bake <file> --familiar <id> --inline-style <css file> --control <control id> [--stable-id <id>]`
compiles an inline style against a built-in theme.
`--theme-bake <theme bake>` in place of `--familiar <id>` compiles it against a baked
theme. A baked theme keeps its resolved palette, light and dark, so `role()` gives the
same colours as against the theme it was baked from.

```css
/* inline style of a button */
opacity: 0.95;
::part(face):hover {
  background-color: #f0f0f0;
}
:state(danger)::part(label) {
  color: role(ink-on-paper foreground);
}
```

Refused: a declaration after a block, E203 at `scale` (line 4, column 1).

```css
/* inline style of a button */
opacity: 0.95;
::part(face) { opacity: 0.9; }
scale: 1.02;
```

Refused: an at-rule, E206 at `@media` (line 2, column 1).

```css
/* inline style of a button */
@media (forced-colors: active) {
  ::part(face) { opacity: 1; }
}
```

## At-rules

| At-rule | Where | How many | Entry |
|---|---|---|---|
| `@theme` | first item of a user theme's sheet | one | [@theme](#theme) |
| `@import` | after `@theme`, before every other item | 16 | [@import](#import) |
| `@media` | top level | any | [@media](#media) |
| `@keyframes` | top level | 64 | [@keyframes](#keyframes) |
| `@filter` | top level | 64 | [@filter](#filter) |
| `@relations` | top level | any blocks, 256 relations | [@relations](#relations) |
| `@seed` | top level | any; the last one counts | [@seed](#seed) |
| `@structure` | top level | any; the last one counts | [@structure](#structure) |
| `@stock-icons` | top level | any | [@stock-icons](#stock-icons) |
| `@container` | — | — | refused: E305 at the top level, E206 in a block ([@container](#container)) |
| any other | top level | — | skipped, W104 ([Other at-rules](#other-at-rules)) |

None of them may stand inside a block (E206).

### @import

```text
import = "@import" string ";" ;
```

| Part | Rule |
|---|---|
| Prelude | exactly one string; `url(...)` or anything more is E201 |
| Name | in a package, an installed package's name (`[a-z0-9][a-z0-9-]{0,63}`) that the manifest's `imports` lists with the SHA-256 of that package's `theme.json`; in a user theme, a package name or a sub-sheet of the theme (`@import "editor.css";`) |
| Position | before every item but `@theme` (E204) |
| Count | 16 (E506) |
| Effect | the imported package's sheet is compiled before the importer's, in one cascade |

| Diagnostic | When |
|---|---|
| E201 | the prelude is not one string |
| E204 | after another item |
| E506 | a seventeenth import |
| E603 | the package is not installed, or the manifest does not list it |
| E604 | the installed package's manifest has another hash than the one pinned |
| E605 | a package imports itself through any chain |

Valid (with `demo/themes/gost_paints` installed, `--library`, and the package's manifest
pinning it in `imports`):

```css
@import "gost-paints";

button::part(face) {
  background-color: var(--gost-a-319);
}
```

Refused: an import nothing installs.

```css
@import "no-such-theme";
```

```text
sheet.theme.css:1:9: error E603 import_not_installed: no-such-theme
```

### @theme

```text
theme-header = "@theme" "{" { descriptor } "}" ;
descriptor   = ( "version" | "engine" | "author" | "provenance" ) ":" string ";" ;
```

`@theme` is the header of a user theme: a `.css` file in the user's themes folder,
which has no manifest ([User themes](../user-themes.md)). A file there without it is not
a theme (E601 `no @theme header: not a theme`). In a package's sheet it is E207, because
the package's text is compiled after its base's text and the header is then not the
first item.

| Descriptor | Value | Default | Meaning |
|---|---|---|---|
| `version` | one string | empty | informational |
| `engine` | one string `">=X.Y"`, X and Y decimal without a sign or a leading zero, each at most 65535 | none | the lowest engine that runs the theme; a newer bound than the running engine is E607 |
| `author` | one string | empty | informational |
| `provenance` | one string | empty | informational |

| Diagnostic | When |
|---|---|
| E207 | not the first item, a second header, or a header in a package's sheet: a package's manifest carries these fields |
| E201 | anything in the prelude |
| E401 `a descriptor's value is one string` | a value that is not one string, or one with `!important` |
| E401 `an engine bound as ">=0.3"` | an `engine` value of another form |
| W101 | an unknown descriptor; it is dropped |

A repeated descriptor takes the later value. Valid, as the first item of a user theme's
sheet:

```css
/* a user theme's sheet */
@theme {
  version: "1.0.0";
  engine: ">=0.3";
  author: "A. Writer";
  provenance: "written by hand";
}
```

Refused in a package's sheet, even as its first item:

```css
@theme { version: "1.0.0"; }
button::part(face) { opacity: 0.9; }
```

```text
sheet.theme.css:1:1: error E207 theme_header_misplaced
```

### @media

```text
media-rule   = "@media" [ query { "," query } ] "{" { style-rule } "}" ;
query        = media-type [ "and" feature { "and" feature } ]
             | feature { "and" feature } ;
media-type   = "all" | "screen" ;
feature      = "(" feature-name ":" feature-value ")" ;
```

| Feature | Values | Holds when |
|---|---|---|
| `prefers-color-scheme` | `light` \| `dark` | the window's color scheme is dark (`dark`) or not (`light`) |
| `forced-colors` | `active` \| `none` | forced high contrast is on (`active`) or off |
| `prefers-reduced-motion` | `reduce` \| `no-preference` | the presentation asks for reduced motion |
| `resolution` | a number above 0 with `dppx` or `x` | the window's scale equals it |
| `min-resolution` | the same | the window's scale is at least it |
| `max-resolution` | the same | the window's scale is at most it |

- A comma list holds where any of its queries holds; `and` joins features of one query.
- An empty prelude is one unconditional query.
- Feature names and keywords match in any ASCII case.
- One feature twice in a query joins them: two resolution bounds keep the narrower; two
  different keywords make a query no window meets, which lowers nothing and is not
  reported.
- Each window evaluates the conditions against its own facts.
- A block's rules are lowered once for each query that names only known features.
  A block no query lowers is still checked, so its errors refuse the sheet.
- `:root` blocks inside `@media` give the palette's conditional variants
  ([palette](palette.md#conditional-palettes)).

| Diagnostic | When |
|---|---|
| E405 | `not`, `only` or `or`; a media type other than `all` and `screen` (`print`); a feature without a value; a range form (`resolution >= 2dppx`); a nested condition; a function |
| E305 | a size feature: `width`, `height`, `min-width`, `max-width`, `min-height`, `max-height`, `aspect-ratio`, `min-aspect-ratio`, `max-aspect-ratio`, `orientation`, `inline-size`, `block-size` |
| E406 | a keyword the feature lacks |
| E404 | a resolution unit other than `dppx` and `x` (`2dpi`) |
| E403 | a resolution not above zero |
| E402 | a keyword feature given a number; a resolution given a keyword or a number without a unit (`E402 a resolution in dppx or x`) |
| E401 | anything else out of place: a missing `)`, `and` first, a query missing after `,` |
| W105 | a feature the language does not know: its query lowers nothing, and a block whose only query it is applies nowhere |

A control's look depends on its states and facts, never on its size, so that one
resolution serves layout and painting: every size test is refused.

A diagnostic of the prelude names the block: `(in @media <prelude>)`.

Valid:

```css
@media (prefers-color-scheme: dark) and (forced-colors: none), (min-resolution: 2dppx) {
  button::part(face) { opacity: 0.9; }
}
@media screen and (prefers-reduced-motion: reduce) {
  button::part(face) { transition: none; }
}
```

Refused: `not`.

```css
@media not (forced-colors: active) {
  button::part(face) { opacity: 0.9; }
}
```

```text
sheet.theme.css:1:8: error E405 value_form_not_admitted: not (in @media not (forced-colors: active))
```

Refused: a size test.

```css
@media (min-width: 600px) {
  button::part(face) { opacity: 0.9; }
}
```

```text
sheet.theme.css:1:9: error E305 size_test_not_admitted: min-width (in @media (min-width: 600px))
```

Refused: a range form.

```css
@media (resolution >= 2dppx) {
  button::part(face) { opacity: 0.9; }
}
```

```text
sheet.theme.css:1:20: error E405 value_form_not_admitted: a media range (in @media (resolution >= 2dppx))
```

Refused: a resolution without a unit.

```css
@media (min-resolution: 2) {
  button::part(face) { opacity: 0.9; }
}
```

```text
sheet.theme.css:1:25: error E402 value_wrong_kind: a resolution in dppx or x (in @media (min-resolution: 2))
```

Skipped with a warning: an unknown feature.

```css
@media (hover: hover) {
  button::part(face) { opacity: 0.9; }
}
```

```text
sheet.theme.css:1:9: warning W105 unknown_media_feature: hover (in @media (hover: hover))
```

### @keyframes

```text
keyframes-rule = "@keyframes" ( ident | string ) "{" { keyframe-block } "}" ;
keyframe-block = offset { "," offset } "{" declarations "}" ;
offset         = "from" | "to" | percentage ;
```

| Part | Rule |
|---|---|
| Name | one ident or one string. Not `none`, `initial`, `inherit`, `unset`, `default`, `revert` or `revert-layer` (E401). A string names the text between its quotes. |
| Offsets | `from` (0%), `to` (100%), or a percentage from 0% to 100%, comma separated |
| Declarations | `opacity`, `scale` and `translate`, as their static values are read; a number parameter that the primitive of the rule playing the keyframes declares animated, a number or a px length. Any other name is read as such a parameter. |
| `!important` | E205 |
| Count | 64 in one sheet (E514) |
| Order | an `animation` may name keyframes written after it; a later `@keyframes` of the same name replaces the earlier one |

| Diagnostic | When |
|---|---|
| E401 | no name, two names, or a reserved name |
| E301 | an offset that is not `from`, `to` or a percentage, or a missing comma |
| E403 | a percentage outside 0% to 100% |
| E205 | `!important` on a declaration |
| E405 `an em length in @keyframes` | an `em` length |
| E405 `an expression that reads inputs` | an expression reading an input, a state or a parameter |
| E405 `<property>: keyframes move opacity, scale, translate and primitive parameters` | any other property the language has |
| W107 | a property the language leaves out (the declaration is dropped) |
| E402 | a parameter's value that is not a number or a px length |
| E402 `an animated parameter` | a parameter the primitive does not declare animated |
| E405 `<name>: keyframes move opacity, scale, translate and the parameters of the rule's primitive` | a name the primitive of the rule playing the keyframes does not have |
| E405 `a looping animation's timing function: linear, ease-in-out or steps()` | a loop timed with anything else, the default `ease` included |
| E405 | a loop whose keyframes lack `from` or `to`, in a rule without its own value of that parameter |
| E416 | a `var()` of a custom property defined in more than one place |
| E411 | an `animation` naming keyframes no `@keyframes` defines |
| E514 | a sixty-fifth `@keyframes` |

An animation that loops (`infinite`) moves the primitive's number parameters only; one
that moves `opacity`, `scale` or `translate` runs once. A looping animation of `opacity`
is E405 `opacity in a looping animation, which moves the primitive's parameters`. A loop's
timing function is `linear`, `ease-in-out` or `steps()`, so `animation: a 1s infinite`
with the default `ease` is E405. A loop whose keyframes lack `from` or `to` takes that end
from the rule's own value of the parameter, and is E405 without one.

Valid:

```css
@keyframes pulse {
  from, 50% { opacity: 1; }
  to { opacity: 0.6; scale: 1.05; translate: 0 2px; }
}
@keyframes "soft pulse" {
  to { opacity: 0.8; }
}
button::part(face) {
  animation: pulse 1.2s ease-in-out;
}
check-box::part(indicator) {
  animation: "soft pulse" 1s;
}
```

Refused: a reserved name.

```css
@keyframes none {
  from { opacity: 1; }
}
```

```text
sheet.theme.css:1:12: error E401 value_syntax: none (in @keyframes none)
```

Refused: a property keyframes do not move.

```css
@keyframes pulse {
  to { color: red; }
}
```

```text
sheet.theme.css:2:8: error E405 value_form_not_admitted: color: keyframes move opacity, scale, translate and primitive parameters (in @keyframes pulse, color)
```

Refused: an em length.

```css
@keyframes slide {
  to { translate: 1em 0; }
}
```

```text
sheet.theme.css:2:19: error E405 value_form_not_admitted: an em length in @keyframes (in @keyframes slide, translate)
```

Valid: a loop of an animated parameter.

```css
@keyframes glow {
  from { amplitude: 0.2; }
  to { amplitude: 1; }
}
button::part(face) {
  primitive: bulge;
  animation: glow 1s ease-in-out infinite;
}
```

Refused: a loop timed with the default `ease`.

```css
@keyframes glow {
  from { amplitude: 0.2; }
  to { amplitude: 1; }
}
button::part(face) {
  primitive: bulge;
  animation: glow 1s infinite;
}
```

```text
sheet.theme.css:7:14: error E405 value_form_not_admitted: a looping animation's timing function: linear, ease-in-out or steps() (in button::part(face))
```

Refused: a parameter the primitive does not declare animated.

```css
@keyframes glow {
  to { exponent: 3; }
}
button::part(face) {
  primitive: bulge;
  animation: glow 1s;
}
```

```text
sheet.theme.css:6:14: error E402 value_wrong_kind: an animated parameter (in button::part(face))
```

Refused: `!important`.

```css
@keyframes pulse {
  from { opacity: 1 !important; }
  to { opacity: 0.5; }
}
```

```text
sheet.theme.css:2:21: error E205 important_in_keyframes
```

### @filter

```text
filter-rule        = "@filter" ident "{" { filter-declaration } "}" ;
filter-declaration = "color-matrix" ":" matrix ";"
                   | "component-transfer" ":" transfer ";" ;
matrix             = number{20} | "saturate(" number ")"
                   | "hue-rotate(" angle ")" | "luminance-to-alpha" ;
transfer           = channel function [ channel function ] [ channel function ] [ channel function ] ;
channel            = "red" | "green" | "blue" | "alpha" ;
function           = "identity" | "table(" number { [","] number } ")"
                   | "discrete(" number { [","] number } ")"
                   | "linear(" number number ")" | "gamma(" number number number ")" ;
```

A theme-declared filter, named by `filter: url(#<name>)` or `filter: url("#<name>")`
([Theme filters and masks](../theme-filters-and-masks.md)).

| Part | Rule |
|---|---|
| Prelude | one ident (E201 otherwise) |
| `color-matrix` | 20 numbers, four rows (red, green, blue, alpha) of four factors and an offset, on straight color from 0 to 1, as SVG's `feColorMatrix type="matrix"`; or `saturate()`, `hue-rotate()` or `luminance-to-alpha`. Each declaration composes after the matrix so far. After a `component-transfer` it is E405. |
| `component-transfer` | up to four channel and function pairs, space separated, each channel at most once; an unnamed channel is `identity`. `table()` and `discrete()` take 1 to 32 values. At most one per block (E405 `a second component-transfer`). |
| Other properties | W107 `<name> in @filter`, dropped |
| Count | 64 (E403) |
| Order | a filter may be named before it is declared; a later filter of the same name is the one used |

Valid:

```css
@filter sepia-ink {
  color-matrix: 0.393 0.769 0.189 0 0  0.349 0.686 0.168 0 0  0.272 0.534 0.131 0 0  0 0 0 1 0;
}
@filter posterize {
  color-matrix: saturate(0.5);
  component-transfer: red discrete(0 0.5 1) green discrete(0 0.5 1) blue discrete(0 0.5 1);
}
button::part(face) {
  filter: url(#sepia-ink);
}
check-box::part(well) {
  filter: url(#posterize);
}
```

Refused: a transfer without its channel.

```css
@filter posterize {
  component-transfer: discrete(0 0.5 1);
}
```

```text
sheet.theme.css:2:23: error E402 value_wrong_kind: red, green, blue or alpha (in @filter posterize, component-transfer)
```

Refused: a string prelude.

```css
@filter "soft" {
  color-matrix: saturate(0.5);
}
```

```text
sheet.theme.css:1:9: error E201 unexpected_token: string
```

### @relations

```text
relations-rule = "@relations" "{" { name ":" relation ";" } "}" ;
relation       = "order(" term "," term { "," term } ")" [ "within(" family ")" ]
               | "step(" layer "," layer "," number "," number ")"
               | "near(" state "," state "," number "," number ")" [ "within(" family ")" ]
               | "distinct(" ( layer | family ) "," "reserved(" ident ")" "," number ")"
               | "contrast(" "ink" "," ( layer | family | "every-layer" ) "," number ")"
               | "recede(" layer "," layer { "," layer } "," number ")" ;
layer          = "back" | "surface" | "raised" | "overlay" | "ink" | "accent" ;
state          = "rest" | "hover" | "pressed" | "selected" | "disabled" ;
family         = a visual family in kebab case (selectors.md, :family()) ;
```

The relations a theme is checked against each time it compiles
([Theme depth checks](../theme-depth-checks.md)). Commas between arguments may be left
out. Every number is finite and at least 0; where a form takes two, the first is at most
the second. An `order()`'s terms are all layers or all states.

| Part | Rule |
|---|---|
| Prelude | empty (E201 otherwise) |
| Declaration name | any ident, the relation's name; a name stated again replaces the earlier relation (a package restating a base's) |
| Count | 256 relations over every block (E517) |
| Checked | at every compilation of a program theme, in each scheme, state and family named |

| Diagnostic | When |
|---|---|
| E402 | a form, term or argument of the wrong shape; the detail gives the form |
| E406 | an unknown layer, state or family term |
| E402 `within(<family>)` | an unknown family in `within()` |
| E201 | anything after `within()` |
| E420 | a `contrast` relation the compiled theme breaks: the theme is refused |
| W406 | any other relation the compiled theme breaks: the theme is kept |
| E517 | a 257th relation |

Valid:

```css
@relations {
  ink-reads: contrast(ink, every-layer, 4.5);
  danger-apart: distinct(surface, reserved(danger), 0.05);
}
:root {
  reserved: danger #c42b1c;
}
```

Refused: `contrast()` whose first term is not `ink`.

```css
@relations {
  ink-reads: contrast(surface, ink, 4.5);
}
```

```text
sheet.theme.css:2:14: error E402 value_wrong_kind: contrast(ink, <layer, family or every-layer>, <ratio>) (in @relations, ink-reads)
```

Refused: a contrast the theme does not hold. One line is printed for each family, state and scheme that breaks it, at most 32; the first four:

```css
@relations {
  ink-reads: contrast(ink, every-layer, 21);
}
```

```text
sheet.theme.css:2:3: error E420 relation_contrast_broken: ink-reads: ink on window:selected 11.534, outside [21.000, 21.000] (in @relations, ink-reads)
sheet.theme.css:2:3: error E420 relation_contrast_broken: ink-reads: ink on panel:selected 11.534, outside [21.000, 21.000] (in @relations, ink-reads)
sheet.theme.css:2:3: error E420 relation_contrast_broken: ink-reads: ink on card:selected 11.534, outside [21.000, 21.000] (in @relations, ink-reads)
sheet.theme.css:2:3: error E420 relation_contrast_broken: ink-reads: ink on button:selected 10.757, outside [21.000, 21.000] (in @relations, ink-reads)
...
```

### @seed

```text
seed-rule = "@seed" "{" "accent" ":" color ";" { seed-descriptor } "}" ;
```

The color the theme's layers and states are derived from
([Theme depth checks: seeded themes](../theme-depth-checks.md#seeded-themes)).

| Descriptor | Value | Default | Range |
|---|---|---|---|
| `accent` | one color | required | — |
| `gold` | one color | `rgb(255 207 102)` | — |
| `elevation-step` | one plain number | 0.035 | 0.005 to 0.12 |
| `gold-margin` | one plain number, or an angle in `deg` | 30 | 0 to 180 degrees |

| Diagnostic | When |
|---|---|
| E402 `@seed { accent: <color>; ... }` | no `accent` |
| E402 `one color` | a color descriptor that is not one color |
| E403 | a number outside its range |
| W107 `<name> in @seed` | any other descriptor; it is dropped |
| E201 | anything in the prelude |

The descriptors may come in any order. Valid:

```css
@seed {
  accent: #0067c0;
  gold: #c9a227;
}
```

Refused: no accent.

```css
@seed {
  gold: #c9a227;
}
```

```text
sheet.theme.css:1:1: error E402 value_wrong_kind: @seed { accent: <color>; ... } (in @seed, gold)
```

Refused: out of range.

```css
@seed {
  accent: #2f6fd6;
  elevation-step: 0.5;
}
```

```text
sheet.theme.css:3:3: error E403 value_out_of_range: a number from 0.005 to 0.12 (in @seed, elevation-step)
```

### @structure

```text
structure-rule = "@structure" "{" { structure-descriptor } "}" ;
```

A floor's structure: its focus cues, pressed offset, scroll arrows and compatibility
colors. A block starts from the defaults below, so a descriptor not written takes its
default, not an earlier block's value; the last block is the sheet's.

| Descriptor | Value | Default |
|---|---|---|
| `face`, `face-light`, `paper`, `border`, `dark-border`, `text`, `disabled-text`, `accent`, `accent-light`, `link`, `visited-link` | one color | `#f0f0f0`, `#ffffff`, `#ffffff`, `#a0a0a0`, `#646464`, `#000000`, `#808080`, `#0078d7`, `#cce4f7`, `#0066cc`, `#800080` |
| `focus` | `dotted` \| `solid`, then a width from 0 to 8, in px or unitless | `solid 1px` |
| `pressed-offset` | two lengths, each from -8 to 8 px | `0 0` |
| `scroll-arrows` | `auto` \| `none` | `auto` |
| `focus-ring` | a width above 0 and an offset from 0, each a length up to 16px | `3px 2px` |
| `splitter-grip-reach` | a length from 0 to 256px | `40px` |
| `selection-field` | `persistent` \| `follow-pointer` | `persistent` |
| `show-diagnostics` | `off` \| `on` | `off` |
| `state-layers` | six fractions or percentages from 0 to 1: hover, focus, pressed, dragged, disabled content, disabled ground | `0.08 0.10 0.12 0.16 0.38 0.50` |

| Diagnostic | When |
|---|---|
| E402 | a value of the wrong form; the detail gives the form |
| W107 `<name> in @structure` | any other descriptor; it is dropped |
| E201 | anything in the prelude |

Valid:

```css
@structure {
  focus: dotted 1px;
  pressed-offset: 1px 1px;
  scroll-arrows: auto;
  focus-ring: 2px 1px;
  face: #f0f0f0;
}
```

Refused:

```css
@structure {
  focus: dashed 1px;
}
```

```text
sheet.theme.css:2:3: error E402 value_wrong_kind: dotted or solid, then a width from 0 to 8px (in @structure, focus)
```

### @stock-icons

```text
stock-icons-rule = "@stock-icons" "{" { icon-name ":" 'url("resource:' file '")' ";" } "}" ;
icon-name        = ( "outline" | "solid" ) "-" ( "16" | "20" | "24" ) "-" name ;
```

Each declaration names a stock icon variant (`outline-24-academic-cap`) that one of the
package's SVG resources replaces ([User themes: SVG files and stock
icons](../user-themes.md#svg-files-and-stock-icons)). Whether the variant exists, and
whether the file reads as SVG, is judged when the vectors are read. A later declaration
of the same variant replaces the earlier one.

| Diagnostic | When |
|---|---|
| W107 `<name> in @stock-icons` | a name not of the form above; it is dropped |
| E402 `url("resource:<file>.svg")` | a value that is not one `resource:` URL (a `bundle:` image included) |
| E413 | a resource the manifest does not list, or a `bundle:` name GUI.Forms does not ship |
| W501 | a variant the stock icon set does not hold; the stock icon stays |
| W503 | a file that does not read as vectors; the stock icon stays |
| E201 | anything in the prelude |

Dropped with a warning: a name of another form.

```css
@stock-icons {
  bold-24-academic-cap: url("resource:cap.svg");
}
```

```text
sheet.theme.css:2:3: warning W107 property_not_admitted: bold-24-academic-cap in @stock-icons (in @stock-icons, bold-24-academic-cap)
```

Refused: a bundled image.

```css
@stock-icons {
  outline-24-academic-cap: url("bundle:window-light");
}
```

```text
sheet.theme.css:2:3: error E402 value_wrong_kind: url("resource:<file>.svg") (in @stock-icons, outline-24-academic-cap)
```

### @container

`@container` tests a control's size, which the language refuses for the reason given
under [@media](#media). At the top level it is E305; inside a block it is E206, as any
at-rule is.

```css
@container (min-width: 400px) {
  button::part(face) { opacity: 0.9; }
}
```

```text
sheet.theme.css:1:1: error E305 size_test_not_admitted: @container
```

### Other at-rules

Any other at-rule at the top level is skipped with W104: its prelude and its block, if
it has one, are kept in the text and not read. This covers `@property`, `@supports`,
`@layer`, `@font-face`, `@namespace`, `@page` and `@charset`. Its block must still
balance (E202). Inside a block it is E206.

```css
@supports (display: grid) {
  button::part(face) { opacity: 0.9; }
}
@property --glow {
  syntax: "<color>";
  inherits: false;
  initial-value: red;
}
@layer base;
button::part(label) { opacity: 0.9; }
```

```text
sheet.theme.css:1:1: warning W104 unknown_at_rule: @supports
sheet.theme.css:4:1: warning W104 unknown_at_rule: @property
sheet.theme.css:9:1: warning W104 unknown_at_rule: @layer
```

## See also

- [GUI.Forms theme selectors](selectors.md)
- [GUI.Forms theme values](values.md)
- [GUI.Forms theme diagnostics](diagnostics.md)
- [GUI.Forms theme compilation](../theme-compilation.md)
