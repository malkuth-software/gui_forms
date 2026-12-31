(theme-reference-diagnostics)=
# GUI.Forms theme diagnostics

Every finding of the theme compiler has a code, a name, a severity, a place and one
detail. This page lists every theme code with the condition that raises it, what of the
theme survives, and a minimal sheet that produces it, with the line
`gui_forms_theme_check` prints. The codes are declared in
{src}`src/core/theme_language/diagnostics/theme_diagnostics.hpp`; E990 is in
{src}`src/core/engine/theme_compiler/theme_compiler_seam.cpp`. The form document codes
E801 to E830 are in [GUI.Forms form language](../form-language.md), the composite-control
codes E900 to E925 and W950 in [GUI.Forms control language](../control-language.md).

## Severity and what survives

- An **error** (E) refuses the whole theme: a package cascade, a user theme or an inline
  style. Nothing of it is installed, and the theme in use stays. The compiler stops at the
  first error, but the tokenizer reports every lexical error of a sheet before it stops.
- A **warning** (W) drops one declaration, one selector, one rule or one at-rule's block,
  or reports and keeps; each entry below says which. The rest applies.
- The class is the hundreds digit: E1xx lexical, E2xx structure, E3xx selectors, E4xx
  values, E5xx limits, E6xx packages, E7xx reserved names, E9xx a program without a
  compiler and the unbuilt forms; W1xx unknown names, W2xx colors, W3xx engine versions,
  W4xx inline styles and schemes, W5xx icons.
- With `--warnings-as-errors`, `gui_forms_theme_check` exits 1 on a warning too.

## The printed line

```text
<file>:<line>:<column>: <severity> <code> <name>: <detail> (in <rule>, <property>)
```

- `<file>` is the sheet's path. Tokenizer and parser findings (E1xx, E2xx, E503, E206)
  print the bare sheet path (`demo.theme.css:1:9:`); other findings print it prefixed by
  the package's name (`demo/demo.theme.css`). The examples here show the sheet's own
  name, `sheet.theme.css`. A finding about the package
  as a whole has no line and column (`theme.json: error E601 ...`).
- The line and column count from 1; the column counts Unicode scalar values.
- `: <detail>` is left out where there is none; `(in <rule>)` where the finding has no
  rule, and `, <property>` where it has no property.
- The library also writes each finding to standard error as one log line:
  `gui-forms-theme=error|code:E101 invalid_utf8|file:a.theme.css|line:3|column:7|rule:|property:|detail:`,
  with `%`, `|` and control bytes in the fields written as `%` and two hexadecimal digits.
- One compilation keeps at most 1,000 records and counts the rest
  (`gui-forms-theme=dropped|count:<n>`); when they are full, an error takes the place of
  the latest warning. A detail is at most 64 bytes of the sheet's text.

## E1xx lexical

| Code | Name | Condition |
|---|---|---|
| E101 | `invalid_utf8` | a run of bytes that is not well-formed UTF-8 |
| E102 | `nul_byte` | a NUL byte |
| E103 | `unterminated_string` | a string with no closing quote before a line break or the end |
| E104 | `unterminated_comment` | a `/*` with no `*/` |
| E105 | `escape_not_admitted` | a backslash escape outside a style rule's selector, or an escape of U+0000, a surrogate or past U+10FFFF |
| E106 | `bad_url` | `url(` not followed by a quote or `#` |
| E107 | `token_not_admitted` | `<!--` or `-->` |
| E108 | `number_too_precise` | a number of more than 19 significant digits |
| E109 | `number_out_of_range` | a number that is not zero and lies below 10^-40, or at 10^40 or more (`1e40` is E109) |

All refuse the theme.

E101: `button::part(face) { background-color: #e8e8e8; } /* ` then the byte 0xFF, then ` */`:

```text
sheet.theme.css:1:54: error E101 invalid_utf8
```

E102: `button::part(face) { background-color: #e8e8e8; }` then a NUL byte:

```text
sheet.theme.css:1:50: error E102 nul_byte
```

```{code-block} css
:force:

@import "gost-paints;
```

```text
sheet.theme.css:1:9: error E103 unterminated_string
```

```css
button::part(face) { opacity: 0.9; }
/* never closed
```

```text
sheet.theme.css:2:1: error E104 unterminated_comment
```

```{code-block} css
:force:

button::part(face) {
  background-color: \72 ed;
}
```

