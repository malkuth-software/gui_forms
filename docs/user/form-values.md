(form-values)=
# GUI.Forms form values

An attribute of a form document sets one property, and the property's
**kind** decides how its value is read. This page gives, for each kind, the
exact forms a value may take, the C++ value it becomes, and what is refused
with which diagnostic. [Form documents](forms.md) is the guide to writing a
document; [the form language reference](form-language.md) catalogs its
elements, reserved attributes and diagnostics; [the generated code](form-generated-code.md)
shows where each value lands in C++. The values are the same values a
program writes through [properties](properties.md).

The rules are those of
{src}`src/core/form_language/form_model/form_model.cpp`, the model the form
compiler, the run-time loader and the editor share.

## Notation

Grammar lines are EBNF:

| Written | Means |
|---|---|
| `"true"` | the characters as written, case and all |
| `a b` | `a`, then `b` |
| `a \| b` | `a` or `b` |
| `[ a ]` | `a`, or nothing |
| `{ a }` | `a` repeated zero or more times |
| `ws` | one or more XML whitespace characters: space, tab, carriage return, line feed |
| `digit`, `hex` | `0`–`9`; `0`–`9`, `a`–`f`, `A`–`F` |

Every refused example on this page is the third line of this document, so
each diagnostic's line is 3 and its column counts from the start of that
line, two spaces of indentation included:

```xml refused
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="v">
  <check-box id="a" checked="yes"/>
</panel>
```

The diagnostic is printed as the form compiler prints it:
`v.form:3:30: error: E807 form_value_invalid: a checked:` is file, line,
column, code, code name, the object's stable ID, the property as written,
and a detail (empty here). Every diagnostic is the output of
`gui_forms_form_compiler`.

## How a value is read

1. **XML decodes the attribute first.** Entities (`&amp;`, `&lt;`, `&gt;`,
   `&quot;`, `&apos;`) and character references (`&#10;`, `&#x3A9;`) become
   their characters. A line break or a tab written literally in an
   attribute becomes a space, as XML requires: write `&#10;` for a line
   feed. An undefined entity, or a bare `<` or `&`, is not XML: E821.
