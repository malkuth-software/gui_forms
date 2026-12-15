# OpenBridge controls in GUI.Forms

GUI.Forms composes the OpenBridge control set from its own controls. Each
OpenBridge component maps to a GUI.Forms composite, a stock control, or a
backlog entry with its reason. No OpenBridge code, markup, styles or colours
are used: the composites are `.control` documents built from stock controls,
and their look is the Lodestar theme's, a palette of GUI.Forms' own.

The Gallery shows the composites on four panel pages, each holding one panel
in the OpenBridge style beside the same panel in the ARINC 661 style:

| Page | Panel |
|---|---|
| `avionics-panel` | A flight deck: heading, attitude, air data, an engine gauge, mode keys, an alert. |
| `naval-panel` | A conning position: heading, rudder, rate of turn, propeller levers, brilliance, an alert. |
| `radio-panel` | Radio management: channels with active and standby frequencies, receive keys, an alert. |
| `engine-room-panel` | An engine control room: the engine lever, gauges, pumps and valves, tanks, alerts. |

## The composites

The documents are in `demo/bridge/controls`, each with its lock file. The
Gallery generates each as a class in `gui_forms::gallery::bridge` with
`gui_forms_add_control`; a program loads one at run time with
`load_composite_definition`. Each composite's content root is one FlexPanel
docked fill, so a composite placed in a CSS container without bounds takes
the natural size and first baseline of its content (GUI.Forms
CompositeControl, layout stage A). Values arrive as numbers for the scales
and as text for the readouts: the program formats each reading.

| Composite | Built from | Properties | Events |
|---|---|---|---|
| BridgeReadout | Label | `caption`, `value-text`, `unit` | none |
| BridgeSetpointReadout | Label | `caption`, `value-text`, `setpoint-text`, `unit` | none |
| BridgeRadialGauge | RadialGauge, Label | `caption`, `value` (0 to 100), `value-text`, `unit` | none |
| BridgeBarGauge | LinearGauge, Label | `caption`, `value` (0 to 100), `value-text`, `unit` | none |
| BridgeHeading | LinearGauge, Label | `caption`, `heading` (0 to 360), `heading-text`, `course-text` | none |
| BridgeRudder | LinearGauge, Label | `caption`, `angle` (−35 to 35), `angle-text`, `order-text` | none |
| BridgeRateOfTurn | LinearGauge, Label | `caption`, `rate` (−60 to 60), `rate-text`, `unit` | none |
| BridgeAttitude | LinearGauge, Label | `caption`, `pitch` (−30 to 30), `roll` (−60 to 60), `pitch-text`, `roll-text` | none |
| BridgeCommandLever | TrackBar, LinearGauge, Label | `caption`, `order` (two-way), `response`, `order-text`, `response-text` | `order-changed` |
| BridgeSwitchUnit | ToggleSwitch, IndicatorLamp, Label | `caption`, `command-on` (two-way), `feedback`, `feedback-text` | `command-changed` |
| BridgeAlertRow | IndicatorLamp, Label, Button | `lamp-state`, `title`, `detail`, `time-text` | `acknowledged` |
| BridgeAlertButton | Button, Badge | `text`, `count` | `invoked` |
| BridgeModeKey | IndicatorLamp, Button | `text`, `lamp-state` | `invoked` |
| BridgeTopBar | Button, Label, Badge | `title`, `context`, `time-text`, `alert-count` | `menu-invoked`, `alerts-invoked` |
| BridgeBrilliance | Button, TrackBar, Label | `caption`, `level` (two-way), `level-text` | `level-changed`, `day-chosen`, `dusk-chosen`, `night-chosen` |
| BridgeFrequency | SevenSegmentDisplay, Button, Label | `caption`, `active-text`, `standby-text` | `swapped`, `tuned-up`, `tuned-down` |

The lamp properties take IndicatorLamp's states: `off`, `on` (a caution),
`error` (an alarm) and `fault` (a warning). BridgeFrequency has no OpenBridge
counterpart; the radio panel needs it.

## The Lodestar theme

