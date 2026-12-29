# GUI.Forms form documents

A **form document** (a `.form` file) describes an interface: which controls
exist, their stable IDs, where they sit, their property values and their
bindings. It holds nothing else. The build turns each document into a C++
class, and your program attaches the behavior.

This page is the guide. The exact catalog is the [form language
reference](form-language.md): every element, attribute, value form
([Form values](form-values.md)) and diagnostic, with complete documents;
the [generated code](form-generated-code.md) shows what the build makes of
one, and the [control language reference](control-language.md) covers
`.control` composites.

A form has no theme and no handlers (a [mockup](mockups) may declare
handlers that only record themselves):

- Colors and fonts belong to the program's theme. The form names each
  object's role with `classes`, and the theme gives that role its look
  ([Themes](themes)).
- Behavior belongs to program code. Event handlers attach to the generated
  members, and a window's [rules](rules) live on the window.

![The build generates a class from settings.form. Creating the window connects its controls to the model.](diagrams/gf-form.svg)


## A document

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- settings.form -->
<form xmlns="urn:gui-forms:form:1" id="settings.window"
    text="Settings"
    client-size="content"
    accept-button="settings.ok"
    cancel-button="settings.cancel">
  <flex-panel id="settings.root" padding="16"
      style="flex-direction: column; row-gap: 1rem">
    <grid-panel id="settings.fields"
        style="grid-template-columns: auto 1fr; align-items: baseline; column-gap: 0.75rem; row-gap: 0.5rem">
      <span anchor="0 0" columns="2"/>
      <check-box id="settings.autosave"
          text="Save automatically"
          cell="0 0">
        <bind property="checked" to="autosave"/>
      </check-box>
      <label id="settings.interval.caption" text="Interval (minutes)"/>
      <numeric-up-down id="settings.interval" classes="field" item-style="justify-self: start">
        <bind property="value" to="interval_minutes"/>
      </numeric-up-down>
    </grid-panel>
    <flex-panel id="settings.actions" style="justify-content: end; column-gap: 0.5rem">
      <button id="settings.ok" text="OK" classes="default-action">
        <bind property="command" to="accept"/>
      </button>
      <button id="settings.cancel" text="Cancel">
        <bind property="command" to="dismiss"/>
      </button>
    </flex-panel>
  </flex-panel>
</form>
```

The grid gives the fields a caption column as wide as its widest caption,
and the row of buttons ends at the trailing edge. Nothing is placed by
coordinates: every control takes its size from its content, the window
sizes itself to the result, and a translation or a larger text scale
reflows it.

A form document is XML, read by STXlib's bounded XML reader (`stxlib::xml`): UTF-8
(a byte order mark is admitted), elements, attributes, comments, the five
predefined entities and character references. There is no DTD, no CDATA and
no processing instruction other than the leading XML declaration. The file
keeps the `.form` extension.

- **The namespace.** The root element declares
  `xmlns="urn:gui-forms:form:1"`, and no other element declares one. The
  version is in the name: an incompatible vocabulary takes a new number
  (`:2`). No XSD or other XML schema ships: the build checks a document
  ([Refusals](#refusals)), and `gui_forms_add_form_schema` writes the form
  schema as JSON.

- **Objects.** Each object is an element named by its registered type in
  kebab case (`check-box`, `numeric-up-down`), and `form` is a window. The
  `id` attribute holds the object's stable ID and is required. Child
  elements are the object's children, in z-order and tab-traversal order
  as written. An object holds no text: only whitespace and comments
  between its children. Ten element names are reserved and are no
  objects: `bind` (a binding, below), `span` (a grid's region), `pair` and
  `run` (below), the geometry `well`, `seam`, `fold`, `shelf` and `relief`
  ([Layout](layout.md#geometry)), and `style`, which is refused (E810).
- **Properties.** Each other attribute is a property: its schema name in
  kebab case, its value in the attribute (`tab-index="2"`,
  `anchor="top right"`, `padding="4 8"`). The property's type decides how
  the value is read. A value the type cannot take is refused with its line
  and column. Attributes may be written in any order, on one line or one
  per line; the generated code sets them in the order written. An
  attribute is always a value: a property is bound with a `bind` element
  instead ([Bindings](#bindings)).
- **Text.** A text property's value is the attribute's text, after XML
  decodes it: `&amp;`, `&lt;`, `&quot;` and so on, and `&#10;` for a line
  break (XML reads a literal line break in an attribute as a space). No
  text needs an escape of its own: `text="bind(x) is a call"` is that text.