```text
sheet.theme.css:2:21: error E105 escape_not_admitted: an escape outside a selector
```

```css
button::part(face) {
  background-image: url(face.png);
}
```

```text
sheet.theme.css:2:21: error E106 bad_url
```

```css
<!-- button::part(face) { opacity: 0.9; } -->
```

```text
sheet.theme.css:1:1: error E107 token_not_admitted: <!--
```

```css
button::part(face) {
  opacity: 0.123456789012345678901;
}
```

```text
sheet.theme.css:2:12: error E108 number_too_precise: 0.123456789012345678901
```

```css
button::part(face) {
  opacity: 1e41;
}
```

```text
sheet.theme.css:2:12: error E109 number_out_of_range: 1e41
```

## E2xx structure

| Code | Name | Condition |
|---|---|---|
| E201 | `unexpected_token` | a token where the structure admits none of its kind: a stray token in a block, a prelude that is not the at-rule's form, the end of the sheet inside an item |
| E202 | `unbalanced_block` | a `{`, `(`, `[` or function never closed, or a closer with no opener or the wrong one |
| E203 | `declaration_outside_rule` | a declaration outside every block; in an inline style, a declaration after a block |
| E204 | `import_after_rules` | an `@import` after another item |
| E205 | `important_in_keyframes` | `!important` in a keyframe block |
| E206 | `nesting_not_admitted` | a rule or at-rule inside a block; any at-rule in an inline style |
| E207 | `theme_header_misplaced` | `@theme` not the first item, a second one, or in a package's sheet |

All refuse the theme.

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

```css
button::part(face) {
  opacity: 0.9;
```

```text
sheet.theme.css:1:20: error E202 unbalanced_block: not closed
```

```css
background-color: #e8e8e8;
```

```text
sheet.theme.css:1:1: error E203 declaration_outside_rule
```

```css
button::part(face) { opacity: 0.9; }
@import "gost-paints";
```

```text
sheet.theme.css:2:1: error E204 import_after_rules
```

```css
@keyframes pulse {
  from { opacity: 1 !important; }
  to { opacity: 0.5; }
}
```

```text
sheet.theme.css:2:21: error E205 important_in_keyframes
```

```{code-block} css
:force:

button {
  &:hover { opacity: 0.9; }
}
```

```text
sheet.theme.css:2:3: error E206 nesting_not_admitted: delim
```

```css
button::part(face) { opacity: 0.9; }
@theme { version: "1.0.0"; }
```

```text
sheet.theme.css:2:1: error E207 theme_header_misplaced
```

## E3xx selectors

| Code | Name | Condition |
|---|---|---|
| E301 | `selector_syntax` | a selector not of the admitted forms; the detail says which rule it breaks; also a keyframe offset that is not `from`, `to` or a percentage |
| E302 | `combinator_not_admitted` | `+`, `~`, `&`, or a combinator or whitespace inside `:is()`, `:where()`, `:not()` |
| E303 | `pseudo_class_not_admitted` | a refused CSS pseudo-class or pseudo-element; `:not()` inside `:not()` |
| E304 | `attribute_selector_not_admitted` | `[...]` |
| E305 | `size_test_not_admitted` | `@container`, or a size media feature |

All refuse the theme. The admitted and refused forms are listed in
[GUI.Forms theme selectors](selectors.md).

```css
button:edge(left, seam) { opacity: 0.9; }
```

```text
sheet.theme.css:1:13: error E301 selector_syntax: ':edge()' takes top, end, bottom or start, then free, seam, well or joined (in button:edge(left, seam))
```

```css
label ~ text-box { opacity: 0.9; }
```

```text
sheet.theme.css:1:7: error E302 combinator_not_admitted: ~ (in label ~ text-box)
```

```css
button::before { opacity: 0.5; }
```

```text
sheet.theme.css:1:7: error E303 pseudo_class_not_admitted: before (in button::before)
```

```css
button[disabled] { opacity: 0.5; }
```

```text
sheet.theme.css:1:7: error E304 attribute_selector_not_admitted (in button[disabled])
```

```css
@container (min-width: 400px) {
  button::part(face) { opacity: 0.9; }
}
```

```text
sheet.theme.css:1:1: error E305 size_test_not_admitted: @container
```

## E4xx values