`demo/themes/lodestar` is a theme package whose sheet sets colours, font
roles and weights, and no lengths: geometry belongs to the forms and the
composites. Its palette is two blocks of `--lodestar-` custom properties,
one per colour scheme, and every rule reads them through var() or a colour
role, so the palette is the only place a colour is written. Both styles
follow the window's colour scheme: dark ink on a light ground by day, light
ink on a near-black ground by night. The ARINC 661 widgets are told apart by
monospace type and their ink code: cyan selectable, green active, magenta
setpoint, amber caution, red warning. A page sets the sheet on its panel
with `Control::set_theme_sheet`; the rest of the Gallery keeps its theme.

## The ARINC 661 style

Until the ARINC 661 importer supplies its widgets, the panels show the
ARINC 661 style with stock controls:

| ARINC 661 widget | GUI.Forms control on the panels |
|---|---|
| Label | Label, in an ink-code class (`a661-select`, `a661-active`, `a661-setpoint`, `a661-caution`, `a661-warning`) |
| PushButton | Button (`a661-key`) |
| ToggleButton | ToggleSwitch |
| CheckButton | CheckBox |
| EditBoxNumeric | NumericUpDown |
| GpArcCircle as a dial | RadialGauge |
| GpRectangle as a bar | LinearGauge |
| Picture as an annunciator | IndicatorLamp |
| Label as a frequency readout | SevenSegmentDisplay |

## Every OpenBridge component

The list covers the 300 `obc-` component registrations of the OpenBridge web
components (117 composed by a bridge composite,
38 by a stock control, 106 in the backlog,
39 outside the control set). The family is
OpenBridge's.

