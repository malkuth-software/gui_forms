# OpenBridge and GUI.Forms

On a bridge display, a change of lighting can affect every instrument at once. A heading, its selected course and a warning sector must remain distinguishable in daylight and at night. The instrument still has to show which value came from a sensor and which one the operator selected. That distinction has to survive a change of palette, the loss of the sensor and the arrival of another command.

[OpenBridge][ob] supplies a maritime design system, working components and examples. Its [implementation][source] gives GUI.Forms a reference for how an instrument should appear and respond. The comparison covers presentation, interaction and application state. A maritime component has no implied ARINC address or message format.

<a href="../_static/navigation.html">Open the instrument study</a> to switch between four palettes and two sets of readings. Each view comes from GUI.Forms running the same form, theme and three instrument renderers.

## Reading a circular instrument

The position of a mark on a circle expresses a quantity. Its distance from the center can distinguish an order from a measurement. A heading indicator needs both coordinates even when the vessel has reached the ordered heading. In that case the two marks share an angle and must remain distinguishable.

The native study uses three `DrawingSurface` controls. Each receives an independent snapshot of its values and renders with the same named colors. The form places the controls. The theme styles the toolbar, labels, separators, focus outlines and selected commands. The instrument code uses the palette to draw geometry that depends on the readings.

| Instrument | Underway | Turning | What the drawing must preserve |
|---|---|---|---|
| [Heading][heading-picture] | Heading 311°, course 338°, order 311° | Heading 012°, course 355°, order 044° | A solid heading arrow, an outlined course arrow and a smaller order marker on the outer ring. North stays fixed. |
| [Speed through water][speed-picture] | 50.0 kn | 14.5 kn | The needle traverses 270° from −20 to 100 kn. The filled band always starts at zero, a quarter turn to the left of the vertical. |
| [Rudder][rudder-picture] | 30° to starboard, 45° ordered | 24° to port, 35° ordered | The neutral position is at the bottom. The filled sector grows to either side of zero. The order marker moves independently. |

For the heading instrument, let θ be the bearing clockwise from north. A point at radius *r* on the display lies at *(x + r sin θ, y − r cos θ)* relative to the center *(x, y)*. The heading arrow points out from the center. The [order marker][marker] points inward toward the scale. When the heading reaches the order, the marker is drawn at four fifths of its ordinary size. The rudder uses the same calculation with the angle measured from the downward vertical. The speed scale maps each knot to 2.25°. All three controls can therefore share the geometry of a ring, a radial tick and a marker while retaining different meanings for their values.

In the OpenBridge reference images the ends of the speed and rudder scales are rounded. The native study forms each rounded corner in radial coordinates and keeps the outline one logical pixel wide. It uses the bundled Selawik face and adds rudder readouts. It exercises two fixed snapshots. A production component also needs typed input properties, invalid-data states, scale-dependent label placement and an accessible description of each reading.

## Where a theme is sufficient

The OpenBridge [palette definitions][pal] provide Bright, Day, Dusk and Night variants and four size families. In the regular family a minimum visual target of 32 CSS pixels fits inside a minimum touch target of 48. A small glyph can occupy little space on the display while remaining easy to select.

GUI.Forms can give the painted part and its input region different bounds. A useful comparison measures both. Place two adjacent controls at their minimum spacing and press either side of the boundary. Repeat at fractional scale. A screenshot can establish the visual gap. The input trace establishes who owns the gap.

| Design choice | Where it belongs in GUI.Forms | First comparison |
|---|---|---|
| Foreground, panel, line and emphasis colors | Named theme roles for each palette | Compare text, symbols, warning cues and disabled states on the actual surface at each setting. |
| Palette and display brilliance | Two application settings, with the selected palette supplied to the theme | Switch Day to Dusk at fixed brilliance, then vary brilliance without changing palette or alert priority. |
| Component size | Layout metrics and the control's measured parts | Compare a compact station and a touch station at the same display resolution. |
| Selected, requested, actual and unavailable values | Typed state on the component or its model | Change the requested value while the actual value remains constant. Withdraw the sensor and restore it. |
| Symbols and instrument markings | A resource library and retained drawing | Check orientation, baseline and stroke at each scale. Keep the meaning of the symbol when its color changes. |

The [GUI.Forms media vocabulary](../user/theme-color-schemes.md) provides light and dark color schemes. For a first implementation, select among four named theme variants explicitly. An operator can then choose Dusk on a system that still requests a light appearance. Test forced colors and reduced motion independently.

## Following a slider through a release

An OpenBridge [slider][slider] has two useful reports. A `value` event supplies the current setting. A `change` event marks completion. The mouse and touch release handlers can report completion even when the final position equals the last reported position.

In the GUI.Forms specimen the initial value was 60. A write of 60 produced no event. A write of 61 produced one `value_changed`. Pressing the center of the track produced another. Releasing at the same point produced no further value event.

The [track bar][track] ends tracking on release and passes the final position to the [range control][range]. The range control returns early if the value is unchanged. A consumer that waits for a final value change can therefore wait indefinitely for a gesture that has already ended.