- **Lists.** A text collection, such as `items` or `classes`, is one
  attribute of items separated by whitespace. An item that holds whitespace
  or begins with a quote is quoted, with single quotes inside a
  double-quoted attribute: `items="AM FM 'Wide FM'"`. A quoted item takes
  the escapes `\n`, `\r`, `\t`, `\"`, `\'`, `\\` and `\u{H}`, and no
  others.
- **Classes.** `classes="field wide"` gives an object the classes a theme
  selects (`.field`, `.wide`).
- **Comments** are `<!-- ... -->`, anywhere XML admits them (not inside a
  tag). An untouched document round-trips byte for byte, and an edit of one
  property changes only that property's bytes. The same property written in
  program code and in a document is the same property
  ([Properties](properties)).
- **Layout declarations.** The CSS layout panels (`flex-panel`,
  `grid-panel`, `block-panel`) take their container declarations as their
  `style` property, and each child its `item-style`:
  `style="grid-template-columns: 1fr 2fr; column-gap: 6px"`. These are
  layout declarations, in `px`, `em`, `rem`, `ch`, `dpx`, percentages and the
  spacing names (`related`, `group`, ...; see
  [Spacing names](layout.md#spacing-names)); a theme sets no lengths.
  `padding` and `margin` attributes take the names too. Each panel admits
  its own set of declarations, checked when the document compiles: a
  declaration the panel does not admit refuses the document (E831).
  See [Layout](layout.md). A grid's named spans are `span`
  elements directly inside it, before or between its children:
  `<span name="head" anchor="0 0" columns="2"/>`, placed with
  `area="head"` on a child.
- **Placement.** A CSS layout panel places its children, so a child of
  one writes no `bounds` (E822): a size it must have is its `item-style`
  `width` and `height`, and without one it takes its content's size. A
  panel, a group box, their scaled kinds, a material panel, a splitter
  panel, a tab page, a wizard page and a user control place their children
  by `bounds`, with `dock` and `anchor`, as Windows
  Forms does. The container states it with the reserved attribute
  `placement="absolute"`, which changes nothing at run time; the docs, the
  examples and the templates write it wherever they place by coordinates,
  and the example lint (`tools/check_example_placement.py`) fails on one
  that does not.
- **Pairs and runs.** Two reserved elements relate the objects inside
  them and are no objects: no `id`, no member in the generated class, no
  node at run time. `<pair>` holds a lead (a caption) and its subject (the
  field): every pair of a container shares one lead column, the lead names
  its subject and its mnemonic focuses it, and the two carry the theme
  facts `:lead` and `:subject`. `<run axis="row" distribute="equispaced">`
  lays two or more members along a flex panel's main axis and spreads them
  over its free space (`left`, `center`, `right`, `justify`,
  `equispaced`); each member publishes its position in the run.
  `lead-scope="yes"` on a container makes every pair below it share one
  lead column, so captions in separate group boxes line up. See
  [Layout](layout.md#pairs-and-runs).
- **The window's size.** The form's `client-size` is two numbers, or
  `content`: the window is sized to its control's content, and its minimum
  size to that control's narrowest layout (WPF's `SizeToContent`). It is
  measured once, when the window is made, before it is shown
  (`Window::size_client_to_content`); the generated class says which with
  `window_sizes_to_content`.

## Refusals

A document is refused before anything is built when it is wrong, and every
defect found is reported together. Each diagnostic carries its code, the
file, the line and the column: of the element's `<` for an object, of the
attribute's name for a property, and of the offending word inside a value.
A refused document generates nothing.

| Code | Refused |
|---|---|
| E801 `form_root_invalid` | an object without an `id`, a `form` element below the root, or a `form` root that does not hold exactly one control (a root of an unknown name is E802) |
| E802 `form_type_unknown` | a type the form schema does not list |
| E803 `form_identity_repeated` | one stable ID on two objects |
| E804 `form_property_unknown` | a property the type does not list, set or named by a `bind` |
| E805 `form_property_read_only` | a property a document may not set |
| E806 `form_member_repeated` | one property written twice on one object (under two spellings, as an attribute and by a `bind`, or by two `bind` elements), or one span or geometry name twice in one container (XML itself refuses an attribute written twice, as E821) |
| E807 `form_value_invalid` | a value the property's kind does not admit, or that the property refuses |
| E809 `form_children_not_admitted` | a child element inside a type that holds no children, or anything inside a `bind` |
| E810 `form_style_block` | an element named `style`: the look belongs to the theme, reached by `classes` |
| E812 `form_generation_refused` | something the C++ generator cannot spell: a type without a C++ name, a stable ID that is no member name or clashes with another, a root that is not a control, a binding source spelled with a leading `_`, a `__` or a C++ keyword, or a binding without `MODEL`. A stable ID that spells one of the generated class's own members is not refused here: the generated header fails to compile ([Generated form code](form-generated-code.md)) |
| E813 `form_presentation_property` | a color or font property: it belongs in the theme |
| E814 `form_span_conflict` | grid spans that overlap, a span past the grid's limit or over a placed child, an `area` naming no span, a `cell` inside a span |
| E815 `form_escape_invalid` | an escape the language does not admit, in a quoted list item |
| E816 `form_handler_removed` | an `on-<interaction>` handler attribute: attach behavior from program code |
| E817 `form_binding_invalid` | a `bind` without `property` or `to`, a `to` that is not one C++ identifier, an empty `field`, a `field` or `mode` on a Command, a binding on a property that is not bindable, on a property the parent provides, or on a `form` root's property, or a `bind` without `field` on a property no `Value` carries (anything but a boolean, signed integer or number) |
| E818 `form_binding_option_invalid` | an unknown `bind` attribute, or a misplaced one, such as `mode="two-way"` on a one-way property |
| E820 `form_property_renamed` | a property the language spells another way: `layout-direction` is written `right-to-left` (left-to-right is `no`, right-to-left is `yes`, inherit is `inherit`) |
| E821 `form_xml_invalid` | a document that is not well-formed XML in the reader's subset (the detail names what the reader found), text inside an object, or a missing, wrong or extra `xmlns` |
| E822 `form_bounds_in_flow` | `bounds` on a child of a CSS layout panel, written or bound: give the size in `item-style` (`width`, `height`), or none |
| E823 `form_placement_invalid` | `placement` on a CSS layout panel, or a value other than `absolute` on a container that places by bounds |
| E824 `form_geometry_invalid` | a geometry element (`well`, `seam`, `fold`, `shelf`, `relief`) with an authored coordinate, a placement its kind or its panel does not admit, a reference to anything but a direct child, an unknown attribute or any content; see layout.md, Geometry |
| E825 `form_pair_invalid` | a `pair` without exactly two controls inside it, or with anything else inside (a `bind`, a `span`, geometry, text) or any attribute |
| E826 `form_run_invalid` | a `run` with fewer than two members, an `axis` other than `row` or `column`, a `distribute` other than `left`, `center`, `right`, `justify` or `equispaced`, anything but controls and pairs inside, or another attribute |
| E827 `form_operator_bounds` | `bounds` on a member of a pair or a run, written or bound |
| E828 `form_operator_placement` | a pair outside a `grid-panel` or a `flex-panel`, or a run outside a `flex-panel`: a container that places absolutely has no tracks |
| E829 `form_operator_nesting` | a pair or a run inside a pair, or a run inside a run; a run of pairs is admitted |
| E830 `form_operator_reference` | an operator attribute that names an object of the document: an operator names no control |
| E831 `form_layout_style_refused` | a `style` or `item-style` declaration the layout reader or the panel refuses |
| E999 `not_yet_built` | a value for an object or other collection property, which a document cannot write as an attribute |

Loading a document at run time adds two:

| Code | Refused |
|---|---|
| E811 `form_load_refused` | a type the run-time registry cannot make, or an object, child, value or span a made object refuses |
| E819 `form_binding_source_refused` | a binding whose source is missing, of another kind, or refused; in a mockup, a fixture value of the wrong kind or a `shown-in` that names nothing that can show it |

## Loading a document at run time

A program can load a document while it runs, with no build step, through
{src}`include/gui_forms/forms/form_documents/form_documents.hpp` and
{src}`include/gui_forms/forms/form_mockup/form_mockup.hpp`:

- `check_form_document` checks a document as the form compiler would and
  returns every diagnostic with its file, line, column, code and detail.
- `load_form_document_window` loads a document that binds nothing into a
  window to look at.
- `load_form_document_controls` loads a document whose root is a control
  (no `form`) and binds nothing as a detached control tree, for the program
  to add to a window or page it already has; the GUI.Forms A661 importer's
  control-rooted translations load this way.
- `FormMockup` loads a document, its fixture data and a theme sheet into a
  control of your window, and replaces what it shows each time you load
  again. Its bindings read the fixture instead of a model, and its
  `on-<interaction>` attributes record themselves instead of being
  refused. [Mockups](mockups) describes it and the fixture format.

Each refusal is reported with the codes above, at the same lines and
columns as the form compiler reports it.

## The window is the form

A document whose root is `form` describes a window. Its root properties are
the window's own attributes, and it takes exactly four: `text` (the
title), `client-size`, and the `accept-button` and `cancel-button`, each
naming a button's stable ID in the document (E807 otherwise). None of them
can be bound (E817). The form's single child element is the window's root control.

`gui_forms_add_form` with `MODEL` generates a class that is the window. It
is a `gui_forms::Window` subclass whose controls are typed members, made in
document order and bound to the model when the class is constructed:

```cmake
find_package(GUIForms CONFIG REQUIRED COMPONENTS Controls)
gui_forms_add_form(my_app forms/settings.form CLASS SettingsWindow NAMESPACE my_app
                   MODEL my_app::Settings MODEL_HEADER my_app/settings.hpp)
```

```cpp
#include "settings_form.hpp"   // generated: <stem>_form.hpp in the build tree

my_app::Settings settings{};   // the model, declared before the window
std::unique_ptr<my_app::SettingsWindow> window = std::make_unique<my_app::SettingsWindow>(settings);
(*window).settings_ok;         // a std::shared_ptr<gui_forms::Button> member
my_app::SettingsWindow::window_title;   // "Settings"
gui_forms::ApplicationResult result = application.run(std::move(window));   // the run owns the window
```

`run` takes the window by `std::unique_ptr`: the run owns it until the
window closes. A test that only drives the model constructs the window on
the stack instead (`my_app::SettingsWindow window(settings);`) and never
runs it.

- **Members.** Each control and component is a public member named after its
  stable ID, with dots and hyphens turned into underscores
  (`settings.ok` becomes `settings_ok`). A wrong name does not compile.
- **The model** is named once, in the CMake call. Its members are the
  sources the document binds, found by name: `to="autosave"` reads
  `settings.autosave`. A form that binds nothing is constructed without a
  model.
- **The application.** Each constructor has an overload that takes an
  `Application&` first. Without it, the window joins the current
  application, or makes its own resources when there is none, as a test
  does.
- **A control root.** A document whose root is a control (`user-control`,
  `panel` and so on) generates a subclass of that control's type instead,
  made with `X::make(model)`. The layout panels (`flex-panel`,
  `grid-panel`, `block-panel`, `flow-layout-panel-compat`,
  `table-layout-panel-compat`) are final: their measure, arrange and the
  solver state they keep for inspection are one contract a subclass could
  break. A document rooted in one generates a class that holds the panel
  as its first member instead; `X::make(model)` returns that class by
  value, and `root_control()` is the control to show or add to a parent.
- **Application types.** `TYPES "note_card,my_app::NoteCard,user_control,my_app/note_card.hpp"`
  lets a document name your own control types.
- **Composite controls.** `COMPOSITES "controls/card-with-action.control,my_app::CardWithAction,card_with_action_control.hpp"`
  lets a document name a composite control that `gui_forms_add_control`
  generates. The document names it by its `.control` name
  (`<card-with-action title="Storage">`) and sets or binds its declared
  properties like any control's. The element's children go into the
  composite's slot, in document order. A composite without a slot refuses
  children (E809). The composite's own children stay private: a form
  cannot name or reach them. A composite whose children make one visible
  top-level child docked fill measures as that child does, plus its
  padding and the child's margin, and answers that child's baselines, so
  in a CSS container it takes a natural size without `bounds`.

A designer reads the same types from the form schema. `gui_forms_add_form_schema(my_app
OUTPUT form_schema.json COMPOSITES ...)` runs the form compiler's `--schema` mode at build
time. It writes every type a document may name, as JSON: the type's properties and
interactions, and whether its children go into it, into a slot or nowhere. For a
composite, it also lists the slot, the events and the commands. A designer lists and
places exactly what the build compiles.

The form schema and the control lock file describe what authors write, so they keep
the document's kind words: an event declared `payload="boolean"` is listed as
`boolean`. The control schema ({src}`manifests/control-schema.json`) and the C ABI are the
run-time surface and use C++'s words for the same payload (`bool`; `double`,
`std::int64_t`, `Point` and so on for the other kinds), the words every C++ event's
payload is written in.

