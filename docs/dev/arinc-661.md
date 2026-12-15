# ARINC 661 and GUI.Forms

Two applications can share a cockpit display without sharing a windowing toolkit. Each application identifies the information it owns and the operations the crew can request. The cockpit display system (CDS) draws the controls, interprets input and reports the resulting actions. An application can survive a change of display hardware or appearance if those operations retain their meaning.

Consider a check button. The application can set its state to indicate that a function is selected. A crew member can select the same function by pressing the button. Both paths put a check mark in the same place. Only the second begins with a request from the crew. A display that sends a command whenever the check mark changes can return the application's own update to it.

This distinction determines how to import a display into GUI.Forms. The [form](../user/forms.md) describes the objects and their arrangement. The [theme](../user/theme-language.md) draws their parts. A separate description must preserve who can change each value, which actions cause reports and what information each report carries.

[Part 1, Supplement 9][p1] defines the interface between the user application (UA) and the CDS. The display supplier has considerable latitude over appearance. [Part 2, Supplement 1][p2] provides a language and an execution model for specifying components, including their appearance and behavior. An installation can implement a Part 1 control directly in GUI.Forms. Reading a Part 2 component definition is a separate capability.

## What a definition file has to preserve

The public [J661 distribution][j661] contains a definition file named `ARINC_WidgetSet1.xml`. Application 1 has a layer numbered 56. A panel on that layer contains four push buttons. Button 51 names 53 as its next focus target. In the source the bottom buttons have a vertical position of zero. The two top buttons have a position of 8,500 in a layer 10,000 units high.

A 480-unit square preview of this layer puts button 51 at `(0, 408)` with size `168 × 72`. Its lower edge is at 480. For this unrotated rectangle the top edge is `(10000 − 0 − 1500) × 480 / 10000`. Inverting the position alone would put the whole button below the panel.

The following fragment comes from a GUI.Forms mockup of this example.

```xml
<scaled-panel id="ua1.layer56" placement="absolute" design-size="480 480">
  <button id="ua1.layer56.w51" bounds="0 408 168 72"
          text="CLICK ME!" classes="style0" on-clicked="selection"/>
</scaled-panel>
```

An ARINC 661 layer places its widgets by position, so the layer's container
writes `placement="absolute"`.

The stable ID lets a reader find this object in the running tree. A translator must also preserve its numeric address, the loaded definition, the widget type and the focus reference. A replacement definition might reuse all three numbers. A delayed event from the old button still belongs to the old definition.

| Source information | Representation in GUI.Forms | Additional work at import |
|---|---|---|
| Application, layer, context and widget identity | Stable ID, retained object and a lookup table | Bind the application to its connection. Resolve each reference in its declared scope. Distinguish successive loads. |
| Parent and child relationships | Ordered children in a form | Resolve cross-references after indexing. Validate permitted parent types, anonymous elements and references that cross layers. |
| Position, size, rotation and clipping | Bounds, layout and drawing transforms | Retain original units and anchors. Compose transforms before rounding. Use the inverse transform and the same clip for input. |
| Initial parameters | Typed form attributes and bindings | Preserve encoded type, limits, defaults and supplement. Separate initial values from parameters the UA may write later. |
| Style, text, pictures and symbols | Theme roles, fonts, images and drawing resources | Resolve indices against the installation's resource tables. An unknown style or symbol needs a diagnostic with the original address. |
| Focus, navigation and extensions | Focus scopes, tab order and input routes | Preserve explicit links and extension data. Source order alone cannot express the link from 51 to 53. |

