# Controls and theme capabilities

A GUI.Forms control owns its state, input and accessibility; the theme owns
the appearance of the parts the control publishes. A knob, a heading
indicator and a progress ring can share a diameter, a track width and a
color, and still differ in what they are: the knob accepts a turn, the
heading indicator shows several directions at once, the progress ring
represents work of unknown duration. In Windows Forms one `OnPaint`
override decides both what a control means and how it looks; in GUI.Forms
the theme can restyle a part without changing the value under the pointer.

The split holds even for a slider. The [OpenBridge slider][slider] has a
48-pixel input target around a narrower visible thumb. The thumb's painted
shape, the pointer's offset at pickup, the travel available to the thumb and
the area that accepts input are four separate quantities, and a change to
the painted width leaves the other three alone.

<a href="../_static/control-audit.html">The control and style comparison</a>
lists every compared control with its source properties, events, GUI.Forms
basis and distinguishing test.

## The comparison

The comparison covers [300 OpenBridge component registrations](openbridge.md)
and [118 identified ARINC 661 widget candidates](arinc-661.md); the public
sources leave two of the reported 120 ARINC identities unresolved. ARINC 661
Part 1 leaves appearance to the display supplier, so its presentation column
describes one display design; OpenBridge has a concrete visual reference.
Each entry is counted once, by its principal work, in each of two
classifications. Every ARINC entry also needs the common interface to the
user application. The counts place work; they do not count classes to
implement or certify conformance.

| Principal control work | OpenBridge | ARINC 661 | Example |
|---|---:|---:|---|
| Use an existing control | 12 | 6 | A pie or doughnut chart already has keyed slices and picking. |
| Compose or adapt controls | 140 | 37 | An alarm counter with separate open and silence targets. |
| Supply a reusable control primitive | 130 | 26 | Several directions and an order on one instrument face. |
| Provide a shared service | 18 | 45 | Projections, layer ownership or alert state across views. |
| Translate a data representation | 0 | 4 | A declared field or a scaled value converted before assignment. |

| Principal presentation work | OpenBridge | ARINC 661 | Means |
|---|---:|---:|---|
| Existing rules | 69 | 23 | Existing materials, colors, states and text. |
| Bind values | 29 | 13 | A bound resource, or a registered control-specific value the control reads. |
| Expose parts | 202 | 49 | Geometry, keyed marks, text runs or state the control does not publish, given ordinary styles once published. |
| No independent face | 0 | 33 | The change shows on the receiving control. |

One component can serve several others: an instrument frame serves several
gauges, and one alert record drives a button, a counter and a list.

## What a control publishes

