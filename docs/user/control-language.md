(control-language)=
# GUI.Forms control language reference

A `.control` document defines a control type in XML instead of a C++ class.
The type has its own properties, events, commands, states, parts, part
geometry, pointer and keyboard rules, child controls, focus behavior,
accessibility node and look. The form compiler checks the document, compiles
it and generates a C++ class over `gui_forms::CompositeControl` that embeds
it. A form names the type like any stock control.

This page is the exact catalog of the language: every element, attribute,
value spelling, expression form and diagnostic. The rules are taken from
{src}`src/core/control_language/control_model/control_model.cpp` (the
checker), {src}`src/core/control_language/control_expression/control_expression.cpp`
(the expression parser),
{src}`src/core/control_language/composite_definition/composite_definition.cpp`
(the compiler), {src}`src/core/control_language/control_generator/control_generator.cpp`
(the generated class), {src}`src/core/control_language/control_lock/control_lock.cpp`
(the lock file) and
{src}`include/gui_forms/composites/composite_control/composite_control.hpp`
(the run time). For a stock control written in C++, see
[Custom controls](custom-controls.md).

Every complete document on this page compiles with no diagnostics under
`gui_forms_form_compiler <file> --control --class X --output x.hpp`, and every
refused document prints the line shown beside it.

## Spellings that differ

Read these first. They are the places where a guess from a neighboring
language is wrong.

| What | Written | Not |
|---|---|---|
| The language's own flags: `localizable`, `presentational`, `settles`, `tab-stop`, `animatable` | `yes` or `no` | `true`, `false` (E922) |
| A property's `default` of kind `boolean`, a `style-property`'s `initial` of kind `boolean` | `true` or `false` | `yes`, `no` (E922) |
| `<property kind="...">` for a color | `color` | `colour` (E905) |
| `<style-property kind="...">` for a color | `colour` | `color` (E905) |
| A color `default` of a `<property>` | `#` and 3, 4, 6 or 8 hex digits | |
| A color `initial` of a `<style-property>` | `#rrggbb` or `#rrggbbaa` | 3 or 4 digits (E922) |
| Element, attribute and vocabulary names | kebab case: `read-only`, `toggle-switch`, `arrow-up` | snake case as [the control schema](../controls/generated/schema.md) prints them |
| A child's ID | `id="@name"` | `id="name"` (E921) |
| Comparisons in expressions | functions: `less(a, b)`, `equal(a, b)` | `<`, `==`, `&&`, `!` (E924) |
| Subtraction | `calc(a - b)`, with spaces | `a-b`, which is one word (E918) |
| Function arguments | separated by commas: `inset(region, 2, 6)` | `inset(region, 2 6)` (E924) |

## What a `.control` is and how it is built

A document is XML in the bounded subset form documents use (at most 1 MiB, nesting
at most 64 deep; see [Forms](forms.md)). Its root is `<control>` in the namespace
`urn:gui-forms:control:1`. Its `<children>` hold elements of the form
vocabulary (`urn:gui-forms:form:1`), written unprefixed.

![Form, control and theme documents: what the build checks and what is checked when the control is made.](diagrams/language-pipeline.svg)

### Building one

```cmake
gui_forms_add_control(my_app controls/mute-switch.control CLASS MuteSwitch NAMESPACE my_app)
```

`gui_forms_add_control` runs the form compiler in control mode at build time
({src}`cmake/GUIFormsForms.cmake`). Its arguments:

| Argument | Meaning |
|---|---|
| `<target>` | the target whose sources include the header |
| `<document>` | the `.control` file, relative to the current source directory |
| `CLASS` | the class name (required) |
| `NAMESPACE` | the class's namespace, `::`-separated; the global namespace when omitted |
| `OUTPUT` | the header's path; default `<binary dir>/gui_forms_controls/<stem>_control.hpp`, a `-` in the stem written `_` |
| `TYPES` | application types the children may name: `<name>,<C++ class>,<registry base type>,<header>` |
| `COMPOSITES` | composite controls the children may name: `<document>,<C++ class>,<header>` |
| `USED_BY` | the sources that include the header, so a changed document rebuilds only those |
| `COMPILER` | the form compiler target; default `GUIForms::form_compiler` |

The command line it runs:

```text
gui_forms_form_compiler <document.control> --control --class <Name> --output <header>
                        [--namespace <a::b>] [--type <description>]...
                        [--composite <description>]... [--check]
```

The compiler reads and checks the document (E900 to E925, with E923 only from the lock check, and W950), compiles it
(E999 for forms the run time does not run, and the theme language's codes for
the `<look>`), and writes the header only when its bytes change. With `--check`
it writes nothing and fails when the header differs from what it would write.
Diagnostics go to standard error, one per line:

```text
<file>:<line>:<column>: error: E918 control_reference_unknown: <rule> <attribute>: <detail>
```

`<rule>` is the declaration's name, `<attribute>` the attribute concerned.
Exit status: 0 done, 1 refused or stale, 2 usage or I/O. A warning alone
(W950, or a theme warning in the look) does not refuse.

### Using one in a form

A form names a composite by its document's `name`, once the form is compiled
with `--composite` (CMake: `gui_forms_add_form(... COMPOSITES "<document>,<C++ class>,<header>")`):

```xml
<?xml version="1.0" encoding="UTF-8"?>
<form xmlns="urn:gui-forms:form:1" id="mixer" text="Mixer" client-size="360 160">
  <flex-panel id="mixer.column" padding="12"
              style="flex-direction: column; row-gap: 8px">
    <search-bar id="mixer.search" query="drums"/>
    <spin-counter id="mixer.channel" caption="Channel" minimum="1" maximum="16" value="1"/>
    <level-meter id="mixer.level" value="42"/>
    <mute-switch id="mixer.mute" text="Mute channel" muted="false"/>
  </flex-panel>
</form>
```

```text
gui_forms_form_compiler mixer.form --class X --output mixer.hpp --namespace app \
    --composite "spin-counter.control,app::SpinCounter,spin_counter_control.hpp" \
    --composite "mute-switch.control,app::MuteSwitch,mute_switch_control.hpp" \
    --composite "level-meter.control,app::LevelMeter,level_meter_control.hpp" \
    --composite "search-bar.control,app::SearchBar,search_bar_control.hpp"
```

The four composites are the complete documents under
[Complete documents](#complete-documents).

- The composite's declared properties are its attributes, in kebab case. The
  form sets them in document order, so write a range's bounds (`minimum`,
  `maximum`) ahead of the value they hold.
- A `<bind>` reaches only a property declared `bindable="one-way"` or
  `"two-way"`; any other is E817 (`the property is not bindable`).
- The element's children go into the composite's `<slot>`. A composite without
  a slot refuses children:

  ```text
  slotless.form:4:5: error: E809 form_children_not_admitted: panel.note: mute_switch
  ```

- The composite's own children stay private: a form cannot name or reach them.
- A program receives the composite's declared events through
  `CompositeControl::raised()`, as a `CompositeEvent` (the event's name and its
  payload).

The `--composite` descriptions are read in order. A composite's children may
name the application types and the composites listed ahead of it.

## Notation

Value grammars on this page are EBNF: `a b` is a sequence, `a | b` a choice,
`[ a ]` optional, `{ a }` zero or more, `"x"` a literal word. `NUMBER`, in an
attribute that is not an expression, is an optional `-`, digits, and an
optional `.` with at least one digit after it: `8`, `-3`, `0.5`, `.5`. `5.`,
`+5` and `1e3` are refused. `NAME` is a kebab-case name: a lowercase letter, then
lowercase letters, digits and single inner hyphens, not ending in a hyphen.

## The root element

```xml
<control xmlns="urn:gui-forms:control:1" name="mute-switch" version="1.0"
         base="user-control" family="choice">
  ...
</control>
```

| Attribute | Required | Default | Accepted | Refused |
|---|---|---|---|---|
| `xmlns` | yes | | exactly `urn:gui-forms:control:1` | E900; a prefixed `xmlns:x` is E900 |
| `name` | yes | | `NAME`, not the name of a registered type (`button`) | E901; missing E904 |
| `version` | yes | | `<major>.<minor>`, each 1 to 6 digits | E901; missing E904 |
| `base` | no | `user-control` | `user-control`, `scrollable-control` | E905 |
| `family` | no | `panel` | a recipe family, kebab case (`accent-button`) | E905 |

Any other attribute is E903. The type registers under its name in snake case
(`mute_switch`). The theme addresses it by its kebab name (`mute-switch`).

The root holds these elements, in any order, each at the top level:

| Element | How many | Section |
|---|---|---|
| `property` | any | [property](#property) |
| `event` | any | [event](#event) |
| `command` | any | [command](#command) |
| `publish` | any | [publish and state](#publish-and-state) |
| `state` | at most 16 | [publish and state](#publish-and-state) |
| `part` | at most 30 | [part](#part) |
| `style-property` | at most 32 | [style-property](#style-property) |
| `children` | at most one | [children](#children) |
| `focus` | at most one | [focus](#focus) |
| `key` | any | [key and on](#key-and-on) |
| `on` | any | [key and on](#key-and-on) |
| `semantics` | at most one | [semantics](#semantics) |
| `look` | at most one | [look](#look) |

Any other element is E902, a second `children`, `focus`, `semantics` or `look`
too. An element named `style` is E917 at the top level, inside `property` or
`part`, inside a `key` or `on` rule, and anywhere in `<children>`; elsewhere it
is E902, and inside `<look>` it is E900. Only `<look>` and
`<description>` hold text; text in any other element is E900. An `xmlns`
attribute on any element but the root is E900.

### Names

Declared names live in six separate namespaces: properties, events, commands,
states (published and custom), parts, and children's local IDs. A name written
twice in one namespace is E906. A property may share a name with an event. Two
more rules:

- a part may not be named `region` or `focus`, the parts every control has (E906);
- a property may not take the name of a property of the base type (E906).

## property

```xml
<property name="value" kind="number" default="0" range="minimum maximum" bindable="two-way"
          changed="value-changed" affects="paint semantics">
  <description>The count, held between minimum and maximum.</description>
</property>
```

| Attribute | Required | Default | Accepted | Refused |
|---|---|---|---|---|
| `name` | yes | | `NAME` | E922; missing E904 |
| `kind` | yes, unless `alias` | | a kind word ([table](#property-kinds)) | E905; with `alias` E903; missing E904 |
| `default` | no | the kind's | a value of the kind ([table](#property-kinds)) | E922 |
| `range` | no | | two bounds, each a `NUMBER` or the name of a property this document declares | not two: E922; a bound naming nothing: E918; a cycle: E919 |
| `bindable` | no | `no` | `no`, `one-way`, `two-way` | E905 |
| `category` | no | `Behavior` | any text; the property grid's category | |
| `changed` | no | | the name of a declared `<event>`, raised when the value changes | E918 |
| `affects` | no | | words from `measure`, `arrange`, `layout`, `paint`, `hit-test`, `semantics`, space-separated | E905 |
| `localizable` | no | `no` | `yes`, `no` | E922 |
| `presentational` | no | `no` | `yes`, `no` | E922; with `bindable` other than `no`, or with `changed`: E922 |
| `alias` | no | | `@child.property`, a property of a child | E918; a plain property name: E919 for a cycle, else E999 |

The compiled definition does not keep `localizable`: it is checked and has no
run-time effect on the composite. A presentational property is a paint-only value: it raises no event, takes no
binding, and a drag's `preview` may write it. An alias exposes a child's
property as the composite's own and takes that property's kind.

Children of `<property>`:

| Element | Attributes | Notes |
|---|---|---|
| `description` | none | text: the property's description |
| `choice` | `name` (required, `NAME`) | an enumeration's choices, in order; required for `kind="enumeration"` (E922 without), refused on any other kind (E902); a repeated choice is E906 |

Any other child element is E902.

### Property kinds

| `kind` | `default` written as | Default | Event payload C++ type | Generated accessors |
|---|---|---|---|---|
| `boolean` | `true` or `false` | `false` | `bool` | `read_<name>()` / `write_<name>(bool)` |
| `number` | one `NUMBER` | `0` | `double` | `double` |
| `signed-integer` | a whole number from −2^63 to 2^63−1; `1.0` is admitted | `0` | `std::int64_t` | none |
| `unsigned-integer` | a whole number from 0 to 2^64−1 | `0` | `std::uint64_t` | none |
| `text` | any text | empty | `std::string` | `std::string` |
| `enumeration` | one of its `<choice>` names | the first choice | `PropertyEnumValue` | none |
| `color` | `#` and 3, 4, 6 or 8 hex digits | | `Color` | none |
| `font` | no default (E922) | | `FontSpec` | none |
| `image` | no default (E922) | | `ImageId` | none |
| `size` | two `NUMBER`s: width height | | `Size` | none |
| `point` | two `NUMBER`s: x y | | `Point` | none |
| `rectangle` | four `NUMBER`s: x y width height | | `Rect` | none |
| `insets` | one, two or four `NUMBER`s | | `Insets` | none |
| `command` | no default (E922) | | `std::string` | none |

Numbers in a default are separated by spaces; a comma is E922
(`'1,2' is not a default of kind point`). A property of a kind without
generated accessors is reached by name through `property_value` and
`set_property_value`.

`color` and `font` properties belong to the theme. Only three color
properties may be declared, each with `kind="color"`: `authored-background`,
`authored-foreground` and `content-color`. Any other `color` property, and every
`font` property, is E916.

A `command` property holds a command a form binds (`<bind property="search-command" to="..."/>`); the `invoke` action runs it.

## event

```xml
<event name="value-changed" payload="number"/>
```

| Attribute | Required | Accepted | Refused |
|---|---|---|---|
| `name` | yes | `NAME` | E922; missing E904 |
| `payload` | no | a property kind word | E905 |

An event holds no element (E902). A property's `changed` event carries the
property's value when the event declares a `payload`. A `raise` action or call
raises its event with no payload.

## command

```xml
<command name="step-up" enabled="less(value, maximum)" run="step(value, step)"
         semantic-action="increment"/>
```

| Attribute | Required | Accepted | Refused |
|---|---|---|---|
| `name` | yes | `NAME` | E922; missing E904 |
| `enabled` | no | a condition expression; the command runs only while it holds | E918, E924, E925 |
| `run` | no | action calls ([Functions](#functions), action calls), run in order | E918, E924, E925 |
| `semantic-action` | no | a semantic action, kebab case (`set-value`) | E905 |

Something must run every command: a part's `activates`, a `run` action in a
`key` or `on` rule, its own `semantic-action`, or a call in `<semantics actions>`.
A command nothing runs is E912.

## publish and state

```xml
<publish state="checked" when="property(muted)"/>
<state name="silent" when="property(muted) or not(greater(level, 0))"/>
```

`<publish>` sets a standard state of the control (from the [state
list](../controls/generated/schema.md#vocabulary), kebab case) while its
condition holds. `<state>` declares a custom state, addressed in the look as
`:state(silent)`.

| Element | Attribute | Required | Accepted | Refused |
|---|---|---|---|---|
| `publish` | `state` | yes | a standard state, kebab case (`read-only`) | E905 |
| `publish` | `when` | yes | a condition | E918, E924, E925 |
| `state` | `name` | yes | `NAME`, not a standard state's name | E922; a standard name E908 |
| `state` | `when` | yes | a condition | E918, E924, E925 |

Neither holds an element (E902). More than 16 custom states is E907. A custom
state that the `<look>` never names as `:state(<name>)` is W950. A state whose
condition reads itself through `state()` is E919.

## part

A part is a named rectangle of the control's anatomy, drawn by the theme and
optionally taking the pointer. A `box` may name any part, and the boxes are
evaluated in document order, so a box reads the parts declared ahead of it.
Of two overlapping parts, the one declared later takes the pointer.

```xml
<part name="up" role="actuator" composed-from="button" states="hot pressed" shape="cap-end"
      box="split(buttons, block, 0.5) first" press="repeat" activates="step-up"
      disabled-when="not(command-enabled(step-up))"/>
```

| Attribute | Required | Default | Accepted | Refused |
|---|---|---|---|---|
| `name` | yes | | `NAME`, not `region` or `focus` | E922; repeated E906 |
| `role` | yes | | a part role, kebab case (`tick-label`) | E905 |
| `composed-from` | no | | a recipe family (`button`): the part draws as that family | E905 |
| `states` | no | | standard states the part shows on its own, space-separated (`hot pressed`) | E905 |
| `shape` | no | unspecified | `rounded-rectangle`, `pill`, `circle`, `cap-start`, `cap-end` | E905 |
| `corner-radius` | no | | one or four `NUMBER`s, none negative | E922 |
| `box` | no | the client rectangle | a geometry expression ([Functions](#functions)) | E909, E910, E918, E924, E925 |
| `present` | no | always | a condition; an absent part has no box and takes no pointer | E918, E924, E925 |
| `hit` | no | `shape` when `press` is written, else `none` | `shape`, `box`, `none`, `expand(<NUMBER>)` (not negative) | E905; a bad `expand` E922 |
| `press` | no | | `click`, `down`, `repeat`, `drag`, or `click drag` | E905; other combinations E922 |
| `activates` | no | | a declared command | E918 |
| `disabled-when` | no | | a condition; the part shows `disabled` while it holds | E918, E924, E925 |
| `mark` | no | | a mark, kebab case (`arrow-up`) | E905 |
| `paint` | no | `theme` | `theme`, or `hook`: the typed class draws it (`CompositeControl::paint_hook`) | E905; `hook` on a `region` or `focus` role E922 |

`press` decides when `activates` runs: `click` on release over the same part,
`down` on the press, `repeat` on the press and then repeatedly while held.
`drag` hands the press to the part's `<drag>`; `click drag` also activates on a
release under the drag threshold.

A part that takes the pointer (`press` written, or `hit` other than `none`) and
neither activates a command nor drags is E911. A part holds at most one
`<drag>` and no other element (E902).

## drag

```xml
<part name="thumb" role="thumb" shape="circle" press="click drag" activates="toggle"
      box="inset(track, 3) square align-inline(choose(checked, end, start))">
  <drag kind="value" mode="commit" axis="inline" range="start-of(track) end-of(track)"
        maps-to="checked" settles="yes" keyboard="none"
        preview="set(drag-position, frame-value)"/>
</part>
```

| Attribute | Required | Default | Accepted | Refused |
|---|---|---|---|---|
| `kind` | yes | | `value`; `placement` and `reorder` are checked and then refused (E999) | E905 |
| `mode` | yes | | `live` (writes `maps-to` on every frame), `commit` (writes it once when the drag ends) | E905 |
| `axis` | no | `inline` | `inline`, `block`; for `placement` also `free`, `dominant` | `left`, `right` E910; others E905 |
| `range` | no | | a geometry expression giving the drag's two ends | E909, E910, E918 |
| `maps-to` | yes | | a declared property of a kind the drag sets | E918; wrong kind E913 |
| `grid` | no | | one `NUMBER`: the step | E922 |
| `targets`, `slots` | no | | parts or `@child` IDs, space-separated | E918 |
| `threshold` | no | `4` | a `NUMBER`, not negative | E922 |
| `settles` | no | `no` | `yes`, `no` | E922 |
| `keyboard` | no | none | a key gesture ([key and on](#key-and-on)) that begins the keyboard path, or `none` | E905 |
| `preview` | no | | action calls run on each frame of a `commit` drag | in `live` mode E913; writing a property that is not presentational E913 |

`maps-to` kinds: a `value` drag sets `number`, `boolean`, `signed-integer` or
`unsigned-integer`; `placement` sets `point`; `reorder` sets an integer.

A drag's result must be reachable from the keyboard. With no `keyboard`
gesture, some `key` rule must write `maps-to` (a `set`, `toggle` or `step`
action, or a `run` of a command whose `run` writes it), or a `<semantics
actions>` call must name it or such a command. Otherwise E913.

A part that presses `drag` without a `<drag>` is E913, and so is a `<drag>` in a
part that does not press `drag`. The compiled drag keeps `mode`, `axis`,
`range`, `maps-to`, `threshold`, `settles`, `keyboard` and `preview`; `grid`,
`targets` and `slots` are checked and have no run-time effect.

## style-property

A style property is a typed CSS custom property the type registers, which a
theme or the `<look>` defines and the theme engine checks against its kind
([Custom controls](custom-controls.md#style-properties-of-your-own)).

```xml
<style-property name="--fill-tint" part="fill" kind="colour" initial="#2f69be" animatable="yes"/>
```

| Attribute | Required | Default | Accepted | Refused |
|---|---|---|---|---|
| `name` | yes | | `--` followed by `NAME` | E922; missing E904 |
| `kind` | yes | | `number`, `length`, `angle`, `integer`, `colour`, `choice`, `boolean` | E905; missing E904 |
| `part` | no | the control itself | a declared part | E918 |
| `minimum`, `maximum`, `initial` | for `number`, `length`, `angle`, `integer` | | `NUMBER`s; minimum below maximum, initial inside; whole numbers for `integer` | missing E904, only the first missing of the three reported; not a number E922 |
| `initial` | for `colour` | | `#rrggbb` or `#rrggbbaa` | E922 |
| `choices`, `initial` | for `choice` | | at least one keyword, each `NAME`, none repeated, separated by spaces; `initial` one of them | E922 |
| `initial` | for `boolean` | | `true`, `false` | E922 |
| `use` | no | `paint` | `paint`, `arrangement` | E905 |
| `animatable` | no | `no` | `yes`, `no`; only for `number`, `length`, `angle`, `colour` | E922 |

The anatomy's own checks report as E922 with the defect's name as detail
(`style_property_range_invalid`, for one). One name twice for the same part is
E906; more than 32 is E907.

## children

`<children>` holds form elements: the stock controls, the application types of
`--type` and the composites of `--composite`, written as a form writes them
([Forms](forms.md)).

```xml
<children>
  <flex-panel id="@row" dock="fill" padding="2 4"
              style="flex-direction: row; align-items: center; column-gap: 4px">
    <text-box id="@field" item-style="flex: 1 1 auto">
      <bind property="text" to="self.query"/>
    </text-box>
    <button id="@go" text="Search"/>
    <button id="@clear" text="Clear" visible="self.has-query"/>
  </flex-panel>
</children>
```

The rules that differ from a form:

- **IDs.** Every child takes `id="@<NAME>"`, a local ID (E921 otherwise).
  Expressions name it `@field`; `@field.text` reads its property.
- **Attributes.** An attribute is a property of the child's type or one its
  parent provides (`dock` inside a dock panel), in kebab case. An unknown or
  read-only property is E921. A color or font property that is not a content
  value is E916: the theme styles children through `classes`.
- **`self.`** An attribute whose value holds `self.` is an expression over the
  composite, kept up to date: `visible="self.has-query"`. `self.<property>`
  is written only in a child's attribute (E918 elsewhere) and names a property
  of the composite or its base.
- **`bind`.** Written directly inside the child it binds (E921 elsewhere), it
  holds nothing.

  | Attribute | Required | Accepted | Refused |
  |---|---|---|---|
  | `property` | yes | a writable property of the child, kebab case | E921; read-only E817 |
  | `to` | yes | `self.<property>`, a property this document declares | not `self.`: E817; naming nothing: E918; naming a base property: E999 |
  | `mode` | no | `one-way`, `two-way` (default: the child property's direction) | E818; `two-way` on a property the user does not edit E818 |
  | `update` | no | `on-change`, `on-validate` | E818 |
  | `converter` | no | none admitted | E999 |

  A property is written once on a child, as an attribute or a bind (E921).
- **`slot`.** At most one `<slot id="@name" .../>`, directly inside
  `<children>` (E921). It is a `user-control` container whatever the `base`,
  and a form's children of the composite go into it. Its attributes are checked
  against the base type's properties.
- **`span`.** Written directly inside a type that holds spans (E921 otherwise),
  as in a form.
- A child inside a type that holds no children is E921; an element naming no
  type is E921.

The compiler writes the children as a form document and loads it through the
form checker, so its form diagnostics (E8xx) apply as in any form. The
children's stable IDs are the instance's own ID followed by the local ID.

## focus

```xml
<focus target="self" visible-cue="part(edge)" mnemonic="property(caption)"/>
```

| Attribute | Required | Default | Accepted | Refused |
|---|---|---|---|---|
| `target` | yes | | `self`, `child(@name)`, `none` | E905; a child that does not exist E918 |
| `tab-stop` | no | `yes` for `self`, else `no` | `yes`, `no` | E922 |
| `visible-cue` | no | | `part(<name>)`: the part that shows the focus | not `part(...)`: E922; an undeclared part: E918 |
| `roving` | no | `none` | `arrows`, `none` | E905 |
| `activation` | no | | `standard`, `one-click`, `two-click` | E905 |
| `mnemonic` | no | | `property(<name>)`, a declared text property or a property of the base | not `property(...)`: E922; anything else: E918 |

`<focus>` holds no element (E902). The run time reads `target` and
`visible-cue`. `tab-stop`, `roving`, `activation` and `mnemonic` are checked
and have no run-time effect: a `self` target always takes focus, and the
mnemonic is not compiled into the definition.

## semantics

The composite's accessibility node. Without `from`, the composite publishes a
node of its own:

```xml
<semantics role="numeric-field" name="property(accessible-name) or property(caption)"
           value="property(value)" range="minimum maximum step"
           actions="increment(step-up) decrement(step-down) set-value(value)"/>
```

| Attribute | Required | Accepted | Refused |
|---|---|---|---|
| `role` | yes, unless `from` | a semantic role, kebab case (`toggle-switch`) | E905; missing E904 |
| `name` | no | an expression giving the name; `a or b` gives the first of its two operands whose text is not empty | E918, E924 |
| `value` | no | an expression giving the value | E918, E924 |
| `range` | no | two or three words, each a property or a `NUMBER`: minimum maximum [step] | E918; other counts E922 |
| `states` | no | calls `<semantic-state>(<condition>)`, space-separated: `checked(property(muted))` | an unknown state E905 |
| `actions` | no | calls `<semantic-action>(<command or property>)`, space-separated | an unknown action E905 |
| `children` | no | `hidden` (default), `exposed` | E905 |
| `from` | no | `child(@name)`: the child's own node is the composite's node | E905; naming no child E918 |

Semantic state words: `enabled`, `visible`, `focusable`, `focused`, `selected`,
`checked`, `mixed`, `read-only`, `expanded`, `busy`, `protected-content`,
`invalid`, `checkable`, `multiselectable`. The schema's `required` is not
among them (E905).

With `from`, the element takes no other attribute (each is E922), and
`<focus target="child(@name)">` must name the same child (E922):

```xml
<focus target="child(@field)" visible-cue="part(focus)"/>
<semantics from="child(@field)"/>
```

### What an active or focusable composite must declare

A composite is active when a part takes the pointer (`press`, or `hit` other
than `none`), and focusable when `<focus target>` is not `none`. Unless its
semantics come `from` a child, such a composite declares:

- `<semantics>` with a `role` other than `generic` and a `name` (E914, reported
  at the root);
- for a focusable one, `<focus visible-cue>` (E914, reported at `<focus>`).

The other cross-checks: E911 (an active part with nothing to do), E912 (a
command nothing runs), E913 (a drag the keyboard cannot reach) and E915 (a key
the composite may not claim).

## key and on

A `<key>` rule runs its actions on a key gesture the composite receives;
an `<on>` rule runs them on a trigger. Both hold action elements, run in
document order.

```xml
<key gesture="enter" claims="dialog-key" when="property(has-query)"><run command="search"/></key>
<on trigger="text-changed(@field)">
  <set property="has-query" to="not(equal(@field.text, ''))"/>
</on>
```

| Element | Attribute | Required | Default | Accepted | Refused |
|---|---|---|---|---|---|
| `key` | `gesture` | yes | | a key gesture | E905 |
| `key` | `phase` | no | `key-up` for `space` and `enter`, else `key-down` | `key-down`, `key-up` | E905 |
| `key` | `claims` | no | | `dialog-key`: the rule takes Enter or Escape from the dialog | E905 |
| `key`, `on` | `when` | no | | a condition; the rule runs only while it holds | E918, E924 |
| `on` | `trigger` | yes | | `<trigger>(<target>)` | E924 (not one call of one argument), E905, E918 |

```text
gesture  = { modifier "+" } key
modifier = "ctrl" | "shift" | "alt" | "meta"
key      = "a" … "z" | "0" … "9" | "f1" … "f24"
         | "space" | "enter" | "escape" | "tab" | "backspace" | "delete" | "insert"
         | "home" | "end" | "page-up" | "page-down"
         | "arrow-up" | "arrow-down" | "arrow-left" | "arrow-right" | "plus" | "minus"
```

A gesture on `tab` is E915: Tab moves focus. A gesture on `enter` or `escape`
without `claims="dialog-key"` is E915.

Triggers:

| Trigger | Target | Fires |
|---|---|---|
| `click`, `mouse-down`, `mouse-up`, `mouse-wheel` | `self` | on the pointer event |
| `activated` | `@child` | a button's `clicked` (pointer, keyboard, mnemonic, semantic press); another control's `click` |
| `focus-gained`, `focus-lost` | `self` | on the focus change |
| `changed` | a property | when the property's value changes |
| `<interaction>-changed` | `@child` | when the child's property changes, by the child type's interaction name in kebab case (`text-changed`) |

The checker admits `self` or a `@child` as the target of every trigger but
`changed`. A pointer or focus rule that names a `@child` compiles and never
fires, and `activated(self)` compiles and never fires.

Another interaction of a child's type (`committed(@field)`) passes the check and
is refused by the compiler (E999). Any other trigger word is E905; a target that
is not `self` or a child (or, for `changed`, not a property) is E918.

### Action elements

Each action element takes exactly the attributes below, all required (E904
missing, E903 others), and holds nothing (E902).

| Element | Attributes | Does | Refused |
|---|---|---|---|
| `set` | `property`, `to` | writes the property; `to` is an expression | the property names nothing: E918; a base property: E999 |
| `toggle` | `property` | flips a boolean property | as `set` |
| `step` | `property`, `by` | adds `by`, an expression, to a number property | as `set` |
| `run` | `command` | runs a declared command if enabled | E918 |
| `raise` | `event` | raises a declared event, with no payload | E918 |
| `focus` | `target` | moves focus to `self` or `@child` | E918 |
| `invoke` | `property` | executes the command a `command` property holds | not a `command` property: E918 |
| `open`, `close` | `target` | checked like `focus`, then refused | E999 |

Any other element inside a rule is E902.

Rule firings nest at most 8 deep (`maximum_composite_rule_depth`); a deeper
firing is refused and counted, never run.

## look

`<look>` holds a theme sheet for this type, in the [theme
language](theme-language.md). It is text: write `<` as `&lt;` (an element in it
is E900); `>` may be written as `&gt;`.

```xml
<look>
  level-meter { --segment-count: 12; --bar-thickness: 6px; }
  level-meter::part(fill) { --fill-tint: #2f69be; transition: --fill-tint 200ms ease-out; }
  level-meter::part(fill):state(hot-zone) { --fill-tint: #c8402a; }
  level-meter::part(track) { --cap: flat; }
</look>
```

- Each selector's first compound names this type, or no type
  (`::part(fill)` alone). A selector beginning with another type is E920.
  Inside, a selector may reach the composite's children by their stock types:
  `card-with-action > flex-panel`.
- The look is compiled against the stock anatomies and the composite's own: its
  parts, its published and custom states and its style properties. Its
  diagnostics carry the file `<document> <look>` and positions counted from the
  look's text, which begins at the character following `<look>`:

  ```text
  x-look-w.control <look>:1:9: warning: W101 unknown_property: probe colr: colr
  x-look-e.control <look>:1:9: error: E999 not_yet_built: probe mask: mask
  ```

- A look that reads a custom property it does not define, or names an unknown
  keyword (an application color role), compiles with each theme instead, and
  its findings come from that theme's compilation. Any other error refuses the
  document.
- The look layers over the theme in effect, rule by rule, at each sheet level.
  Slot content takes no look; a nested composite keeps its own.

## Expressions

Conditions, geometry, actions and child attributes are expressions. One
attribute holds a sequence of terms separated by spaces. In a condition every
term must hold; in a value (a `set`'s `to`, a `step`'s `by`, a semantics
`value`) only the first term is read; in a `box` the terms apply left to
right; in an action list each term is one call.

Every expression attribute may give E905, E909, E910, E924 or E925 besides
the codes its table lists.

```text
sequence    = { expression }
expression  = conjunction { "or" conjunction }
conjunction = sum { "and" sum }
sum         = product { ( "+" | "-" ) product }
product     = unary { ( "*" | "/" ) unary }
unary       = "not" unary | "-" unary | primary
primary     = number | string | word [ "(" arguments ")" ]
            | "@" word [ "." word ] | "self" "." word
            | "(" expression ")"
arguments   = [ expression { "," expression } ]
number      = digits [ "." digits ] { lowercase-letter }
word        = NAME
```

- A word is kebab case, so `-` between two words or a word and a digit joins
  them: `step-1` is one word. Write the operator with spaces: `calc(step - 1)`.
- A call's `(` follows its name with no space; `not(x)` and `not x` mean the same.
- A string is quoted with `'` or `"` (inside an attribute, `'` or `&quot;`),
  with the escapes of form strings: `\n`, `\r`, `\t`, `\"`, `\'`, `\\`, `\u{H}`.
  Another escape is E924.
- A number may carry lowercase letters (`8px`, `90ms`). They are not checked
  and are dropped when the number is read: every number is in logical pixels or
  plain. Write none. A number cannot begin with `.` (E924).
- Space is a term separator, so `inset(region, 2 6)` is E924: arguments take
  commas.

### Operators

| Operator | Meaning | Operands | Precedence |
|---|---|---|---|
| `not`, prefix `-` | logical not, negation | one | highest |
| `*`, `/` | multiply, divide (division by zero gives 0) | numbers | |
| `+`, `-` | add, subtract | numbers | |
| `and` | true when both are true; the right is read only when the left is | any | |
| `or` | true when either is true; the right is read only when the left is false | any | lowest |

There is no `==`, `!=`, `<`, `>`, `&&`, `||` or `!` (E924). A value is true
when it is a true boolean, a number other than 0, or a non-empty text.

### Budget

One attribute's expressions compile to at most 64 nodes (one per operand and
operator) and nest at most 16 deep. More is E925.

### Words

A bare word names one of these, or is E918:

- a property of the composite or its base (its value);
- a part, a command, an event, a standard or custom state;
- a function name;
- a keyword: `start`, `end`, `center`, `inline`, `block`, `first`, `second`,
  `square`, `self`, `true`, `false`, `yes`, `no`, `none`, and the firing values
  `frame-value` (a drag's value on this frame), `frame-fraction` and
  `wheel-notches` (a wheel event's notches).

Two kinds of word are refused in place of these:

| Word | Where | Code |
|---|---|---|
| `left`, `right` | anywhere | E910: positions are `start` and `end`, which mirror under right-to-left |
| `pointer`, `pointer-x`, `pointer-y`, `time`, `time-in-state`, `scale`, `display-scale`, `text-scale` | geometry and conditions | E909: layout and states never read engine inputs. In action lists, action values and child attributes these words pass the check |

`@name` names a child (E918 otherwise), `@name.property` its property (E918
when the child's type has none). `self.property` is written only in a child's
attribute.

### Functions

The checker does not count arguments; the table gives the forms the run time
reads. In the geometry functions (`inset`, `inset-inline`, `inset-block`,
`split`, `after-inline`, `below`, `union`, `start-of`, `end-of`) *subject* is a
part name or `part(x)`; a child (`@x` or `child(@x)`) passes the check and reads
as an empty box. In `state-of` and the state functions, *subject* is `self` or
`@child`.

**Geometry**, terms of a `box` read left to right, each refining the box so
far:

| Function | Reads |
|---|---|
| `inset(subject, a)` | the subject's box inset by `a` on every side |
| `inset(subject, a, b)` | inset by `a` on the block sides and `b` on the inline sides |
| `inset(subject, top, right, bottom, left)` | inset by four values |
| `inset-inline(subject, n)`, `inset-block(subject, n)` | the subject's extent inset by `n` at both ends of one axis |
| `width(n)`, `height(n)` | the box's width or height, at least 0 |
| `align(inline [, block])`, `align-inline(position)`, `align-block(position)` | places the box in the reference: `start`, `end`, `center`, or a number, the box's center, held inside |
| `split(subject, inline \| block, share)` | divides the subject in two along an axis, the first part `share` of it (0 to 1, clamped); the words `first` and `second` then take a part |
| `after-inline(subject, gap)` | starts `gap` past the subject's inline end and runs to the reference's end |
| `below(subject, gap)` | starts `gap` below the subject and runs to the reference's bottom |
| `union(a, b)` | the box holding both |
| `text-extent(property)` | the width and height of the property's text in the control's font |
| `square` (a word) | the box's width and height made the smaller of the two |
| `start-of(subject)`, `end-of(subject)` | the subject's inline start or end, a number |
| `at(property)` | the property's value as a number |
| `at-fraction` | accepted by the checker; reads as no value |

**Values and conditions**:

| Function | Reads |
|---|---|
| `calc(e)` | `e` |
| `choose(c, a, b)` | `a` when `c` is true, else `b` |
| `min(a, b, …)`, `max(a, b, …)` | the least or greatest |
| `clamp(low, value, high)` | `value` held between `low` and `high` (CSS order) |
| `property(name)` | the property's value |
| `present(name)` | whether a property holds a value, or a part is present |
| `equal(a, b)`, `equals(a, b)` | equality: numbers and booleans by value, anything else as text |
| `less`, `greater`, `less-equal`, `greater-equal` `(a, b)` | numeric comparison |
| `not(x)` | logical not |
| `is-true(x)` | `x` as a boolean |
| `state(name)` | whether the composite is in a standard or custom state |
| `state-of(subject, name)` | whether `self` or a child is in a standard state |
| `enabled`, `focused`, `focus-within`, `hovering`, `pressed` `([subject])` | the state of `self` (no argument) or a child; `hovering` is the `hot` state |
| `command-enabled(command)` | whether the command's `enabled` holds |
| `child(@x)`, `part(x)` | the name, to pass where a subject is read |

**Action calls**, in `<command run>` and `<drag preview>`, separated by spaces:

| Call | Does |
|---|---|
| `set(property, value)` | writes the property |
| `toggle(property)` | flips a boolean property |
| `step(property, by)` | adds `by` |
| `run(command)` | runs the command |
| `raise(event)` | raises the event |
| `focus(@child)`, `focus(self)` | moves focus |

`set`, `toggle` and `step` calls here act only on properties this document
declares. A call on a property of the base passes the checker, gives no E999,
and does nothing at run time.

A function the language does not have is E905 (`function 'between'`).

## Vocabularies

The closed lists a document names are on [the control schema's
Vocabulary](../controls/generated/schema.md#vocabulary): part roles, states,
marks, recipe families, semantic roles and semantic actions. That page prints
them in snake case; a document writes each in kebab case, every `_` as `-`:

| Schema | Document |
|---|---|
| `tick_label` (part role) | `role="tick-label"` |
| `read_only` (state) | `state="read-only"`, `states="hot read-only"` |
| `arrow_up` (mark) | `mark="arrow-up"` |
| `accent_button` (family) | `family="accent-button"` |
| `toggle_switch` (semantic role) | `role="toggle-switch"` |
| `set_value` (semantic action) | `semantic-action="set-value"`, `actions="set-value(value)"` |

In the `role`, `family`, `composed-from`, `mark`, `state`, `states` and
`semantic-action` attributes the checker turns each `-` into `_` to look the word up, so
the snake spelling also matches there; in names and expressions it does not.
Write kebab case everywhere.

Custom state names are any `NAME` that is not a standard state; they need not
come from the schema's admitted custom states.

## Complete documents

### A stepper

A number with two repeating arrow parts, keys for every step, and a numeric
accessibility node.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<control xmlns="urn:gui-forms:control:1" name="spin-counter" version="1.0"
         base="user-control" family="editor">
  <property name="value" kind="number" default="0" range="minimum maximum" bindable="two-way"
            changed="value-changed" affects="paint semantics">
    <description>The count, held between minimum and maximum.</description>
  </property>
  <property name="minimum" kind="number" default="0"/>
  <property name="maximum" kind="number" default="10"/>
  <property name="step" kind="number" default="1"/>
  <property name="caption" kind="text" default="" category="Appearance" localizable="yes"
            affects="layout paint semantics"/>

  <event name="value-changed" payload="number"/>

  <command name="step-up" enabled="less(value, maximum)" run="step(value, step)"
           semantic-action="increment"/>
  <command name="step-down" enabled="greater(value, minimum)" run="step(value, calc(0 - step))"
           semantic-action="decrement"/>

  <part name="face" role="face" shape="rounded-rectangle" corner-radius="4" box="inset(region, 0)"/>
  <part name="edge" role="edge" shape="rounded-rectangle" corner-radius="4" box="inset(region, 0)"/>
  <part name="label" role="label" present="not(equal(caption, ''))"
        box="inset(region, 2, 6) text-extent(caption) align-block(center)"/>
  <part name="buttons" role="region" box="inset(region, 1) width(18) align-inline(end)"/>
  <part name="up" role="actuator" composed-from="button" states="hot pressed" shape="cap-end"
        box="split(buttons, block, 0.5) first" press="repeat" activates="step-up"
        disabled-when="not(command-enabled(step-up))"/>
  <part name="down" role="actuator" composed-from="button" states="hot pressed" shape="cap-end"
        box="split(buttons, block, 0.5) second" press="repeat" activates="step-down"
        disabled-when="not(command-enabled(step-down))"/>
  <part name="up-glyph" role="glyph" mark="arrow-up" box="inset(up, 4)"/>
  <part name="down-glyph" role="glyph" mark="arrow-down" box="inset(down, 4)"/>

  <focus target="self" visible-cue="part(edge)" mnemonic="property(caption)"/>
  <key gesture="arrow-up"><run command="step-up"/></key>
  <key gesture="arrow-down"><run command="step-down"/></key>
  <key gesture="page-up"><step property="value" by="calc(step * 10)"/></key>
  <key gesture="page-down"><step property="value" by="calc(0 - step * 10)"/></key>
  <key gesture="home"><set property="value" to="minimum"/></key>
  <key gesture="end"><set property="value" to="maximum"/></key>

  <semantics role="numeric-field" name="property(accessible-name) or property(caption)"
             value="property(value)" range="minimum maximum step"
             actions="increment(step-up) decrement(step-down) set-value(value)"/>

  <look>
    spin-counter::part(up):hover, spin-counter::part(down):hover { transition: face 90ms ease; }
    spin-counter::part(up):active, spin-counter::part(down):active { translate: 0 1px; }
  </look>
</control>
```

### A toggle with a custom state

A switch whose track and label toggle on a click, a published `checked`, a
custom `silent` state, and a look that styles all three.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<control xmlns="urn:gui-forms:control:1" name="mute-switch" version="1.0"
         base="user-control" family="choice">
  <property name="muted" kind="boolean" default="false" bindable="two-way"
            changed="muted-changed" affects="paint semantics"/>
  <property name="level" kind="number" default="0.5" bindable="one-way" affects="paint"/>
  <property name="text" kind="text" default="Mute" category="Appearance" localizable="yes"
            affects="layout paint semantics"/>

  <event name="muted-changed" payload="boolean"/>
  <command name="toggle" enabled="enabled(self)" run="toggle(muted)" semantic-action="press"/>

  <publish state="checked" when="property(muted)"/>
  <state name="silent" when="property(muted) or not(greater(level, 0))"/>

  <part name="track" role="track" shape="pill" states="hot pressed"
        box="inset(region, 0) width(36) height(20) align-inline(start) align-block(center)"/>
  <part name="thumb" role="thumb" shape="circle" states="hot pressed"
        box="inset(track, 3) square align-inline(choose(muted, end, start))"/>
  <part name="label" role="label" present="not(equal(text, ''))"
        box="inset(region, 0) after-inline(track, 8) text-extent(text) align-block(center)"/>
  <part name="hit-area" role="region" box="union(track, label)" hit="box" press="click"
        activates="toggle"/>

  <focus target="self" visible-cue="part(track)" mnemonic="property(text)"/>
  <key gesture="space"><run command="toggle"/></key>

  <semantics role="toggle-switch" name="property(accessible-name) or property(text)"
             states="checked(property(muted))" actions="press(toggle)"/>

  <look>
    mute-switch::part(thumb) { transition: translate 150ms ease; }
    mute-switch::part(track):checked { background: #b8452f; }
    mute-switch:state(silent)::part(label) { opacity: 0.6; }
  </look>
</control>
```

### Style properties and a passive node

A meter that takes no pointer and no focus, so it needs no focus cue. It
registers five style properties, sets them in its look, and publishes a
`meter` node.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<control xmlns="urn:gui-forms:control:1" name="level-meter" version="1.0"
         base="user-control" family="progress">
  <property name="value" kind="number" default="0" range="0 100" bindable="one-way"
            affects="paint semantics"/>
  <property name="unit" kind="text" default="%" category="Appearance" affects="semantics"/>
  <property name="peak" kind="boolean" default="false" bindable="one-way" affects="paint"/>

  <publish state="invalid" when="greater(value, 100)"/>
  <state name="hot-zone" when="greater-equal(value, 85) or property(peak)"/>

  <part name="track" role="track" shape="rounded-rectangle" corner-radius="3"
        box="inset(region, 0) height(8) align-block(center)"/>
  <part name="fill" role="fill" shape="rounded-rectangle" corner-radius="3"
        box="inset(track, 0)"/>

  <style-property name="--segment-count" kind="integer" minimum="1" maximum="40" initial="10"/>
  <style-property name="--bar-thickness" kind="length" minimum="2" maximum="24" initial="8"
                  use="arrangement"/>
  <style-property name="--fill-tint" part="fill" kind="colour" initial="#2f69be"
                  animatable="yes"/>
  <style-property name="--cap" part="track" kind="choice" choices="flat round" initial="round"/>
  <style-property name="--glow" kind="boolean" initial="false"/>

  <semantics role="meter" name="property(accessible-name)" value="property(value)"
             range="0 100" states="invalid(state(invalid))"/>

  <look>
    level-meter { --segment-count: 12; --bar-thickness: 6px; }
    level-meter::part(fill) { --fill-tint: #2f69be; transition: --fill-tint 200ms ease-out; }
    level-meter::part(fill):state(hot-zone) { --fill-tint: #c8402a; }
    level-meter::part(track) { --cap: flat; }
  </look>
</control>
```

### Children, keys and rules

A search field built from a text box and two buttons. It uses every action but
`toggle`, `open` and `close`, both triggers on children, keys that claim Enter and
Escape, and hands its node and focus to the text box.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<control xmlns="urn:gui-forms:control:1" name="search-bar" version="1.0"
         base="user-control" family="editor">
  <property name="query" kind="text" default="" bindable="two-way" changed="query-changed"
            affects="semantics"/>
  <property name="has-query" kind="boolean" default="false"/>
  <property name="searches" kind="signed-integer" default="0"/>
  <property name="search-command" kind="command" bindable="one-way"/>

  <event name="query-changed" payload="text"/>
  <event name="search-requested" payload="text"/>
  <event name="cleared"/>

  <command name="search" enabled="property(has-query)" run="raise(search-requested)"/>
  <command name="clear" run="set(query, '') focus(@field)"/>

  <part name="face" role="face" shape="rounded-rectangle" corner-radius="4" box="inset(region, 0)"/>
  <part name="edge" role="edge" shape="rounded-rectangle" corner-radius="4" box="inset(region, 0)"/>

  <children>
    <flex-panel id="@row" dock="fill" padding="2 4"
                style="flex-direction: row; align-items: center; column-gap: 4px">
      <text-box id="@field" item-style="flex: 1 1 auto">
        <bind property="text" to="self.query"/>
      </text-box>
      <button id="@go" text="Search"/>
      <button id="@clear" text="Clear" visible="self.has-query"/>
    </flex-panel>
  </children>

  <on trigger="text-changed(@field)">
    <set property="has-query" to="not(equal(@field.text, ''))"/>
  </on>
  <on trigger="activated(@go)" when="property(has-query)">
    <step property="searches" by="1"/>
    <run command="search"/>
    <invoke property="search-command"/>
  </on>
  <on trigger="activated(@clear)">
    <run command="clear"/>
    <raise event="cleared"/>
  </on>
  <on trigger="focus-gained(self)"><focus target="@field"/></on>

  <key gesture="enter" claims="dialog-key" when="property(has-query)"><run command="search"/></key>
  <key gesture="escape" claims="dialog-key"><run command="clear"/></key>
  <key gesture="ctrl+backspace"><set property="query" to="''"/></key>

  <focus target="child(@field)" visible-cue="part(focus)"/>
  <semantics from="child(@field)"/>
</control>
```

A form placing all four is under [Using one in a form](#using-one-in-a-form).

## The generated class

`gui_forms_form_compiler mute-switch.control --control --class MuteSwitch --namespace app --output mute_switch_control.hpp`
writes this header. The embedded document is shortened here to its first line:

```cpp
// Generated by gui_forms_form_compiler from mute-switch.control. Do not edit: change the document and build again.
#pragma once

#include "gui_forms/composites/composite_control/composite_control.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <array>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace app {

// The `mute-switch` composite control.
class MuteSwitch : public gui_forms::CompositeControl {
public:
    // The document, embedded at build time, and the types its children name.
    static constexpr std::string_view document_name = "mute-switch.control";
    static constexpr std::string_view document = R"gfcontrol(<?xml version="1.0" encoding="UTF-8"?>
...)gfcontrol";
    static constexpr std::array<gui_forms::CompositeChildType, 0> child_types{};

    explicit MuteSwitch(gui_forms::StableId stable_id)
        : gui_forms::CompositeControl(std::move(stable_id), shared_definition()) {}

    // The definition, loaded on first use and shared by every instance.
    // std::logic_error when it is refused: the build checked it, so only a
    // library that differs from the compiler's refuses it.
    [[nodiscard]] static std::shared_ptr<const gui_forms::CompositeDefinition> shared_definition() {
        static const gui_forms::detail::ProcessStatic<
            const std::shared_ptr<const gui_forms::CompositeDefinition>> made{&load_definition};
        return made.get();
    }

    // `muted`, as the registered property holds it.
    [[nodiscard]] bool read_muted() const {
        const std::optional<gui_forms::BindingValue> value = property_value("muted");
        const bool* held = value ? std::get_if<bool>(&*value) : nullptr;
        if (held == nullptr) return false;
        return *held;
    }
    void write_muted(bool value) { set_property_value("muted", gui_forms::BindingValue{std::move(value)}); }
    // `level`, as the registered property holds it.
    [[nodiscard]] double read_level() const {
        const std::optional<gui_forms::BindingValue> value = property_value("level");
        const double* held = value ? std::get_if<double>(&*value) : nullptr;
        if (held == nullptr) return 0.0;
        return *held;
    }
    void write_level(double value) { set_property_value("level", gui_forms::BindingValue{std::move(value)}); }
    // `text`, as the registered property holds it.
    [[nodiscard]] std::string read_text() const {
        const std::optional<gui_forms::BindingValue> value = property_value("text");
        const std::string* held = value ? std::get_if<std::string>(&*value) : nullptr;
        if (held == nullptr) return std::string{};
        return *held;
    }
    void write_text(std::string value) { set_property_value("text", gui_forms::BindingValue{std::move(value)}); }

private:
    [[nodiscard]] static std::shared_ptr<const gui_forms::CompositeDefinition> load_definition() {
        const gui_forms::CompositeLoadResult loaded =
            gui_forms::load_composite_definition(document_name, document, child_types);
        if (!loaded) throw std::logic_error("MuteSwitch: the embedded definition was refused");
        return loaded.definition;
    }
};

} // namespace app
```

- `read_<name>` and `write_<name>` exist for each `boolean`, `number` and `text`
  property that is not presentational, named in snake case. A write goes
  through the registered property and is refused as `set_property_value`
  refuses it.
- An alias property gets a `std::string` `read_`/`write_` pair whatever its
  target's kind; `read_` returns an empty string for a target that is not text.
  Read such a property through `property_value`.
- `child_types` lists each type the children name besides the base, and the
  header includes each one's header. For the search bar:

  ```cpp
  #include "gui_forms/controls/button.hpp"
  #include "gui_forms/controls/flex_panel.hpp"
  #include "gui_forms/controls/text_box.hpp"
  ...
  static constexpr std::array<gui_forms::CompositeChildType, 3> child_types{
      gui_forms::composite_child_type<gui_forms::FlexPanel>("flex_panel"),
      gui_forms::composite_child_type<gui_forms::TextBox>("text_box"),
      gui_forms::composite_child_type<gui_forms::Button>("button"),
  };
  ```

- An instance is made like any control,
  `gui_forms::make_control<app::MuteSwitch>(gui_forms::StableId("mixer.mute"))`.
- The generator refuses (E812) a class or namespace that is not an identifier
  path, a child type with no C++ class or header, a document over 60,000 bytes,
  and a document holding `)gfcontrol"`.

A program may also load a document at run time with
`gui_forms::load_composite_definition(file, document, child_types)`, which runs
the same checks and returns the definition or the diagnostics.

## The lock file

A type's lock file, `<name>.control.lock`, lists its contract: the names a
later minor version of the same major version may only add to. It is text,
one entry per line, in the document's order by category:

```text
control <name> <major>.<minor>
property <name> <kind>          a kind word, or `alias`
event <name> <payload>          a kind word, or `none`
command <name>
publish <state>
state <name>
part <name> <role>              the role in kebab case
style <identity> <kind>         `<name>`, or `<part>.<name>` for a part's
```

Blank lines and lines beginning with `#` are skipped. The lock of
`demo/composites/toggle-pill.control`:

```text
control toggle-pill 1.0
property checked boolean
property text text
property drag-position number
event checked-changed boolean
command toggle
publish checked
part track track
part hit-area region
part thumb thumb
part label label
```

Within one major version, a locked entry that the document removes, renames or
gives another kind, a version lower than the lock's, another type's lock, or a
malformed line is E923, at the lock's line. A different major version is not
held to the lock.

What checks it: the form compiler and `gui_forms_add_control` neither read
nor write lock files. The functions that write and check one
(`write_control_lock`, `check_control_lock`) are called only from the test
suite. Its tests require each committed lock of `demo/composites` and
`demo/bridge/controls` to equal what `write_control_lock` gives for the
document. Run against your own documents, no build step reports E923.

## Diagnostics

Every defect is reported in one pass, grouped by check phase: the root, then
each declaration as it is read, then names, references, reachability, cycles,
the look and the style properties. Within a phase the order is the document's,
so the output is not in line order overall (one document prints 5:49 E922, then
4:3 E906, then 2:45 E918). A refused document changes nothing. Codes E900 to
E925 (E923 only from the lock check) and W950 come
from the checker, E999 from the compiler, and the theme language's codes from
the `<look>`. Each example is a complete document; the line under it is the
compiler's output.

| Code | Name | Refuses |
|---|---|---|
| E900 | `control_xml_invalid` | XML outside the subset; a missing or wrong `xmlns`, a prefixed namespace, an `xmlns` below the root; text in an element other than `look` and `description`; an element inside `look` |
| E901 | `control_root_invalid` | a root other than `control`; a `name` that is not kebab case or is a registered type's; a `version` that is not `<major>.<minor>` |
| E902 | `control_element_unknown` | an element the parent does not admit; a second `children`, `focus`, `semantics` or `look`; a second `drag` in a part; `choice` outside an enumeration |
| E903 | `control_attribute_unknown` | an attribute the element does not have; `kind` beside `alias` |
| E904 | `control_attribute_missing` | a required attribute missing |
| E905 | `control_vocabulary_unknown` | a word outside its closed list: kind, role, state, family, mark, shape, press, hit, axis, trigger, semantic role or action, function, key gesture |
| E906 | `control_name_repeated` | a name twice in its namespace; a part named `region` or `focus`; a base property redeclared; a choice twice |
| E907 | `control_limit_exceeded` | more than 30 parts, 16 custom states or 32 style properties |
| E908 | `control_state_shadows_standard` | a custom `state` named as a standard state |
| E909 | `control_geometry_engine_input` | an engine input read in geometry or a condition |
| E910 | `control_physical_direction` | `left` or `right` in an expression or an `axis` |
| E911 | `control_part_inactive` | a part that takes the pointer and neither activates nor drags |
| E912 | `control_command_unreachable` | a command nothing runs |
| E913 | `control_drag_invalid` | `press="drag"` without `<drag>` or the reverse; `preview` in live mode or writing a property that is not presentational; `maps-to` of the wrong kind; a result the keyboard cannot reach |
| E914 | `control_semantics_missing` | an active or focusable composite without a role and name, or a focusable one without `visible-cue` |
| E915 | `control_key_not_admitted` | a key on Tab, or on Enter or Escape without `claims="dialog-key"` |
| E916 | `control_presentation_property` | a declared `color` or `font` property other than the three admitted colors; a child's color or font attribute |
| E917 | `control_style_outside_look` | an element named `style` at the top level, in `property` or `part`, in a rule, or in `<children>` |
| E918 | `control_reference_unknown` | a name that refers to nothing declared; `self.` outside a child's attribute |
| E919 | `control_cycle` | a cycle among aliases, ranges or `state()` conditions |
| E920 | `control_look_foreign_type` | a look selector beginning with another type |
| E921 | `control_child_invalid` | a child ID that is not `@name`; a type the schema lacks; an unknown or read-only property; a child inside a type that holds none; a second or nested `slot`; a misplaced `bind` or `span`; a property written twice on a child |
| E922 | `control_value_invalid` | a value not of its form: a flag other than `yes`/`no`, a default not of its kind, a bad number, an enumeration without choices, a style property's anatomy defect, a `from` with other attributes |
| E923 | `control_lock_violation` | a lock file entry the document broke ([The lock file](#the-lock-file)) |
| E924 | `control_expression_invalid` | an expression that does not parse; a trigger that is not one call of one argument |
| E925 | `control_expression_over_budget` | more than 64 nodes, or nesting deeper than 16 |
| W950 | `control_state_without_cue` | a custom state the look never names (a warning: the document compiles) |
| E999 | `not_yet_built` | forms the checker passes and the run time does not run (below) |

Bind refusals inside `<children>` use the form codes E817
(`form_binding_invalid`) and E818 (`form_binding_option_invalid`).

### One refused document per code

E900, a missing namespace; text in an element; XML that does not close:

```xml
<control name="probe" version="1.0">
</control>
```
```text
e900-ns.control:1:1: error: E900 control_xml_invalid: control xmlns: the root declares xmlns="urn:gui-forms:control:1"
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <event name="changed">payload</event>
</control>
```
```text
e900-text.control:2:3: error: E900 control_xml_invalid: event: <event> holds text
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <event name="changed">
</control>
```
```text
e900-xml.control:3:1: error: E900 control_xml_invalid: : mismatched_end_tag
```

E901, a name and a version; a registered name:

```xml
<control xmlns="urn:gui-forms:control:1" name="Probe" version="1">
</control>
```
```text
e901-name.control:1:48: error: E901 control_root_invalid: control name: 'Probe' is not a kebab-case name
e901-name.control:1:64: error: E901 control_root_invalid: control version: '1' is not <major>.<minor>
```

```xml
<control xmlns="urn:gui-forms:control:1" name="button" version="1.0">
</control>
```
```text
e901-taken.control:1:48: error: E901 control_root_invalid: control name: a type named button is already registered
```

E902:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <widget/>
</control>
```
```text
e902.control:2:3: error: E902 control_element_unknown: widget: <control> has no element <widget>
```

E903:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <event name="changed" kind="boolean"/>
</control>
```
```text
e903.control:2:25: error: E903 control_attribute_unknown: changed kind: <event> has no attribute kind
```

E904:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="level"/>
</control>
```
```text
e904.control:2:3: error: E904 control_attribute_missing: level kind: <property> needs kind (or alias)
```

E905, the two color spellings and a base. A `style-property` whose kind is
unknown is read as `number`, so its missing range is reported too:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="content-color" kind="colour"/>
</control>
```
```text
e905-colour.control:2:40: error: E905 control_vocabulary_unknown: content-color kind: kind 'colour'
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <style-property name="--tint" kind="color" initial="#336699"/>
</control>
```
```text
e905-color.control:2:39: error: E905 control_vocabulary_unknown: --tint kind: style property kind 'color'
e905-color.control:2:3: error: E904 control_attribute_missing: --tint minimum: <style-property> of this kind needs minimum
e905-color.control:2:3: error: E922 control_value_invalid: --tint: style_property_range_invalid
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0" base="panel">
</control>
```
```text
e905-base.control:1:75: error: E905 control_vocabulary_unknown: control base: base 'panel' (user-control or scrollable-control)
```

E906:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="level" kind="number"/>
  <property name="level" kind="number"/>
  <part name="region" role="region"/>
</control>
```
```text
e906.control:3:3: error: E906 control_name_repeated: level: property level is declared twice
e906.control:4:3: error: E906 control_name_repeated: region: region is a part every control has
```

E907, a document with 31 `<part name="pN" role="region"/>` lines, the last on
line 32:

```text
e907.control:32:3: error: E907 control_limit_exceeded: p31: more than 30 parts (with region and focus, the anatomy's 32)
```

E908:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <state name="checked" when="true"/>
  <look>probe:state(checked) { opacity: 0.5; }</look>
</control>
```
```text
e908.control:2:16: error: E908 control_state_shadows_standard: checked name: checked is a standard state: publish it with <publish>
```

E909:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <part name="spot" role="glyph" box="inset(region, 0) width(pointer-x)"/>
</control>
```
```text
e909.control:2:62: error: E909 control_geometry_engine_input: spot box: 'pointer-x' is an engine input, which layout and states may not read
```

E910:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <part name="spot" role="glyph" box="inset(region, 0) width(8) align-inline(left)"/>
</control>
```
```text
e910.control:2:78: error: E910 control_physical_direction: spot box: 'left': positions are start and end, which mirror under right-to-left
```

E911:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <part name="spot" role="actuator" press="click"/>
  <semantics role="group" name="property(accessible-name)"/>
</control>
```
```text
e911.control:2:3: error: E911 control_part_inactive: spot press: an active part activates a command or starts a drag
```

E912:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <command name="reset"/>
</control>
```
```text
e912.control:2:3: error: E912 control_command_unreachable: reset: no part, key, rule or semantic action runs reset
```

E913, a drag part without a drag; a drag of the wrong kind; a drag the keyboard
cannot reach:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="level" kind="number" default="0"/>
  <part name="thumb" role="thumb" press="drag"/>
  <semantics role="group" name="property(accessible-name)"/>
</control>
```
```text
e913-nodrag.control:3:3: error: E913 control_drag_invalid: thumb press: a part pressing drag holds a <drag>
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="label" kind="text"/>
  <part name="thumb" role="thumb" press="drag">
    <drag kind="value" mode="live" maps-to="label" keyboard="arrow-right"/>
  </part>
  <semantics role="group" name="property(accessible-name)"/>
</control>
```
```text
e913-kind.control:4:45: error: E913 control_drag_invalid: thumb maps-to: label is of kind text, which this drag's kind cannot set
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="level" kind="number" default="0"/>
  <part name="thumb" role="thumb" press="drag">
    <drag kind="value" mode="live" maps-to="level"/>
  </part>
  <semantics role="group" name="property(accessible-name)"/>
</control>
```
```text
e913-keyboard.control:4:5: error: E913 control_drag_invalid: level keyboard: the keyboard cannot reach level: give the drag a keyboard gesture, or a key that writes it
```

E914, both checks at once:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <focus target="self"/>
</control>
```
```text
e914.control:1:1: error: E914 control_semantics_missing: probe semantics: an active or focusable composite declares a semantic role and a name source
e914.control:2:3: error: E914 control_semantics_missing: focus visible-cue: a focusable composite shows a focus cue
```

E915, Tab; Enter without a claim:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="on" kind="boolean" default="false"/>
  <key gesture="tab"><toggle property="on"/></key>
</control>
```
```text
e915-tab.control:3:17: error: E915 control_key_not_admitted: tab gesture: Tab moves focus; a composite may not claim it
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="on" kind="boolean" default="false"/>
  <key gesture="enter"><toggle property="on"/></key>
</control>
```
```text
e915-enter.control:3:17: error: E915 control_key_not_admitted: enter gesture: Enter and Escape are the dialog's keys unless claims="dialog-key"
```

E916, a declared color; a child's color:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="tint" kind="color" default="#336699"/>
</control>
```
```text
e916-declared.control:2:31: error: E916 control_presentation_property: tint kind: a look belongs to the theme; only authored-background, authored-foreground and content-color are admitted
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <children>
    <label id="@caption" fore-color="#336699"/>
  </children>
</control>
```
```text
e916-child.control:3:26: error: E916 control_presentation_property: label fore-color: a look belongs to the theme, reached by classes
```

E917 (a `<style>` that holds text is also E900):

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <style/>
</control>
```
```text
e917.control:2:3: error: E917 control_style_outside_look: style: style belongs in <look>
```

E918, an undeclared command; `self.` in a condition:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <part name="spot" role="actuator" press="click" activates="reset"/>
  <semantics role="group" name="property(accessible-name)"/>
</control>
```
```text
e918.control:2:62: error: E918 control_reference_unknown: spot activates: command reset is not declared
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="on" kind="boolean" default="false"/>
  <state name="lit" when="self.on"/>
  <look>probe:state(lit) { opacity: 0.5; }</look>
</control>
```
```text
e918-self.control:3:27: error: E918 control_reference_unknown: lit when: self.on is written in a child's attribute only
```

E919:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <state name="lit" when="state(glowing)"/>
  <state name="glowing" when="state(lit)"/>
  <look>probe:state(lit), probe:state(glowing) { opacity: 0.5; }</look>
</control>
```
```text
e919.control:2:3: error: E919 control_cycle: lit state: state:lit depends on itself through state
e919.control:3:3: error: E919 control_cycle: glowing state: state:glowing depends on itself through state
```

E920:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <look>button { opacity: 0.5; }</look>
</control>
```
```text
e920.control:2:9: error: E920 control_look_foreign_type: look: a <look> rule styles probe, not button
```

E921, an ID without `@`; two slots; an unknown type:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <children>
    <label id="caption"/>
  </children>
</control>
```
```text
e921-id.control:3:16: error: E921 control_child_invalid: label id: 'caption' is not a local ID (@name)
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <children>
    <slot id="@first"/>
    <slot id="@second"/>
  </children>
</control>
```
```text
e921-slot.control:4:5: error: E921 control_child_invalid: slot: a composite has at most one <slot>
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <children>
    <gauge id="@dial"/>
  </children>
</control>
```
```text
e921-type.control:3:5: error: E921 control_child_invalid: gauge: the schema has no type gauge
```

E922, a flag written `true`; a default written `yes`; an enumeration without
choices:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="caption" kind="text" localizable="true"/>
</control>
```
```text
e922-flag.control:2:53: error: E922 control_value_invalid: caption localizable: 'true' is not yes or no
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="on" kind="boolean" default="yes"/>
</control>
```
```text
e922-default.control:2:47: error: E922 control_value_invalid: on default: 'yes' is not a default of kind boolean
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="size" kind="enumeration" default="small"/>
</control>
```
```text
e922-enum.control:2:3: error: E922 control_value_invalid: size kind: an enumeration lists its <choice> elements
e922-enum.control:2:53: error: E922 control_value_invalid: size default: 'small' is not a default of kind enumeration
```

E923 has no compiler output: no build step reads a lock file
([The lock file](#the-lock-file)).

E924, a comparison operator:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="level" kind="number" default="0"/>
  <state name="high" when="level &gt; 5"/>
  <look>probe:state(high) { opacity: 0.5; }</look>
</control>
```
```text
e924.control:3:34: error: E924 control_expression_invalid: high when: unexpected '>'
```

`level == 5` gives `unexpected '='` at the same place.

E925, nesting 17 deep:

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="level" kind="number" default="0"/>
  <state name="deep" when="not(not(not(not(not(not(not(not(not(not(not(not(not(not(not(not(not(true)))))))))))))))))"/>
  <look>probe:state(deep) { opacity: 0.5; }</look>
</control>
```
```text
x-deep.control:3:92: error: E925 control_expression_over_budget: deep when: nested deeper than 16
```

A sum of 33 numbers in one value is 67 nodes:
`high when: 67 instructions, more than 64`.

W950 (the document compiles; exit status 0):

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="on" kind="boolean" default="false"/>
  <state name="lit" when="property(on)"/>
</control>
```
```text
w950.control:3:3: warning: W950 control_state_without_cue: lit: custom state lit has no rule in <look> and no role cue
```

### E999: what the checker passes and the compiler refuses

| Written | Detail |
|---|---|
| `converter` on a child's `bind` | `converters are reserved (converter)` |
| `alias` naming a property of the composite, not `@child.property` | `an alias of another property of the composite` |
| a `drag` of kind `placement` or `reorder` | `placement and reorder drags are not run yet` |
| an `<open>` or `<close>` action | `open and close wait for overlays in composites` |
| a trigger on a child's interaction that is not `<property>-changed` | `a child's typed interaction other than a property change` |
| `set`, `toggle`, `step` or `invoke` on a property of the base, not declared here | `the action's property is not one the composite declares` |
| a child `bind` to `self.<property>` of the base | `a binding to '<property>', not a property the composite declares` (reported at the root, 1:1) |

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="level" kind="number" default="0"/>
  <children>
    <text-box id="@field">
      <bind property="text" to="self.level" converter="number"/>
    </text-box>
  </children>
</control>
```
```text
e999-converter.control:5:45: error: E999 not_yet_built: @field text: converters are reserved (converter)
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="level" kind="number" default="0"/>
  <property name="amount" alias="level"/>
</control>
```
```text
e999-alias.control:3:3: error: E999 not_yet_built: amount: an alias of another property of the composite
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="spot" kind="point" default="0 0"/>
  <part name="handle" role="thumb" press="drag">
    <drag kind="placement" mode="live" axis="free" maps-to="spot" keyboard="arrow-right"/>
  </part>
  <semantics role="group" name="property(accessible-name)"/>
</control>
```
```text
e999-placement.control:4:5: error: E999 not_yet_built: handle: placement and reorder drags are not run yet
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <children>
    <button id="@more" text="More"/>
  </children>
  <on trigger="activated(@more)"><open target="@more"/></on>
</control>
```
```text
e999-open.control:5:34: error: E999 not_yet_built: activated(@more): open and close wait for overlays in composites
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <property name="query" kind="text" default=""/>
  <children>
    <text-box id="@field"/>
  </children>
  <on trigger="committed(@field)"><set property="query" to="@field.text"/></on>
</control>
```
```text
e999-trigger.control:6:3: error: E999 not_yet_built: committed(@field): a child's typed interaction other than a property change
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <children>
    <button id="@off" text="Off"/>
  </children>
  <on trigger="activated(@off)"><set property="enabled" to="false"/></on>
</control>
```
```text
e999-base.control:5:33: error: E999 not_yet_built: activated(@off): the action's property is not one the composite declares
```

```xml
<control xmlns="urn:gui-forms:control:1" name="probe" version="1.0">
  <children>
    <label id="@caption">
      <bind property="text" to="self.accessible-name"/>
    </label>
  </children>
</control>
```
```text
e999-bindbase.control:1:1: error: E999 not_yet_built: text: a binding to 'accessible-name', not a property the composite declares
```

The shipped `demo/composites/stepper-field.control` binds its field's text
through `converter="number"` and is refused, by design and by test:

```text
stepper-field.control:44:45: error: E999 not_yet_built: @field text: converters are reserved (converter)
```

`toggle-pill.control` and `card-with-action.control` in the same folder
compile with no diagnostics.