| OpenBridge component | Family | GUI.Forms |
|---|---|---|
| `obc-chart-object-vessel-button` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-aton` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-button` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-button-aton` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-button-data` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-button-vessel` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-card` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-card-header` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-controller` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-data` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-graphic-line` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-group` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-header` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-layer` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-layer-stack` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-line` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-object` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-object-aton` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-object-data` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-object-vessel` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-pointer` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-selection-frame` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-poi-vessel` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-ruler-pointer` | ar | Outside the control set: a chart overlay, for a chart service |
| `obc-analog-threeway-valve` | automation | BridgeSwitchUnit |
| `obc-analog-valve` | automation | BridgeSwitchUnit (an open and shut command; a position setpoint is backlog) |
| `obc-automation-badge` | automation | BridgeModeKey |
| `obc-automation-button` | automation | BridgeModeKey |
| `obc-automation-input-modal` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-automation-readout` | automation | BridgeReadout |
| `obc-automation-tank` | automation | BridgeBarGauge |
| `obc-bipolar-transistor` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-bus` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-capacitor` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-converter` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-corner-line` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-damper` | automation | BridgeSwitchUnit |
| `obc-digital-threeway-valve` | automation | BridgeSwitchUnit |
| `obc-digital-valve` | automation | BridgeSwitchUnit |
| `obc-diodes` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-direction-line` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-electricity-battery` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-end-point-line` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-fan` | automation | BridgeSwitchUnit (the faceplate: command and feedback; the process symbol is backlog) |
| `obc-filter` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-gauge-generator` | automation | BridgeRadialGauge |
| `obc-gauge-motors-and-pumps` | automation | BridgeRadialGauge |
| `obc-gauge-valve` | automation | BridgeRadialGauge |
| `obc-ground` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-heat-exchanger` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-heat-pump` | automation | BridgeSwitchUnit |
| `obc-horizontal-line` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-hydraulic-check-valve` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-hydraulic-separator` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-hydraulic-valve-4-3` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-hydraulic-valve-x-2` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-indicator-battery` | automation | BridgeBarGauge |
| `obc-indicator-engine` | automation | BridgeRadialGauge |
| `obc-indicator-generator` | automation | BridgeRadialGauge |
| `obc-indicator-tank-atmospheric` | automation | BridgeBarGauge |
| `obc-line-cross` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-line-overlap` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-logic` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-mosfet` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-motor` | automation | BridgeSwitchUnit (the faceplate: command and feedback; the process symbol is backlog) |
| `obc-non-return-valve` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-pressure-reduction-valve` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-pressure-sustain-valve` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-pump` | automation | BridgeSwitchUnit (the faceplate: command and feedback; the process symbol is backlog) |
| `obc-resistor` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-router` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-source` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-switch` | automation | BridgeSwitchUnit |
| `obc-three-way-line` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-transformer` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-transmitter` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-transmitter-button` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-transmitter-stack` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-valve-analog-three-way-icon` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-valve-analog-two-way-icon` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-vertical-line` | automation | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-area-graph` | bars-graphs | GUI.Forms PlotView |
| `obc-donut-chart` | bars-graphs | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-line-graph` | bars-graphs | GUI.Forms PlotView |
| `obc-pie-chart` | bars-graphs | GUI.Forms PieChart |
| `obc-polar-chart` | bars-graphs | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-radial-bar-chart` | bars-graphs | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-alert-list` | building-blocks | FlexPanel column of BridgeAlertRow |
| `obc-alert-list-experimental` | building-blocks | FlexPanel column of BridgeAlertRow |
| `obc-bar-horizontal` | building-blocks | BridgeBarGauge |
| `obc-bar-vertical` | building-blocks | BridgeBarGauge (the bar is horizontal; a vertical orientation is backlog) |
| `obc-circular-progress` | building-blocks | Backlog: composable from GUI.Forms DrawingSurface |
| `obc-instrument-radial` | building-blocks | BridgeRadialGauge |
| `obc-readout-block` | building-blocks | BridgeReadout |
| `obc-accordion-card` | components | Backlog: composable from GUI.Forms ExpandableSections |
| `obc-accordion-item` | components | GUI.Forms ExpandableSections |
| `obc-advice-button` | components | Backlog: composable from GUI.Forms Button |
| `obc-advice-floating-item` | components | BridgeAlertRow |
| `obc-advice-menu-item` | components | BridgeAlertRow |
| `obc-advice-message-item` | components | BridgeAlertRow |
| `obc-alert-button` | components | BridgeAlertButton |
| `obc-alert-button-item` | components | BridgeAlertButton |
| `obc-alert-counter-item` | components | BridgeAlertButton |
| `obc-alert-floating-item` | components | BridgeAlertRow |
| `obc-alert-frame` | components | Panel framing BridgeAlertRow |
| `obc-alert-icon` | components | IndicatorLamp |
| `obc-alert-icon-experimental` | components | IndicatorLamp |
| `obc-alert-list-details` | components | BridgeAlertRow (one alert; the list is a FlexPanel column of them) |
| `obc-alert-list-details-experimental` | components | BridgeAlertRow |
| `obc-alert-menu` | components | FlexPanel column of BridgeAlertRow |
| `obc-alert-menu-experimental` | components | FlexPanel column of BridgeAlertRow |
| `obc-alert-menu-item` | components | BridgeAlertRow |
| `obc-alert-menu-item-experimental` | components | BridgeAlertRow |
| `obc-alert-subsystem-button` | components | BridgeAlertButton |
| `obc-alert-subsystem-counter` | components | BridgeAlertButton |
| `obc-app-button` | components | Backlog: composable from GUI.Forms Button |
| `obc-app-menu` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-attachment-list-item` | components | Backlog: composable from GUI.Forms Card |
| `obc-audio-output` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-audio-recording-item` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-automation-button-readout-stack` | components | BridgeModeKey |
| `obc-badge` | components | GUI.Forms Badge |
| `obc-battery-icon` | components | BridgeBarGauge |
| `obc-breadcrumb` | components | GUI.Forms BreadcrumbTrail |
| `obc-brilliance-menu` | components | BridgeBrilliance |
| `obc-button` | components | GUI.Forms Button |
| `obc-calendar` | components | GUI.Forms MonthCalendar |
| `obc-card` | components | GUI.Forms Card |
| `obc-chat-message` | components | Backlog: composable from GUI.Forms Card |
| `obc-check-button` | components | GUI.Forms CheckBox |
| `obc-checkbox` | components | GUI.Forms CheckBox |
| `obc-checkbox-item` | components | Backlog: composable from GUI.Forms CheckBox |
| `obc-checkbox-list` | components | GUI.Forms CheckedListBox |
| `obc-clock` | components | Label (the program formats the time) |
| `obc-command-button` | components | BridgeModeKey |
| `obc-command-menu` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-communication-table` | components | Backlog: composable from GUI.Forms DataGridView |
| `obc-context-menu-input` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-date-item` | components | Label (the program formats the date) |
| `obc-diagnostic-button` | components | Backlog: composable from GUI.Forms Button |
| `obc-diagnostic-menu` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-divider` | components | Backlog: composable from GUI.Forms Panel |
| `obc-dropdown-button` | components | GUI.Forms DropDownButton |
| `obc-elevated-card` | components | Backlog: composable from GUI.Forms Card |
| `obc-elevated-card-radio` | components | Backlog: composable from GUI.Forms RadioButton |
| `obc-elevated-card-radio-group` | components | Backlog: composable from GUI.Forms RadioButton |
| `obc-event-item` | components | BridgeAlertRow |
| `obc-event-list` | components | FlexPanel column of BridgeAlertRow |
| `obc-filter-chip` | components | GUI.Forms TokenBox |
| `obc-floating-item` | components | Backlog: composable from GUI.Forms Card |
| `obc-form-container` | components | Backlog: composable from GUI.Forms FormLayout |
| `obc-form-footer-container` | components | Backlog: composable from GUI.Forms FormLayout |
| `obc-form-group` | components | Backlog: composable from GUI.Forms FormLayout |
| `obc-form-item` | components | Backlog: composable from GUI.Forms FormLayout |
| `obc-icon-button` | components | GUI.Forms Button |
| `obc-icon-check-button` | components | Backlog: composable from GUI.Forms CheckBox |
| `obc-input-chip` | components | GUI.Forms TokenBox |
| `obc-keyboard-full` | components | Outside the control set: a program service (alert management, keyboards) |
| `obc-keyboard-numeric` | components | Outside the control set: a program service (alert management, keyboards) |
| `obc-menu-button` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-message-menu-item` | components | BridgeAlertRow |
| `obc-modal-window` | components | GUI.Forms ModalLayer |
| `obc-navigation-item` | components | Backlog: composable from GUI.Forms NavigationPane |
| `obc-navigation-item-group` | components | Backlog: composable from GUI.Forms NavigationPane |
| `obc-navigation-menu` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-notification-badge-button` | components | BridgeAlertButton |
| `obc-notification-button` | components | BridgeAlertButton |
| `obc-notification-floating-item` | components | BridgeAlertRow |
| `obc-notification-menu-item` | components | BridgeAlertRow |
| `obc-notification-message-item` | components | BridgeAlertRow |
| `obc-number-input-field` | components | GUI.Forms NumericUpDown |
| `obc-pagination` | components | Backlog: composable from GUI.Forms PageStrip |
| `obc-pivot-item` | components | Backlog: composable from GUI.Forms TabControl |
| `obc-pivot-item-group` | components | Backlog: composable from GUI.Forms TabControl |
| `obc-progress-bar` | components | GUI.Forms ProgressBar |
| `obc-progress-button` | components | Backlog: composable from GUI.Forms ProgressRing |
| `obc-progress-indicator-dots` | components | GUI.Forms Spinner |
| `obc-radio` | components | GUI.Forms RadioButton |
| `obc-rich-button` | components | Backlog: composable from GUI.Forms Button |
| `obc-scrollbar` | components | GUI.Forms ScrollBar |
| `obc-sequence-card` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-sequence-connector` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-sequence-item` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-sequence-loading-spinner` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-sequence-modal` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-sequence-step` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-sequence-toolbar` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-slide-button` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-slider` | components | Backlog: composable from GUI.Forms TrackBar |
| `obc-slider-double` | components | BridgeCommandLever (order and response on one lever; two thumbs on one track are backlog) |
| `obc-split-button` | components | GUI.Forms DropDownButton |
| `obc-start-stop-switch` | components | BridgeSwitchUnit |
| `obc-status-indicator` | components | IndicatorLamp |
| `obc-stepper-box` | components | GUI.Forms NumericUpDown |
| `obc-system-button` | components | Backlog: composable from GUI.Forms Button |
| `obc-system-menu` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-tab-item` | components | Backlog: composable from GUI.Forms TabControl |
| `obc-tab-row` | components | GUI.Forms TabControl |
| `obc-tabbed-card` | components | Backlog: composable from GUI.Forms TabControl |
| `obc-table` | components | GUI.Forms DataGridView |
| `obc-table-header-item` | components | Backlog: composable from GUI.Forms DataGridView |
| `obc-tag` | components | Backlog: composable from GUI.Forms Badge |
| `obc-text-input-field` | components | GUI.Forms TextBox |
| `obc-textarea-field` | components | GUI.Forms TextBox |
| `obc-textbox` | components | GUI.Forms TextBox |
| `obc-title-container` | components | Backlog: composable from GUI.Forms FlexPanel |
| `obc-toggle-button-group` | components | Backlog: composable from GUI.Forms ChoiceGroup |
| `obc-toggle-button-option` | components | Backlog: composable from GUI.Forms ChoiceGroup |
| `obc-toggle-button-three-state` | components | Backlog: composable from GUI.Forms ChoiceGroup |
| `obc-toggle-button-vertical-group` | components | Backlog: composable from GUI.Forms ChoiceGroup |
| `obc-toggle-button-vertical-option` | components | Backlog: composable from GUI.Forms ChoiceGroup |
| `obc-toggle-switch` | components | GUI.Forms ToggleSwitch |
| `obc-toggletip` | components | Backlog: composable from GUI.Forms ToolTip |
| `obc-tooltip` | components | GUI.Forms ToolTip |
| `obc-top-bar` | components | BridgeTopBar |
| `obc-topbar-message-item` | components | BridgeAlertRow |
| `obc-tree-navigation` | components | GUI.Forms TreeView |
| `obc-tree-navigation-group` | components | Backlog: composable from GUI.Forms TreeView |
| `obc-tree-navigation-item` | components | Backlog: composable from GUI.Forms TreeView |
| `obc-user-button` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-user-menu` | components | Backlog: composable from GUI.Forms CompositeControl |
| `obc-vendor-button` | components | Backlog: composable from GUI.Forms Button |
| `obc-integration-app-bar` | integration-systems | Outside the control set: an integration bar, for the host program |
| `obc-integration-bar` | integration-systems | Outside the control set: an integration bar, for the host program |
| `obc-integration-bar-dropdown` | integration-systems | Outside the control set: an integration bar, for the host program |
| `obc-integration-button` | integration-systems | Outside the control set: an integration bar, for the host program |
| `obc-integration-dropdown-button` | integration-systems | Outside the control set: an integration bar, for the host program |
| `obc-integration-fleet-button` | integration-systems | Outside the control set: an integration bar, for the host program |
| `obc-integration-tabs` | integration-systems | Outside the control set: an integration bar, for the host program |
| `obc-integration-vessel-menu` | integration-systems | Outside the control set: an integration bar, for the host program |
| `obc-integration-vessel-selector` | integration-systems | Outside the control set: an integration bar, for the host program |
| `obc-attitude` | navigation-instruments | BridgeAttitude |
| `obc-azimuth-thruster` | navigation-instruments | BridgeCommandLever (thrust; the azimuth angle is backlog) |
| `obc-azimuth-thruster-labeled` | navigation-instruments | BridgeCommandLever (thrust; the azimuth angle is backlog) |
| `obc-badge-command` | navigation-instruments | BridgeModeKey |
| `obc-bearing-indicator` | navigation-instruments | BridgeHeading (a tape; the bearing rose is backlog) |
| `obc-compass` | navigation-instruments | BridgeHeading (a tape; the compass rose is backlog) |
| `obc-compass-flat` | navigation-instruments | BridgeHeading (a tape, as the flat compass) |
| `obc-compass-indicator` | navigation-instruments | BridgeHeading (a tape; the compass rose is backlog) |
| `obc-compass-sector` | navigation-instruments | BridgeHeading (a tape; the sector rose is backlog) |
| `obc-current` | navigation-instruments | BridgeReadout (speed and set as text; the arrow drawing is backlog) |
| `obc-depth` | navigation-instruments | BridgeBarGauge |
| `obc-depth-actual` | navigation-instruments | BridgeBarGauge |
| `obc-depth-indicator` | navigation-instruments | BridgeBarGauge |
| `obc-depth-top-band` | navigation-instruments | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-draft-trim` | navigation-instruments | BridgeReadout (the values as text; the hull drawing is backlog) |
| `obc-gauge-bar-indicator` | navigation-instruments | BridgeBarGauge |
| `obc-gauge-horizontal` | navigation-instruments | BridgeBarGauge |
| `obc-gauge-proportional` | navigation-instruments | BridgeBarGauge |
| `obc-gauge-radial` | navigation-instruments | BridgeRadialGauge |
| `obc-gauge-radial-indicator` | navigation-instruments | BridgeRadialGauge |
| `obc-gauge-trend` | navigation-instruments | Sparkline beside a BridgeReadout (backlog as one composite) |
| `obc-gauge-trend-indicator` | navigation-instruments | Sparkline beside a BridgeReadout (backlog as one composite) |
| `obc-gauge-vertical` | navigation-instruments | BridgeBarGauge (the bar is horizontal; a vertical orientation is backlog) |
| `obc-gnss-skyplot` | navigation-instruments | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-graph-mini` | navigation-instruments | Sparkline |
| `obc-heading` | navigation-instruments | BridgeHeading |
| `obc-heading-indicator` | navigation-instruments | BridgeHeading |
| `obc-heave` | navigation-instruments | BridgeBarGauge |
| `obc-heave-indicator` | navigation-instruments | BridgeBarGauge |
| `obc-indicator-graph` | navigation-instruments | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-instrument-field` | navigation-instruments | BridgeSetpointReadout |
| `obc-main-engine` | navigation-instruments | BridgeCommandLever |
| `obc-main-engine-indicator` | navigation-instruments | BridgeCommandLever |
| `obc-pitch` | navigation-instruments | BridgeAttitude |
| `obc-pitch-indicator` | navigation-instruments | BridgeAttitude |
| `obc-pitch-roll` | navigation-instruments | BridgeAttitude |
| `obc-pitch-roll-heave` | navigation-instruments | BridgeAttitude (pitch and roll; heave beside it as a BridgeReadout) |
| `obc-pitch-roll-yaw` | navigation-instruments | BridgeAttitude (pitch and roll; yaw beside it as a BridgeReadout) |
| `obc-position-deviation` | navigation-instruments | BridgeReadout (the values as text; the plot is backlog) |
| `obc-propulsion-azimuth-indicator` | navigation-instruments | BridgeCommandLever (thrust; the azimuth angle is backlog) |
| `obc-rate-of-turn` | navigation-instruments | BridgeRateOfTurn |
| `obc-readout` | navigation-instruments | BridgeReadout |
| `obc-readout-list` | navigation-instruments | FlexPanel column of BridgeReadout |
| `obc-readout-list-item` | navigation-instruments | BridgeReadout (one item; a list is a FlexPanel column of them) |
| `obc-roll` | navigation-instruments | BridgeAttitude |
| `obc-roll-indicator` | navigation-instruments | BridgeAttitude |
| `obc-rot-indicator` | navigation-instruments | BridgeRateOfTurn |
| `obc-rot-linear` | navigation-instruments | BridgeRateOfTurn |
| `obc-rot-sector` | navigation-instruments | BridgeRateOfTurn |
| `obc-rudder` | navigation-instruments | BridgeRudder |
| `obc-rudder-indicator` | navigation-instruments | BridgeRudder |
| `obc-speed-arrows` | navigation-instruments | BridgeReadout (the speeds as text; the arrow drawing is backlog) |
| `obc-speed-directions` | navigation-instruments | BridgeReadout (the speeds as text; the arrow drawing is backlog) |
| `obc-speed-gauge` | navigation-instruments | BridgeRadialGauge |
| `obc-speed-indicator` | navigation-instruments | BridgeRadialGauge |
| `obc-surge-sway-yaw` | navigation-instruments | BridgeReadout (the values as text; the hull drawing is backlog) |
| `obc-thruster` | navigation-instruments | BridgeCommandLever |
| `obc-top-view-propulsion` | navigation-instruments | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-tunnel-thruster` | navigation-instruments | BridgeCommandLever |
| `obc-velocity-projection-plot` | navigation-instruments | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-watch` | navigation-instruments | BridgeRadialGauge (the circular frame and readout; the watch face is a RadialGauge) |
| `obc-watch-flat` | navigation-instruments | BridgeRadialGauge |
| `obc-wind` | navigation-instruments | BridgeReadout pair (speed and direction; the wind rose is backlog) |
| `obc-wind-indicator` | navigation-instruments | BridgeReadout pair (speed and direction; the wind rose is backlog) |
| `obc-wind-propulsion` | navigation-instruments | Backlog: a drawn symbol or instrument (DrawingSurface or a new control) |
| `obc-alert-detail-page` | pages | Outside the control set: a page composition, not a control |
| `obc-alert-list-page-small` | pages | Outside the control set: a page composition, not a control |
| `obc-alert-list-page-small-experimental` | pages | Outside the control set: a page composition, not a control |
