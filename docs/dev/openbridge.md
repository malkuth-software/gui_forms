# OpenBridge and GUI.Forms

[OpenBridge][ob] is a maritime design system with working web components
and examples. GUI.Forms uses its [implementation][source], pinned at one
revision, as a reference for how a bridge instrument appears and responds,
and takes none of its code, markup, styles or colors: the GUI.Forms
composites and their Lodestar theme are listed on
[OpenBridge controls in GUI.Forms](openbridge-mapping.md). This page covers
the comparison: what a bridge display requires of presentation, interaction
and application state, and which GUI.Forms mechanism meets each requirement.
A maritime component carries no ARINC 661 address or message format.

On a bridge a change of lighting affects every instrument at once. A heading,
its selected course and a warning sector stay distinguishable in daylight
and at night, and the instrument shows which value came from a sensor and
which one the operator selected, through a change of palette, the loss of
the sensor and the arrival of another command.

<a href="../_static/navigation.html">The instrument study</a> switches
between four palettes and two sets of readings; each view is GUI.Forms
running the same form, theme and three instrument renderers.

## Circular instruments

The angle of a mark on a circle carries a quantity; its distance from the
center separates an order from a measurement. A heading indicator needs both
coordinates when the vessel holds the ordered heading, because the two marks
then share an angle.

The study uses three `DrawingSurface` controls. Each receives its own
snapshot of the readings and draws with the same named colors. The form
places them; the theme styles the toolbar, labels, separators, focus
outlines and selected commands; the instrument code draws the geometry the
readings decide.

| Instrument | Underway | Turning | The drawing keeps |
|---|---|---|---|
| [Heading][heading-picture] | heading 311°, course 338°, order 311° | heading 012°, course 355°, order 044° | a solid heading arrow, an outlined course arrow and a smaller order marker on the outer ring; north fixed |
| [Speed through water][speed-picture] | 50.0 kn | 14.5 kn | a needle over 270° from −20 to 100 kn; the filled band starts at zero, a quarter turn left of vertical |
| [Rudder][rudder-picture] | 30° starboard, 45° ordered | 24° port, 35° ordered | neutral at the bottom; the filled sector grows to either side of zero; the order marker moves on its own |

