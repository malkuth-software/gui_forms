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
Supplement 9 widget types are added as their definitions become available;
until then a DF naming one is refused.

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
the widget creation command, so a binary reader into the same model waits
for that text.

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
font or colour.

Every object's stable ID is a function of its address alone:
`a661.ua<application>.layer<layer>` for a layer and
`a661.ua<application>.layer<layer>.w<ident>` for a widget. The IDs are
unique across the applications of one display and do not change when
other widgets are added, removed or reordered.

The address table has one entry per layer and widget, sorted by address:
its stable ID, ARINC 661 and GUI.Forms types, the parameters an
application may set (with the property each sets), the events it raises
(with the interaction each comes from), and the properties the form does
not express, as written (fonts, colour indices, pictures, focus motion,
entry validation).

The translation writes nothing for a definition with refusals, a widget
type that is not translated, a property its type does not have, or a value
the form cannot express (a rotated label, a vertical slider, a numeric
edit box with its legend shown). Every refusal is reported together.

`SelectedEntry` and the entry events count from `first_entry_index`, 1 by
default with 0 meaning no entry, which is how the sample DFs write them.

### Placed or flowed, window or control tree

| Option | Value | The form |
|---|---|---|
| `layout` | `TranslationLayout::placed` (default) | each widget at its DF position and size, in absolute bounds: the DF's display reproduced; text that grows with the text scale is clipped by the DF's sizes |
| `layout` | `TranslationLayout::flow` | the layers as flex columns and the containers as wrapping flex rows, in document order; a widget with a natural size (text, list, slider) takes it and follows the text scale; a picture or active area keeps its DF size. Positions are still checked |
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
service of the display. **map**: the map widgets, until a map control
exists. Every status but translated is refused by the translation.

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
`GpVertexBuffer` and `GpVertexRender`. They join the map when their
definitions do.