Each part has a role, geometry and state, and the GUI.Forms theme engine
resolves its look. A control can register a bounded number, length, angle,
integer, color, choice or Boolean through its
[style property declarations](../user/custom-controls.md#style-properties-of-your-own).
A paint property invalidates paint; an arrangement property can change
measurement and layout; a state rule never moves an arrangement metric on
hover. A composite control ({src}`src/controls/composite_control/composite_control.cpp`) describes child controls,
conditions, commands, typed events, press and drag behavior, a circle, pill
or rounded rectangle for one part and an expanded hit region for another. A
native paint hook draws what the built-in shapes do not.

## Four cases

**A signed instrument scale.** The stock `RadialGauge` ({src}`src/controls/instruments/gauge_base/radial_gauge/radial_gauge.cpp`) fixes a
270° sweep and lights the interval from its minimum to the reading, so on a
speed scale from −20 to 100 knots a stopped vessel lights one sixth of the
sweep. The <a href="../_static/navigation.html">OpenBridge instrument study</a>
lights from zero to the reading. The engine represents an arc ({src}`include/gui_forms/engine/part_painting/part_painting.hpp`) by a
start angle and a signed sweep, and has scale mapping ({src}`include/gui_forms/plots/scale/scale.hpp`),
tick generation ({src}`include/gui_forms/plots/tick_generator/tick_generator.hpp`) and radial placement and picking ({src}`include/gui_forms/layout/radial_layout/radial_layout.hpp`).
Radial placement measures degrees clockwise from the positive x-axis, parts
measure radians clockwise from twelve o'clock, and a control that uses both
converts once. `RadialGauge` has no fill origin, reference value or inverse
mapping from pointer to value; a signed scale is a control of its own.

**A two-ended range.** `TrackBar` ({src}`src/controls/range_control/track_bar/track_bar.cpp`) has one value, one thumb and one
filled interval, and its extent sets both dimensions of a square thumb. An
OpenBridge [double slider][double] needs two values, an active endpoint, a
crossing policy, keyboard access to both endpoints, two thumb parts and
independent visual dimensions; GUI.Forms has no such control.
`DragTracker` ({src}`include/gui_forms/drag/drag_tracker/drag_tracker.hpp`) supplies tracking and cancellation for one.

**A diagram with live equipment.** A pipe that meets a pump depends on a
point in the pump's local coordinates: turning the pump moves the connection,
its hit area and the route together. `NodeGraph` ({src}`include/gui_forms/controls/node_graph.hpp`) and
`NodeCanvas` ({src}`include/gui_forms/controls/node_canvas.hpp`) supply stable identities, links, ports, routing and
picking. They have no equipment symbol whose terminals are part of its
geometry, so the theme can set a conductor's weight, dash and state ink but
the graph alone decides whether a crossing is a connection.

**Coordinates shared with input.** An ARINC rotation container carries an
explicit pivot. A GUI.Forms
[material transform](../user/theme-filters-and-masks.md#transform) turns the
painted material about the center of its box and never moves where a nested
child receives input. A transformed group needs a forward transform, its
inverse for input, clipping, damage and accessible bounds, and a projected
view also needs the projection revision each frame used, so that a pick
resolves against what the operator saw.

## Where the theme language stops

<a href="../_static/control-audit.html?tab=Style">The fourteen style decisions</a>
come down to two facilities that unrelated controls share:

| Capability | Present | Limit |
|---|---|---|
| Stroke treatment | The painter ({src}`include/gui_forms/types/painter/painter.hpp`) accepts caps, joins, dashes and trim; dial parts read stroke width. | No part takes a cap, join, dash interval, phase or halo from the theme; `stroke-dasharray` and `stroke-linecap` on a gauge part are W101 and discarded. |
| Typography of measured parts | Controls select fonts; separate labels carry their own sizes. | Secondary text that a control sizes itself (a gauge caption) ignores the theme's `font-size`. |

[Registered properties](../user/theme-language.md#registered-custom-properties)
cover bounded choices and scalar metrics; a list of dash intervals is not
one.

| The control or its declaration decides | The presentation decides |
|---|---|
| Whether a target is reached, its angle and its reference | Marker shape, outline, size and radial offset in the reached state |
| Whether two connections join | Stroke, dash, halo and crossing treatment |
| The input area, focus order and gesture end | Visible face, hover and focus indication |
| Unit, precision, unavailable state and grouping of an accessible value | Digit face, unit size, weight and baseline spacing |
| When content collapses to a compact arrangement | Appearance of the compact mode |
| Alert instance, priority, acknowledgement and timing | The indication of an already determined phase |

The [OpenBridge setpoint code][setpoint] shows the division: the triangle
points inward and shrinks when the actual and commanded values coincide. The
control publishes the coincidence; a registered length sets the reduced
size. An ambient theme effect is no clock for a watchdog or a
synchronized alert, because repeated views enter the tree at different
times: a common clock supplies phase, the application the condition, the
theme the visible result.

## What the compiler and renderer accepted

The <a href="../_static/control-audit.html?tab=Tests">test ledger</a> holds 59
compiler inputs, deliberately invalid ones among them: the installed SDK
accepted 35 without diagnostics, 11 with warnings and refused 13. A render
test changed one declaration at a time in a window holding a radial gauge, a
track bar, a label and a button:

| Change | Compiler | Render |
|---|---|---|
| Gauge value arc to 19px | accepted | the arc changed |
| Needle to a dot with a 9px stroke | accepted | the needle changed |
| A label's font to 24px | accepted | the label changed |
| The gauge caption's font to 38px | accepted | unchanged: the gauge sizes its caption from the face |
| An unregistered `--sweep-angle` | accepted | unchanged: nothing reads the name |
| `height` and `min-width` on the track bar thumb | accepted | unchanged; a background change showed |
| A second thumb or a setpoint on a stock type | W106 | no part matched the selector |
| `stroke-dasharray` or `stroke-linecap` on a gauge part | W101 | the declaration was discarded |

Of twenty edited captures, eleven changed pixels and nine matched the
baseline; the initial, repeated and restored baselines matched. Machine: Apple
M4, offscreen renderer; compiler: Clang 22.1.8, Release; window: 384 × 428
logical pixels. A match holds for that
state and size only. Three causes look alike in an editor and the compiler
reports none of them: a selector that matches nothing, a matched property
nothing reads, and a value the current state hides.

## Palettes and symbols

[OpenBridge's palette file][colors] holds 1,121 to 1,143 distinct
declarations in each of its four palette blocks; its TypeScript and
stylesheets name 1,167 variables, the difference being size, spacing,
typography and local variables. Of the names referenced directly and present
in all four blocks, 244 resolve to colors through literals and simple
aliases. A GUI.Forms theme accepts 1,024 distinct custom property names and
refuses the 1,025th, and 32 application color roles and refuses the 33rd, so
a whole palette does not fit: a theme takes the roles a component family
reads, expands their aliases and names a forced-colors fallback per
foreground, background and outline. Four reduced sheets of 18 instrument
color names each compile. The <a href="../_static/control-audit.html?tab=Colors">color comparison</a>
lists the components that read each name.

The <a href="../_static/control-audit.html?tab=Icons&amp;mode=Review">SVG comparison</a>
separates the 2,307 icon registrations into 2,246 literal designs, 60
aliases and one dynamic selector. Both GUI.Forms reader profiles produce
visible 48 × 48 rasters for all 4,491 literal variants, and changing the slot
assignments changes every raster. Fifteen cursor designs report skipped
filters and three report skipped paths, 36 variants in all: the reader names
what it omits even when the rest makes a plausible picture, and fidelity
needs a visual reference.

## See also

- [OpenBridge controls in GUI.Forms](openbridge-mapping.md) for the
  composites built from this comparison.
- [GUI.Forms A661 definition files](../user/a661-definition-files.md) for
  the ARINC 661 widget map.

[slider]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/components/slider/slider.css
[double]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/components/slider-double/slider-double.ts
[colors]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/palettes/variables.css
[setpoint]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/svghelpers/setpoint.ts
