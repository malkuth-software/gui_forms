# ARINC 661 and GUI.Forms

ARINC 661 lets several user applications (UAs) share a cockpit display
without sharing a windowing toolkit. Each UA names the information it owns
and the operations the crew can request; the cockpit display system (CDS)
draws the widgets, interprets input and reports the resulting actions. A
display survives a change of hardware or appearance as long as those
operations keep their meaning. [Part 1, Supplement 9][p1] defines the UA–CDS
interface and leaves appearance to the display supplier; [Part 2,
Supplement 1][p2] adds a markup language and execution model for components,
appearance and behavior included.

GUI.Forms A661 (`GUIForms::A661`) reads a definition file (DF) into an
indexed model, translates it into a form of stock controls and connects the
loaded form to an application in the same process, by ARINC 661 address
([GUI.Forms A661 definition files](../user/a661-definition-files.md) gives
the API). The application and the display are one program: there is no UA–CDS
protocol, no network and no Part 2 reader. This page covers what an ARINC
661 display requires and how GUI.Forms meets each requirement.

## Who changed a value

A check button shows one check mark whether the UA set its state or the crew
pressed it; only the press is a request from the crew. A display that sends
a command whenever the mark changes returns the application's own update to
it. GUI.Forms A661 separates the two causes at the source:
`Display::set_parameter` writes a parameter and raises no widget event, as a
CDS does not echo a UA's write, and `suppressed_echoes()` counts what such
writes caused. Crew input, and program code that changes a control directly,
raise the event.

