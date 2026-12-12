# Controls and theme capabilities

A knob, a heading indicator and a progress ring can have the same diameter, track width and color. The knob accepts a turn, the heading indicator can show several directions at once, and the progress ring can represent work of unknown duration. The controls can share much of their drawing code. They need different state, input and accessibility behavior.

The distinction matters even in a conventional slider. The [OpenBridge slider][slider] has a 48-pixel input target around a much narrower visible thumb. A theme can restyle the thumb that GUI.Forms publishes. Its shape, the position of the pointer at pickup, the travel available to the thumb and the area that accepts input are four separate quantities. Changing the painted width should leave the value under the pointer unchanged.

<a href="../_static/control-audit.html">Explore the control and style comparison</a>. Select a count to see the corresponding controls, or open a control to inspect its source properties, events, proposed implementation and distinguishing test.

## Two decisions for each control

The comparison covers [300 OpenBridge component registrations](openbridge.md) and [118 identified ARINC 661 widget candidates](arinc-661.md). Two identities remain unresolved against the reported ARINC total of 120. Part 1 generally leaves appearance to the display supplier. The ARINC presentation column therefore describes how GUI.Forms could implement a particular display design. The OpenBridge comparison has a concrete visual reference.

The first decision concerns the implementation that owns the behavior. It counts each entry once, by the principal work involved. All ARINC entries also need the common interface to the user application.

| Principal control work | OpenBridge | ARINC 661 | Example |
|---|---:|---:|---|
| Use an existing control | 12 | 6 | A pie or doughnut chart already has keyed slices and picking. |
| Compose or adapt controls | 140 | 37 | Combine an alarm counter with separate open and silence targets. |
| Supply a reusable control primitive | 130 | 26 | Position several directions and an order on one instrument face. |
| Provide a shared service | 18 | 45 | Coordinate projections, layer ownership or alert state across views. |
| Translate a data representation | 0 | 4 | Convert a declared field or a scaled value before assigning it. |

The second decision concerns what the designer can reach. It counts the same entries independently.

| Principal presentation work | OpenBridge | ARINC 661 | Implementation |
|---|---:|---:|---|
| Existing rules | 69 | 23 | Set existing materials, colors, states and text. |
| Bind values | 29 | 13 | Bind a resource or register a typed control-specific value and consume it. |
| Expose parts | 202 | 49 | Publish the missing geometry, keyed marks, text runs or state. Give those parts ordinary styles. |
| No independent face | 0 | 33 | Show the resulting change on the receiving control. |

A component can appear in several other components. For example, an instrument frame can serve several gauges, and the same alert record can drive a button, a counter and a list. These are estimates of where the work belongs. They do not count independent classes to implement or certify conformance.

## What a control already knows