Without `MODEL` or `DERIVED`, `gui_forms_add_form` generates the
document class template over an owner, with `initialize_component(owner)`.

A window holds each stable ID once, so a document instantiated twice in one window
needs a scope for each instance. `initialize_component(owner, scope)` puts every
object's stable ID under `scope`: `<scope>.<id>` (`gui_forms::scoped_stable_id`). An
empty scope leaves the document's IDs as written, which is what
`initialize_component(owner)` does. The owner's own stable ID is a natural scope:

```cpp
// Two cards, each with its own instance of the same document.
document_.initialize_component(*this, stable_id().value());
```

The members keep their names. Only the IDs change, so a theme rule that names one of
the document's controls by its ID (`#gallery.controls.flow`) does not match a scoped
instance. Select such controls by type or class instead.

## Bindings

A property is bound with a `bind` element inside its object, which names
the property and the source:

```xml
<check-box id="settings.auto" text="Save automatically">
  <bind property="checked" to="autosave"/>
</check-box>
<progress-bar id="job.progress">
  <bind property="value" to="progress" mode="one-way"/>
</progress-bar>
```

A binding is structure, like the object that holds it, so it is an element
and never an attribute's value: every attribute stays a literal value. A
`bind` goes directly inside the object, before or between its children
(first, by convention), even in a type that holds no children. It holds
nothing itself and has no `id`.