| Code | Name | Condition |
|---|---|---|
| E401 | `value_syntax` | a value whose tokens are not one of the admitted forms; an empty value |
| E402 | `value_wrong_kind` | an operand or argument of the wrong kind: units that do not agree, a color where a number is needed, `inherit` where it is not admitted, a primitive that does not paint the role selected |
| E403 | `value_out_of_range` | a number outside its position's range; a constant expression that evaluates to its fallback (a division by zero) |
| E404 | `unit_not_admitted` | a unit outside the language |
| E405 | `value_form_not_admitted` | a CSS form outside the language: a refused function, a relative `rgb()`, `transition: all`, a color hint, `unset`, an expression that reads inputs outside a primitive parameter, `!important` in the palette, and the others the reference pages name |
| E406 | `keyword_unknown` | a keyword the position does not list: an unknown choice of a primitive parameter, an unknown role, layer or media keyword |
| E407 | `too_many_layers` | more layers than the position holds: more than 8 fill layers, more than one text shadow |
| E408 | `expression_invalid` | an expression the engine's compiler refuses for a reason other than its budget |
| E409 | `variable_undefined` | a `var()` of a name no rule defines, with no fallback; or a name defined only where nothing holds, read in the palette or a keyframe |
| E410 | `variable_cycle` | custom properties that read each other in a cycle |
| E411 | `keyframes_undefined` | an `animation` naming keyframes no `@keyframes` defines |
| E413 | `resource_unknown` | a `url("resource:<name>")` the manifest does not list, or a `url("bundle:<name>")` GUI.Forms does not ship |
| E415 | `colour_role_undefined` | `role()` of a role the palette in effect does not declare |
| E416 | `variable_cannot_vary` | a `var()` of a custom property defined in more than one place, read where it cannot vary: in `@keyframes` or the palette |
| E417 | `effect_unknown` | an `effect` naming an effect the registry does not hold |
| E420 | `relation_contrast_broken` | a `contrast` relation the compiled theme breaks |
| E421 | `floor_invalid` | a package floor whose evaluated recipes do not make a valid theme |

All refuse the theme. E412 and E414 are not assigned. The value reader refuses each
malformed expression with E401, E402 or E507 before the engine's compiler sees it, so a
sheet does not reach E408.
E421 needs a package with its own floor (`floor` in its manifest).

```css
button::part(face) { background-color: #12345; }
```

```text
sheet.theme.css:1:40: error E401 value_syntax: #12345 (in button::part(face), background-color)
```

```css
button::part(face) { background-color: inherit; }
```

```text
sheet.theme.css:1:40: error E402 value_wrong_kind: inherit (in button::part(face), background-color)
```

```css
button::part(face) { opacity: calc(1 / 0); }
```

```text
sheet.theme.css:1:31: error E403 value_out_of_range: division_by_zero (in button::part(face), opacity)
```

```css
button::part(face) { border-radius: 1vw; }
```

```text
sheet.theme.css:1:37: error E404 unit_not_admitted: vw (in button::part(face), border-radius)
```

```css
button::part(face) { transition: all 200ms; }
```

```text
sheet.theme.css:1:34: error E405 value_form_not_admitted: all: a transition names its property (in button::part(face), transition)
```

```css
button::part(face) { background-color: role(paper); }
```

```text
sheet.theme.css:1:45: error E406 keyword_unknown: paper (in button::part(face), background-color)
```

```css
button::part(label) { text-shadow: 0 1px 0 #fff, 0 -1px 0 #000; }
```

```text
sheet.theme.css:1:36: error E407 too_many_layers: 1 text shadow (in button::part(label), text-shadow)
```

```css
button::part(face) { opacity: var(--missing); }
```

```text
sheet.theme.css:1:35: error E409 variable_undefined: --missing (in button::part(face), opacity)
```

```css
button { --a: var(--b); --b: var(--a); }
button::part(face) { opacity: var(--a); }
```

```text
sheet.theme.css:1:34: error E410 variable_cycle: --a (in button::part(face), opacity)
```

```css
button::part(face) {
  animation: missing 1s;
}
```

```text
sheet.theme.css:2:14: error E411 keyframes_undefined: missing (in button::part(face))
```

```css
button::part(face) { background-image: url("resource:missing.png"); }
```

```text
sheet.theme.css:1:44: error E413 resource_unknown: missing.png (in button::part(face), background-image)
```

