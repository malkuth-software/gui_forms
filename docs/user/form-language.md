(form-language)=
# GUI.Forms form language reference

This page is the exact catalog of the form document language
(`urn:gui-forms:form:1`): the XML it is written in, its root, its objects
and properties, every reserved attribute and element, the layout
declarations, bindings and every diagnostic, with complete documents at the
end. [Form documents](forms.md) is the guide; [Form values](form-values.md)
gives the value syntax of each property kind, and [the generated
code](form-generated-code.md) what the compiler makes of a document.
Layout itself is [Layout](layout.md); bindings at run time are [Data
binding](data-binding.md) and [Values, commands and
binding](values-commands-and-binding.md).

The rules are those of {src}`src/core/form_language/form_model/form_model.cpp`
(the model) and {src}`src/core/form_language/form_xml/form_xml.cpp` (the
reader), which the form compiler, the run-time loader and the editor share.
Grammar lines use the notation of [Form values](form-values.md#notation).
Every diagnostic on this page is the output of `gui_forms_form_compiler`
for the document beside it, in its own format:
`file:line:column: error: <code> <name>: <stable ID> <property>: <detail>`.
Diagnostics are listed in the order the compiler reports them: the defects
found while reading the document in document order, then those that need
the whole document (spans, geometry references, operators, the form root's
buttons).

![Form, control and theme documents: what the build checks and what is checked when the control is made.](diagrams/language-pipeline.svg)

## The XML subset

A form document is UTF-8 XML in GUI.Forms' bounded subset
({src}`include/gui_forms/xml/types/xml_types.hpp`):

- elements, attributes, character data between elements (only whitespace
  in a form document), comments (read and dropped), the five predefined
  entities and numeric character references;
- an optional leading `<?xml version="1.0" encoding="UTF-8"?>`, and a byte
  order mark;
- no DTD, no other processing instruction, no CDATA section, no external
  entity, no namespace prefixes (`:` is an ordinary name character), and no
  element holding both text and elements.

| Limit | Value | Refusal |
|---|---|---|
| Document size | 1 MiB (1,048,576 bytes) | E821 `input_too_large` |
| Depth | 64 elements, the root at depth 1 | E821 `depth_exceeded` |
| Elements | 65,536 | E821 `element_limit_exceeded` |
| Attributes on one element | 64 | E821 `attribute_limit_exceeded` |
| A name | 256 bytes | E821 `name_too_long` |
| An attribute value, character data or a comment | 64 KiB | E821 `value_too_long` |

Anything outside the subset is one E821 whose detail is the reader's error
name, at the reader's position: `invalid_utf8`, `invalid_character`,
`unexpected_end`, `syntax_error`, `invalid_name`, `duplicate_attribute`,
`mismatched_end_tag`, `unknown_entity`, `invalid_character_reference`,
`doctype_refused`, `processing_instruction_refused`, `cdata_refused`,
`invalid_declaration`, `invalid_comment`, `missing_root_element`,
`content_after_root`, `mixed_content`, `unsupported_encoding`, or a limit's
name above. Nothing else of the document is checked then.

**`e821c.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <label id="a" text="one" text="two"/>
</panel>
```

```text
e821c.form:3:28: error: E821 form_xml_invalid: : duplicate_attribute
```

**`e821e.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p"/>
<panel id="q"/>
```

```text
e821e.form:3:1: error: E821 form_xml_invalid: : content_after_root
```

## The root

A document holds exactly one top-level element (XML's own rule). It
declares the vocabulary, `xmlns="urn:gui-forms:form:1"`, and no other
element declares a namespace (E821).

The root is one of:

- **`form`**: a window. It holds exactly one control, the window's root
  control, besides any components (E801 otherwise), and `form` is admitted
  nowhere else (E801).
- **any control**: a control-root document, whose generated class is or
  holds that control ([the generated code](form-generated-code.md)).

The model admits a component as the root, but nothing can be made of it:
the generator refuses it (E812 `the root is not a control`) and so does the
run-time loader (E811).

The `form` root takes exactly these four attributes besides `id` and
`xmlns`. None can be bound (E817).

| Attribute | Value | Refused |
|---|---|---|
| `text` | the window's title: text | |
| `client-size` | two numbers or spacing names (`width height`), or the word `content`: the window sizes its client area to its control's content and takes its minimum size from the control's narrowest layout | E807 |
| `accept-button` | the stable ID of an object of the document, the button Enter presses | E807 `names no object of the document` |
| `cancel-button` | the stable ID of an object of the document, the button Escape presses | E807 `names no object of the document` |

Any other attribute on `form` is E804 (`size` included).

## Objects

Every element that is not reserved is an **object**: its name is a
registered type in kebab case, its `id` is the object's stable ID, and its
child elements are its children in document order, which is z-order and
tab order.

```text
element-name = run { "-" run }               (* a registered name, '_' written '-' *)
run          = ( lowercase | digit ) { lowercase | digit }
stable-id    = segment { "." segment }
segment      = run { "-" run }
```

- **The type.** An element names a type of the form schema; any other
  name, an uppercase or `_` spelling included, is E802 with the name as
  written in the detail.
- **The stable ID.** `id` is required on every object (E801 `an object
  needs an id`) and unique in the document (E803). A stable ID that is not
  `stable-id` above (an uppercase letter, an underscore, an empty segment)
  is E807 (`a stable ID is '.'-separated segments of lowercase letters and
  digits joined by single '-'`).
- **Text.** An object holds no text: only whitespace and comments between
  its children (E821 `an object holds no text`).
- **Children.** A control holds children; a component holds none, and an
  element inside one is E809 (the detail names the parent's type). A
  composite control's children go into its slot, and a composite without
  a slot refuses them (E809).
- **Tab pages.** A `tab-control` makes each `tab-page` child one of its
  pages (`add_page`); any other child is added as a child.

**The types and their properties.** The form schema lists every type a
document may name, with each type's properties (name, kind, writable,
bindable, enumeration choices), the properties it provides to its
children, its interactions and where its children go (`self`, `slot`,
`refused`, `none`). The form compiler writes it as JSON:
`gui_forms_form_compiler --schema --output form_schema.json`, or
`gui_forms_add_form_schema(<target> OUTPUT form_schema.json)` in CMake
([the generated code](form-generated-code.md#gui_forms_add_form_schema)),
with the application's own `TYPES` and `COMPOSITES`. Each type's `element`
is the name a document writes; every other name in it is snake_case, which a
document writes in kebab case (`tab_index` is `tab-index`). Each property
also says whether it is `readable`, its default binding direction
(`binding`: `one_way` or `two_way`, [below](#bind)), whether its
enumeration is `flags` ([Form values](form-values.md#enumeration)) and
whether it is a `content_value` ([Form values](form-values.md#content-values)).
A command property (kind `object`, `readable` false) is bound only, to a
Command. The control schema page,
[schema.md](../controls/generated/schema.md), lists the same types' property
names, snake_case, from the run-time registry.

**Components.** The stock components are `command`, `open-file-dialog`,
`save-file-dialog`, `folder-browser-dialog`, `color-dialog` and
`help-book-system`. A component has an `id` and no properties: any other
attribute on one is E804. It becomes a member of the generated class and is
no control's child, wherever it is written.

**Application types and composites.** The compiler's `--type` adds an
application's control type, and `--composite` a composite control from its
`.control` document; a document names either like a stock type
([the generated code](form-generated-code.md#the-compilers-command-line)).

## Properties

Every attribute that is not reserved sets one property, named in kebab
case, to its literal value. An attribute is always a value; a property is
bound with a [`bind`](#bind) element. Attributes may be written in any
order; each object's properties are applied in the order written, its
bindings after them, and the properties its parent provides last, in the
parent's order.

An attribute's name is resolved in this order:

1. `id` and, on the root, `xmlns`: reserved. `xmlns` elsewhere, and any
   `xmlns:` prefix, is E821.
2. `placement` on a container that places by bounds or by flow, and
   `lead-scope` on any object: reserved ([below](#reserved-attributes)).
3. A property of the object's own type.
4. A property the parent's type provides to its children
   ([below](#parent-provided-properties)).
5. `layout-direction`: E820, written `right-to-left`.
6. A name beginning `on-` that is no property: E816 (a mockup records it
   instead; [Mockups](mockups.md)). `on-text` on a `toggle-switch` is its
   property.
7. Anything else: E804, the detail `neither <type> nor its parent's type
   <parent> provides it` (or the type alone, on the root).

A property found is then checked: one not writable is E805 (no property of
the stock schema is read-only); a color or font property that is not a
content value is E813; `bounds` on a child of a CSS layout panel is E822,
and on a member of a pair or a run E827; a property written twice is E806;
the value is read by its kind ([Form values](form-values.md)).

## Reserved attributes

| Attribute | Where | Value | Refused |
|---|---|---|---|
| `id` | every object | its stable ID | E801 missing, E803 repeated |
| `xmlns` | the root only | `urn:gui-forms:form:1` | E821 |
| `placement` | a container that places its children by bounds: `panel`, `group-box`, `scaled-panel`, `scaled-group-box`, `material-panel`, `user-control`, `tab-page`, `splitter-panel`, `wizard-page` | `absolute` only. It states the placement and changes nothing: such a container places by bounds whether or not it is written | E823 for another value; E823 on a CSS layout panel; on any other type an ordinary name (E804 when the type has no such property) |
| `lead-scope` | any control | `yes` or `no`. `yes` makes every pair below the object share one lead column | E807 for another value, and on a component |

Three ordinary properties carry the language's structure:

| Attribute | Where | Value |
|---|---|---|
| `classes` | every control | a text collection: the classes a theme selects (`classes="field wide"` matches `.field` and `.wide`) |
| `style` | `flex-panel`, `grid-panel`, `block-panel` | the panel's [layout declarations](#layout-declarations) |
| `on-<interaction>` | nowhere | E816: a form names no program code |

## Parent-provided properties

A container provides some properties to its direct children, which each
child writes on its own element. They are looked up after the child's own
properties, set after them, and never bound (E817).

| Attribute | Provided by | Kind | Value |
|---|---|---|---|
| `item-style` | `flex-panel`, `grid-panel`, `block-panel` | text | the child's [item declarations](#layout-declarations) |
| `area` | `grid-panel` | text | the name of a `span` of the grid (E814 otherwise); empty is automatic placement |
| `cell` | `grid-panel` | point | `row column`, whole numbers from 0, not inside a span other than at its anchor (E807, E814) |
| `cell` | `table-layout-panel-compat` | point | `row column` |
| `row-span`, `column-span` | `table-layout-panel-compat` | unsigned integer | the cells the child spans |
| `flow-break` | `flow-layout-panel-compat` | boolean | whether the flow breaks after the child |
| `child-track` | `responsive-track-panel` | unsigned integer | the track the child sits in |
| `group-spec` | `command-overflow-panel` | text | the child's overflow group |

A grid child is placed by `area` or `cell`, never by placement lines in its
`item-style`; writing either replaces the other at run time.

## Reserved elements

Ten element names are no objects: they have no `id`, no member in the
generated class and no node at run time.

### `bind`

Directly inside any object, a type that holds no children included. It
binds one property and holds nothing (E809). See [Bind](#bind).

| Attribute | Required | Default | Value | Refused |
|---|---|---|---|---|
| `property` | yes | | the property, in kebab case, of the object's own type | E817 missing; E804 unknown; E806 set or bound already; E817 not bindable, provided by the parent, or a `form` root's |
| `to` | yes | | one C++ identifier: the owner's or the model's member | E817 missing or not one identifier; E812 a reserved spelling (a leading `_`, `__`, a keyword) |
| `field` | no | | a field of the records of a `BindingSource` `to` names; not empty | E817 empty, or on a Command |
| `mode` | no | the property's | `one-way` or `two-way` | E818 another value; `two-way` on a one-way property; E817 on a Command |
| `update` | no | `on-validate` | `on-change` or `on-validate` | E818 another value; on anything but a two-way text property bound to a field |
| `converter` | no | | the name of a converter the program registers: one C++ identifier; only with `field` | E818 not one identifier, or without `field`; at run time E819 `no converter named <name>` when the load has none of that name |

Any other attribute is E818.

### `span`

Directly inside a `grid-panel`, before or between its children. It
declares one region of the grid and holds nothing (E809).

| Attribute | Required | Default | Value | Refused |
|---|---|---|---|---|
| `anchor` | yes | | `row column`: two whole numbers from 0, below the grid's limit of 10,000 lines | E807 `two cell numbers, row column`; E807 `a span needs an anchor` |
| `rows` | no | `1` | a whole number from 1 | E807 `one whole number from 1` |
| `columns` | no | `1` | a whole number from 1 | E807 `one whole number from 1` |
| `name` | no | anonymous | lowercase letters, digits and single `-`, unique among the grid's spans; not a stable ID | E807; E806 repeated |

Any other attribute is E804. A span anywhere but in a type that holds
spans is E809 (`<type> holds no spans`). Two spans sharing a cell, a span
past the limit, and a `cell` inside a span are E814. An anonymous span is
filled by the child placed at its anchor.

### `pair`

Directly inside a `grid-panel` or a `flex-panel`, or inside a `run` of a
`flex-panel` (E828 elsewhere). It holds exactly two controls, the lead and
the subject, in that order, and nothing else (E825). It takes no attribute
(E825; E830 when the value names an object). Its two objects are the
container's children.

### `run`

Directly inside a `flex-panel` (E828 elsewhere). It holds two or more
members, each a control or a pair (E826).

| Attribute | Required | Default | Value | Refused |
|---|---|---|---|---|
| `axis` | no | `row` | `row` or `column` | E826 |
| `distribute` | no | `left` | `left`, `center`, `right`, `justify` or `equispaced` | E826 |

Any other attribute is E826, or E830 when its value names an object. A
pair or a run in a pair, and a run in a run, is E829. `bounds` on a member
of a pair or a run is E827.

### Geometry: `well`, `seam`, `fold`, `shelf`, `relief`

Directly inside a `flex-panel`, `grid-panel` or `block-panel` (E824
`<type> holds no geometry` elsewhere), each declares one geometry object of
its panel, placed only relative to the layout ([Geometry](layout.md#geometry)).
Each holds nothing and takes exactly one placement.

| Kind | Placement (exactly one) | Panels |
|---|---|---|
| `well` | `fill="content"`, `area="<span name>"`, `around="<ids>"` | `area` on `grid-panel` only |
| `seam` | `between="<id> <id>"`, `edge="top\|bottom\|start\|end"`, `gaps="rows\|columns\|both"` | `gaps` on `flex-panel` and `grid-panel` |
| `fold` | `from="<point>"` and `to="<point>"` | all three |
| `shelf` | `line="<n>"` (from 1), `under="<ids>"` | all three |
| `relief` | `for="<id>"` | all three |

```text
point = [ id ":" ] corner [ ws percent ]
corner = "top-start" | "top" | "top-end" | "end" | "bottom-end" | "bottom" | "bottom-start" | "start" | "center"
percent = number "%"                          (* 0 to 100, along the side *)
```

| Attribute | On | Value | Refused |
|---|---|---|---|
| `name` | every kind | lowercase letters, digits and single `-`, unique among the panel's geometry | E807; E806 repeated |
| `classes` | every kind | style class names, whitespace-separated | E807 |
| `width` | every kind | a length: a number with `px`, `em`, `rem`, `%` or `dpx` (1 to 64), a spacing name, or `0` | E807 |
| `depth` | every kind | a length, no `%` | E807 |
| `outset` | every kind | a length | E807 |

An `<id>` names a direct child of the panel; `around` and a fold's end may
also name an earlier well of the panel by its name (E824 otherwise). `x`,
`y`, `left`, `top`, `right`, `bottom`, `bounds`, `height`, `points` and
`position`, and a fold's end written as numbers, are authored coordinates:
E824. A wrong count of ids, an `edge`, `gaps` or `line` outside its words,
and `fill` other than `content` are E807. Any other attribute is E824.

### `style`

Refused (E810): the look belongs to the theme, reached through `classes`.
The element is still read, so an editor keeps the document's text.

## Layout declarations

The CSS layout panels take their container declarations in `style` and each
child's in `item-style`, both CSS declaration lists, read by
{src}`src/core/layout/style_reader/layout_style_reader.cpp`. Each panel
admits its own set ({src}`src/controls/scrollable_control/container_control/flex_panel/flex_panel.cpp`,
`grid_panel.cpp`, `block_panel.cpp`). [The CSS containers](layout.md#the-css-containers)
describes what they do.

**They are checked when the document is read**, by the same reader and
the same admitted sets the panel applies: a declaration the reader or the
panel refuses is E831 (`form_layout_style_refused`) at the attribute, from
the form compiler (`--check` included) and from a run-time load alike
([E831](#e831-form_layout_style_refused)). A style a program sets at run
time (`set_property_value("style", ...)`) is checked when it is set and
throws `std::invalid_argument`.

### The declaration list

```text
declarations = [ declaration ] { ";" [ declaration ] }
declaration  = property-name ":" value
```

- Property names and keywords match in any ASCII case.
- A later declaration of a property replaces an earlier one.
- At most 64 declarations, and brackets nested at most 32 deep.
- A declaration that restates the initial value passes on any panel: the
  check compares what was read with what the panel keeps.
- `box-sizing: border-box` is read and changes nothing, on every panel;
  `content-box` is refused.

### Refused everywhere

A form's style refuses every warning a theme would drop, so no
declaration is ever ignored:

| Written | Code inside the refusal |
|---|---|
| a property the reader does not know, a custom property (`--x`) or a vendor prefix | `unknown_property` (W101) |
| `float`, `clear`, `grid`, `grid-template`, `grid-gap`, `grid-row-gap`, `grid-column-gap`, `writing-mode`, `direction`, `columns`, `column-count`, `column-width`, `column-span`, `column-fill`, `contain`, `container`, `container-type`, `container-name`, `z-index`, `visibility`, `overflow`, `overflow-x`, `overflow-y`, `white-space`, `justify-tracks` | `property_not_admitted` (W107) |
| `row-rule`, `column-rule` | `property_not_admitted`, naming `<seam gaps="rows"/>` or `<seam gaps="columns"/>` |
| `var()`, `env()`, `attr()`, `!important`, a value that is only `inherit`, `initial`, `unset`, `revert` or `revert-layer` | `value_form_not_admitted` (E405); a `var()` in a gap names its replacement: `a theme sets no gap: write a length or spacing name in the form` |
| `position: fixed` or `sticky`; a two-keyword `display`; `display` keywords such as `flow-root`, `table` or `list-item` | `value_form_not_admitted` (E405) |
| `display` in a panel's `style`, and in an item style other than the values its panel admits below | refused by the panel |
| `padding` and its longhands, in either attribute | refused by every panel: padding is the control's `padding` attribute |
| a `margin` length other than `0` | refused by every panel: an item style takes only `auto` margins; a child's margin lengths are its `margin` attribute |
| `grid-template-areas` | refused by `grid-panel`: named areas are `span` elements |
| `grid-row`, `grid-column`, `grid-area`, `grid-row-start`, `grid-row-end`, `grid-column-start`, `grid-column-end` | refused by `grid-panel`'s items: a child is placed by `area` or `cell` |

### Values

```text
length-percentage = number unit | "0" | number "%" | spacing-name | calc | min | max | clamp
unit              = "px" | "em" | "rem" | "ch" | "dpx"
size              = "auto" | "min-content" | "max-content" | "fit-content(" length-percentage ")" | length-percentage
max-size          = "none" | "min-content" | "max-content" | "fit-content(" length-percentage ")" | length-percentage
flex-basis        = "auto" | "content" | length-percentage
gap               = "normal" | length-percentage                  (* not negative *)
margin-side       = "auto" | "0"                                   (* in an item style *)
inset-side        = "auto" | length-percentage                     (* may be negative *)
```

- `px` is a logical pixel; `em` the element's font size (a child's in its
  item style, the panel's in its own); `rem` the root control's font size;
  `ch` the advance of `0`; `dpx` a whole number of device pixels from 1 to
  64, which stands alone, never inside `calc()`, `min()`, `max()` or
  `clamp()`. Any other unit is E404 (`unit_not_admitted`), and a number
  other than `0` without a unit is E402.
- A spacing name is its fixed length ([Spacing names](layout.md#spacing-names)).
- `calc()` adds, subtracts, multiplies and divides lengths and
  percentages; `+` and `-` need whitespace on both sides. `min()`, `max()`
  and `clamp(lo, value, hi)` bound lengths; `clamp()` takes three.
- A literal negative length is refused (E403) except in an inset.

### `flex-panel`

| `style` admits | Values |
|---|---|
| `flex-direction` | `row` `row-reverse` `column` `column-reverse` |
| `flex-wrap` | `nowrap`, `wrap`, `wrap-reverse`, `balance`, `wrap balance` or `wrap-reverse balance` (`balance` with `nowrap` is refused; [Draft CSS](layout.md#draft-css)) |
| `flex-flow` | a direction and a wrap, in either order, with an optional `balance` |
| `justify-content`, `align-content` | `normal` `stretch` `start` `end` `flex-start` `flex-end` `center` `space-between` `space-around` `space-evenly` |
| `align-items` | `normal` `stretch` `start` `end` `flex-start` `flex-end` `center` `baseline` |
| `place-content` | `align-content` then an optional `justify-content` |
| `gap`, `row-gap`, `column-gap` | `gap`: a row gap and an optional column gap |

| A child's `item-style` admits | Values |
|---|---|
| `flex` | `none`, `auto`, or `<grow> [<shrink>] [<flex-basis>]` (CSS's shorthand: an omitted grow or shrink is 1, an omitted basis 0) |
| `flex-grow`, `flex-shrink` | a number, not negative |
| `flex-basis` | `flex-basis` |
| `order` | an integer |
| `align-self` | `auto` and the `align-items` values |
| `width`, `height`, `min-width`, `min-height`, `inline-size`, `block-size`, `min-inline-size`, `min-block-size` | `size` |
| `max-width`, `max-height`, `max-inline-size`, `max-block-size` | `max-size` |
| `aspect-ratio` | `auto`, or `<w> [/ <h>]`, positive numbers |
| `margin`, `margin-top`, `margin-right`, `margin-bottom`, `margin-left`, `margin-block`, `margin-block-start`, `margin-block-end` | `margin-side` (one to four in `margin`) |
| `position` | `static` `relative` `absolute` |
| `inset`, `top`, `right`, `bottom`, `left`, `inset-block`, `inset-block-start`, `inset-block-end`, `inset-inline`, `inset-inline-start`, `inset-inline-end` | `inset-side` |
| `display` | `contents`, on a child that is a `flex-panel`, `grid-panel` or `block-panel` |

`margin-inline` and its longhands are refused in every item style.

### `grid-panel`

| `style` admits | Values |
|---|---|
| `grid-template-columns`, `grid-template-rows` | `none`, or a track list |
| `grid-auto-flow` | `row`, `column` or `dense`, or `row` or `column` with `dense` in either order; `dense` alone is `row dense` |
| `grid-auto-columns`, `grid-auto-rows` | one or more track sizes, no `repeat()` |
| `justify-content`, `align-content` | as on `flex-panel` |
| `justify-items`, `align-items` | `normal` `stretch` `start` `end` `flex-start` `flex-end` `center` `baseline` |
| `place-content`, `place-items` | the `align-` value, then an optional `justify-` value |
| `gap`, `row-gap`, `column-gap` | as on `flex-panel` |

```text
track-list = { line-names | track-size | repeat }
line-names = "[" { ident } "]"                      (* not "span" or "auto" *)
repeat     = "repeat(" ( integer | "auto-fill" | "auto-fit" ) "," { line-names | track-size } ")"
track-size = breadth | "minmax(" min-breadth "," breadth ")" | "fit-content(" length-percentage ")"
breadth    = length-percentage | number "fr" | "auto" | "min-content" | "max-content"
min-breadth = breadth without "fr"
```

At most 10,000 tracks and 1,024 line names. A list with `auto-fill` or
`auto-fit` holds one automatic repeat, and then every track is fixed (a
length at one end). Line names are admitted and placement never reads them;
inside an `auto-fill` or `auto-fit` repeat they are refused (E405 `line
names inside an automatic repeat`), and so is a `[name]` in
`grid-auto-columns` or `grid-auto-rows` (E405 `named grid lines`).

| A child's `item-style` admits | Values |
|---|---|
| `justify-self`, `align-self` | `auto` `normal` `stretch` `start` `end` `flex-start` `flex-end` `center` `baseline` |
| `place-self` | `align-self`, then an optional `justify-self` |
| the sizes, `aspect-ratio`, the margins, `position` and the insets | as on `flex-panel` |
| `display` | `contents`, on a child that is a `flex-panel`, `grid-panel` or `block-panel` |

### `block-panel`

| `style` admits | Values |
|---|---|
| `text-align` | `start` `end` `left` `right` `center` |

| A child's `item-style` admits | Values |
|---|---|
| `display` | `block` or `inline-block` on any child; `inline-flex` on a `flex-panel` child; `inline-grid` on a `grid-panel` child |
| `vertical-align` | `baseline` `middle` `top` `bottom` |
| the sizes, `aspect-ratio`, the margins, `position` and the insets | as on `flex-panel` |

The line strut and the font are the panel's own properties, not
declarations.

### The refusal

A declaration the reader refuses is one E831 per diagnostic, at the
attribute, whose detail is `<code name> at <line>:<column> (<property>):
<detail>`, the position inside the attribute's text: `property_not_admitted
at 1:1 (float): float`. A declaration the reader admits and the panel does
not is one E831 whose detail is the panel's `<Panel>.<property> does not
admit <the declarations>; <guidance>`, for example `GridPanel.style does not
admit grid-template-areas: ...; define spans with span blocks and place
children with their area and cell properties` and `FlexPanel.item_style does
not admit padding-top: 4px; ...; the child's margin lengths are its own
margin`. The `<property>` is `style` or `item_style`.

A value the reader admits and the panel's own check does not is E831 with
one of these texts as its detail (and, for a style a program sets at run
time, the `std::invalid_argument` thrown):

| Text | For |
|---|---|
| `FlexPanel.style holds a value flex containers do not admit` | a `flex-panel` style value out of the panel's range, such as a `calc()` gap that comes out negative |
| `GridPanel.style holds a value grids do not admit` | the same on a `grid-panel` |
| `GridPanel template columns hold a track list grids do not admit`, `GridPanel template rows hold a track list grids do not admit` | a track list the grid refuses |
| `FlexPanel item layout holds a value flex items do not admit` | a flex item's value the item record does not admit |
| `GridPanel item layout holds a value grid items do not admit` | the same on a grid item |
| `BlockPanel item layout holds a value block flow items do not admit` | the same on a block item |
| `FlexPanel display: contents is for a FlexPanel, GridPanel or BlockPanel child`, and its `GridPanel` form | `display: contents` on any other child |

A literal negative `flex-grow` or `flex-shrink` (`flex-grow: -1`) is
refused by the reader itself, `value_out_of_range` (E403) in the E831
detail, before the item check.

## Bind

```xml
<check-box id="settings.autosave" text="Save automatically">
  <bind property="checked" to="autosave"/>
</check-box>
```

A `bind` element binds one property of the object it is in: the property
takes the source's value at the element's place in document order, after
the object's attributes, and subscribes in the same step. The sources are
the owner's members (a document class), or the model's (a derived class),
or the run-time load's named sources. [Values, commands and
binding](values-commands-and-binding.md) and [Data binding](data-binding.md)
describe the sources.

| The property's kind | `field` | `to` names | The generated call |
|---|---|---|---|
| boolean | none | a `gui_forms::Value<bool>` | `bind_form_value<BindingValueKind::boolean>(control, "checked", owner.autosave, direction)` |
| signed integer | none | a `gui_forms::Value<std::int32_t>` | `bind_form_value<BindingValueKind::signed_integer>(...)` |
| number | none | a `gui_forms::Value<double>` | `bind_form_value<BindingValueKind::number>(...)` |
| any other kind | none | E817 `no Value carries this property's kind: bind a BindingSource field` | |
| any kind | written | a `std::shared_ptr<gui_forms::BindingSource>`; the field of its current record | `bind_form_field(control, "text", owner.people, std::string("name"), direction, trigger)` |
| `command` | not admitted (E817) | a `gui_forms::Command` | `(*control).bind(owner.save)` |
| a composite's `kind="command"` property | not admitted (E817) | a `gui_forms::Command` | `(*control).bind_command("action_command", &owner.manage)` |

A `Value` of another type than the kind's does not compile. An unsigned
integer, a text and an enumeration bind only through a field.

**The direction.** Each property has a default direction: two way for a
value the user changes through the control, one way otherwise.
`mode="one-way"` narrows a two-way default; `mode="two-way"` restates it,
and on a one-way property is E818 `two-way applies to a property the user
edits through the control`. The form schema publishes the direction as
each property's `binding` (`one_way` or `two_way`); in C++ it is the
property's table spec (`.binding_direction =
PropertyBindingDirection::two_way`). In the stock schema the two-way
properties are exactly these:

| Element | Two-way property |
|---|---|
| `text-box` | `text` |
| `combo-box` | `text`, `selected-index` |
| `check-box`, `toggle-switch` | `checked` |
| `range-control`, `track-bar`, `rating`, `value-bar`, `progress-bar`, `sweep-scope`, `numeric-up-down`, `scroll-bar`, `h-scroll-bar`, `v-scroll-bar`, `lcd-gauge`, `linear-gauge`, `radial-gauge`, `dial` | `value` |
| `color-value-editor` | `value` (a content value) |

Every other bindable property binds one way. `color-picker` `value` is
two way too, and refused as a presentation property (E813).

**The update.** `update` applies only to a two-way text property bound to
a field: `on-validate` (the default) writes the text back when the control
validates, `on-change` on every edit. `update` on a Value binding, on a
non-text property, or with `mode="one-way"` is E818.

**The command.** A type that takes a Command lists a bindable `command`
property, and a composite lists each of its `kind="command"` properties
declared `bindable="one-way"` (`action-command`). Each is bound by its source
alone (`field` or `mode` is E817), to a `gui_forms::Command`; an attribute
`command="..."` is E999. The generated code calls `(*control).bind(owner.x)`
for the `command` slot and `(*control).bind_command("action_command",
&owner.x)` for a composite's, by the property's registered name.

**The converter.** `converter="<name>"` on a field binding passes the
value through a `gui_forms::FormConverter` (its `format` toward the
control, its `parse` back for a two-way binding): in generated code the
owner's or model's member `<name>`, at a run-time load the `FormConverters`
given to the load (E819 `no converter named <name>` when it has none). A
converter on a binding without `field` is E818.

**Not bound.** The `form` root's four attributes and the properties a
parent provides are never bound (E817). A property is either set or bound,
once (E806).

At run time a binding whose source is missing, of another kind than the
property's, or refused by its field source is E819
([the diagnostics](#e819-form_binding_source_refused)).

## Diagnostics

Every defect is reported, and a refused document generates nothing. The
column is that of an element's `<`, an attribute's name, or the offending
word inside a value; for a `bind`, that of its element or of the
attribute value at fault. Codes E801 to E831 are form documents (there
is no E808); E999 refuses a value no document writes (an object or a
collection that is not text).

| Code | Name | Refused |
|---|---|---|
| E801 | `form_root_invalid` | an object without `id`; a `form` below the root; a `form` that does not hold exactly one control |
| E802 | `form_type_unknown` | an element naming no type of the schema |
| E803 | `form_identity_repeated` | one stable ID on two objects |
| E804 | `form_property_unknown` | an attribute or a `bind`'s `property` naming nothing; an unknown `span` attribute |
| E805 | `form_property_read_only` | a property the type does not let a document set |
| E806 | `form_member_repeated` | a property set or bound twice; a span name or geometry name repeated in one container |
| E807 | `form_value_invalid` | a value its kind does not admit, or outside the property's declared range; a stable ID that is not one; a `span`'s or geometry element's value; `lead-scope`; a `form` button naming nothing |
| E809 | `form_children_not_admitted` | an element inside a type that holds none; a `span` outside a grid; anything inside a `bind` or `span` |
| E810 | `form_style_block` | a `style` element |
| E811 | `form_load_refused` | at run time: an object, child, value, span, geometry or operator a made object refuses |
| E812 | `form_generation_refused` | something the generator cannot spell |
| E813 | `form_presentation_property` | a color or font that is not a content value, written or bound |
| E814 | `form_span_conflict` | spans sharing a cell; a span past the limit; an `area` naming no span; a `cell` inside a span |
| E815 | `form_escape_invalid` | an escape a quoted item does not admit |
| E816 | `form_handler_removed` | an `on-<interaction>` attribute |
| E817 | `form_binding_invalid` | a malformed or unbindable binding |
| E818 | `form_binding_option_invalid` | an unknown or misplaced `bind` attribute |
| E819 | `form_binding_source_refused` | at run time: a binding its source refuses |
| E820 | `form_property_renamed` | `layout-direction` |
| E821 | `form_xml_invalid` | XML outside the subset; text in an object; a missing, wrong or extra namespace |
| E822 | `form_bounds_in_flow` | `bounds` on a child of a CSS layout panel |
| E823 | `form_placement_invalid` | `placement` on a CSS layout panel, or not `absolute` |
| E824 | `form_geometry_invalid` | a geometry element the panel cannot hold |
| E825 | `form_pair_invalid` | a `pair` that is not two controls and nothing else |
| E826 | `form_run_invalid` | a `run` that is not two or more members, or a wrong attribute |
| E827 | `form_operator_bounds` | `bounds` on a member of a pair or a run |
| E828 | `form_operator_placement` | a pair or a run in a container without tracks for it |
| E829 | `form_operator_nesting` | an operator inside an operator, but a pair in a run |
| E830 | `form_operator_reference` | an operator attribute naming an object |
| E831 | `form_layout_style_refused` | a `style` or `item-style` declaration the layout reader or the panel refuses |
| E999 | `not_yet_built` | an object or non-text collection value written as an attribute |

### E801 `form_root_invalid`

Details: `an object needs an id`, `a form holds one control`, `a form is
only the root`.

**`e801a.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1">
</panel>
```

```text
e801a.form:2:1: error: E801 form_root_invalid: : an object needs an id
```

**`e801b.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<form xmlns="urn:gui-forms:form:1" id="w" text="Two roots">
  <panel id="a"/>
  <panel id="b"/>
</form>
```

```text
e801b.form:2:1: error: E801 form_root_invalid: w: a form holds one control
```

**`e801c.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <form id="w"/>
</panel>
```

```text
e801c.form:3:3: error: E801 form_root_invalid: w: a form is only the root
```

### E802 `form_type_unknown`

Detail: the element's name as written.

**`e802.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <CheckBox id="a"/>
  <check_box id="b"/>
  <textbox id="c"/>
</panel>
```

```text
e802.form:3:3: error: E802 form_type_unknown: a: CheckBox
e802.form:4:3: error: E802 form_type_unknown: b: check_box
e802.form:5:3: error: E802 form_type_unknown: c: textbox
```

### E803 `form_identity_repeated`

Detail: the stable ID.

**`e803.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <label id="name"/>
  <text-box id="name"/>
</panel>
```

```text
e803.form:4:3: error: E803 form_identity_repeated: name: name
```

### E804 `form_property_unknown`

Detail: `neither <type> nor its parent's type <parent> provides it`; the
type alone on the root or for a `bind`'s `property`; `span` for a span's
attribute.

**`e804.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <label id="a" checked="true"/>
  <label id="b" tab_index="2"/>
  <label id="c" Text="Name"/>
</panel>
```

```text
e804.form:3:17: error: E804 form_property_unknown: a checked: neither label nor its parent's type panel provides it
e804.form:4:17: error: E804 form_property_unknown: b tab_index: neither label nor its parent's type panel provides it
e804.form:5:17: error: E804 form_property_unknown: c Text: neither label nor its parent's type panel provides it
```

### E805 `form_property_read_only`

A property whose descriptor is not writable, written or bound; detail
empty. No property of the stock schema is read-only (every property in its
`--schema` output is writable), so only an application or composite type
that declares one can give it.

### E806 `form_member_repeated`

Detail: empty for a property; `a span's name` or `a geometry name`.

**`e806.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <check-box id="a" checked="true">
    <bind property="checked" to="flag"/>
  </check-box>
</panel>
```

```text
e806.form:4:21: error: E806 form_member_repeated: a checked: 
```

**`e806b.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<grid-panel xmlns="urn:gui-forms:form:1" id="g">
  <span name="head" anchor="0 0" columns="2"/>
  <span name="head" anchor="1 0" columns="2"/>
</grid-panel>
```

```text
e806b.form:4:3: error: E806 form_member_repeated: g head: a span's name
```

### E807 `form_value_invalid`

A property's value: detail empty, or the tokenizer's defect
([Form values](form-values.md) has one refused example per kind). A
reserved element's or attribute's value: the detail says what is admitted.

**`e807.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<form xmlns="urn:gui-forms:form:1" id="w" accept-button="ok">
  <panel id="p" lead-scope="true">
    <command id="c" lead-scope="yes"/>
  </panel>
</form>
```

```text
e807.form:3:29: error: E807 form_value_invalid: p lead-scope: lead-scope is yes or no
e807.form:4:21: error: E807 form_value_invalid: c lead-scope: lead-scope belongs on a control: a command holds no pairs
e807.form:2:43: error: E807 form_value_invalid: w accept_button: names no object of the document
```

**`e807span.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<grid-panel xmlns="urn:gui-forms:form:1" id="g">
  <span name="Head" anchor="0" rows="0"/>
  <span columns="2"/>
  <label id="a" cell="1.5 0"/>
</grid-panel>
```

```text
e807span.form:3:15: error: E807 form_value_invalid: g span: a span's name is lowercase letters, digits and single '-'
e807span.form:3:29: error: E807 form_value_invalid: g anchor: two cell numbers, row column
e807span.form:3:38: error: E807 form_value_invalid: g rows: one whole number from 1
e807span.form:4:3: error: E807 form_value_invalid: g anchor: a span needs an anchor
e807span.form:5:17: error: E807 form_value_invalid: a cell: two cell numbers, row column
```

**`e807id.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <label id="Name_Label"/>
  <label id="name..label"/>
</panel>
```

```text
e807id.form:3:3: error: E807 form_value_invalid: Name_Label id: a stable ID is '.'-separated segments of lowercase letters and digits joined by single '-'
e807id.form:4:3: error: E807 form_value_invalid: name..label id: a stable ID is '.'-separated segments of lowercase letters and digits joined by single '-'
```

### E809 `form_children_not_admitted`

Detail: the parent's type; `<type> holds no spans`; `a bind holds no
elements and no text`; `a span holds only anchor, rows and columns`.

**`e809.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <panel id="q">
    <command id="save">
      <label id="inner"/>
    </command>
  </panel>
  <label id="l"><span anchor="0 0"/></label>
</panel>
```

```text
e809.form:5:7: error: E809 form_children_not_admitted: inner: command
e809.form:8:17: error: E809 form_children_not_admitted: l span: label holds no spans
```

**`e809b.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <check-box id="a">
    <bind property="checked" to="flag">true</bind>
  </check-box>
</panel>
```

```text
e809b.form:4:5: error: E809 form_children_not_admitted: a bind: a bind holds no elements and no text
```

### E810 `form_style_block`

**`e810.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <style>label { color: red; }</style>
</panel>
```

```text
e810.form:3:3: error: E810 form_style_block: p: move its rules to the project theme, on a class the object names in `classes`
```

### E811 `form_load_refused`

Reported only by a run-time load (`check_form_document` does not make
objects; `load_form_document_window`, `load_form_document_controls` and
`FormMockup` do), never by the form compiler. The detail is the refusal:
the exception a made object throws (an image no resource holds), or `the
root is not a control`, `<type> has no creator`, `<type> has no
slot for children`, `the container refuses the span`, `the container
refuses the geometry`, `<type> lays out no pairs`, `<type> lays out no runs`, `properties are set on
controls only`. Nothing loaded is kept. In generated code the same
refusals are exceptions thrown by `initialize_component`, which leave the
form as it was.

### E812 `form_generation_refused`

Details: `the member <name> is also <id>'s` (two IDs that spell one
member); `the stable ID does not spell a C++ member (it starts with a
digit, holds a reserved double underscore or is a keyword)`; `<type> has no
C++ spelling for the generator`; `the binding's source <to> is a reserved
spelling`; `the form binds: a derived class needs its model type
(gui_forms_add_form MODEL)`; `the root is not a control`; `the member
<name> is one the generated class declares itself` (a stable ID spelling
`initialize-component`, `root-control`, `make` and the rest, [the generated
code](form-generated-code.md#members-and-their-names)); with `--derived` and
a derived (not composed) root, `the member <name> hides <Base>::<name>`.

**`e812.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <label id="settings.ok"/>
  <label id="settings-ok"/>
  <label id="2nd"/>
  <label id="class"/>
  <label id="a__b"/>
</panel>
```

```text
e812.form:4:3: error: E812 form_generation_refused: settings-ok: the member settings_ok is also settings.ok's
e812.form:5:3: error: E812 form_generation_refused: 2nd: the stable ID does not spell a C++ member (it starts with a digit, holds a reserved double underscore or is a keyword)
e812.form:6:3: error: E812 form_generation_refused: class: the stable ID does not spell a C++ member (it starts with a digit, holds a reserved double underscore or is a keyword)
e812.form:7:3: error: E812 form_generation_refused: a__b: the stable ID does not spell a C++ member (it starts with a digit, holds a reserved double underscore or is a keyword)
```

**`e812b.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<form xmlns="urn:gui-forms:form:1" id="w" client-size="region region">
  <panel id="p">
    <check-box id="a"><bind property="checked" to="_x"/></check-box>
    <check-box id="b"><bind property="checked" to="a__b"/></check-box>
    <check-box id="c"><bind property="checked" to="class"/></check-box>
  </panel>
</form>
```

```text
e812b.form:4:23: error: E812 form_generation_refused: a checked: the binding's source _x is a reserved spelling
e812b.form:5:23: error: E812 form_generation_refused: b checked: the binding's source a__b is a reserved spelling
e812b.form:6:23: error: E812 form_generation_refused: c checked: the binding's source class is a reserved spelling
```

**`e812c.form`**, compiled as a document class:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <label id="initialize-component"/>
  <label id="root-control"/>
</panel>
```

```text
e812c.form:3:3: error: E812 form_generation_refused: initialize-component: the member initialize_component is one the generated class declares itself
e812c.form:4:3: error: E812 form_generation_refused: root-control: the member root_control is one the generated class declares itself
```

With `--derived`, a member may not hide one of the class it derives from:
`<label id="padding"/>` in a `user-control` root gives `the member padding
hides gui_forms::UserControl::padding`.

### E813 `form_presentation_property`

Written: the detail names the theme properties to use; bound: ``set it in
the project theme on a class the object names in `classes` ``.
[Form values](form-values.md#content-values) lists the content values.

**`e813.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="v">
  <label id="a" back-color="#ffffff"/>
</panel>
```

```text
e813.form:3:17: error: E813 form_presentation_property: a back-color: set it in the project theme (color, background, border-color) on a class the object names in `classes`
```

### E814 `form_span_conflict`

Details: `it shares a cell with an earlier span`, `it ends past the grid's
limit`, `names no span of the parent`, `it lies inside a span; place the
child at the span's anchor`.

**`e814.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<grid-panel xmlns="urn:gui-forms:form:1" id="g" style="grid-template-columns: 1fr 1fr">
  <span name="head" anchor="0 0" columns="2"/>
  <span name="side" anchor="0 1" rows="2"/>
  <label id="a" area="foot"/>
  <label id="b" cell="0 1"/>
</grid-panel>
```

```text
e814.form:4:3: error: E814 form_span_conflict: g side: it shares a cell with an earlier span
e814.form:5:17: error: E814 form_span_conflict: a area: names no span of the parent
e814.form:6:17: error: E814 form_span_conflict: b cell: it lies inside a span; place the child at the span's anchor
```

### E815 `form_escape_invalid`

Detail: the escape as written. [Form values](form-values.md#text-collections)
has the escapes.

**`e815.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="v">
  <list-box id="a" items="'bad \q'"/>
</panel>
```

```text
e815.form:3:27: error: E815 form_escape_invalid: a items: \q
```

### E816 `form_handler_removed`

**`e816.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <button id="ok" text="OK" on-click="save"/>
</panel>
```

```text
e816.form:3:29: error: E816 form_handler_removed: ok on-click: a form names no program code: attach the behavior from program logic
```

### E817 `form_binding_invalid`

**`e817.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<grid-panel xmlns="urn:gui-forms:form:1" id="g">
  <text-box id="a">
    <bind to="name"/>
  </text-box>
  <text-box id="b">
    <bind property="text"/>
  </text-box>
  <text-box id="c">
    <bind property="text" to="person.name"/>
  </text-box>
  <text-box id="d">
    <bind property="text" to="name"/>
  </text-box>
  <label id="e">
    <bind property="cell" to="where"/>
  </label>
  <label id="f">
    <bind property="tab-stop" to="flag"/>
  </label>
  <button id="h">
    <bind property="command" to="save" field="x"/>
  </button>
  <text-box id="i">
    <bind property="text" to="people" field=""/>
  </text-box>
</grid-panel>
```

```text
e817.form:4:5: error: E817 form_binding_invalid: a bind: a bind names the property it binds
e817.form:7:5: error: E817 form_binding_invalid: b text: a bind names its source: to="<member>"
e817.form:10:31: error: E817 form_binding_invalid: c text: the binding's source is one C++ identifier
e817.form:13:5: error: E817 form_binding_invalid: d text: no Value carries this property's kind: bind a BindingSource field
e817.form:16:21: error: E817 form_binding_invalid: e cell: a property the parent provides is not bound
e817.form:19:21: error: E817 form_binding_invalid: f tab-stop: the property is not bindable
e817.form:22:5: error: E817 form_binding_invalid: h command: a Command is bound by its source alone
e817.form:25:46: error: E817 form_binding_invalid: i text: the binding's field is empty
```

**`e817b.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<form xmlns="urn:gui-forms:form:1" id="w">
  <bind property="text" to="title"/>
  <panel id="p"/>
</form>
```

```text
e817b.form:3:19: error: E817 form_binding_invalid: w text: the form's window properties are not bound
```

### E818 `form_binding_option_invalid`

**`e818.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <label id="a">
    <bind property="text" to="people" field="name" mode="two-way"/>
  </label>
  <text-box id="b">
    <bind property="text" to="people" field="name" mode="both"/>
  </text-box>
  <text-box id="c">
    <bind property="text" to="people" field="name" mode="one-way" update="on-change"/>
  </text-box>
  <check-box id="d">
    <bind property="checked" to="flag" update="on-change"/>
  </check-box>
  <text-box id="e">
    <bind property="text" to="people" field="name" update="always"/>
  </text-box>
  <text-box id="f">
    <bind property="text" to="people" field="name" format="upper"/>
  </text-box>
</panel>
```

```text
e818.form:4:58: error: E818 form_binding_option_invalid: a text: two-way applies to a property the user edits through the control
e818.form:7:58: error: E818 form_binding_option_invalid: b text: mode is one-way or two-way
e818.form:10:75: error: E818 form_binding_option_invalid: c text: update applies to a two-way binding
e818.form:13:48: error: E818 form_binding_option_invalid: d checked: update applies to a text property bound to a field
e818.form:16:60: error: E818 form_binding_option_invalid: e text: update is on-change or on-validate
e818.form:19:52: error: E818 form_binding_option_invalid: f format: a bind writes property, to, field, mode and update
```

### E819 `form_binding_source_refused`

Reported only by a run-time load: a binding whose source the load was not
given, a source of another kind than the property's, or a field source
that refuses the binding; in a mockup also a fixture value of the wrong
kind, or a `shown-in` that names nothing that can show it
([Mockups](mockups.md)). Nothing loaded is kept.

### E820 `form_property_renamed`

**`e820.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p" layout-direction="right-to-left">
</panel>
```

```text
e820.form:2:44: error: E820 form_property_renamed: p layout-direction: write right-to-left instead: left-to-right is no, right-to-left is yes, inherit is inherit
```

### E821 `form_xml_invalid`

The reader's errors are in [The XML subset](#the-xml-subset). The model's:
`the root declares xmlns="urn:gui-forms:form:1"`, `only the root declares
the namespace, and no prefix is declared`, `an object holds no text`.

**`e821a.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel id="p">
</panel>
```

```text
e821a.form:2:1: error: E821 form_xml_invalid:  xmlns: the root declares xmlns="urn:gui-forms:form:1"
```

**`e821b.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <label id="a" xmlns="urn:gui-forms:form:1"/>
  <label id="b">Name</label>
</panel>
```

```text
e821b.form:3:17: error: E821 form_xml_invalid: a xmlns: only the root declares the namespace, and no prefix is declared
e821b.form:4:3: error: E821 form_xml_invalid: b: an object holds no text
```

### E822 `form_bounds_in_flow`

**`e822.form`**

```text
<?xml version="1.0" encoding="UTF-8"?>
<flex-panel xmlns="urn:gui-forms:form:1" id="f">
  <button id="ok" text="OK" bounds="0 0 90 28"/>
</flex-panel>
```

```text
e822.form:3:29: error: E822 form_bounds_in_flow: ok bounds: a flex_panel places its children: give a size as item-style="width: 90px; height: 28px", or leave it out and the child takes its content's size
```

### E823 `form_placement_invalid`

**`e823.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<flex-panel xmlns="urn:gui-forms:form:1" id="f" placement="absolute">
  <panel id="p" placement="relative"/>
</flex-panel>
```

```text
e823.form:2:49: error: E823 form_placement_invalid: f placement: a flex_panel places its children by flow; placement="absolute" belongs on a panel or group-box
e823.form:3:28: error: E823 form_placement_invalid: p placement: a panel places its children by their bounds: write absolute
```

### E824 `form_geometry_invalid`

A geometry element's own values are E807, as the third and fifth lines
show.

**`e824.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<flex-panel xmlns="urn:gui-forms:form:1" id="f">
  <well x="0" y="0"/>
  <well area="head"/>
  <seam between="a"/>
  <relief for="nobody"/>
  <shelf line="0"/>
  <fold from="0 0" to="10 10"/>
  <seam gaps="rows" colour="red"/>
  <well/>
  <label id="a" text="A"/>
</flex-panel>
```

```text
e824.form:3:9: error: E824 form_geometry_invalid: f x: an authored coordinate: place it by fill="content", area or around
e824.form:3:15: error: E824 form_geometry_invalid: f y: an authored coordinate: place it by fill="content", area or around
e824.form:4:9: error: E824 form_geometry_invalid: f area: flex_panel's layout has no area
e824.form:5:18: error: E807 form_value_invalid: f between: two children's stable IDs
e824.form:7:16: error: E807 form_value_invalid: f line: a line number from 1
e824.form:8:15: error: E824 form_geometry_invalid: f from: an authored coordinate: name a child's point
e824.form:8:24: error: E824 form_geometry_invalid: f to: an authored coordinate: name a child's point
e824.form:9:21: error: E824 form_geometry_invalid: f colour: not an attribute of a seam
e824.form:10:3: error: E824 form_geometry_invalid: f well: a well is placed by fill="content", area or around
e824.form:6:3: error: E824 form_geometry_invalid: f relief: nobody is no child
```

**`e824b.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <seam edge="top"/>
</panel>
```

```text
e824b.form:3:3: error: E824 form_geometry_invalid: p seam: panel holds no geometry; a flex, grid or block panel does
```

### E825 `form_pair_invalid`

**`e825.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<grid-panel xmlns="urn:gui-forms:form:1" id="g">
  <pair>
    <label id="a" text="Name"/>
  </pair>
  <pair kind="caption">
    <label id="b" text="Age"/>
    <numeric-up-down id="c"/>
  </pair>
  <pair>
    <label id="d" text="Mail"/>
    <bind property="text" to="x"/>
    <text-box id="e"/>
  </pair>
</grid-panel>
```

```text
e825.form:12:5: error: E825 form_pair_invalid: g bind: a pair holds two objects and nothing else: write a binding inside its object, and spans and geometry in the container
e825.form:6:9: error: E825 form_pair_invalid: g kind: a pair takes no attributes
e825.form:3:3: error: E825 form_pair_invalid: g pair: a pair holds exactly two objects, its lead and its subject; this one holds 1
```

**`e825b.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<grid-panel xmlns="urn:gui-forms:form:1" id="g">
  <pair>
    <label id="a" text="Name"/>
    <command id="c"/>
  </pair>
</grid-panel>
```

```text
e825b.form:3:3: error: E825 form_pair_invalid: g pair: a pair's lead and subject are controls, never components
```

### E826 `form_run_invalid`

**`e826.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<flex-panel xmlns="urn:gui-forms:form:1" id="f">
  <run>
    <button id="a" text="A"/>
  </run>
  <run axis="diagonal" distribute="middle" gap="4">
    <button id="b" text="B"/>
    <button id="c" text="C"/>
  </run>
</flex-panel>
```

```text
e826.form:6:14: error: E826 form_run_invalid: f axis: a run's axis is row or column
e826.form:6:36: error: E826 form_run_invalid: f distribute: a run's distribute is left, center, right, justify or equispaced
e826.form:6:44: error: E826 form_run_invalid: f gap: a run takes axis and distribute only
e826.form:3:3: error: E826 form_run_invalid: f run: a run holds two or more members, objects or pairs; this one holds 1
```

### E827 `form_operator_bounds`

**`e827.form`**

```text
<?xml version="1.0" encoding="UTF-8"?>
<flex-panel xmlns="urn:gui-forms:form:1" id="f">
  <run>
    <button id="a" text="A" bounds="0 0 80 28"/>
    <button id="b" text="B"/>
  </run>
</flex-panel>
```

```text
e827.form:4:29: error: E827 form_operator_bounds: a bounds: a member of a pair or a run is placed by it: give a size as item-style="width: 90px", or leave it out and the member takes its content's size
```

### E828 `form_operator_placement`

**`e828.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <pair>
    <label id="a" text="Name"/>
    <text-box id="b"/>
  </pair>
</panel>
```

```text
e828.form:3:3: error: E828 form_operator_placement: p pair: a panel places its children absolutely: put the pair in a grid-panel or a flex-panel
```

**`e828b.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<grid-panel xmlns="urn:gui-forms:form:1" id="g">
  <run>
    <button id="a" text="A"/>
    <button id="b" text="B"/>
  </run>
</grid-panel>
```

```text
e828b.form:3:3: error: E828 form_operator_placement: g run: a grid_panel has no tracks for one: put the run in a flex-panel
```

### E829 `form_operator_nesting`

Details: `a pair holds its lead and its subject, never an operator`, `a run
holds objects and pairs, never a run`.

**`e829.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<flex-panel xmlns="urn:gui-forms:form:1" id="f">
  <run>
    <button id="a" text="A"/>
    <button id="b" text="B"/>
    <run>
      <button id="c" text="C"/>
      <button id="d" text="D"/>
    </run>
  </run>
</flex-panel>
```

```text
e829.form:6:5: error: E829 form_operator_nesting: f run: a run holds objects and pairs, never a run
```

### E830 `form_operator_reference`

An operator attribute any of whose words is a stable ID of the document.

**`e830.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<grid-panel xmlns="urn:gui-forms:form:1" id="g">
  <pair lead="a">
    <label id="a" text="Name"/>
    <text-box id="b"/>
  </pair>
</grid-panel>
```

```text
e830.form:3:9: error: E830 form_operator_reference: g lead: an operator names no control: its members are the objects inside it
```

### E831 `form_layout_style_refused`

Detail: one reader diagnostic, or the panel's refusal ([The
refusal](#the-refusal)).

**`e831.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<flex-panel xmlns="urn:gui-forms:form:1" id="f" style="float: left">
  <label id="a" item-style="padding-top: 4px"/>
</flex-panel>
```

```text
e831.form:2:50: error: E831 form_layout_style_refused: f style: property_not_admitted at 1:1 (float): float
e831.form:3:17: error: E831 form_layout_style_refused: a item-style: FlexPanel.item_style does not admit padding-top: 4px; padding is the control's padding attribute; the child's margin lengths are its own margin
```

### E999 `not_yet_built`

Detail: `a value of this kind`
([Form values](form-values.md#objects-and-other-collections)).

**`e999.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<panel xmlns="urn:gui-forms:form:1" id="p">
  <button id="a" command="save"/>
</panel>
```

```text
e999.form:3:18: error: E999 not_yet_built: a command: a value of this kind
```

## Complete examples

Each document compiles with no diagnostic. The layout declarations in them
are of the panels' admitted sets above.

### A dialog with accept and cancel

**`dialog.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- A dialog: Enter presses OK, Escape presses Cancel. -->
<form xmlns="urn:gui-forms:form:1" id="rename.window" text="Rename"
    client-size="content" accept-button="rename.ok" cancel-button="rename.cancel">
  <flex-panel id="rename.root" padding="group" style="flex-direction: column; row-gap: group">
    <grid-panel id="rename.fields" style="grid-template-columns: auto 1fr; gap: related">
      <pair>
        <label id="rename.name.caption" text="&amp;Name"/>
        <text-box id="rename.name" columns="30"/>
      </pair>
    </grid-panel>
    <flex-panel id="rename.actions" style="justify-content: end; column-gap: related">
      <button id="rename.ok" text="OK" item-style="min-width: 90px"/>
      <button id="rename.cancel" text="Cancel" item-style="min-width: 90px"/>
    </flex-panel>
  </flex-panel>
</form>
```

### A control-root document

**`control-root.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- A control root: no window; the generated class is the control. -->
<user-control xmlns="urn:gui-forms:form:1" id="volume" placement="absolute"
    minimum-size="160 56">
  <label id="volume.caption" text="Volume" bounds="0 0 160 20"/>
  <track-bar id="volume.level" bounds="0 24 160 28" anchor="top left right"
      minimum="0" maximum="100" value="50"/>
</user-control>
```

### Absolute placement, dock and anchor

**`absolute.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<form xmlns="urn:gui-forms:form:1" id="notes.window" text="Notes" client-size="480 320">
  <panel id="notes.root" placement="absolute">
    <tool-strip id="notes.tools" dock="top"/>
    <status-strip id="notes.status" dock="bottom"/>
    <text-box id="notes.text" multiline="true" bounds="8 40 464 240"
        anchor="top bottom left right"/>
  </panel>
</form>
```

### A grid with spans, `area` and `cell`

**`grid-spans.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<grid-panel xmlns="urn:gui-forms:form:1" id="app.layout"
    style="grid-template-columns: 1fr 1fr auto; grid-template-rows: auto 1fr auto; gap: related">
  <span name="footer" anchor="2 0" columns="3"/>
  <span anchor="0 2" rows="2"/>
  <label id="app.title" cell="0 0" text="Title"/>
  <list-box id="app.items" cell="0 2" items="One Two Three"/>
  <button id="app.ok" area="footer" text="OK" item-style="justify-self: end"/>
  <text-box id="app.note"/>
</grid-panel>
```

### Pairs sharing a lead column across group boxes

**`lead-scope.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- One lead column for every pair below the root: the captions of both
     group boxes line up. -->
<flex-panel xmlns="urn:gui-forms:form:1" id="prefs" lead-scope="yes"
    style="flex-direction: column; row-gap: section">
  <group-box id="prefs.general" text="General" padding="group">
    <grid-panel id="prefs.general.fields" dock="fill"
        style="grid-template-columns: auto 1fr; gap: related">
      <pair>
        <label id="prefs.name.caption" text="&amp;Name"/>
        <text-box id="prefs.name"/>
      </pair>
    </grid-panel>
  </group-box>
  <group-box id="prefs.advanced" text="Advanced" padding="group">
    <grid-panel id="prefs.advanced.fields" dock="fill"
        style="grid-template-columns: auto 1fr; gap: related">
      <pair>
        <label id="prefs.cache.caption" text="&amp;Cache size (MB)"/>
        <numeric-up-down id="prefs.cache" minimum="0" maximum="4096" value="256"/>
      </pair>
    </grid-panel>
  </group-box>
</flex-panel>
```

### A run with `distribute`

**`run.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<flex-panel xmlns="urn:gui-forms:form:1" id="wizard.nav" padding="group" style="column-gap: related">
  <run distribute="justify">
    <button id="wizard.back" text="Back"/>
    <button id="wizard.next" text="Next"/>
    <button id="wizard.finish" text="Finish"/>
  </run>
</flex-panel>
```

### Geometry

**`geometry.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<grid-panel xmlns="urn:gui-forms:form:1" id="mixer"
    style="grid-template-columns: 1fr 1fr; grid-template-rows: auto auto; gap: group">
  <span name="meters" anchor="1 0" columns="2"/>
  <well name="deck" area="meters" depth="2px" classes="sunken"/>
  <seam name="split" gaps="columns" width="1px"/>
  <fold from="mixer.left:top-start" to="mixer.right:bottom-end 50%"/>
  <shelf line="1" width="2px"/>
  <relief for="mixer.left" depth="1px"/>
  <label id="mixer.left" cell="0 0" text="Left"/>
  <label id="mixer.right" cell="0 1" text="Right"/>
  <progress-bar id="mixer.meter" area="meters"/>
</grid-panel>
```

### A tab control with tab pages

**`tabs.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<tab-control xmlns="urn:gui-forms:form:1" id="options">
  <tab-page id="options.general" text="General" placement="absolute">
    <check-box id="options.autosave" text="Save automatically" bounds="12 12 220 24"/>
  </tab-page>
  <tab-page id="options.view" text="View" placement="absolute">
    <check-box id="options.grid" text="Show the grid" bounds="12 12 220 24"/>
  </tab-page>
</tab-control>
```

### Components

**`components.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- Components are members of the generated class; they take no properties
     and are no control's children. -->
<form xmlns="urn:gui-forms:form:1" id="viewer.window" text="Viewer" client-size="640 480">
  <open-file-dialog id="viewer.open"/>
  <command id="viewer.refresh"/>
  <panel id="viewer.root" placement="absolute">
    <picture-box id="viewer.picture" dock="fill"/>
  </panel>
</form>
```

### Text collections, quotes and escapes

**`lists.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<flex-panel xmlns="urn:gui-forms:form:1" id="radio" style="flex-direction: column; row-gap: related">
  <list-box id="radio.bands" items="AM FM 'Wide FM' &quot;Short wave&quot;"/>
  <combo-box id="radio.mode" items='Stereo Mono "Auto (best)"' selected-index="0"/>
  <domain-up-down id="radio.notes" items="'It\'s on' 'Tab\there' 'Omega \u{3A9}'"/>
  <label id="radio.hint" classes="hint muted" text="Two lines:&#10;the second one"/>
</flex-panel>
```

The bands are `AM`, `FM`, `Wide FM` and `Short wave`; the notes `It's on`,
`Tab` and a tab and `here`, and `Omega Ω`.

### Fields of a `BindingSource`

**`fields.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- Fields of the current record of the owner's BindingSource `people`. -->
<grid-panel xmlns="urn:gui-forms:form:1" id="person"
    style="grid-template-columns: auto 1fr; gap: related">
  <pair>
    <label id="person.name.caption" text="&amp;Name"/>
    <text-box id="person.name">
      <bind property="text" to="people" field="name" update="on-change"/>
    </text-box>
  </pair>
  <pair>
    <label id="person.age.caption" text="&amp;Age"/>
    <numeric-up-down id="person.age" minimum="0" maximum="150">
      <bind property="value" to="people" field="age"/>
    </numeric-up-down>
  </pair>
  <pair>
    <label id="person.active.caption" text="Active"/>
    <check-box id="person.active">
      <bind property="checked" to="people" field="active" mode="one-way"/>
    </check-box>
  </pair>
  <label id="person.summary">
    <bind property="text" to="people" field="summary"/>
  </label>
</grid-panel>
```

### Scalar Values

**`values.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- Scalar Values of the owner: Value<bool>, Value<int>, Value<double>. -->
<flex-panel xmlns="urn:gui-forms:form:1" id="player" style="flex-direction: column; row-gap: related">
  <check-box id="player.loop" text="Loop">
    <bind property="checked" to="loop"/>
  </check-box>
  <combo-box id="player.speed" items="0.5x 1x 2x">
    <bind property="selected-index" to="speed_index"/>
  </combo-box>
  <track-bar id="player.volume" minimum="0" maximum="100">
    <bind property="value" to="volume"/>
  </track-bar>
  <progress-bar id="player.position">
    <bind property="value" to="position" mode="one-way"/>
  </progress-bar>
  <label id="player.status">
    <bind property="enabled" to="loop"/>
  </label>
</flex-panel>
```

### Command bindings

**`commands.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<flex-panel xmlns="urn:gui-forms:form:1" id="edit.bar" style="column-gap: related; align-items: center">
  <button id="edit.undo" text="Undo">
    <bind property="command" to="undo"/>
  </button>
  <button id="edit.redo" text="Redo">
    <bind property="command" to="redo"/>
  </button>
  <check-box id="edit.wrap" text="Wrap lines">
    <bind property="command" to="toggle_wrap"/>
  </check-box>
  <link-label id="edit.help" text="Help">
    <bind property="command" to="show_help"/>
  </link-label>
</flex-panel>
```

### A wrapping flex row with item styles

**`wrap.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<flex-panel xmlns="urn:gui-forms:form:1" id="tags"
    style="flex-wrap: wrap; gap: related; align-items: center">
  <label id="tags.caption" text="Tags" item-style="flex: none"/>
  <button id="tags.red" text="Red" item-style="min-width: 90px"/>
  <button id="tags.green" text="Green" item-style="min-width: 90px"/>
  <text-box id="tags.new" item-style="flex: 1 1 12rem; min-width: 8rem"/>
  <button id="tags.add" text="Add" item-style="margin-left: auto"/>
</flex-panel>
```

### Block flow with inline items

**`block.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<block-panel xmlns="urn:gui-forms:form:1" id="account" padding="group" style="text-align: center">
  <label id="account.lead" text="Signed in as"
      item-style="display: inline-block; vertical-align: middle"/>
  <link-label id="account.user" text="pat"
      item-style="display: inline-block; vertical-align: middle"/>
  <button id="account.out" text="Sign out" item-style="width: 120px; margin: 0 auto"/>
</block-panel>
```

### A composite control in a form

The composite is {src}`demo/composites/card-with-action.control`, compiled
first with `--control`; the form names it by the document's `name` and
fills its slot with its children.

```text
gui_forms_form_compiler card-with-action.control --control --class CardWithAction \
    --namespace my_app --output card_with_action_control.hpp
gui_forms_form_compiler composite.form --class Doc --output composite_form.hpp \
    --composite "card-with-action.control,my_app::CardWithAction,card_with_action_control.hpp"
```

**`composite.form`**

```xml
<?xml version="1.0" encoding="UTF-8"?>
<flex-panel xmlns="urn:gui-forms:form:1" id="storage" style="flex-direction: column; row-gap: group">
  <card-with-action id="storage.card" title="Storage" action-text="Manage">
    <bind property="action-command" to="manage"/>
    <label id="storage.used" text="12 GB of 64 GB used"/>
  </card-with-action>
</flex-panel>
```

A composite's properties are those its document declares, set or bound as
its document admits: `card-with-action` declares `title` and `action-text`
`bindable="one-way"`, and its `action-command`, a `kind="command"` property,
binds to a `gui_forms::Command` (the generated code calls
`bind_command("action_command", &owner.manage)`). A property declared
without `bindable` is E817 in a `bind`.