GUI.Forms' own interaction record cannot make that distinction afterwards. In
a windowless test a property write, `perform_click()` and a pointer press and
release on the same `CheckBox` each produced one `checked_changed`; a second
write of `true` produced none. The [mockup recorder](../user/mockups.md#handlers-and-events)
records after the state changes, when the cause is gone, and a binding can
refuse an edit, so a record of the press alone would report a change that
never happened. `Display` keeps the cause by scope instead: a control's
change notification is synchronous with its write, so the scope of
`set_parameter` covers every notification that write causes, and a
notification outside it is crew input.

## What a definition file carries

The public [J661 distribution][j661] holds `ARINC_WidgetSet1.xml`: UA 1 has
layer 56, whose panel holds four push buttons. Button 51 names 53 as its
next focus target. The bottom buttons sit at a vertical position of 0 and
the top two at 8,500 in a layer 10,000 units high. ARINC 661 places a widget
from its parent's bottom-left corner with y upward; a GUI.Forms form places
it from the top left with y downward, scaled by `pixels_per_unit`. In a
480-unit square, button 51 lands at `(0, 408)`, `168 × 72`: its top edge is
`(10000 − 0 − 1500) × 480 / 10000`. Inverting the position alone puts the
whole button below the panel.

| DF information | GUI.Forms A661 | Present limit |
|---|---|---|
| Application, layer and widget identity | stable ID `a661.ua<A>.layer<L>.w<W>`, a function of the address alone; the address table, sorted by address; `Display` borrows the controls | a control removed from the tree refuses its parameters (`stale_widget`) and raises nothing |
| Parent and child relationships | widgets in document order under one panel per layer | a child of a widget type that holds none is refused |
| Position and size | absolute bounds (`TranslationLayout::placed`) or flex rows and columns (`flow`) | a rotated label and a vertical slider are refused |
| Parameters | the parameters an application can set, each with the property it sets | structured properties and coordinate arrays are refused |
| Style, fonts, pictures, colors | the classes `a661-style-<n>` and `a661-<type>` for the theme | the form carries no font or color; the table lists what it does not express |
| Focus and extensions | listed in the table as not expressed | focus links and extensions are refused |

Every refusal carries its line and column, and the translation writes nothing
while any remain. A DF's XML form is read; the binary form is not, because
the J661 data gives each widget's creation structure and block codes but not
the DF and layer block headers or the widget creation command. A refused
form leaves the displayed tree in place, as a refused
[mockup reload](../user/mockups.md#hot-reload) does.

## An event name does not determine its payload

In J661's [widget metadata][meta] one event name carries different
representations:

| Widget | Event | Payload |
|---|---|---|
| `PushButton` | `A661_EVT_SELECTION` | empty |
| `MapHorz_ItemList` | `A661_EVT_SELECTION` | unsigned 16-bit value |
| `CheckButton` | `A661_EVT_STATE_CHANGE` | unsigned byte carrying the state |
| `Slider` | `A661_EVT_VALUE_CHANGE` | `ulong` in J661's type vocabulary |

The encoder follows the widget type and event, and the representation comes
from the protocol's type dictionary: a C++ type of a similar name can have a
different width. An edit box separates a change to its buffer, confirmation
and cancellation; GUI.Forms A661 keeps an edit session over the text field
and raises `A661_EVT_STRING_CHANGE`, `A661_EVT_STRING_CONFIRMED` and
`A661_EVT_STRING_CHANGE_ABORTED` for the three
([the event table](../user/a661-definition-files.md#connecting-the-application)).

## Part 1 coverage

The J661 data defines 84 widget types, and `widget_types()` gives each a
status:

| Status | Types | Meaning |
|---|---:|---|
| translated | 14 | a stock control the translation writes |
| composite | 25 | stock controls composed, or geometry the form must declare |
| new control | 13 | a control or painter GUI.Forms does not have (symbols, graphics primitives, rotation and translation containers) |
| service | 18 | no visual of its own (connectors, focus links, data scaling, watchdogs, animations) |
| map | 14 | the map widgets; GUI.Forms has no map control |

The translation refuses every status but translated. The
<a href="../_static/arinc661.html">widget inventory</a> covers 118 candidate
names against a working total of [120 widgets][count] for Supplement 9; the
public sources leave two identities unresolved. J661 gives metadata for 83 of
them; the rest come from the [SCADE library appendix][scade], [release
notes][notes] and [supplement descriptions][s7]. A DF naming a Supplement 9
type that the data does not define is refused. Map items, extensions and
symbol commands are separate vocabularies: the sampled J661 file has 48, 11
and 20 records of them.

| Part 1 subject | GUI.Forms mechanism | What decides equivalence |
|---|---|---|
| Definition loading | bounded XML reader, indexed model, refusals with position | the same addresses, defaults, references and errors from XML and binary forms of one DF |
| Layers | one panel per layer, focus scopes, overlays | visibility, activation and focus apart; a layer withdrawn during capture |
| Parameter access | `Display::set_parameter`, `ParameterOutcome` | lengths, queries, unsupported operations and recovery |
| Arrays and counts | checked views and batched changes | contents and count delivered in either order; no index past initialized data |
| Interaction | pointer capture, [key routing](../user/input-and-focus.md), touch | keyboard, pointer and touch apart; visibility changed between press and release |
| Text and numeric entry | text boxes, masks, `NumericUpDown` | encoded length against visible characters; packed decimals (status: new control) |
| Graphics and external images | drawing surfaces, [live surfaces](../user/live-surfaces.md) | which symbol-table or vertex revision each draw consumes |
| Time and supervision | [window clocks](../user/time-threads-and-first-frame.md) and timers | a paused animation clock never suspends a watchdog |
| Resource limits | [fixed memory](strict_forms.md), `XmlLimits` | layer, string, item and event budgets exhausted independently |

## Part 2 and the control language

A GUI.Forms `.control` document is the nearest counterpart to a Part 2
component: it declares typed properties and events, combines parts and
children, publishes visual states, defines commands and binds input to them,
and its expression grammar ({src}`src/core/control_language/control_expression/control_expression.hpp`) covers conditions,
arithmetic, geometry and references to local parts and properties. A `.form`
places instances; the theme decides their look. GUI.Forms reads no UIML.

| UIML subject | `.control` counterpart | Not represented |
|---|---|---|
| Group, rectangle, text and image | child controls, parts, drawing primitives | image tint and border images as UIML defines them |
| Component interface | composite declarations, bindings, typed events | UIML's input/output initialization order |
| Relations and properties | expressions, commands, state predicates | getter and setter side effects |
| State machines and input | state predicates with focus, pointer and gesture routes | explicit transition tables with guards and reentry |
| Scripts and libraries | none | executable content of any kind |

## Pocket Reference

The devkit's Pocket Reference opens `.form` files through Mockup Factory. Its
ARINC 661 specimen projects the panel and six controls of J661's 28-widget
example and keeps all 28 source addresses in its record. The Gallery's
`avionics-panel` and the other bridge pages hold one ARINC 661-style panel
each ([OpenBridge controls in GUI.Forms](openbridge-mapping.md)).
Equivalence with a reference CDS is shown per widget by the same sequence of
application updates and input actions on both, compared state and ordered
reports after every step, steps that produce nothing included
([High-integrity software engineering](assurance.md)).

[p1]: https://saemobilus.sae.org/standards/arinc661p1-9-661p1-9-cockpit-display-system-interfaces-user-systems-part-1-avionics-interfaces-basic-symbology-behavior
[p2]: https://saemobilus.sae.org/standards/arinc661p2-1-661p2-1-cockpit-display-system-interfaces-part-2-user-interface-markup-language-uiml
[j661]: https://sourceforge.net/projects/j661/files/Version%201.8.1b2/
[meta]: https://j661.sourceforge.net/articles/article_widgetmeta.html
[scade]: https://ansyshelp.ansys.com/public/Views/Secured/SCADE/v251/en/PDFS/SCADE%20ARINC%20Help%20Resources/Manuals/UA%20Page%20Creator%20User%20Manual/UserManual_ARC-PC-UM-25.pdf#page=153
[notes]: https://ansyshelp.ansys.com/public/Views/Secured/corp/v261/en/pdf/Ansys_Release_Notes.pdf#page=350
[s7]: https://www.intertekinform.com/en-gb/standards/arinc-661-p1-2019-supp-7-98550_saig_arinc_arinc_2729790/
[count]: https://aerospace-innovations.com/making-sense-of-the-arinc-661-standard/
