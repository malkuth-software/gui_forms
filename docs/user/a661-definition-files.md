# GUI.Forms A661 definition files

GUI.Forms A661 (`gui_forms.a661`, the CMake target `GUIForms::A661`) reads
an ARINC 661 definition file (DF) into an indexed model, translates the
model into a GUI.Forms form document, and connects the loaded form to an
application in process, by ARINC 661 address. It is a library of its own
over the controls: no GUI.Forms control names an ARINC 661 type, and the
form it writes uses stock controls only.

There is no UA–CDS protocol and no network. The application and the
display are one program; the application sets parameters by address and
receives the widget events with their ARINC 661 meaning, on the UI thread.

The widget definitions are those of Supplements 2 to 7, from the J661
project's data (its notice: `j661-notice.txt`, installed with the library).
A DF naming a Supplement 9 widget type that the data does not define is
refused.

## Reading a DF

```cpp
#include "gui_forms/a661.hpp"

const gui_forms::a661::DefinitionRead read = gui_forms::a661::read_definition_xml(df_text);
const gui_forms::a661::Definition* definition = read.definition();
if (definition == nullptr) {
    // Not XML, or not a DF: (*read.failure()).error and .position.
}
for (const gui_forms::a661::Refusal& refusal : (*definition).refusals) {
    // refusal.code, refusal.position (line, column), refusal.construct, refusal.detail
}
```

`read_definition_xml` reads the DF's XML form as J661 writes it
(`a661_df`, `a661_layer`, `a661_widget`, each with a `model` of `prop`
and `arrayprop` elements) with GUI.Forms' bounded XML reader, under
`XmlLimits`. The model keeps every layer and widget in document order,
every property as written, and each widget's parent and children; each
layer indexes its widgets by `WidgetIdent`.

What the model does not take is a refusal with its line and column, never
a silent loss: extensions, symbol tables, structured properties,
coordinate and structured array entries, other elements and attributes,
a supplement outside 2 to 7, a missing or out-of-range ident, an ident
repeated in a layer, a `LayerId` repeated in the DF, a widget type outside
the data or outside the DF's supplement, and a child of a widget that
holds none. Expected faults in the input never throw.

The binary DF is not read. The J661 data gives each widget's creation
structure and the block codes, but not the DF and layer block headers or
the widget creation command, so GUI.Forms A661 has no binary reader.

### The DF's XML

The reader takes exactly these elements, each in the place shown, and refuses
any other element or attribute where it stands. Element names are lowercase as
written here; property names and values are case-sensitive.