GUI.Forms gives each part a role, geometry and state. The engine resolves its look. A control can also register a bounded number, length, angle, integer, color, choice or Boolean through its [style property declarations](../user/custom-controls.md#style-properties-of-your-own). A change to a paint property invalidates paint. An arrangement property can change measurement and layout. A state rule cannot move an arrangement metric on hover.

A [composite control][composite] can describe child controls, conditions, commands, typed events, press and drag behavior. It can use a circle, pill or rounded rectangle for one part and an expanded hit region for another. A native paint hook handles graphics outside the built-in shapes. This is enough to try a substantial portion of both collections without adding syntax to the theme language.

### A signed instrument scale

The stock [radial gauge][radial] fixes a 270° sweep and lights the interval from its minimum to the reading. That choice has a visible consequence. On a speed scale from −20 to 100 knots, a stopped vessel would light one sixth of the available sweep. The <a href="../_static/navigation.html">OpenBridge instrument study</a> lights the interval from zero to the reading. At rest there is no colored interval.

The engine already represents [an arc][arc] by a start angle and signed sweep. It also has [scale mapping][scale], [tick generation][ticks], and [radial placement and picking][radial-layout] for equally spaced items. The latter uses degrees clockwise from the positive x-axis. Parts use radians clockwise from twelve o’clock. A shared control implementation needs one explicit conversion between those conventions.

A general scale needs a domain, a reference value, an origin, a direction and a sweep. Its forward mapping locates a value. Its inverse answers which value a pointer indicates. A partial arc needs a policy for motion through the gap. A cyclic bearing needs a rule for crossing north. On an instrument with a fixed diameter, the layout reserves space for labels and external marks before placing the scale.

The theme can choose the tick width, band inset, end radius and mark shape. The control supplies the measured value, the ordered value, whether they coincide and the visible range. A change in palette must preserve the meaning of every angle.

### A two-ended range

[TrackBar][track] exposes one value, one thumb and one filled interval. Its extent changes both dimensions of a square thumb. An OpenBridge [double slider][double] needs two values and a way to identify which one is being edited. If the two endpoints meet, the user must still be able to reach either one.

Reuse [DragTracker][drag] for tracking and cancellation. The range control needs an active endpoint, a crossing policy, a snapshot of both initial values, keyboard access to both endpoints and a terminal report even when the value is unchanged. The theme needs two thumb parts, the selected interval, label positions and independent visual dimensions. The distinction between a value update and the end of a gesture also applies to a single slider.

### A diagram with live equipment

A pipe that meets a pump depends on a point in the pump’s local coordinate system. Turning the pump must move the connection, its hit area and the route together. An icon can supply a static body. A live symbol also needs named terminals, direction, state and an explicit indication of which internal channels conduct.

[NodeGraph][graph] and [NodeCanvas][canvas] already supply stable identities, links, ports, routing and picking. The reusable addition is an equipment symbol whose terminals are part of its geometry. The theme can then assign conductor weight, dash pattern, state ink and the appearance of a jump at a crossing. The graph determines whether the crossing is a connection.

### Coordinates shared with input

An ARINC rotation container carries an explicit pivot. A [material transform](../user/theme-filters-and-masks.md#transform) in GUI.Forms turns the painted material about the center of its box. Changing that appearance cannot establish where a nested child receives input.

A retained group needs a forward transform, the inverse used for input, clipping, damage and accessible bounds. A projected map or augmented view also needs the revision of the projection used to draw the frame. Otherwise a later pick can resolve to an object that had already moved when the operator pressed it.

## Where the theme language could grow

<a href="../_static/control-audit.html?tab=Style">Inspect the fourteen style decisions</a>. Two facilities have strong uses across otherwise unrelated controls.

| Shared capability | What is available | Proposed addition |
|---|---|---|
| Stroke treatment | The [painter][painter] accepts caps, joins, dashes and trim. Dial parts consume stroke width. | Give path-bearing parts a common description of cap, join, dash intervals, phase and halo. Validate the interval count, cycle length and maximum outward reach when compiling. Damage must include the outer stroke. |
| Typography of measured parts | Controls can select fonts. Separate labels can carry distinct sizes. Some controls calculate secondary text sizes internally. | Allow a control to declare measured text roles for values, units, legends, signs and tick ranks. Resolve their fonts before measurement. A change in metrics must invalidate layout. Keep state-only color and emphasis changes inexpensive. |

The first implementation can use [registered properties](../user/theme-language.md#registered-custom-properties) for bounded choices and scalar metrics. A list of dash intervals is a stronger case for a language addition than a single marker inset. A shared text treatment becomes valuable when many controls must align the same unit, sign, baseline and decimal point at different scales.

| Keep in the control or its declaration | Keep in presentation |
|---|---|
| Whether a target is reached, its angle and its reference | Marker shape, outline, size and radial offset in the reached state |
| Whether two connections join | Stroke, dash, halo and crossing treatment |
| The permitted input area, focus order and gesture end | Visible face, hover and focus indication |
| Unit, precision, unavailable state and grouping of an accessible value | Digit face, unit size, weight and baseline spacing |
| When content collapses to a compact arrangement | Appearance of the published compact mode |
| Alert instance, priority, acknowledgement and timing | The visual indication for an already determined phase |

The [OpenBridge setpoint code][setpoint] illustrates the division. The triangle points inward, and its size changes when actual and commanded values coincide. The control can publish the coincidence state. A registered length or scale can then set the reduced marker size. A role for this marker can be shared across rudders, heading indicators and thrust displays.

An ambient effect is inappropriate as the only source of time for a watchdog or synchronized alert. Repeated views may enter the tree at different times. A common clock supplies phase and the application supplies the active condition. The theme describes the visible result, including any steady alternative.

## What the compiler and renderer accepted

The <a href="../_static/control-audit.html?tab=Tests">native test ledger</a> contains 59 independent compiler inputs. The installed SDK accepted 35 without diagnostics, accepted 11 with warnings and refused 13. The cases include deliberately invalid input. A separate render test changes one declaration at a time in a window containing a radial gauge, a track bar, a label and a button.

| Change in the sampled window | Compiler | Render observation |
|---|---|---|
| Set the gauge value arc to 19px | Accepted | The arc changed. |
| Set the needle to a dot with a 9px stroke | Accepted | The needle changed. |
| Give a label a 24px font | Accepted | The label changed. |
| Give the gauge caption a 38px font | Accepted | The capture stayed identical. The gauge supplies a size calculated from the face. |
| Define an unregistered `--sweep-angle` | Accepted | The capture stayed identical. A name needs a consumer. |
| Set `height` and `min-width` on the track bar thumb | Accepted | The stock square stayed identical. A change to its background affected the image. |
| Address a second thumb or setpoint on an existing stock type | W106 | Neither selector found a corresponding part. |
| Set `stroke-dasharray` or `stroke-linecap` on a gauge part | W101 | The compiler discarded the unknown instruction. |

Twenty edited captures were compared with the baseline. Eleven changed pixels and nine matched. The initial, repeated and restored baselines matched. The comparison uses a 384 × 428 Windows Professional window, the installed GUI.Forms SDK, Clang 22.1.8 in Release mode and the M4 offscreen renderer. A match applies to that state and size. Source inspection distinguishes an unused property from an inactive part. The installed SDK predates the working tree’s explicit binding of two flex and grid gap properties.

An optional diagnostic for theme authors could identify the part selected, the winning declaration, the field read by the control and the invalidation it causes. This would distinguish three cases that otherwise look much alike in an editor. The selector may match nothing. A matched property may have no consumer. A consumed value may be hidden by the current state.

## Palettes and symbols

[OpenBridge’s palette file][colors] contains 1,121 to 1,143 distinct declarations in each of the four principal palette blocks. The component scan found 1,167 variable names in TypeScript and adjacent stylesheets. These sets differ because size, spacing, typography and local variables have other scopes. Of the directly referenced names present in all four blocks, 244 resolved to colors through literals and simple aliases.

GUI.Forms accepted 1,024 distinct custom property names in the generated test and refused 1,025. It accepted 32 application color roles and refused 33. Copying an entire palette across would spend the budget on names a particular display may never use.

Select the roles a component family actually reads, expand the required aliases and supply an explicit fallback for forced colors. The four reduced sheets tested here each contain 18 instrument color names from the intersection. All four compiled. Their common line-role fallback is a capacity experiment. A finished theme should choose the fallback appropriate to each foreground, background and outline. The <a href="../_static/control-audit.html?tab=Colors">color comparison</a> shows the component users for each name.

The <a href="../_static/control-audit.html?tab=Icons&amp;mode=Review">SVG comparison</a> separates the 2,307 icon registrations into 2,246 literal designs, 60 aliases and one dynamic selector. Both GUI.Forms reader profiles produced visible 48 × 48 rasters for all 4,491 literal variants. Changing the slot assignments changed every raster. Fifteen cursor designs reported skipped filters and three designs reported skipped paths. Together those account for 36 variants. The reader reports the omitted content even where the remaining paths produce a plausible picture. A visual reference is still necessary to establish fidelity.

## Implementation sequence

1. **Expose the scale and its parts.** Implement a shared scale with an inverse, an explicit fill origin, named tick ranks and independent markers. Compare the existing heading, rudder and speed studies across palettes and at the angular boundaries.
2. **Separate measurement from appearance.** Add measured readouts, two visual thumb dimensions and a distinct terminal gesture report. Verify baseline stability, equal-value release and cancellation before introducing a double slider.
3. **Share shapes and coordinate systems.** Give symbols named anchors and terminals. Reuse the same geometry for paint, picking and accessible bounds. Exercise an ARINC transformed group and an OpenBridge device with connected pipes.
4. **Check the presentation contract.** Use the same stroke and text definitions on the instrument, diagram and map examples. Promote the common fields that actually require shared syntax. Keep the source-specific address, protocol, phase and alert policies in their respective services.

The component matrix records engineering judgments and proposed tests. The TypeScript scan records direct class declarations and literal uses. Inheritance, dynamic event names and application-supplied behavior need separate traces. For ARINC, the [public source inventory](arinc-661.md#part-1-coverage) distinguishes the entries with J661 metadata from those known by name. Part 2 import also requires an execution profile for initialization, state transitions and notifications.

[slider]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/components/slider/slider.css
[double]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/components/slider-double/slider-double.ts
[colors]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/palettes/variables.css
[setpoint]: https://github.com/Ocean-Industries-Concept-Lab/openbridge-webcomponents/blob/62a769827717f9cb0b959752beb9de99fd90f41a/packages/openbridge-webcomponents/src/svghelpers/setpoint.ts
[composite]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/src/controls/composite_control/composite_control.cpp
[radial]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/src/controls/instruments/gauge_base/radial_gauge/radial_gauge.cpp
[arc]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/include/gui_forms/engine/part_painting/part_painting.hpp
[scale]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/include/gui_forms/plots/scale/scale.hpp
[ticks]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/include/gui_forms/plots/tick_generator/tick_generator.hpp
[radial-layout]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/include/gui_forms/layout/radial_layout/radial_layout.hpp
[track]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/src/controls/range_control/track_bar/track_bar.cpp
[drag]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/include/gui_forms/drag/drag_tracker/drag_tracker.hpp
[graph]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/include/gui_forms/controls/node_graph.hpp
[canvas]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/include/gui_forms/controls/node_canvas.hpp
[painter]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/include/gui_forms/types/painter/painter.hpp