The existing [form reader](../user/forms.md#refusals) checks a GUI.Forms document against its schema. A definition file needs its own reader. The proposed import path reads the XML representation into an indexed model, validates it, and produces a form and a companion description of the external interface. A binary reader can produce the same model. Each reader needs tests against its own source format.

A preview can show the controls it understands if it lists every omission. An operational load must reject an unsupported required construct before replacing the displayed tree. GUI.Forms already preserves the previous tree on a refused [mockup reload](../user/mockups.md#hot-reload). The address table, resource references and event routes must change with the tree.

## The conversation with an application

The [J661 protocol description][protocol] distinguishes requests to a layer and writes to widgets from layer notifications and widget events. A window can contain more than one such conversation.

| Direction | Example | What the implementation needs to know |
|---|---|---|
| UA to CDS | Request a layer or move focus to a widget | Which application owns the layer, what the display manager permits and where focus can move. |
| CDS to UA | Report layer activation or request reinitialization | Which state has actually taken effect and which data must be supplied again. |
| UA to CDS | Change a label, enable a button or update a list | The target's current definition, the writable parameter, its representation and its relationship to other parameters. |
| CDS to UA | Report a selection, an edited string or a state change | The cause, target, event type, payload and order relative to other effects of that input. |

### A state change and a selection

In a windowless GUI.Forms test, a property write, a programmatic activation and a pointer press and release on widget 57 produced the same `checked_changed` interaction. The recorder supplied the handler name, stable ID, interaction and sequence number.

| Operation | Recorded result | Information available to the caller |
|---|---|---|
| Write `checked = true` to the unchecked control | One change | The code applying the update knows its origin. |
| Write `true` a second time | No change | The property already holds that value. |
| Reset, then call `perform_click()` | One change on activation | A program can invoke the same activation path as an input device. |
| Press and release over the checked control | One change | The input route knows which device and action began the change. |

The [mockup recorder](../user/mockups.md#handlers-and-events) records the interaction after the state changes. At that point its record alone cannot answer who requested the change. The implementation of [CheckBox][check] also permits a binding to refuse an edit. Recording only the original press would report a change that might never occur.

The adapter needs the origin of each operation through completion. Keep the initiating request, target generation and input sequence together. At the actual state transition, copy the accepted value into an outgoing record if the widget's reporting rule calls for one. Deliver the record in order. A callback may already have changed the control again by the time delivery occurs.

A single flag that mutes all events during an update loses information when a callback starts a second operation. A nested operation needs its own cause. The first regression test should apply a UA write, reenter another control, then complete the original write. Compare both output streams, including absence of an unintended echo.

### An event name does not determine its payload

In J661's [widget metadata][meta], two selections have different representations.

| Source widget | Event | Payload in the sampled definition |
|---|---|---|
| `PushButton` | `A661_EVT_SELECTION` | Empty |
| `MapHorz_ItemList` | `A661_EVT_SELECTION` | Unsigned 16-bit value |
| `CheckButton` | `A661_EVT_STATE_CHANGE` | Unsigned byte carrying the state |
| `Slider` | `A661_EVT_VALUE_CHANGE` | `ulong` in J661's type vocabulary |

Select the encoder by the active profile, widget type and event. Obtain the representation from the protocol type dictionary. A C++ host type with a similar name can have a different width. An edit box adds another distinction. A change to the editing buffer, confirmation and cancellation have separate meanings. Test all three with the same visible text.

## Part 1 coverage

[Controls and theme capabilities](control-capabilities.md) considers the implementation and presentation of each candidate separately. A device report, a focus route and a conversion of data between two widgets can all require code without adding a visible control.

The <a href="../_static/arinc661.html">searchable widget inventory</a> identifies a GUI.Forms starting point and a distinguishing test for each of 118 candidate names. The working target of [120 widgets][count] comes from a published account of Supplement 9. The public sources leave two identities unresolved. J661 provides metadata for 83 of the candidates. The remaining names come from the [SCADE library appendix][scade], [release notes][notes] and [supplement descriptions][s7]. These counts measure the inventory. A control earns an equivalence result by reproducing its behavior.

| Work | Candidates | Representative cases |
|---|---:|---|
| Adapt a stock control | 15 | Button, checkbox, list, text field, slider and tab pages |
| Compose existing controls or add interaction behavior | 40 | Alternate legends, grouped selection, popups, blinking, transforms and masks |
| Draw a custom presentation | 14 | Symbols, graphic primitives, triangle strips and vertex data |
| Supply a shared service or state machine | 49 | Maps, focus links, device input, data conversion, watchdogs and external sources |

The inventory covers widgets separately from map items, extensions and symbol commands. In the sampled J661 file these have 48, 11 and 20 records respectively. Implementing a map widget without the item vocabulary would still leave a map definition unreadable.

| Part 1 subject | Existing mechanism | Decisive implementation test |
|---|---|---|
| Definition loading and version selection | Bounded XML, typed objects, schema diagnostics | Read XML and binary examples of one definition. Compare addresses, defaults, references, extension data and errors. Refuse a newer unsupported profile without replacing the current one. |
| Layer management and super layers | Retained subtrees, focus scopes and overlays | Exercise visibility, activation and focus separately. Withdraw an active layer during capture. Verify routing and the notifications observed by each application. |
| Message blocks and parameter access | [Bounded I/O](../user/bounded-io.md), UI dispatch and property access | Split input at each byte boundary. Check lengths, extended blocks, queries, unsupported operations and recovery at a known boundary. |
| Arrays and their counts | Checked views, typed buffers and batched changes | Deliver replacement contents and their count in either order. Expose no readable index beyond the initialized data. Establish the exact observation boundary for the selected profile. |
| Interaction | Pointer capture, [key routing](../user/input-and-focus.md) and touch | Test keyboard, pointer and touch separately. Change visibility between press and release. Compare focus, cancellation and event order. |
| Text and numeric entry | Text, masks, numeric controls and validation | Compare maximum encoded length with visible character count. Round-trip packed decimal values. Exercise sign, bounds, partial edits, confirmation and abort. |
| Graphics and external images | Drawing surfaces and [live surfaces](../user/live-surfaces.md) | Change a symbol table or vertex buffer while an earlier frame is pending. Verify which revision each draw consumes. |
| Maps and spatial scenes | Retained drawing and external frame presentation | Resolve projection, camera, source and item identity. Compare picking with the visible revision when two sources reuse an item number. |
| Time and supervision | [Window clocks](../user/time-threads-and-first-frame.md) and timers | Test a popup deadline, missed refreshes, failure indication and recovery with a controlled clock. A paused animation clock must never silently suspend supervision. |
| Resource limits and faults | [Fixed memory](strict_forms.md), bounded readers and explicit failure results | Exhaust the selected layer, string, item and event budgets independently. Record the accepted state, diagnostic and subsequent service to the other applications. |

The Supplement 9 summary specifically identifies changes to super layers, extended blocks, parameter queries, strings, arrays and map handling. An earlier J661 example cannot settle their later semantics. Each implemented profile needs a record of the applicable supplement, accepted options and expected results for those cases.

## Part 2 and the control language

A GUI.Forms `.control` document is the closest existing counterpart to a reusable UIML component. It can declare typed properties and events, combine parts and children, publish visual states, define commands and assign input to those commands. Its [expression grammar][expr] includes conditions, arithmetic, geometry and references to local parts and properties. A `.form` places instances of the resulting type. The theme selects how the parts appear.

A useful initial subset would import a component with a background rectangle, image, label and a selectable region. Give the component an input value, a local pressed state, an output event and a disabled state. Run it with an initial value set before attachment, then change the value during a press. The reference trace must establish when the initial value becomes observable, which handlers run and whether release produces an event.

| UIML subject | Candidate representation | What must be established |
|---|---|---|
| Group, rectangle, text and image | Child controls, parts and drawing primitives | Coordinate space, clipping, image tint, border images, stacking and text placement |
| Component interface | [Composite declarations][control], bindings and typed events | Input and input/output initialization, declared types, conversion rules and bounded strings and arrays |
| Relations and properties | Expressions, commands and state predicates | Evaluation order, conflicting writes, getter and setter effects and change notification |
| State machines and input | Explicit transition tables paired with focus, pointer and gesture routes | Initial state, guards, transition order, reentry, cancellation and termination |
| Scripts, libraries and custom primitives | A separately selected execution profile | Admitted operations, resource bounds, library identity and deterministic results. Reject unknown executable content in the initial subset. |

The profile needs an explicit list of accepted elements. Preserve the source location of every expression. A construct whose execution order cannot be represented must identify that construct at import, before anyone relies on the preview.

## Demonstrating equivalence in Pocket Reference

The devkit edition of Pocket Reference opens `.form` files through Mockup Factory. A first specimen projects the panel and six of the controls in J661's 28-widget example. It preserves all 28 source addresses in its accompanying record. The unused regions let a reviewer see how the selected controls were positioned. The source focus link and event encodings remain separate test obligations.

Give each widget a specimen, a sequence of application updates, a sequence of input actions and the expected outgoing records. For a nonvisual widget, show its effect on a receiving control. A focus link needs two endpoints. A watchdog needs a clock, an interruption and recovery. A map item needs a source and a pickable target.

Run the same sequence against a reference implementation and the GUI.Forms adapter. Compare the state and ordered reports after every step, including steps expected to produce no output. Check the image separately against the chosen presentation. The [engineering assurance discussion](assurance.md) describes how to relate those observations to the implementation.

[p1]: https://saemobilus.sae.org/standards/arinc661p1-9-661p1-9-cockpit-display-system-interfaces-user-systems-part-1-avionics-interfaces-basic-symbology-behavior
[p2]: https://saemobilus.sae.org/standards/arinc661p2-1-661p2-1-cockpit-display-system-interfaces-part-2-user-interface-markup-language-uiml
[j661]: https://sourceforge.net/projects/j661/files/Version%201.8.1b2/
[protocol]: https://j661.sourceforge.net/articles/article_arinc661prococol.html
[meta]: https://j661.sourceforge.net/articles/article_widgetmeta.html
[scade]: https://ansyshelp.ansys.com/public/Views/Secured/SCADE/v251/en/PDFS/SCADE%20ARINC%20Help%20Resources/Manuals/UA%20Page%20Creator%20User%20Manual/UserManual_ARC-PC-UM-25.pdf#page=153
[notes]: https://ansyshelp.ansys.com/public/Views/Secured/corp/v261/en/pdf/Ansys_Release_Notes.pdf#page=350
[s7]: https://www.intertekinform.com/en-gb/standards/arinc-661-p1-2019-supp-7-98550_saig_arinc_arinc_2729790/
[count]: https://aerospace-innovations.com/making-sense-of-the-arinc-661-standard/
[expr]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/src/core/control_language/control_expression/control_expression.hpp
[control]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/src/core/control_language/control_model/control_model.hpp
[check]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/src/controls/button_base/check_box/check_box.cpp