| Element | Where | Attributes | Holds |
|---|---|---|---|
| `a661_df` | the root | `name` (optional, the form's title), `library_version` (optional, unsigned, at most 2^32−1), `supp_version` (required, 2 to 7) | one `model` and the `a661_layer` elements |
| `model` | in `a661_df`, `a661_layer` or `a661_widget`, one each | none | `prop`; in a widget's model also `arrayprop` |
| `a661_layer` | in `a661_df` | `name` (optional) | one `model` and the `a661_widget` elements |
| `a661_widget` | in `a661_layer` or a container widget | `name` (optional), `type` (required: an `A661_` type of the [widget map](#the-widget-map)) | one `model` and child `a661_widget` elements (a container type only: `child_not_admitted`) |
| `prop` | in a `model` | `name`, `value` (both required) | nothing |
| `arrayprop` | in a widget's `model` | `name` (required) | `entry` elements, in order |
| `entry` | in `arrayprop` | `value` (required) | nothing |

A root other than `a661_df` is not a DF: `read_definition_xml` fails with
`ReadError::not_a_definition`, and input that is not XML of the subset with
`ReadError::xml_invalid`. Everything else is a refusal in
`Definition::refusals`, sorted by position. A second `model` in one element is
`unsupported_element`. A property name written twice in one model is
`repeated_property`.

The properties the reader itself interprets:

| Owner | Property | Required | Value |
|---|---|---|---|
| the DF's model | `ApplicationId` | yes | an ident, 1 to 65535 |
| a layer's model | `LayerId` | yes | an ident, 1 to 65535, unique in the DF |
| a layer's model | `ContextNumber` | no | 0 to 65535 |
| a layer's model | `Width`, `Height` | yes | a positive integer, in screen units |
| a widget's model | `WidgetIdent` | yes | an ident, 1 to 65535, unique in its layer |

Every other property is kept as written; the translation reads it
([What each translated type admits](#what-each-translated-type-admits)).

### Value spellings

| Kind | Written | Refused |
|---|---|---|
| unsigned integer (idents, `StyleSet`, `NextFocusedWidget`, `SelectedEntry`, `ContextNumber`, `supp_version`, `library_version`) | decimal digits only | a sign, a space, a fraction, a value past the property's bound |
| signed integer (`PosX`, `PosY`, `SizeX`, `SizeY`, `Width`, `Height`) | an optional `-` and decimal digits, within the 32-bit signed range | `+`, a space, a fraction |
| decimal (`MinValue`, `MaxValue`, `Value`, `TicsFine`, `MajorTickInterval`, `RotationAngle`) | a finite number beginning with a digit, `-` or `.`: `500.0`, `-3`, `1e2`, `.5` | `+1`, `inf`, `nan`, a space |
| flag (`Enable`, `Visible`, `LegendRemoved`) | `A661_TRUE`, `A661_FALSE` | `true`, `1`, `TRUE` |
| selection state (`CheckButtonState`, `InnerState`) | `A661_SELECTED`, `A661_UNSELECTED` | `A661_TRUE` |
| alignment (`Alignment`, where translated) | `A661_LEFT`, `A661_CENTER`, `A661_RIGHT` | any other: `unsupported_value` |
| slider orientation (`Orientation`) | `A661_LEFT_TO_RIGHT`, `A661_RIGHT_TO_LEFT`, `A661_BOTTOM_TO_TOP`, `A661_TOP_TO_BOTTOM` | any other: `invalid_value` |

### Refusal codes

`Refusal::code` is a `RefusalCode`; `refusal_code_name` gives its name.

| Name | Raised by | Refuses |
|---|---|---|
| `unsupported_supplement` | reader | a `supp_version` outside 2 to 7 |
| `unsupported_element` | reader | an element the reader does not take (an extension, a symbol table, a structured property or entry), or one in a place it does not admit |
| `unsupported_attribute` | reader | an attribute the element does not have |
| `missing_property` | reader, translation | a required attribute or property absent; for the translation, `PosX` and `PosY`, and `SizeX` and `SizeY` on a sized type |
| `invalid_value` | reader, translation | a value not of its kind or outside its range; an empty extent; a `pixels_per_unit` that is not finite and above zero |
| `repeated_property` | reader | a property name twice in one model |
| `repeated_ident` | reader | a `WidgetIdent` on two widgets of a layer, a `LayerId` on two layers |
| `unknown_widget_type` | reader | a type that is no widget type of Supplements 2 to 7 |
| `widget_type_not_in_supplement` | reader | a type the DF's supplement does not have |
| `child_not_admitted` | reader | a child widget inside a type that holds none |
| `unsupported_widget_type` | translation | a type whose status is not translated |
| `unsupported_property` | translation | a property, or an array property, the type does not take; a `prop` for an array property or an `arrayprop` for a scalar one |
| `unsupported_value` | translation | a value the form cannot express: a shown legend, an alignment other than left, center or right |

### A complete DF

This DF uses seven of the translated types: six widgets inside one panel of one layer. It
holds every required property and only properties those types take.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<a661_df name="Cabin lights" library_version="0" supp_version="6">
  <model>
    <prop name="ApplicationId" value="7"/>
  </model>
  <a661_layer name="main">
    <model>
      <prop name="LayerId" value="1"/>
      <prop name="ContextNumber" value="0"/>
      <prop name="Width" value="10000"/>
      <prop name="Height" value="5000"/>
    </model>
    <a661_widget name="frame" type="A661_PANEL">
      <model>
        <prop name="WidgetIdent" value="1"/>
        <prop name="Enable" value="A661_TRUE"/>
        <prop name="Visible" value="A661_TRUE"/>
        <prop name="PosX" value="0"/>
        <prop name="PosY" value="0"/>
        <prop name="SizeX" value="10000"/>
        <prop name="SizeY" value="5000"/>
        <prop name="StyleSet" value="1"/>
      </model>
      <a661_widget name="title" type="A661_LABEL">
        <model>
          <prop name="WidgetIdent" value="10"/>
          <prop name="Visible" value="A661_TRUE"/>
          <prop name="PosX" value="500"/>
          <prop name="PosY" value="4000"/>
          <prop name="SizeX" value="4000"/>
          <prop name="SizeY" value="700"/>
          <prop name="Alignment" value="A661_LEFT"/>
          <prop name="LabelString" value="CABIN"/>
        </model>
      </a661_widget>
      <a661_widget name="all-on" type="A661_PUSH_BUTTON">
        <model>
          <prop name="WidgetIdent" value="11"/>
          <prop name="Enable" value="A661_TRUE"/>
          <prop name="Visible" value="A661_TRUE"/>
          <prop name="PosX" value="500"/>
          <prop name="PosY" value="3000"/>
          <prop name="SizeX" value="3000"/>
          <prop name="SizeY" value="800"/>
          <prop name="StyleSet" value="8"/>
          <prop name="Alignment" value="A661_CENTER"/>
          <prop name="LabelString" value="ALL ON"/>
        </model>
      </a661_widget>
      <a661_widget name="reading" type="A661_CHECK_BUTTON">
        <model>
          <prop name="WidgetIdent" value="12"/>
          <prop name="Enable" value="A661_TRUE"/>
          <prop name="Visible" value="A661_TRUE"/>
          <prop name="PosX" value="4000"/>
          <prop name="PosY" value="3000"/>
          <prop name="SizeX" value="3000"/>
          <prop name="SizeY" value="800"/>
          <prop name="CheckButtonState" value="A661_UNSELECTED"/>
          <prop name="LabelString" value="READING"/>
        </model>
      </a661_widget>
      <a661_widget name="dimmer" type="A661_SLIDER">
        <model>
          <prop name="WidgetIdent" value="13"/>
          <prop name="Enable" value="A661_TRUE"/>
          <prop name="Visible" value="A661_TRUE"/>
          <prop name="PosX" value="500"/>
          <prop name="PosY" value="2000"/>
          <prop name="SizeX" value="6000"/>
          <prop name="SizeY" value="800"/>
          <prop name="MinValue" value="0"/>
          <prop name="MaxValue" value="100"/>
          <prop name="Value" value="60"/>
          <prop name="MajorTickInterval" value="10"/>
          <prop name="Orientation" value="A661_LEFT_TO_RIGHT"/>
        </model>
      </a661_widget>
      <a661_widget name="scene" type="A661_COMBO_BOX">
        <model>
          <prop name="WidgetIdent" value="14"/>
          <prop name="Enable" value="A661_TRUE"/>
          <prop name="Visible" value="A661_TRUE"/>
          <prop name="PosX" value="500"/>
          <prop name="PosY" value="1000"/>
          <prop name="SizeX" value="4000"/>
          <prop name="SizeY" value="800"/>
          <prop name="SelectedEntry" value="1"/>
          <arrayprop name="EntryList">
            <entry value="DAY"/>
            <entry value="NIGHT"/>
            <entry value="BOARDING"/>
          </arrayprop>
        </model>
      </a661_widget>
      <a661_widget name="minutes" type="A661_EDIT_BOX_NUMERIC">
        <model>
          <prop name="WidgetIdent" value="15"/>
          <prop name="Enable" value="A661_TRUE"/>
          <prop name="Visible" value="A661_TRUE"/>
          <prop name="PosX" value="5000"/>
          <prop name="PosY" value="1000"/>
          <prop name="SizeX" value="3000"/>
          <prop name="SizeY" value="800"/>
          <prop name="MinValue" value="0"/>
          <prop name="MaxValue" value="120"/>
          <prop name="Value" value="30"/>
          <prop name="TicsFine" value="5"/>
          <prop name="LegendRemoved" value="A661_TRUE"/>
        </model>
      </a661_widget>
    </a661_widget>
  </a661_layer>
</a661_df>
```

Its objects' stable IDs are `a661.ua7.layer1` for the layer and
`a661.ua7.layer1.w1`, `.w10` to `.w15` for the widgets. With the default
`first_entry_index` of 1, `SelectedEntry` 1 selects `DAY`, index 0 of the
combo box.

## Translating to a form

```cpp
gui_forms::a661::TranslationOptions options{};   // 0.048 px per unit, first entry 1
const gui_forms::a661::Translation translation =
    gui_forms::a661::translate_definition(*definition, options);
const gui_forms::a661::TranslatedForm* form = translation.form();
// (*form).form_text: a .form document; (*form).table: the address table.
```

The form is one `form` whose root panel holds one panel per layer, each at
the window's origin with its layer's `Width` and `Height`, and the layer's
widgets in document order. ARINC 661 places a widget from its parent's
bottom-left corner with y upwards; the form places it from the top left
with y downwards, scaled by `pixels_per_unit`. A widget's `StyleSet`
becomes the class `a661-style-<n>` and its type the class
`a661-<type>` (`a661-push-button`), for the theme; the form carries no
font or color.

Every object's stable ID is a function of its address alone:
`a661.ua<application>.layer<layer>` for a layer and
`a661.ua<application>.layer<layer>.w<ident>` for a widget. The IDs are
unique across the applications of one display and do not change when
other widgets are added, removed or reordered.

The address table has one entry per layer and widget, sorted by address:
its stable ID, ARINC 661 and GUI.Forms types, the parameters an
application may set (with the property each sets), the events it raises
(with the interaction each comes from), and the properties the form does
not express, as written (fonts, color indices, pictures, focus motion,
entry validation).

The translation writes nothing for a definition with refusals, a widget
type that is not translated, a property its type does not have, or a value
the form cannot express (a numeric edit box with its legend shown, an
alignment other than left, center or right). Every refusal is reported together.

### What each translated type admits

Each translated type takes exactly the properties listed for it; any other
property is `unsupported_property`. Most types share these:

| Property | Effect |
|---|---|
| `WidgetIdent` | the widget's address and stable ID |
| `Enable` | flag → `enabled` |
| `Visible` | flag → `visible` |
| `PosX`, `PosY`, `SizeX`, `SizeY` | the widget's `bounds` (placed), scaled by `pixels_per_unit`; y is flipped from the parent's bottom edge |
| `StyleSet` | the class `a661-style-<n>` |
| `NextFocusedWidget` | the address table's `next_focus`; no effect on the form |
| `LabelString` | text → `text` |

A property marked *recorded* below is kept in the address table entry's
`recorded` list as written and has no effect on the form. The parameters an
application may set through `Display::set_parameter` are the properties routed
as a flag, a selection state, a text, a decimal or an entry index: `Enable`,
`Visible`, `LabelString`, `String`, `CheckButtonState`, `InnerState`,
`MinValue`, `MaxValue`, `Value`, `TicsFine`, `MajorTickInterval` and
`SelectedEntry`, on the types that take them. `Alignment` and `Orientation` set
a form property and are not parameters.

`auto-size="false"` in the Control column is written in the placed layout only.

| ARINC 661 type | Control | Takes | Raises |
|---|---|---|---|
| `A661_PANEL` | `panel` | `WidgetIdent`, `Enable`, `Visible`, `PosX`, `PosY`, `SizeX`, `SizeY`, `StyleSet` | |
| `A661_BASIC_CONTAINER` | `panel` | `WidgetIdent`, `Enable`, `Visible`, `PosX`, `PosY`; no size: it extends to its parent's far edges | |
| `A661_LABEL` | `label`, `auto-size="false"` | `WidgetIdent`, `Visible`, `PosX`, `PosY`, `SizeX`, `SizeY`, `StyleSet`, `LabelString`; `Alignment` → `alignment` (`start`, `center`, `end`); `RotationAngle` → `rotation` (degrees, the text turned about the box's center; the box and the layout are unchanged, and the painted outsets grow to the turned text); recorded: `Anonymous`, `MaxStringLength`, `MotionAllowed`, `Font`, `ColorIndex` | |
| `A661_PUSH_BUTTON` | `button`, `auto-size="false"` | the shared set, `LabelString`; `Alignment` → `text-alignment` (`middle-left`, `middle-center`, `middle-right`); recorded: `MaxStringLength`, `AutomaticFocusMotion`, `EntryValidation` | `A661_EVT_SELECTION` |
| `A661_PICTURE_PUSH_BUTTON` | `button`, `auto-size="false"` | as `A661_PUSH_BUTTON`; recorded also: `PictureReference`, `PicturePosition` | `A661_EVT_SELECTION` |
| `A661_CHECK_BUTTON` | `check-box`, `auto-size="false"` | the shared set, `LabelString`; `CheckButtonState` → `checked`; `Alignment` → `text-alignment`; recorded: `MaxStringLength`, `AutomaticFocusMotion`, `PicturePosition`, `EntryValidation` | `A661_EVT_STATE_CHANGE` |
| `A661_TOGGLE_BUTTON` | `check-box`, `auto-size="false"` | the shared set; `String` → `text`; `InnerState` → `checked`; `Alignment` → `text-alignment`; recorded: `MaxStringLength`, `AlternateFlag`, `AutomaticFocusMotion`, `AlternateString`, `EntryValidation` | `A661_EVT_STATE_CHANGE` |
| `A661_SLIDER` | `track-bar` | the shared set; `MinValue` → `minimum`, `MaxValue` → `maximum`, `Value` → `value`, `MajorTickInterval` → `tick-frequency`; `Orientation` `A661_RIGHT_TO_LEFT` → `right-to-left="yes"`, `A661_BOTTOM_TO_TOP` → `orientation="vertical"` (a range control's), `A661_TOP_TO_BOTTOM` → `orientation="vertical" reversed="true"` (`reversed` is the track bar's); recorded: `ShowMajorLabels`, `Alignment`, `AutomaticFocusMotion`, `LsbMultiple`, `MinorTickMultiple`, `MajorTickReference`, `EntryValidation` | `A661_EVT_VALUE_CHANGE` |
| `A661_COMBO_BOX` | `combo-box` | the shared set; `EntryList` (an `arrayprop`) → `items`; `SelectedEntry` → `selected-index`, less `first_entry_index` (−1 below it); recorded: `SelectingAreaWidth`, `SelectingAreaHeight`, `MaxNumberOfEntries`, `NumberOfEntries`, `MaxStringLength`, `OpeningEntry`, `Alignment`, `OpeningMode`, `AutomaticFocusMotion`, `EntryValidation` | `A661_EVT_SEL_ENTRY_CHANGE` |
| `A661_EDIT_BOX_TEXT` | `text-box` | the shared set, `LabelString`; recorded: `StartCursorPos`, `MaxStringLength`, `AutomaticFocusMotion`, `ReportAllChanges`, `Alignment`, `EntryValidation` | the four edit box events |
| `A661_EDIT_BOX_NUMERIC` | `numeric-up-down` | the shared set; `MinValue` → `minimum`, `MaxValue` → `maximum`, `Value` → `value`, `TicsFine` → `increment`; `Alignment` → `text-alignment` (`start`, `center`, `end`); `LegendRemoved` only as `A661_TRUE`; recorded: `TicsCoarse`, `LegendAreaSizeX`, `StartCursorPosByte`, `MaxFormatStringLength`, `MaxLegendStringLength`, `LegendPosition`, `AutomaticFocusMotion`, `ReportAllChanges`, `NumericKeyFlag`, `CyclicFlag`, `FormatString`, `LegendString`, `EntryValidation` | the four edit box events |
| `A661_SCROLL_LIST` | `list-box` | the shared set; `LabelStringArray` (an `arrayprop`) → `items`; `EnableArray` (an `arrayprop`) recorded; recorded: `MaxNumberOfEntries`, `NumberOfEntries`, `SelectedEntry`, `MaxStringLength`, `FirstAccessibleEntry`, `FirstVisibleEntry`, `ShiftFirstVisibleEntry`, `VerticalScroll`, `Alignment`, `FlagReportVisibleEntry`, `AutomaticFocusMotion`, `DefaultStyleText` | `A661_EVT_SEL_ENTRY_CHANGE`, `A661_EVT_FIRST_VIS_ENTRY_CHANGE` |
| `A661_PICTURE` | `picture-box` | `WidgetIdent`, `Visible`, `PosX`, `PosY`, `SizeX`, `SizeY`, `StyleSet`; recorded: `Anonymous`, `PictureReference` | |
| `A661_ACTIVE_AREA` | `panel` | the shared set; recorded: `AutomaticFocusMotion` | `A661_EVT_SELECTION` |

"The shared set" is `WidgetIdent`, `Enable`, `Visible`, `PosX`, `PosY`, `SizeX`,
`SizeY`, `StyleSet` and `NextFocusedWidget`. Every type but
`A661_BASIC_CONTAINER` needs all four of `PosX`, `PosY`, `SizeX` and `SizeY`
(`missing_property`); the basic container needs `PosX` and `PosY`. Every
widget's element also carries the class `a661-` followed by its type without
`A661_`, lowercased, with each `_` as `-` (`a661-push-button`). A layer carries
the class `a661-layer`. The four edit box events
are `A661_EVT_EDITBOX_OPENED`, `A661_EVT_STRING_CHANGE`,
`A661_EVT_STRING_CONFIRMED` and `A661_EVT_STRING_CHANGE_ABORTED`.

`SelectedEntry` and the entry events count from `first_entry_index`, 1 by
default with 0 meaning no entry, which is how the sample DFs write them.

### Placed or flowed, window or control tree

| Option | Value | The form |
|---|---|---|
| `layout` | `TranslationLayout::placed` (default) | each widget at its DF position and size, in absolute bounds: the DF's display reproduced; text that grows with the text scale is clipped by the DF's sizes |
| `layout` | `TranslationLayout::flow` | the layers as flex columns and the containers as wrapping flex rows, in document order; a widget with a natural size (text, list, slider) takes it and follows the text scale; a picture or active area keeps its DF size, scaled by `pixels_per_unit` as the placed layout's bounds are, as its item style's `width` and `height`. Positions are still checked |
| `root` | `TranslationRoot::form` (default) | a `form`, for `load_form_document_window` or the form compiler's window class |
| `root` | `TranslationRoot::control` | the display panel alone (`a661.ua<A>.display`), for `load_form_document_controls`, to mount in a page or window the program already has |

```cpp
gui_forms::a661::TranslationOptions options{};
options.layout = gui_forms::a661::TranslationLayout::flow;
options.root = gui_forms::a661::TranslationRoot::control;
const gui_forms::a661::Translation translation = gui_forms::a661::translate_definition(*definition, options);
const std::string& text = (*translation.form()).form_text;
gui_forms::FormDocumentControls loaded = gui_forms::load_form_document_controls(
    gui_forms::FormDocumentSchema::registry(), "ua1.form", 8U, text.data(), text.size());
(*page).add_child(loaded.root());
```

Placed is Windows Forms' designer model (absolute `Location` and `Size`);
flow is the WPF and HTML model (`StackPanel`/`WrapPanel`, flexbox). A
certified CDS reproduces the DF placed; a demonstration or a resizable
tool display flows it.

## Connecting the application

```cpp
// window: the form loaded (load_form_document_window, or a class the
// form compiler wrote).
std::unique_ptr<gui_forms::a661::Display> display =
    std::make_unique<gui_forms::a661::Display>(*(*window).root(), (*form).table);
(*display).set_event_sink(&on_widget_event, &application);

gui_forms::a661::Address address{};
address.application = 1U;
address.layer = 1U;
address.widget = 12U;
const gui_forms::a661::ParameterOutcome outcome = (*display).set_parameter(
    address, "LabelString", gui_forms::a661::ParameterValue::text("ARM"));
```

`Display` attaches once to the controls whose stable IDs the table names
and subscribes to the interactions their entries route; nothing is looked
up per event. A crew action reaches the sink as a `WidgetEvent`: the
address, the ARINC 661 event, and its payload (a selection state, an entry
index, a value or a text).

A change made through `set_parameter` raises no event, as a CDS does not
echo a UA's own write; `suppressed_echoes()` counts what such writes
caused. Program code that changes a control directly is not an
application write and raises the event as crew input would.

Every translated widget raises exactly the events the J661 data lists for
its type (`widget_events`):

| ARINC 661 event | Widget | From | Payload |
|---|---|---|---|
| `A661_EVT_SELECTION` | push and picture push button | `clicked` (pointer, key, access key) | none |
| `A661_EVT_SELECTION` | active area | `click` (pointer) | none |
| `A661_EVT_STATE_CHANGE` | check and toggle button | `checked_changed` | state |
| `A661_EVT_VALUE_CHANGE` | slider | `value_changed` | value |
| `A661_EVT_SEL_ENTRY_CHANGE` | combo box, scroll list | `selected_index_changed` | entry |
| `A661_EVT_FIRST_VIS_ENTRY_CHANGE` | scroll list | `ListBox::top_index_changed` | entry |
| `A661_EVT_EDITBOX_OPENED` | text and numeric edit box | the field takes focus | none |
| `A661_EVT_STRING_CHANGE` | text and numeric edit box | Enter on a changed text, or any Enter with `ReportAllChanges`; a change outside a session (spin button, program code) | text |
| `A661_EVT_STRING_CONFIRMED` | text and numeric edit box | Enter on an unchanged text | text |
| `A661_EVT_STRING_CHANGE_ABORTED` | text and numeric edit box | Escape, or focus leaving before Enter; the opening text is put back | text (the opening one) |

An edit box is an edit session the display keeps over the control's text
field (a `TextBox`, or a `NumericUpDown`'s field), as a CDS keeps one:
keystrokes inside the session raise nothing; Enter validates and Escape
aborts. The display sets the text box's `accepts_enter` and
`accepts_escape`, so the keys end the session and do not reach the
window's accept and cancel buttons. A numeric box's text is its value
written shortest (`12000`, `118.5`).

## Addressing from MCP

While a `Display` lives, the program serves three model tools and one
inspect section over every display whose root is in the call's window
(`gui_forms/automation/tools/model_tools.hpp`):

| Tool | Access | Arguments | Answers |
|---|---|---|---|
| `a661_address` | read | `application`, `layer`, `widget` (or `address`: `a661.ua1.layer2.w10`) | the widget's stable ID (the target `snapshot`, `act` and `text` take), its ARINC 661 and GUI.Forms types, whether attached, each parameter with its property and current value, each event with its code and payload kind; for a layer (no widget), its widgets |
| `a661_set_parameter` | acting, settles | an address, `parameter`, `value` (flag, number or text) | `applied`, or `not_found`, `invalid_arguments` (no such parameter, value refused), `stale_identity` |
| `a661_events` | read | none | the crew events of the window's displays, oldest first, at most 64 per display: address, stable ID, event, payload |
| inspect `a661` | read | | each display's layers and widgets with their types |

A model writes through `a661_set_parameter` as the application does: no
event follows. A model's `act` on a widget's stable ID is crew input and
raises the widget's events.

## The widget map

`widget_types()` holds every widget type of the data with its code, the
supplements that have it, and its status. **translated**: a stock control,
written by the translation. **composite**: stock controls composed, or one
with geometry the form must declare. **new control**: a control or painter
GUI.Forms does not have. **service**: no visual of its own, an in-process
service of the display. **map**: the map widgets; GUI.Forms has no map
control. Every status but translated is refused by the translation.

| ARINC 661 type | Code | Supplements | Status | GUI.Forms basis | Needs |
|---|---|---|---|---|---|
| `A661_PANEL` | `0xA1F0` | 2+ | translated | `panel` |  |
| `A661_TABBED_PANEL_GROUP` | `0xA330` | 2+ | composite | `tab-control` | its pages' inset is ARINC 661 geometry: the form must declare the strip extent |
| `A661_TABBED_PANEL` | `0xA320` | 2+ | composite | `tab-page` | with its group |
| `A661_BASIC_CONTAINER` | `0xA020` | 2+ | translated | `panel` |  |
| `A661_SIZE_TO_FIT_CONTAINER` | `0xA4A0` | 3+ | composite | `flex-panel` | size from the visible children: a flex panel with ARINC 661 spacing |
| `A661_SHUFFLE_TO_FIT_CONTAINER` | `0xA4B0` | 3+ | composite | `flex-panel` | packs the visible children: a flex panel with ARINC 661 spacing |
| `A661_BLINKING_CONTAINER` | `0xA030` | 2+ | composite | `panel` | blinks on the window's clock (AnimationTimer) |
| `A661_MASK_CONTAINER` | `0xA1C0` | 2+ | composite | `panel` | clips paint and input to a mask |
| `A661_TRANSLATION_CONTAINER` | `0xA360` | 2+ | new control | `panel` | a container that offsets its children's paint and input |
| `A661_ROTATION_CONTAINER` | `0xA2D0` | 2+ | new control | `panel` | a container that rotates its children's paint and input |
| `A661_MUTUALLY_EXCLUSIVE_CONTAINER` | `0xA400` | 2+ | composite | `panel` | shows one child, VisibleChild, at a time |
| `A661_SCROLL_PANEL` | `0xA300` | 2+ | composite | `scrollable-control` | a sheet larger than its frame, with ARINC 661 frame positions |
| `A661_MENU_BAR` | `0xA1D0` | 2+ | composite | `menu-strip` | buttons placed by ButtonPos and ButtonSize |
| `A661_POP_UP_PANEL` | `0xA290` | 2+ | composite | `popup-container-box` | opened by its button |
| `A661_POP_UP_MENU` | `0xA270` | 2+ | composite | `context-menu` | entries from an entry array |
| `A661_POP_UP_MENU_BUTTON` | `0xA280` | 2+ | composite | `drop-down-button` | opens a pop-up menu |
| `A661_POP_UP_PANEL_BUTTON` | `0xA4E0` | 4+ | composite | `drop-down-button` | opens a pop-up panel |
| `A661_COMBO_BOX` | `0xA070` | 2+ | translated | `combo-box` |  |
| `A661_COMBO_BOX_EDIT` | `0xA0E0` | 2+ | composite | `combo-box` | an editable combo box with ARINC 661 confirm and abort events |
| `A661_SCROLL_LIST` | `0xA2F0` | 2+ | translated | `list-box` |  |
| `A661_PUSH_BUTTON` | `0xA2A0` | 2+ | translated | `button` |  |
| `A661_PICTURE_PUSH_BUTTON` | `0xA240` | 2+ | translated | `button` |  |
| `A661_RADIO_BOX` | `0xA2B0` | 2+ | composite | `panel` | its toggle buttons as one radio group |
| `A661_CHECK_BUTTON` | `0xA050` | 2+ | translated | `check-box` |  |
| `A661_TOGGLE_BUTTON` | `0xA340` | 2+ | translated | `check-box` |  |
| `A661_PICTURE_TOGGLE_BUTTON` | `0xA250` | 2+ | composite | `check-box` | a picture and an alternate picture per state |
| `A661_SLIDER` | `0xA440` | 2+ | translated | `track-bar` |  |
| `A661_EDIT_BOX_TEXT` | `0xA0D0` | 2+ | translated | `text-box` |  |
| `A661_EDIT_BOX_MASKED` | `0xA0A0` | 2+ | composite | `masked-text-box` | AlphaMask and NumericMask written as a GUI.Forms mask |
| `A661_EDIT_BOX_MULTILINE` | `0xA0B0` | 2+ | composite | `text-box` | a multi-line box with ARINC 661 lines |
| `A661_EDIT_BOX_NUMERIC` | `0xA0C0` | 2+ | translated | `numeric-up-down` |  |
| `A661_EDIT_BOX_NUMERIC_BCD` | `0xA0C2` | 3+ | new control | `text-box` | packed decimal digits: an edit box of its own |
| `A661_ACTIVE_AREA` | `0xA010` | 2+ | translated | `panel` |  |
| `A661_CURSOR_POS_OVERLAY` | `0xA090` | 2+ | composite | `panel` | reports the cursor position over it |
| `A661_CURSOR_OVER` | `0xA480` | 3+ | composite | `panel` | reports cursor entry and exit |
| `A661_SYMBOL` | `0xA310` | 2+ | new control | `drawing-surface` | the ARINC 661 symbol table, painted by a symbol control |
| `A661_SYMBOL_ANIMATED` | `0xA450` | 2+ | new control | `drawing-surface` | a symbol that animates on the window's clock |
| `A661_GP_LINE` | `0xA120` | 2+ | new control | `drawing-surface` | an ARINC 661 graphics primitive control (line styles, halo, fill index) |
| `A661_GP_LINE_POLAR` | `0xA130` | 2+ | new control | `drawing-surface` | an ARINC 661 graphics primitive control |
| `A661_GP_TRIANGLE` | `0xA150` | 2+ | new control | `drawing-surface` | an ARINC 661 graphics primitive control |
| `A661_GP_ARC_CIRCLE` | `0xA0F0` | 2+ | new control | `drawing-surface` | an ARINC 661 graphics primitive control |
| `A661_GP_CROWN` | `0xA110` | 2+ | new control | `drawing-surface` | an ARINC 661 graphics primitive control |
| `A661_GP_ARC_ELLIPSE` | `0xA100` | 2+ | new control | `drawing-surface` | an ARINC 661 graphics primitive control |
| `A661_GP_RECTANGLE` | `0xA140` | 2+ | new control | `drawing-surface` | an ARINC 661 graphics primitive control |
| `A661_LABEL` | `0xA160` | 2+ | translated | `label` |  |
| `A661_LABEL_COMPLEX` | `0xA170` | 2+ | composite | `text-block` | styled runs within one label |
| `A661_PICTURE` | `0xA200` | 2+ | translated | `picture-box` |  |
| `A661_PICTURE_ANIMATED` | `0xA210` | 2+ | composite | `picture-box` | frames advanced on the window's clock |
| `A661_CONNECTOR` | `0xA080` | 2+ | service |  | routes a layer of another application into this one |
| `A661_DATA_CONNECTOR` | `0xA088` | 6+ | service |  | routes data between applications |
| `A661_FOCUS_LINK` | `0xA490` | 3+ | service |  | a focus edge across layers |
| `A661_BUFFER_FORMAT` | `0xA040` | 2+ | service |  | a parameter buffer's layout |
| `A661_WATCHDOG_CONTAINER` | `0xA460` | 2+ | service | `panel` | a missed-update watchdog on the window's clock |
| `A661_MAPHORZ` | `0xA1B0` | 2+ | map |  | a horizontal map |
| `A661_MAPHORZ_SOURCE` | `0xA1A0` | 2+ | map |  | a horizontal map's source |
| `A661_MAPHORZ_ITEMLIST` | `0xA180` | 2+ | map |  | a horizontal map's items |
| `A661_MAP_LEGACY` | `0xA190` | 2–4 | map |  | Supplements 2 to 4 only |
| `A661_MAPVERT` | `0xA1B2` | 2+ | map |  | a vertical map |
| `A661_MAPVERT_SOURCE` | `0xA1B4` | 2+ | map |  | a vertical map's source |
| `A661_MAPVERT_ITEMLIST` | `0xA1B3` | 2+ | map |  | a vertical map's items |
| `A661_MAP_GRID` | `0xA178` | 2+ | map |  | a map grid |
| `A661_NUMERIC_READOUT` | `0xA406` | 5+ | composite | `label` | a formatted value with a legend |
| `A661_GP_POLYLINE` | `0xA138` | 5+ | new control | `drawing-surface` | an ARINC 661 graphics primitive control |
| `A661_BROADCAST_RECEIVER` | `0xA032` | 5+ | service |  | receives broadcast data |
| `A661_DATA_SCALING_LONG` | `0xA2D8` | 5+ | service |  | scales a long value |
| `A661_DATA_SCALING_ULONG` | `0xA2D9` | 5+ | service |  | scales an unsigned long value |
| `A661_DATA_SCALING_FR180` | `0xA2E0` | 5+ | service |  | scales an angle |
| `A661_MAPHORZ_PANEL` | `0xA189` | 5+ | map |  | a panel in horizontal map coordinates |
| `A661_MAPHORZ_CONTAINER` | `0xA1B8` | 5+ | map |  | a container in horizontal map coordinates |
| `A661_NO_SERVICE_MONITOR` | `0xA4F0` | 2+ | service | `panel` | shows its children when service stops |
| `A661_EXTERNAL_SOURCE` | `0xA188` | 2+ | service | `live-surface` | an external producer's image |
| `A661_MULTI_STATE_BUTTON` | `0xA348` | 6+ | composite | `button` | cycles through a state per legend |
| `A661_GESTURE_AREA` | `0xA1E0` | 6+ | service | `panel` | gesture events from the window's gestures |
| `A661_KEYBOARD_AREA` | `0xA1E1` | 6+ | service | `panel` | key events while it has focus |
| `A661_SCROLL_WHEEL_AREA` | `0xA1E2` | 6+ | composite | `panel` | wheel increments as events |
| `A661_ANIMATION_GROUP` | `0xA1E3` | 6+ | service |  | animations on the window's clock |
| `A661_ANIMATION_ONPARAM` | `0xA1E4` | 6+ | service |  | an animation of one parameter |
| `A661_ANIMATION_ROTATION` | `0xA1E5` | 6+ | service |  | an animated rotation |
| `A661_ANIMATION_SCALE` | `0xA1E6` | 6+ | service |  | an animated scale |
| `A661_ANIMATION_TRANSLATION` | `0xA1E7` | 6+ | service |  | an animated translation |
| `A661_MAPVERT_PANEL` | `0xA1B6` | 6+ | map |  | a panel in vertical map coordinates |
| `A661_MAPVERT_CONTAINER` | `0xA1B5` | 6+ | map |  | a container in vertical map coordinates |
| `A661_MAPHORZ_VERTEXBUFFER` | `0xA1A9` | 6+ | map |  | a horizontal map's vertices |
| `A661_MAP_BOUNDARY` | `0xA1BA` | 6+ | map |  | a map boundary |

Supplement 9 and other sources name types the data does not define, among
them `PagingContainer`, `ScaleContainer`, `LayoutHorizontal`,
`LayoutVertical`, `SymbolPushButton`, `SymbolToggleButton`,
`SelectionListButton`, `Tree`, `Selector`, `PointerRestrictionArea`,
`TouchArea`, `InkArea`, `GpTriangleFan`, `GpTriangleStrip`,
`GpVertexBuffer` and `GpVertexRender`; a DF naming one is refused.