E415, compiled onto the `windows-professional` base, whose palette has no
`chrome-middle`:

```css
/* check: --base windows-professional */
button::part(face) { background-color: role(chrome-middle); }
```

```text
sheet.theme.css:2:45: error E415 colour_role_undefined: chrome-middle (in button::part(face), background-color)
```

```css
button { --o: 0.5; }
check-box { --o: 0.6; }
@keyframes a { to { opacity: var(--o); } }
```

```text
sheet.theme.css:3:34: error E416 variable_cannot_vary: --o (in @keyframes a, opacity)
```

```css
button::part(face) { effect: shimmer-sweep; }
```

```text
sheet.theme.css:1:30: error E417 effect_unknown: shimmer-sweep (in button::part(face), effect)
```

```css
@relations {
  ink-reads: contrast(ink, every-layer, 21);
}
```

```text
sheet.theme.css:2:3: error E420 relation_contrast_broken: ink-reads: ink on window:selected 11.534, outside [21.000, 21.000] (in @relations, ink-reads)
...
```

## E5xx limits

| Code | Name | Limit |
|---|---|---|
| E501 | `sheet_too_large` | 1,048,576 bytes, a package's text with its base and imports included |
| E502 | `too_many_rules` | 10,000 rules, as written and as expanded |
| E503 | `too_many_declarations` | 64 declarations in one block |
| E504 | `nesting_too_deep` | 32 open blocks and groups |
| E505 | `string_too_long` | 4,096 bytes in one string |
| E506 | `too_many_imports` | 16 imports in one sheet |
| E507 | `expression_over_budget` | 64 instructions, a stack 16 deep |
| E508 | `too_many_variable_combinations` | 128 copies of one rule; 4,096 combinations searched |
| E509 | `too_many_is_arguments` | 32 arguments of one `:is()` |
| E510 | `selector_too_long` | 32 simple selectors in one expanded selector; 8 ancestor compounds |
| E511 | `too_many_custom_properties` | 1,024 custom property names |
| E512 | `substitution_too_long` | 4,096 tokens after substitution |
| E513 | `lowered_sheet_too_large` | 16,777,216 lowered bytes, estimated |
| E514 | `too_many_keyframes` | 64 `@keyframes` |
| E515 | `too_many_scoped_variables` | 64 names that some selector redefines and some rule reads |
| E516 | `compile_work_exceeded` | 192 lowering steps a byte plus 4,096, at most 16,777,216 |
| E517 | `too_many_relations` | 256 relations |

All refuse the theme. The sheets below are generated; each line is the output for the
sheet described. E513 and E516 need a sheet whose lowering multiplies past the budget
(many selectors, `@media` queries and palette variants for each rule); no example is
given here.

| Code | Sheet | Output |
|---|---|---|
| E501 | a comment of 1,048,576 bytes | `sheet.theme.css: error E501 sheet_too_large: 1048576` |
| E502 | 10,001 rules `button::part(face) { opacity: 0.9; }`, one a line | `sheet.theme.css:10001:1: error E502 too_many_rules: 10000` |
| E503 | one rule of 65 `opacity: 0.9;` declarations, one a line from line 2 | `sheet.theme.css:66:3: error E503 too_many_declarations: 64` |
| E504 | `button::part(face) { opacity: ` then 33 `(`, `1`, 33 `)` | `sheet.theme.css:1:62: error E504 nesting_too_deep: 32` |
| E505 | `@import "` then 4,097 `a`, then `";` | `sheet.theme.css:1:9: error E505 string_too_long: 4097` |
| E506 | 17 lines `@import "t<n>";` | `sheet.theme.css:17:1: error E506 too_many_imports: 16` |
| E507 | `amplitude: calc(var(--pointer-x) / 1px` and 40 more `+ var(--pointer-y) / 1px` in a `bulge` rule | `sheet.theme.css:1:51: error E507 expression_over_budget: over_budget (in button::part(face), amplitude)` |
| E508 | 8 names each defined by `button.c<n>` and by `check-box`, all read in one rule on line 17 | `sheet.theme.css:17:1: error E508 too_many_variable_combinations: 128 (in button::part(face))` |
| E509 | `:is(` with 33 arguments `button` | `sheet.theme.css:1:235: error E509 too_many_is_arguments: 32 (in :is(button,button,...` |
| E510 | `button` then 32 classes `.c` | `sheet.theme.css:1:70: error E510 selector_too_long: 32 (in button.c.c.c...` |
| E510 | `panel` nine times, then `button` | `sheet.theme.css:1:55: error E510 selector_too_long: 8 ancestor compounds (in panel panel ...` |
| E511 | 1,060 distinct names `--v<n>`, `--w<n>` over lines 2 to 1,061 | `sheet.theme.css:1026:13: error E511 too_many_custom_properties: 1024` |
| E512 | `--d` expanding to more than 4,096 tokens through nested `var()`s, read by `opacity` | `sheet.theme.css:1:29: error E512 substitution_too_long: 4096 (in button::part(face), opacity)` |
| E514 | 65 lines `@keyframes k<n> { to { opacity: 0.5; } }` | `sheet.theme.css:65:1: error E514 too_many_keyframes: 64 (in @keyframes k63)` |
| E515 | 65 names redefined by `button.c<n>` and `check-box`, all read | `sheet.theme.css:10:13: error E515 too_many_scoped_variables: 64` |
| E517 | five `@relations` blocks of 52 `contrast()` relations | `sheet.theme.css:263:3: error E517 too_many_relations: 256 (in @relations, r4_45)` |