A reusable gesture should provide a beginning, zero or more value updates and a terminal outcome. Preserve completion and cancellation separately. A lost capture, dismissal or disabled control can end a drag without accepting the last position. A keyboard step can be complete without a pointer gesture. For an OpenBridge adapter, compare the exact number and order of reports from each input route with the pinned component.

## Alerts

A silence request and an acknowledgement have different consequences. A warning may still require attention after its sound stops. A condition may clear before anyone acknowledges it. The OpenBridge [alert button][alert] exposes separate actions for opening the alert and silencing it. Its [alert model][model] also distinguishes priority, acknowledgement, handover and return to normal.

The application needs one record per alert instance. The button, counter, list and detail page read that record. A list row is a temporary position. If another warning arrives ahead of the selected row while an operator is pressing it, the action must still identify the original alert or be cancelled.

| Sequence to replay | What to compare |
|---|---|
| Open an alert, then silence it | Identity, audible state, visual indication and the outstanding acknowledgement |
| Receive a second alert of higher priority during a press | The subject of the action and the ordering of the list |
| Clear the underlying condition before acknowledgement | Which record remains visible and which actions are available |
| Transfer responsibility or inhibit local acknowledgement | Enabled actions and the identity of the station permitted to respond |
| Change palette while several indications flash | Priority, distinguishability, cadence and phase across all views |

These cases exercise the OpenBridge implementation. An installation's alert policy must identify its own allowed transitions and the authority that confirms them.

## Instruments and process diagrams

The [heading instrument][heading] can show the measured heading, course over ground and a setpoint. One needle bound to one number cannot express the relationship. A useful specimen gives those quantities independent controls. Move the heading from 359° to 1° while the course remains fixed. Compare the reference frame, direction of motion, tick labels and setpoint marker. Repeat with one input unavailable.

For a process diagram, place a pump between two connections. Vary its requested and reported states separately. Rotate the device and change scale. The connection endpoints should still meet the pipes, the label should remain readable and the input region should follow the intended part. GUI.Forms can retain the paths and paint only the changed parts. A shared model must provide device identity and connection geometry to the display and to the input system.

An augmented view adds a moving projection. Capture the frame and its projection together. A pick against a newer projection can identify a different object from the one the operator saw.

## Component coverage

[Controls and theme capabilities](control-capabilities.md) separates the state and geometry a control needs from the style rules that give it a particular appearance. Its comparison records the effects of applying individual declarations to stock controls.

The <a href="../_static/openbridge.html">searchable component inventory</a> lists each registered element, its source file, a proposed GUI.Forms basis and a first comparison. It links to adjacent stories, tests and 2,674 visual references associated with 290 component registrations. Search for “radial” to compare instruments and controls that use a ring or sector. The inventory scanned `@customElement` declarations in TypeScript at the [pinned source revision][source], excluding story and specification files.

| Source group | Component tags | Work to share across specimens |
|---|---:|---|
| Application controls | 128 | Input, selection, editing, menus, command confirmation and alert views |
| Navigation instruments | 65 | Scales, marks, units, references, setpoints and invalid data |
| Automation | 57 | Device state, orientation, ports and connected lines |
| Augmented views | 25 | Projection, occlusion, overlay position and picking |
| Integration systems | 9 | Active vessel or application context and outstanding work |
| Building blocks | 7 | Shared instrument parts, readouts and alert lists |
| Bars and graphs | 6 | Axes, series, sampling and comparison marks |
| Pages | 3 | Coordinated alert detail and list views |

The snapshot contains 300 `obc-` registrations and 2,307 `obi-` icon registrations. These include supporting and experimental elements. A registration establishes an inventory entry. The work estimate groups 37 around a stock control, 84 around composition, 123 around custom drawing and 56 around a shared service. The [source license][license] applies by revision. The comparison uses locally authored GUI.Forms specimens and keeps the reference library separate.

## Pocket Reference

The display settings and alert actions form a separate Mockup Factory specimen. It records palette choices, slider value changes and three separate commands. The radio buttons select a value for inspection. Applying a palette, changing hardware brilliance and running an alert model require the corresponding services.

A form can place the three instrument surfaces in Mockup Factory. The native example installs a paint callback on each surface after loading the form. The XML alone supplies no instrument drawing. For each component, keep a control page for its individual behavior and a station view for interactions that require a neighbor. Reordering an alert list and moving focus between adjacent targets become testable only in the assembled view.

[ob]: https://www.openbridge.no/develop
[source]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/tree/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src
[license]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/LICENSE.txt
[pal]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/palettes/variables.css
[slider]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/components/slider/slider.ts
[alert]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/components/alert-button/alert-button.ts
[model]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/alert-system/iec-62923-alert-standard.ts
[heading]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/navigation-instruments/heading/heading.ts
[track]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/src/controls/range_control/track_bar/track_bar.cpp
[range]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/src/controls/range_control/range_control.cpp
[heading-picture]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/__vis__/linux/__baselines__/navigation-instruments/heading/heading.stories.ts/with-center-readout-auto.png
[speed-picture]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/__vis__/linux/__baselines__/navigation-instruments/speed-gauge/speed-gauge.stories.ts/readout-auto.png
[rudder-picture]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/__vis__/linux/__baselines__/navigation-instruments/rudder/rudder.stories.ts/primary-auto.png
[marker]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/svghelpers/setpoint.ts