The binding is made when the control is created. The property takes the
source's value at the `bind` element's place in document order, after the
object's attributes and inside the control's `begin_init`/`end_init`
bracket, and the subscription is made in the same step. No control is ever
shown with a default value that a binding then overwrites.

| Written | Source | Notes |
|---|---|---|
| `<bind property="checked" to="autosave"/>` | a `Value<bool>`, `Value<int>` or `Value<double>` member | The `Value` type must carry the property's kind, or the generated code does not compile. |
| `<bind property="command" to="accept"/>` | a `Command` member | The button runs the command, follows its enabled state and shows its checked state. |
| `<bind property="text" to="people" field="name"/>` | a `BindingSource` member and a field of its current record | Goes through the control's `data_bindings()`. |

- **`property`** names the bound property in kebab case, as its attribute
  would be written. The object's own type must list it (E804), and it is
  either set or bound, once (E806).
- **`to`** names the source: one C++ identifier, the model's member.
- **`field`** names a field of a `BindingSource`'s records.
- **`mode`**: the property's table entry decides the default. A property
  the user edits binds two way, and anything else binds one way. Write
  `mode="one-way"` to narrow a two-way default; `mode="two-way"` on a
  one-way property is refused (E818).
- **`update`**: a two-way text bound to a field writes back when the
  control validates, as Windows Forms'
  `DataSourceUpdateMode.OnValidation` does, and that is the default
  (`update="on-validate"`). Write `update="on-change"` to write back on
  every edit.