## E6xx packages

| Code | Name | Condition |
|---|---|---|
| E601 | `manifest_invalid` | a `theme.json` that is not JSON, or not the schema: a key missing, of the wrong kind, ill-formed or unknown; a package listed twice; a resource that does not load as an image; a user theme without `@theme` |
| E602 | `file_hash_mismatch` | a package file whose bytes do not have the SHA-256 the manifest gives; the detail is its path |
| E603 | `import_not_installed` | an `@import` of a package that is not installed, or that the manifest's `imports` does not list |
| E604 | `import_hash_mismatch` | an installed package whose manifest's hash is not the one the importer pins |
| E605 | `import_cycle` | a package that imports itself through any chain |
| E606 | `published_value_invalid` | a published value that is ill-formed, listed twice, or that the application does not publish |
| E607 | `engine_too_old` | an engine bound the running engine does not meet; the detail is the version needed |
| E608 | `base_not_registered` | a base the theme registry does not hold, named by `ThemeCompileOptions::base_theme` or a manifest's `base`; `base_theme` set together with `bare_base`; or a manifest's `base-variant` its base does not have; the detail says which |

All refuse the theme. The manifest is described in [GUI.Forms themes: a theme
package](../themes.md#a-theme-package).

E601, a manifest without `engine`:

```json
{"format": "gui-forms-theme/1", "name": "m601", "version": "1.0.0",
 "sheet": {"path": "sheet.theme.css", "sha256": "<the sheet's SHA-256>"}}
```

```text
theme.json: error E601 manifest_invalid: engine
```

E602, a `sha256` that is not the sheet's:

```text
sheet.theme.css: error E602 file_hash_mismatch: sheet.theme.css
```

E603:

```css
@import "no-such-theme";
```

```text
sheet.theme.css:1:9: error E603 import_not_installed: no-such-theme
```

E606, `"published_values": ["progress"]` checked without a program that publishes
`progress`:

```text
theme.json: error E606 published_value_invalid: progress
```

E607, `"engine": ">=99.0"`:

```text
theme.json: error E607 engine_too_old: this theme needs engine >= 99.0; upgrade to run it
```

## E7xx reserved names

| Code | Name | Condition |
|---|---|---|
| E701 | `reserved_input_set` | a theme that defines an engine input (`--pointer-x`, `--pointer-y`, `--time-in-state`, `--display-scale`, `--text-scale`) or a published value its manifest lists |

```css
button::part(face) {
  --pointer-x: 4px;
}
```

```text
sheet.theme.css:2:3: error E701 reserved_input_set: --pointer-x
```

## E990 and E999

| Code | Name | Condition |
|---|---|---|
| E990 | `theme_compiler_left_out` | a program that declares `FIXED_THEME` carries no theme compiler; a call that would compile a theme at run time returns this refusal: `compile_theme_package`, `validate_theme_packages`, `compile_theme_packages`, `compile_installed_theme`, `compile_user_theme`, a built-in package's compile, `set_inline_style(text)` and a composite control's look. The detail names the declaration and the call. In such a program a code theme's floor, parts sheet or floor sheet stops the program instead. |
| E999 | `not_yet_built` | a property of the `background`, `border`, `mask`, `outline` or `transition` family that the language does not list, in a rule or a keyframe; refused so that no interim meaning ships |

E990 is raised by a program, not by a sheet ([Theme compilation: themes compiled at build
time](../theme-compilation.md#themes-compiled-at-build-time)).

```css
button::part(face) { border-inline: 1px solid red; }
```

```text
sheet.theme.css:1:22: error E999 not_yet_built: border-inline (in button::part(face), border-inline)
```

## W1xx unknown names

| Code | Name | Condition | What survives |
|---|---|---|---|
| W101 | `unknown_property` | a property name the language does not know; an unknown `@theme` descriptor | the declaration is dropped |
| W102 | `unknown_primitive` | a `primitive` the registry does not have | the declaration is dropped, and the rule's parameters of that primitive with it |
| W103 | `unknown_function` | a function the language does not know, as a property's value or a timing function | the declaration is dropped |
| W104 | `unknown_at_rule` | an at-rule the language does not know | its block is skipped |
| W105 | `unknown_media_feature` | an `@media` feature the language does not know | its query lowers nothing; a block whose only query it is applies nowhere |
| W106 | `unknown_selector_name` | a control type, part, role, state, family, pseudo-class or pseudo-element the vocabulary does not know | the rule is dropped; for a part the type lacks, or a custom state it does not declare, only that selector of the list |
| W107 | `property_not_admitted` | a known CSS property the language leaves out, or a property where its rule cannot hold it (the palette, `@filter`, `@seed`, `@structure`, `@stock-icons`, a window or popup rule, a part, a relation-fact or `:family()` rule) | the declaration is dropped |
| W108 | `primitive_over_budget` | a registered primitive declaring more operations a device pixel than the engine admits | the `primitive` declaration is dropped, as W102 |
| W109 | `primitive_cost_unbounded` | a registered primitive declaring no cost bound | the `primitive` declaration is dropped, as W102 |
| W110 | `backdrop_not_on_window` | `backdrop` or `backdrop-filter` in a rule that selects anything but windows and popups | the declaration is dropped |
| W111 | `band_not_on_window` | a `band-*` declaration in a rule that selects anything but windows | the declaration is dropped |
| W112 | `part_not_themed` | a surface property on a part a themed control does not paint (a `text-box`'s face or edge), or a color or surface property on its content | the declaration is kept; the detail names the part to style |
| W113 | `font_family_unavailable` | a `font-family` entry naming a family the registry does not have | the entry is passed over; with no family available and no role written, the declaration is dropped |

W108 and W109 come from a program's own primitives (checked with `--controls`); every
built-in primitive is within the budget.

```css
button { colr: red; }
```

```text
sheet.theme.css:1:10: warning W101 unknown_property: colr (in button, colr)
```

```css
button::part(face) { primitive: glass-bead; glass-tint: #fff; }
```

```text
sheet.theme.css:1:33: warning W102 unknown_primitive: glass-bead (in button::part(face), primitive)
```

```css
button::part(face) { opacity: wobble(1); }
```

```text
sheet.theme.css:1:31: warning W103 unknown_function: wobble (in button::part(face), opacity)
```

```css
@layer base;
```

```text
sheet.theme.css:1:1: warning W104 unknown_at_rule: @layer
```

A diagnostic of an @media prelude names the block, `(in @media <prelude>)`.

```css
@media (hover: hover) {
  button::part(face) { opacity: 0.9; }
}
```

```text
sheet.theme.css:1:9: warning W105 unknown_media_feature: hover (in @media (hover: hover))
```

```css
push-button::part(face) { opacity: 0.5; }
```

```text
sheet.theme.css:1:1: warning W106 unknown_selector_name: push-button (in push-button::part(face))
```

```css
button { cursor: pointer; }
```

```text
sheet.theme.css:1:10: warning W107 property_not_admitted: cursor (in button, cursor)
```

```css
button { backdrop: blur(12px); }
```

```text
sheet.theme.css:1:10: warning W110 backdrop_not_on_window: backdrop (in button, backdrop)
```

```css
button { band-width: 2px; }
```

```text
sheet.theme.css:1:10: warning W111 band_not_on_window: band-width (in button, band-width)
```

```css
text-box::part(face) { background-color: #ffffff; }
```

```text
sheet.theme.css:1:24: warning W112 part_not_themed: a themed text-box paints no face; style text-box::part(well) (in text-box::part(face), background-color)
```

```css
button::part(label) { font-family: "Comic Sans MS", sans-serif; }
```

```text
sheet.theme.css:1:36: warning W113 font_family_unavailable: Comic Sans MS (in button::part(label), font-family)
```

## W2xx colors

| Code | Name | Condition | What survives |
|---|---|---|---|
| W201 | `literal_colour_unremappable` | a literal color in a text or edge position (`color`, the border colors, keylines, the outline) of an application or user sheet: forced high contrast can replace it only by its position | the declaration applies |

```css
button::part(face) { border-color: #aabbccdd; }
```

```text
sheet.theme.css:1:36: warning W201 literal_colour_unremappable: #aabbccdd (in button::part(face), border-color)
```

## W3xx engine versions

| Code | Name | Condition | What survives |
|---|---|---|---|
| W301 | `needs_newer_engine` | a sheet compiled for a newer engine than the running one; reported once | the sheet compiles against the running engine |
| W302 | `keyword_from_newer_engine` | in such a sheet, a keyword the running engine lacks | the declaration is dropped (without a newer engine declared, the keyword is E406) |

A package or user theme that declares a newer engine is refused first with E607, so the
theme check does not raise these; they come from a compilation given a newer engine
version directly.

## W4xx inline styles and schemes

| Code | Name | Condition | What survives |
|---|---|---|---|
| W401 | `inline_with_theme` | a window drawing a control's inline style under a theme with rules of its own; once per window; the file names the control (`inline:<control>`) | both apply |
| W402 | `scheme_rules_without_variant` | `@media (prefers-color-scheme: dark)` rules in a sheet whose `color-scheme` lacks `dark`; once | the rules apply nowhere: a window in the dark scheme shows GUI.Forms' own dark theme |
| W403 | `theme_variant_missing` | a window in a scheme its theme has no variant for; once per theme and scheme; the file names the theme (`theme:<id>`), the detail the scheme and the fallback | the window shows GUI.Forms' own theme in that scheme |
| W404 | `inline_colour` | a color set on a control in code (`back_color`, `fore_color`); once per control and property | applied |
| W405 | `clear_control_paints_face` | a control the theme declares clear (`background: transparent`) that still painted a full-face fill of its own; once per control | painted; the backdrop is drawn beneath a face that hides it |
| W406 | `relation_broken` | a relation of `@relations` other than `contrast` that the compiled theme breaks | the theme is kept |

W401, W403, W404 and W405 are raised while a program runs, not by the theme check.

```css
:root { color-scheme: light; }
@media (prefers-color-scheme: dark) {
  button::part(face) { opacity: 0.9; }
}
```

```text
sheet.theme.css: warning W402 scheme_rules_without_variant: color-scheme: light dark
```

```css
@relations {
  hover-step: order(rest, hover, pressed) within(button);
}
```

```text
sheet.theme.css:2:3: warning W406 relation_broken: hover-step: button: rest > hover -0.038, outside [-0.005, 1.000] (in @relations, hover-step)
sheet.theme.css:2:3: warning W406 relation_broken: hover-step: button: rest > hover (dark) -0.058, outside [-0.005, 1.000] (in @relations, hover-step)
```

## W5xx icons

| Code | Name | Condition | What survives |
|---|---|---|---|
| W501 | `icon_unknown` | a user theme's `icons/<identifier>.png` naming no program icon; a package's `@stock-icons` naming a variant the stock set does not hold | the file is ignored; the program's or stock icon stays |
| W502 | `icon_not_overridable` | an icon the program marks fixed | the same |
| W503 | `icon_refused` | an image that does not decode, is over 1,024 by 1,024 pixels or 1 MiB, or is fully transparent; a `@stock-icons` file that does not read as vectors | the same |

The user theme icons are judged while a user theme loads ([User themes: program
icons](../user-themes.md#program-icons)); the `@stock-icons` variants when the package
compiles. A package naming a variant the stock set lacks prints:

```text
demo/demo.theme.css: warning W501 icon_unknown: 24-outline-nonesuch
```

## See also

- [GUI.Forms theme compilation: errors and warnings](../theme-compilation.md#errors-and-warnings)
- [GUI.Forms theme: what is not in the language](not-in-the-language.md)