2. **Text and text collections are read from the decoded text** as
   written (sections [Text](#text) and [Text collections](#text-collections)).
3. **Every other kind is read as CSS tokens**, by the theme language's
   tokenizer. Whitespace and `/* ... */` comments between tokens are
   dropped, so `padding="4 /* vertical */ 8"` is `padding="4 8"`. A value
   holds at most **256 tokens** besides those; a 257th refuses the value
   (E807, at its first token). A lexical defect, such as a quote that is
   never closed, refuses it with the tokenizer's defect named in the detail.
4. **The kind's reader** takes the tokens (the sections below), then the
   property's own rules apply: a property whose standard values are
   exclusive refuses any other value (E807).

| Value | Result |
|---|---|
| `padding="4 /* vertical */ 8"` | admitted: `Insets{.left = 8, .top = 4, .right = 8, .bottom = 4}` |
| `padding="4 'x"` | `3:28: error: E807 form_value_invalid: a padding: unterminated_string` |
| `anchor="top top ... top"` (257 words) | `3:25: error: E807 form_value_invalid: a anchor:` |

A refusal points at the offending token: the extra one, the first that is
not of the kind, or the last one written when one is missing. When XML
rewrote the value (it held an entity, a character reference or a literal
line break), the token offsets do not match the file, and the refusal
points at the value's first character instead.

Names follow the same spelling everywhere: a property, an element and an
enumeration choice are written in kebab case (`tab-index`, `no-wrap`), the
registered snake_case name with each `_` written `-`. A name holding `_` or
an uppercase letter names nothing.

## Boolean

```text
boolean = "true" | "false"
```

C++: `bool`.

| Valid | |
|---|---|
| `<check-box id="a" checked="true"/>` | |
| `<check-box id="a" visible="false"/>` | |

| Refused | Diagnostic |
|---|---|
| `checked="yes"` | `3:30: error: E807 form_value_invalid: a checked:` |
| `checked="True"` | `3:30: error: E807 form_value_invalid: a checked:` |
| `checked="1"` | `3:30: error: E807 form_value_invalid: a checked:` |
| `checked="true false"` | `3:30: error: E807 form_value_invalid: a checked:` |
| `checked=""` | `3:30: error: E807 form_value_invalid: a checked:` |

The reserved attribute `lead-scope` is no boolean: it is `yes` or `no`
([the form language reference](form-language.md#reserved-attributes)).

## Signed integer

```text
signed-integer = [ "+" | "-" ] digit { digit }
```

One number token without a fraction or an exponent, from −9×10¹⁵ to
9×10¹⁵. C++: `std::int64_t`. The stock signed integer properties are
`combo-box` `selected-index` and `value-bar` `precision`.

| Valid | |
|---|---|
| `<combo-box id="a" selected-index="-1"/>` | |
| `<combo-box id="a" selected-index="+2"/>` | |

| Refused | Diagnostic |
|---|---|
| `selected-index="1.0"` | `3:37: error: E807 form_value_invalid: a selected-index:` |
| `selected-index="1e2"` | `3:37: error: E807 form_value_invalid: a selected-index:` |
| `selected-index="2px"` | `3:37: error: E807 form_value_invalid: a selected-index:` |
| `selected-index="0x10"` | `3:37: error: E807 form_value_invalid: a selected-index:` |

## Unsigned integer

```text
unsigned-integer = [ "+" ] digit { digit }
```

As a signed integer, and not negative. C++: `std::uint64_t`. `tab-index`
on every control is one.

| Valid | |
|---|---|
| `<label id="a" tab-index="2"/>` | |
| `<label id="a" maximum-lines="0"/>` | |

| Refused | Diagnostic |
|---|---|
| `tab-index="-1"` | `3:28: error: E807 form_value_invalid: a tab-index:` |
| `tab-index="2.5"` | `3:28: error: E807 form_value_invalid: a tab-index:` |
| `tab-index="two"` | `3:28: error: E807 form_value_invalid: a tab-index:` |

## Number

```text
number   = [ "+" | "-" ] mantissa [ ( "e" | "E" ) [ "+" | "-" ] digit { digit } ]
mantissa = digit { digit } [ "." digit { digit } ] | "." digit { digit }
```

One CSS number token: no unit, no percent sign, no comma, no expression.
C++: `double`. A value outside the property's declared range, where its
descriptor declares one, is E807 (`outside <minimum> to <maximum>`). A bound
the range takes from another property (a track bar's `minimum` and
`maximum`) is that property's written value, or its default; a side with no
bound prints its numeric limit (`1.7976931348623157e+308`). A bound value is
not checked.

| Valid | |
|---|---|
| `<numeric-up-down id="a" value="2.5"/>` | |
| `<numeric-up-down id="a" maximum="1e3"/>` | |
| `<numeric-up-down id="a" increment=".25"/>` | |
| `<numeric-up-down id="a" minimum="-10" value="-4"/>` | |

| Refused | Diagnostic |
|---|---|
| `value="50%"` | `3:34: error: E807 form_value_invalid: a value:` |
| `value="3px"` | `3:34: error: E807 form_value_invalid: a value:` |
| `value="1,5"` | `3:34: error: E807 form_value_invalid: a value:` |
| `value="calc(1 + 2)"` | `3:34: error: E807 form_value_invalid: a value:` |
| `value="1 2"` | `3:34: error: E807 form_value_invalid: a value:` |

## Point

```text
point = number ws number            (* x y *)
```

C++: `gui_forms::Point{.x, .y}`. A point takes no spacing names and no
units.

| Valid | |
|---|---|
| `<label id="a" auto-scroll-offset="0 12"/>` | |
| `<label id="a" auto-scroll-offset="-4 2.5"/>` | |

| Refused | Diagnostic |
|---|---|
| `auto-scroll-offset="10"` | `3:37: error: E807 form_value_invalid: a auto-scroll-offset:` |
| `auto-scroll-offset="10, 20"` | `3:39: error: E807 form_value_invalid: a auto-scroll-offset:` (the comma) |
| `auto-scroll-offset="10px 20px"` | `3:37: error: E807 form_value_invalid: a auto-scroll-offset:` |
| `auto-scroll-offset="related 4"` | `3:37: error: E807 form_value_invalid: a auto-scroll-offset:` |

A grid child's `cell` is a point written `row column`, and must be two
whole numbers inside the grid's limit (E807, detail `two cell numbers, row
column`; see [the form language reference](form-language.md#parent-provided-properties)).

## Size

```text
size   = length ws length           (* width height *)
length = number | spacing-name
```

C++: `gui_forms::Size{.width, .height}`. The form root's `client-size` also
takes the word `content` ([the form language reference](form-language.md#the-root)).

| Valid | |
|---|---|
| `<label id="a" minimum-size="120 28"/>` | |
| `<label id="a" minimum-size="group region"/>` (12 by 32) | |

| Refused | Diagnostic |
|---|---|
| `minimum-size="120"` | `3:31: error: E807 form_value_invalid: a minimum-size:` |
| `minimum-size="120 28 4"` | `3:38: error: E807 form_value_invalid: a minimum-size:` |
| `minimum-size="120px 28"` | `3:31: error: E807 form_value_invalid: a minimum-size:` |
| `minimum-size="auto 28"` | `3:31: error: E807 form_value_invalid: a minimum-size:` |

## Rectangle

```text
rectangle = number ws number ws number ws number   (* x y width height *)
```

C++: `gui_forms::Rect{.x, .y, .width, .height}`. A rectangle takes no
spacing names. `bounds` is written only on a child of a container that
places by bounds (E822 in a CSS layout panel, E827 in a pair or a run).

| Valid | |
|---|---|
| `<label id="a" bounds="16 16 300 28"/>` | |
| `<label id="a" bounds="0 0 10.5 20"/>` | |

| Refused | Diagnostic |
|---|---|
| `bounds="16 16 300"` | `3:31: error: E807 form_value_invalid: a bounds:` |
| `bounds="16,16,300,28"` | `3:27: error: E807 form_value_invalid: a bounds:` (the first comma) |
| `bounds="16 16 related 28"` | `3:31: error: E807 form_value_invalid: a bounds:` |

## Insets

```text
insets = length                                   (* all four *)
       | length ws length                         (* vertical horizontal *)
       | length ws length ws length ws length     (* top right bottom left *)
```

CSS's order, without CSS's three-value form. C++:
`gui_forms::Insets{.left, .top, .right, .bottom}`: `padding="1 2 3 4"`
becomes `Insets{.left = 4.0, .top = 1.0, .right = 2.0, .bottom = 3.0}`.
`padding` and `margin` on every control are insets.

| Valid | |
|---|---|
| `<label id="a" padding="8"/>` | |
| `<label id="a" padding="4 8"/>` | |
| `<label id="a" padding="1 2 3 4"/>` | |
| `<label id="a" margin="part group"/>` (4 vertical, 12 horizontal) | |

| Refused | Diagnostic |
|---|---|
| `padding="1 2 3"` | `3:30: error: E807 form_value_invalid: a padding:` |
| `padding="4px"` | `3:26: error: E807 form_value_invalid: a padding:` |
| `padding="1 2 3 4 5"` | `3:34: error: E807 form_value_invalid: a padding:` |
| `padding="auto"` | `3:26: error: E807 form_value_invalid: a padding:` |

## Spacing names

```text
spacing-name = "optical" | "part" | "related" | "group" | "groups" | "section" | "region"
             (*    2          4         8         12        16         24          32   *)
```

Each name is its fixed length in logical pixels; [Spacing names](layout.md#spacing-names)
says what each one is for. A name is admitted:

- in a size or insets attribute (`minimum-size`, `padding`, `margin`),
  where it is matched exactly, in lowercase;
- in a layout declaration (`style`, `item-style`), where property names and
  keywords match in any ASCII case ([the form language reference](form-language.md#layout-declarations));
- in a geometry element's `width`, `depth` and `outset`.

A point, a rectangle and a number take none (the refused examples above).

## Color

```text
color = "#" ( hex hex hex | hex hex hex hex | hex{6} | hex{8} )
      (*  RGB, RGBA (each digit doubled), RRGGBB, RRGGBBAA *)
```

C++: `gui_forms::Color{.red, .green, .blue, .alpha}`, alpha 255 when it is
not written. A form writes a color only on a content value
([below](#content-values)); every other color property is the theme's
(E813). The stock content color is `color-value-editor` `value`.

| Valid | |
|---|---|
| `<color-value-editor id="a" value="#3a7"/>` | |
| `<color-value-editor id="a" value="#3a78"/>` | |
| `<color-value-editor id="a" value="#33aa77"/>` | |
| `<color-value-editor id="a" value="#33aa7780"/>` | |

| Refused | Diagnostic |
|---|---|
| `value="#3a"` | `3:37: error: E807 form_value_invalid: a value:` |
| `value="#33aa7"` | `3:37: error: E807 form_value_invalid: a value:` |
| `value="#ggg"` | `3:37: error: E807 form_value_invalid: a value:` |
| `value="red"` | `3:37: error: E807 form_value_invalid: a value:` |
| `value="rgb(1, 2, 3)"` | `3:37: error: E807 form_value_invalid: a value:` |
| `<label id="a" back-color="#ffffff"/>` | ``3:17: error: E813 form_presentation_property: a back-color: set it in the project theme (color, background, border-color) on a class the object names in `classes` `` |
| `<color-picker id="a" value="#ff0000"/>` | ``3:24: error: E813 form_presentation_property: a value: set it in the project theme (color, background, border-color) on a class the object names in `classes` `` |

## Font

```text
font    = role ws size ws weight [ ws "italic" ] [ ws "spacing" ws number ]
role    = "control" | "content" | "monospace"
size    = number                 (* above 0, at most 4096, logical pixels *)
weight  = digit { digit }        (* a whole number from 1 to 1000 *)
```

The letter spacing is in logical pixels, from minus a quarter of the size
to the size. The words are lowercase and in this order. C++:
`gui_forms::FontSpec{.role, .size, .weight, .italic, .letter_spacing}`.

A form writes a font only on a content value. No property of the stock
schema is one, so every font a form writes in the SDK is refused with
E813. The valid examples below are on the demonstration control
`typography-specimen`, whose `font` is a content value, and compile
with `gui_forms_form_compiler_lab`, the GUI.Forms build's compiler for the
Gallery's pages; the refused ones too, so their columns are those of
`  <typography-specimen id="a" font="...`.

| Valid | |
|---|---|
| `<typography-specimen id="a" font="content 14 400"/>` | |
| `<typography-specimen id="a" font="control 12 700 italic"/>` | |
| `<typography-specimen id="a" font="monospace 13 400 spacing 0.5"/>` | |
| `<typography-specimen id="a" font="control 12 700 italic spacing 0.24"/>` | |
| `<typography-specimen id="a" font="content 12 400 spacing -3"/>` | |

| Refused | Diagnostic |
|---|---|
| `font="14 400"` | `3:40: error: E807 form_value_invalid: a font:` (two words) |
| `font="serif 14 400"` | `3:37: error: E807 form_value_invalid: a font:` |
| `font="Content 14 400"` | `3:37: error: E807 form_value_invalid: a font:` |
| `font="content 0 400"` | `3:45: error: E807 form_value_invalid: a font:` |
| `font="content 14px 400"` | `3:45: error: E807 form_value_invalid: a font:` |
| `font="content 14 1200"` | `3:48: error: E807 form_value_invalid: a font:` |
| `font="content 14 400.5"` | `3:48: error: E807 form_value_invalid: a font:` |
| `font="content 14 400 bold"` | `3:52: error: E807 form_value_invalid: a font:` |
| `font="content 14 400 spacing"` | `3:52: error: E807 form_value_invalid: a font:` |
| `font="content 14 400 spacing 1 italic"` | `3:62: error: E807 form_value_invalid: a font:` |
| `font="content 12 400 spacing 20"` | `3:60: error: E807 form_value_invalid: a font:` (more than the size) |
| `font="content 12 400 spacing -4"` | `3:60: error: E807 form_value_invalid: a font:` (less than −3) |
| `<label id="a" font="control 12 700"/>` (stock compiler) | ``3:17: error: E813 form_presentation_property: a font: set it in the project theme (font-family, font-size, font-weight, font-style, letter-spacing) on a class the object names in `classes` `` |

## Enumeration

```text
enumeration = choice
flags       = choice { ws choice }
choice      = run { "-" run }        (* a choice's registered name in kebab case *)
run         = ( lowercase | digit ) { lowercase | digit }
```

An enumeration takes one choice; a flags enumeration takes one or more,
combined. C++: `gui_forms::PropertyEnumValue{.type_name, .name, .value}`:
`dock="fill"` becomes `PropertyEnumValue{.type_name = "dock_style", .name =
"fill", .value = 5}`, and `anchor="top right"` becomes `.name = "top,
right", .value = 9`.

**The choices of a property** are in the form schema: the form compiler's
`--schema` output (`gui_forms_add_form_schema`) lists each property's
`choices` in snake_case, which a document writes in kebab case
(`no_wrap` is `no-wrap`). The control schema page
([schema.md](../controls/generated/schema.md)) gives property names only.

**Whether an enumeration is flags** is the property's `flags` in the
`--schema` output; in C++ it is the `flags` member of the property's
enumeration, the third value of its `PropertyEnumerationSpec`
(`{"anchor_styles", ..., true}` in
{src}`src/core/control/control/control.cpp`). In the stock schema exactly
one enumeration is flags: `anchor`. Every other refuses a second word.

| Valid | |
|---|---|
| `<label id="a" dock="fill"/>` | |
| `<label id="a" anchor="top right"/>` | |
| `<label id="a" anchor="none"/>` | |
| `<label id="a" text-wrapping="no-wrap"/>` | |
| `<label id="a" auto-size-mode="grow-only"/>` | |
| `<label id="a" right-to-left="yes"/>` | |

| Refused | Diagnostic |
|---|---|
| `dock="Fill"` | `3:23: error: E807 form_value_invalid: a dock:` |
| `dock="middle"` | `3:23: error: E807 form_value_invalid: a dock:` |
| `dock="top left"` | `3:27: error: E807 form_value_invalid: a dock:` (not flags: the second word) |
| `text-wrapping="no_wrap"` | `3:32: error: E807 form_value_invalid: a text-wrapping:` |
| `anchor="top,right"` | `3:28: error: E807 form_value_invalid: a anchor:` (the comma) |
| `layout-direction="right-to-left"` | `3:17: error: E820 form_property_renamed: a layout-direction: write right-to-left instead: left-to-right is no, right-to-left is yes, inherit is inherit` |

The enumerations of the stock schema, as a document writes them:

| Property | Choices | On |
|---|---|---|
| `activation` | `standard` `one-click` `two-click` | `list-view` |
| `active-border-motion` | `steady` `flashing` `cycling` | every control |
| `align-self` | `automatic` `start` `center` `end` `stretch` | every control |
| `alignment` | `start` `center` `end` | `label` |
| `anchor` (flags) | `none` `top` `bottom` `left` `right` | every control |
| `aspect` | `stretch` `uniform` | `scaled-group-box`, `scaled-panel` |
| `auto-size-mode` | `grow-and-shrink` `grow-only` | every control |
| `backlight` | `off` `on` `timed` `slow-blink` `flash` | `lcd-gauge`, `lcd-pane` |
| `border-style` | `none` `line` `sunken` `raised` | the bordered scrollable controls, 31 types (`text-box`, `list-box`, `panel`, `group-box`, `tab-page`, ...) |
| `caption-alignment` | `start` `center` `end` | `form-layout` |
| `cell-border-style` | `none` `single` `inset` `outset` | `table-layout-panel-compat` |
| `check-state` | `unchecked` `checked` `indeterminate` | `check-box` |
| `cross-alignment` | `start` `center` `end` `stretch` | `flow-layout-panel-compat` |
| `cursor` | `inherit` `arrow` `text` `hand` `crosshair` `resize-horizontal` `resize-vertical` `wait` `forbidden` `resize-diagonal-down` `resize-diagonal-up` `help` | every control |
| `direction` | `horizontal` `vertical` | `plot-axis-item` |
| `dock` | `none` `top` `bottom` `left` `right` `fill` | every control |
| `drop-down-filter` | `none` `prefix` `substring` | `combo-box` |
| `drop-down-style` | `drop-down-list` `drop-down` | `combo-box` |
| `effect-input` | `none` `pointer` `pointer-and-keys` | `progress-bar` |
| `field-sizing` | `fixed` `content` | `text-box` |
| `flow-direction` | `left-to-right` `right-to-left` `top-down` `bottom-up` | `flow-layout-panel-compat` |
| `glyph` | `star` `pip` | `rating` |
| `grow-style` | `fixed-size` `add-rows` `add-columns` | `table-layout-panel-compat` |
| `header-style` | `clickable` `nonclickable` `none` | `list-view` |
| `indicator-style` | `classic` `modern` `toggle` `lamp` | `check-box`, `radio-button` |
| `justify-self` | `automatic` `start` `center` `end` `stretch` | every control |
| `kind` | `line` `stairs` `scatter` `shaded` `bars` `stems` | `plot-series-item` |
| `label-style` | `inside` `outside` `disabled` | `pie-chart` |
| `lamp-style` | `lens` `pinpoint` | `indicator-lamp` |
| `landmark` | `none` `main` `navigation` `search` `form` `region` | every control |
| `main-alignment` | `start` `center` `end` `space-between` `space-around` `space-evenly` | `flow-layout-panel-compat` |
| `mode` | `count` `dot` | `badge` |
| `orientation` | `horizontal` `vertical` | `responsive-track-panel` |
| `presentation` | `buttons` `segmented` | `choice-group` |
| `presentation` | `fill` `field` | `value-bar` |
| `property-sort` | `categorized` `alphabetical` | `property-grid` |
| `right-to-left` | `no` `yes` `inherit` | every control |
| `ring-style` | `theme` `dots` `arc` | `progress-ring` |
| `scale` | `linear` `log10` `symlog` `time` `category` | `plot-axis-item` |
| `scroll-snap` | `none` `proximity` `mandatory` | every scrollable control, the layout panels included, 46 types |
| `selection-mode` | `cell-select` `full-row-select` `full-column-select` `row-header-select` `column-header-select` | `data-grid-view` |
| `selection-mode` | `one` `multiple-extended` | `list-box`, `checked-list-box` |
| `severity` | `information` `warning` `success` `error` | `info-banner` |
| `size-mode` | `normal` `stretch-image` `auto-size` `center-image` `zoom` | `picture-box` |
| `state` | `off` `on` `error` `fault` | `indicator-lamp` |
| `text-align` | `start` `end` `left` `right` `center` | `text-block` |
| `text-alignment` | `start` `center` `end` | `numeric-up-down` |
| `text-alignment` | `top-left` `top-center` `top-right` `middle-left` `middle-center` `middle-right` `bottom-left` `bottom-center` `bottom-right` | the buttons (`button`, `check-box`, `radio-button`, `link-label`, ...) |
| `text-wrapping` | `no-wrap` `word` | `label` |
| `unit` | `none` `percent` `length` `angle` `time` | `value-bar` |
| `vertical-alignment` | `start` `center` `end` | `label` |
| `view` | `details` `list` `small-icon` `large-icon` `tile` | `list-view` |
| `visual-style` | `blocks` `continuous` `marquee` `pulse` `marching-stripes` `laser-etch` | `progress-bar` |
| `visual-style` | `classic` `filled` `compact` | `track-bar` |
| `visual-style` | `standard` `flat` `accent` `command` | `button`, `drop-down-button` |

`layout-direction` is listed in the schema on every control and is refused
(E820): a document writes `right-to-left`.

## Text

```text
text = { any character }       (* the attribute's value after XML decoding *)
```

C++: `std::string`, UTF-8. The whole decoded value is the text, spaces
included; a backslash is an ordinary character. A line feed is `&#10;`.

| Valid | Text |
|---|---|
| `<label id="a" text="Save &amp; close"/>` | `Save & close` |
| `<label id="a" text="Line one&#10;Line two"/>` | two lines |
| `<label id="a" text="bind(x) is a call"/>` | as written |
| `<label id="a" text="Tab\there"/>` | `Tab\there`, with a backslash |
| `<label id="a" text=""/>` | empty |

| Refused | Diagnostic |
|---|---|
| `text="a < b"` | `3:25: error: E821 form_xml_invalid: : syntax_error` |
| `text="a & b"` | `3:25: error: E821 form_xml_invalid: : syntax_error` |
| `text="&nbsp;"` | `3:23: error: E821 form_xml_invalid: : unknown_entity` |

A text written literally across two lines (`text="one` then `two"` on the
next line) is `one two`.

## Text collections

```text
collection = [ ws ] item { ws item } [ ws ]
item       = bare | quoted
bare       = first { not-ws }      (* any characters but whitespace, not beginning with a quote *)
quoted     = "'" { character | escape } "'" | '"' { character | escape } '"'
escape     = "\n" | "\r" | "\t" | "\'" | '\"' | "\\" | "\u{" hex [ hex [ hex [ hex [ hex [ hex ] ] ] ] ] "}"
```

A collection property whose default is a collection of text takes its
items separated by whitespace. An item that holds whitespace or begins with
a quote is quoted: single quotes inside a double-quoted attribute, or the
other way round, or `&quot;`. A quoted item ends at its matching quote,
which must be followed by whitespace or the end. `\u{H}` is the Unicode
scalar of one to six hexadecimal digits, from U+0001 to U+10FFFF and no
surrogate. XML decodes first, so a `&#10;` between items separates them.
C++: a `PropertyCollectionValue` of text items, spelled
`gui_forms::make_property_collection(std::string("String"),
gui_forms::BindingValueKind::text, {...})`.

The stock text collections are `classes` on every control; `items` on
`list-box`, `checked-list-box`, `combo-box` and `domain-up-down`;
`checked-flags` and `flag-names` on `flags-value-editor`; `column-styles`
and `row-styles` on `table-layout-panel-compat`; and `track-specs` on
`responsive-track-panel`.

| Valid | Items |
|---|---|
| `<list-box id="a" items="AM FM 'Wide FM'"/>` | `AM`, `FM`, `Wide FM` |
| `<list-box id="a" items='One "Two words" Three'/>` | `One`, `Two words`, `Three` |
| `<list-box id="a" items="'it\'s fine'"/>` | `it's fine` |
| `<list-box id="a" items="'Tab\tstop' 'Omega \u{3A9}'"/>` | `Tab` tab `stop`, `Omega Ω` |
| `<list-box id="a" items="'\u{1F600}'"/>` | one emoji |
| `<label id="a" classes="field wide"/>` | `field`, `wide` |

| Refused | Diagnostic |
|---|---|
| `items=""` | `3:27: error: E807 form_value_invalid: a items:` |
| `items="'unclosed"` | `3:27: error: E807 form_value_invalid: a items:` |
| `items="'a'b"` | `3:27: error: E807 form_value_invalid: a items:` (a quote not followed by whitespace) |
| `items="'bad \q'"` | `3:27: error: E815 form_escape_invalid: a items: \q` |
| `items="'x\u{D800}'"` | `3:27: error: E815 form_escape_invalid: a items: \u{D800}` |
| `items="'\u{0}'"` | `3:27: error: E815 form_escape_invalid: a items: \u{0}` |
| `items="'\u{110000}'"` | `3:27: error: E815 form_escape_invalid: a items: \u{110000}` |

A refusal inside a collection points at the item's first character, or at
the value's first character when XML rewrote the value. E815's detail is
the escape as written.

## Image

```text
image = resource-name           (* a stable-id-shaped name: "logo", "toolbar.save" *)
```

An `image` property names an image resource of the application
(`ApplicationResources`), resolved when the object is made. C++: the
`gui_forms::ImageId` of that resource. A name no resource holds is E811 at
a run-time load, and a throw from `initialize_component`.

| Valid | |
|---|---|
| `<picture-box id="a" image="logo"/>` | |
| `<picture-box id="a" image="toolbar.save"/>` | |

| Refused | Diagnostic |
|---|---|
| `image="Logo.png"` | `3:30: error: E807 form_value_invalid: a image: an image is named by its resource name: segments of lowercase letters, digits and dashes joined by '.'` |

## Objects and other collections

```text
(* no form *)
```

An `object` property and a collection whose default is not a collection of
text are not written as attributes: E999, detail `a value of this kind`. A
`command` is bound ([below](#command)). No stock collection is of that last
sort.

| Refused | Diagnostic |
|---|---|
| `<button id="a" command="save"/>` | `3:27: error: E999 not_yet_built: a command: a value of this kind` |

## Command

```text
(* bind only: <bind property="command" to="<member>"/> *)
```

A type that takes a Command lists a `command` property of kind object. It
is only bound, by its source alone, to a `gui_forms::Command` member of the
owner ([bind](form-language.md#bind)); an attribute is E999, above. The
stock types that take one are `button`, `button-base`, `check-box`,
`drop-down-button`, `link-label`, `radio-button` and `toggle-switch`. A
composite's `kind="command"` property declared `bindable="one-way"` is bound
the same way (`<bind property="action-command" to="manage"/>`).

| Valid | |
|---|---|
| `<button id="a" text="Save"><bind property="command" to="save"/></button>` | |

## Content values

A form describes what exists, and the theme gives it its look: a color or
font property is refused in a form, written or bound, with E813
(`form_presentation_property`), unless the property is a **content
value**, a value the control shows as its content rather than as its look.
The rule is the property descriptor's `content_value` flag
({src}`include/gui_forms/binding/value/binding_value.hpp`), set in the
property's table spec (`.content_value = true`) and in its property family
file under {src}`tools/property_families/`. The `--schema` JSON carries it
as each property's `content_value`.

The content values:

| Element | Property | Kind | Where |
|---|---|---|---|
| `color-value-editor` | `value` | color | the stock schema |
| `typography-specimen` | `font` | font | the demonstration controls (`gui_forms_form_compiler_lab`) |

Every other color and font property of the stock schema is refused:
`active-border-alternate-color`, `active-border-color`, `back-color` and
`fore-color` on every control; `lamp-color` on `indicator-lamp`,
`radio-button`, `lcd-gauge` and `lcd-pane`; `value` on `color-picker`; and
`font` on `button`, `button-base`, `check-box`, `drop-down-button`,
`group-box`, `label`, `link-label`, `list-view`, `radio-button`,
`scaled-group-box`, `text-block` and `toggle-switch`. The look they would
set is written in the theme, on a class the object names in `classes`
([Themes](themes.md)).

## The same values in other documents

GUI.Forms' other XML documents spell some values differently. Each column
is that document's own reader.

| | `.form` attribute | `.control` | `.settings` `default` | mockup fixture |
|---|---|---|---|---|
| **Boolean** | `true` or `false`, lowercase | a flag (`localizable`, ...) is `yes` or `no`; a boolean property's `default` is `true` or `false` | `true` or `false` | a `boolean` cell or a `value` is `true` or `false` in any ASCII case, or `1` or `0`; a tree item's `expanded` is `true` or `false` |
| **Color** | `#` and 3, 4, 6 or 8 hex digits, on a content value only | a property's `default`: `#` and 3, 4, 6 or 8 hex digits; a style property's color `initial` (`kind="colour"`): `#rrggbb` or `#rrggbbaa` | `#RRGGBB` or `#RRGGBBAA` (`type="colour"`) | no color column |
| **Number** | a CSS number: sign, fraction, exponent and a leading `.` admitted | an optional `-`, digits and an optional fraction (`.5` admitted; no `+`, no exponent) | integer: an optional `-` and digits; number: a decimal number, exponent admitted (`1e3`, `.5`) | integer: an optional `-` and digits; number: a decimal number read in the C locale, exponent admitted |

The form compiler refuses `default="yes"` on a `.control` boolean,
`default="1e3"` and `default="+2"` on its numbers, `default="True"` on a
`.settings` bool, `#36c` on a `.settings` color and `+2` on its integer, and
admits `1e3` and `.5` for a `.settings` number. The fixture column is read
from {src}`src/core/form_language/form_fixture/form_fixture.cpp` and
{src}`src/core/binding/value/binding_value.cpp`; a fixture is checked when
a mockup loads it and by `gui_forms_form_compiler <form> --fixture <file>
--check` ([Mockups](mockups.md)). The `.control` language, including which property
names may hold a color, is the [control language reference](control-language.md);
settings are [Settings schemas](settings-schema.md), and fixtures
[Mockups](mockups.md).