- **`converter`** names a converter the program registers, which converts
  the value both ways ([the form language reference](form-language.md#bind)).
- **Lifetime.** The control owns what the binding made and ends it when the
  control is destroyed. The model must outlive the window, so declare it
  first. A disposed `Value` is not written.
- **Refusals.** An unbindable property or a malformed binding is E817, an
  unknown or misplaced attribute E818. A derived class that binds without
  `MODEL` is E812.

A composite control's `.control` document binds its children to its own
properties the same way, with `to="self.<property>"`:
`<bind property="text" to="self.title" mode="one-way"/>`.

## Behavior

A form names no program code. Attach behavior to the generated members
after the window is made, with an owning component:

```cpp
class SettingsBehavior final : public gf::Component {
public:
    SettingsBehavior(my_app::SettingsWindow& window, my_app::Settings& settings) : settings_(settings) {
        gf::on((*window.settings_interval).value_changed(), *this, &SettingsBehavior::interval_changed);
        gf::on(settings.accept.invoked(), *this, &SettingsBehavior::save);
    }
    // ...
};
```

A collection's items, such as a list's rows or a command bar's buttons, are
data. The program sets them on the members too.

## Rules

A window keeps its [rules](rules) in `window.rules()`. Form documents hold no
rules, so the program adds them after it makes the window, beside the
handlers:

```cpp
gf::Rule clear{};
clear.trigger = gf::trigger::key_pressed(gf::PhysicalKey::escape);
clear.conditions.push_back(gf::condition::focused(*window.settings_interval));
clear.actions.push_back(gf::builtin::invoke(settings.reset));
clear.consume = true;
const gf::RuleAddResult added = window.rules().add(clear);
```

A rule that names a control is disarmed when that control is disposed. A
window's rules end with the window.

## The pieces together

[Move a C++ GUI.Forms program onto a form](converting-an-app) moves a program
written in C++ onto a form, a model, a theme sheet and rules, one step at a
time. {src}`examples/reference/forms/collection_gallery.form` and its program are a
complete window in this shape.