For the heading, with θ the bearing clockwise from north, a point at radius
*r* lies at *(x + r sin θ, y − r cos θ)* from the center *(x, y)*. The
heading arrow points outward; the [order marker][marker] points inward and
is drawn at four fifths of its size when heading and order coincide. The
rudder measures θ from the downward vertical; the speed scale maps one knot
to 2.25°. The three share the geometry of a ring, a radial tick and a marker
and keep different meanings for their values. The study rounds the scale
ends in radial coordinates with a one-logical-pixel outline, uses the bundled
Selawik face and adds rudder readouts. It draws two fixed snapshots: it has
no typed inputs, invalid-data states, scale-dependent label placement or
accessible description of a reading. The stock `RadialGauge` lights from its
minimum, not from zero ([Controls and theme capabilities](control-capabilities.md#four-cases)).

## What the theme decides

The OpenBridge [palette definitions][pal] give Bright, Day, Dusk and Night
variants and four size families. In the regular family a 32 CSS pixel visual
target sits inside a 48 pixel touch target. GUI.Forms gives a painted part
and its input region separate bounds; a screenshot shows the visual gap
between two adjacent controls, and only an input trace at the boundary, at
integer and fractional scale, shows which control owns it.

| Design choice | GUI.Forms mechanism | Comparison |
|---|---|---|
| Foreground, panel, line and emphasis colors | named theme roles per palette | text, symbols, warning cues and disabled states on the real ground at each setting |
| Palette and display brilliance | two application settings; the selected palette passed to the theme | Day to Dusk at fixed brilliance, then brilliance with palette and alert priority fixed |
| Component size | layout metrics and the control's measured parts | a compact station and a touch station at one resolution |
| Selected, requested, actual and unavailable values | typed state on the component or its model | requested value changed with the actual constant; sensor withdrawn and restored |
| Symbols and instrument markings | a resource library and retained drawing | orientation, baseline and stroke at each scale; meaning kept when color changes |

The [GUI.Forms media vocabulary](../user/theme-color-schemes.md) has light and
dark color schemes, not four palettes. A program selects among four named
theme variants itself, so an operator can choose Dusk while the system
requests a light appearance; forced colors and reduced motion are separate
media features.

## A slider through a release

An OpenBridge [slider][slider] reports `value` for the current setting and
`change` for completion, and its mouse and touch release handlers report
completion when the final position equals the last one reported.
GUI.Forms' `RangeControl` ({src}`src/controls/range_control/range_control.cpp`) raises `value_changed` only for a changed
value: with the value at 60, a write of 60 raises nothing and a write of 61
raises one `value_changed`. Completion is a `scroll` event with `RangeAction::thumb_position`: when a
`TrackBar` ({src}`src/controls/range_control/track_bar/track_bar.cpp`) drag ends, `RangeControl::end_thumb_drag` raises
`scroll` with `RangeAction::thumb_position`, at the changed value or, when the
value stands, at the value held: the report a Windows Forms `ScrollBar`
gives as `ScrollEventType.ThumbPosition`, which a Windows Forms `TrackBar`'s
`Scroll` (a plain `EventHandler`) does not carry. A lost capture stops tracking. A keyboard step or a
tracked move that changes the value raises `scroll` with its own
`RangeAction` (`small_increment`, `thumb_track`). A consumer that needs completion
listens for `scroll` with `thumb_position`, not for `value_changed`.

## Alerts

A silence request and an acknowledgement have different consequences: a
warning can need attention after its sound stops, and a condition can clear
before anyone acknowledges it. The OpenBridge [alert button][alert] separates
opening an alert from silencing it, and its [alert model][model] separates
priority, acknowledgement, handover and return to normal.

The application keeps one record per alert instance, and the button, counter,
list and detail page read it. A list row is a position, not an identity: if
a higher-priority warning arrives above the selected row during a press, the
action still names the original alert or is cancelled. GUI.Forms supplies
the views (`BridgeAlertRow`, `BridgeAlertButton`) and stable identities; it
has no alert service, so the transitions an installation permits and the
station allowed to respond are the application's.

| Sequence | Compared |
|---|---|
| Open an alert, then silence it | identity, audible state, indication, outstanding acknowledgement |
| A higher-priority alert during a press | the subject of the action, the order of the list |
| The condition clears before acknowledgement | the record that stays visible, the actions available |
| Responsibility transferred or local acknowledgement inhibited | enabled actions, the station permitted to respond |
| Palette changed while several indications flash | priority, distinguishability, cadence and phase across views |

## Instruments and process diagrams

The [heading instrument][heading] shows measured heading, course over ground
and a setpoint; one needle bound to one number cannot. Moving the heading
from 359° to 1° with the course fixed exercises the reference frame, the
direction of motion, the tick labels and the setpoint marker. A pump between
two pipes keeps its requested and reported states apart, and when it rotates
or scales its connection endpoints, label and input region follow it.
GUI.Forms retains the paths and paints only the changed parts; the model
supplies device identity and connection geometry to the display and to
input. An augmented view adds a moving projection: a frame and its
projection are captured together, because a pick against a newer projection
can name a different object from the one the operator saw.

## Component inventory

The <a href="../_static/openbridge.html">component inventory</a> lists each
registered element with its source file, a GUI.Forms basis and a first
comparison, and links 2,674 visual references across 290 component
registrations. It scans the `@customElement` declarations in TypeScript at
the [pinned revision][source], story and specification files excluded.

| Source group | Component tags | Shared work |
|---|---:|---|
| Application controls | 128 | input, selection, editing, menus, command confirmation, alert views |
| Navigation instruments | 65 | scales, marks, units, references, setpoints, invalid data |
| Automation | 57 | device state, orientation, ports, connected lines |
| Augmented views | 25 | projection, occlusion, overlay position, picking |
| Integration systems | 9 | active vessel or application context, outstanding work |
| Building blocks | 7 | shared instrument parts, readouts, alert lists |
| Bars and graphs | 6 | axes, series, sampling, comparison marks |
| Pages | 3 | coordinated alert detail and list views |

The snapshot holds 300 `obc-` registrations and 2,307 `obi-` icon
registrations, supporting and experimental elements among them. By principal
work, 37 group around a stock control, 84 around composition, 123 around
custom drawing and 56 around a shared service. The [source license][license]
applies by revision.

## Pocket Reference

The display settings and alert actions are a Mockup Factory specimen that
records palette choices, slider value changes and three separate commands; a
radio button there selects a value for inspection and applies nothing. The
three instrument surfaces load in Mockup Factory from a form, but the XML
alone draws no instrument: the native example installs a paint callback on
each surface after loading. A control page covers one component's behavior;
a station view covers what needs a neighbor, such as reordering an alert list
and moving focus between adjacent targets.

[ob]: https://www.openbridge.no/develop
[source]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/tree/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src
[license]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/LICENSE.txt
[pal]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/palettes/variables.css
[slider]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/components/slider/slider.ts
[alert]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/components/alert-button/alert-button.ts
[model]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/alert-system/iec-62923-alert-standard.ts
[heading]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/navigation-instruments/heading/heading.ts
[heading-picture]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/__vis__/linux/__baselines__/navigation-instruments/heading/heading.stories.ts/with-center-readout-auto.png
[speed-picture]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/__vis__/linux/__baselines__/navigation-instruments/speed-gauge/speed-gauge.stories.ts/readout-auto.png
[rudder-picture]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/__vis__/linux/__baselines__/navigation-instruments/rudder/rudder.stories.ts/primary-auto.png
[marker]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/svghelpers/setpoint.ts
