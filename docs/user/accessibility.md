(accessibility)=
# GUI.Forms accessibility

A Windows Forms control is a Win32 window, and Windows publishes it to assistive
technology through the control's own MSAA and UI Automation providers. A GUI.Forms
control is not a native window. Each control describes itself in a
`SemanticDescriptor`; the window assembles the descriptors into one
`SemanticSnapshot`, and each host adapter publishes that snapshot through the
platform's accessibility API. The program writes no provider code: a control
that describes itself correctly is accessible on every host.

## The semantic model

`Window::semantic_snapshot()` is the tree every host reads. Each `SemanticNode`
carries a role, a name, a description, a value, states, actions and the fields
`semantic_field_names()` lists. The snapshot is built after layout, never per
event, and a node's `generation` moves only when a control invalidates
`Dirty::semantics`.

The window completes three things a control does not state itself:

- **Labels.** A `Label` names the control `set_labelled_control` gives it, or, with
  `use_mnemonic`, the control after it in Tab order. The label publishes
  `label_for`; the field publishes `labelled_by` and, while it has no name of its
  own, the label's text as its name.
- **Tooltips.** A control with a plain tooltip (`Control::tool_tip_text`) and no
  name is named by it; a named control takes it as its description.
- **Focus scopes.** While a dialog or any other surface that contains focus is open,
  the snapshot holds that surface alone, with the overlays opened from it. A menu,
  a drop-down and a picker are not modal: the window, or the dialog, they opened over
  stays in the snapshot beside them. An action on a node behind one is refused while
  it is open, except `collapse` on the control that opened it.
- **Visibility.** A node wholly outside the viewports of its scrolling ancestors
  is `clipped`; hosts publish it as off screen.

## Host mapping

| Semantic model | Windows UI Automation | Windows MSAA | macOS NSAccessibility | Linux ATK / AT-SPI |
|---|---|---|---|---|
| role | `ControlType` | `accRole` | `AXRole`, `AXSubrole` | `AtkRole` |
| name, description | `Name`, `HelpText` | `accName`, `accDescription` | `AXDescription`, `AXHelp` | name, description |
| `labelled_by`, `label_for` | `LabeledBy` | none | `AXTitleUIElement` | `LABELLED_BY`, `LABEL_FOR` relations |
| `placeholder` | `HelpText` when no description | `accDescription` | `AXPlaceholderValue` | `placeholder-text` attribute |
| `validation_message` while `invalid` | `HelpText`, in place of the description | none: `accDescription` stays the description | `AXHelp`, in place of the description | description, in place of the description |
| editable text: a text box, or an editable combo box's editor | Text pattern on the field's own node | `accValue` | text attributes | `AtkText` |
| heading `level` | `HeadingLevel` (Windows 10 1809 SDK and later) | none | `AXHeading` role, level as `AXValue` | `ATK_ROLE_HEADING`, `level` attribute |
| table, row, cell, headers | Grid, Table, GridItem, TableItem patterns | children | `AXColumnHeaderUIElements` | `AtkTable`, `AtkTableCell` |
| selection containers | Selection pattern | `accSelection` | selected rows or children | `AtkSelection` |
| `clipped`, hidden | `IsOffscreen` | `STATE_SYSTEM_OFFSCREEN` | frame outside the view | `SHOWING` cleared |
| live region | `LiveSetting`, `LiveRegionChanged` | none | announcement request | `announcement`, or `notification` when assertive |
| `assertive` (an error toast) | `Assertive`, Notification event `ImportantMostRecent` (Windows 10 1709 SDK and later) | none | high priority | `live` attribute `assertive` |
| menu appears, closes | `MenuOpened`, `MenuClosed` | children change | `AXMenuOpened`, `AXMenuClosed` | children changed |
| focus | `AutomationFocusChanged` | `EVENT_OBJECT_FOCUS` naming the focused node | `AXFocusedUIElementChanged` | `focused` state change |
| reveal | ScrollItem pattern | none | none | none |
| `invalid`, `busy` | `IsDataValidForForm` | none | `AXInvalid`, `AXElementBusy` | `INVALID_ENTRY`, `BUSY` states |

`semantic_help_text` is the help text a host publishes: the validation
message while the node is invalid and has one, else the description. An
error a control reports through its provider (`Control::set_provider_error`)
is also a line of its description, `Error: ` and the message, so MSAA's
`accDescription` carries the error and the field's help together while UI
Automation's `HelpText` is the error alone.

An editable combo box publishes its editor through its own node
(`semantic_node_edits_text`): UI Automation's ComboBox control type gives
the field the Value pattern for its text, and GUI.Forms adds the Text pattern
there, with the editor's text and selection, because the editor has no node
of its own to carry it. A drop-down-list combo box, which has no editor,
publishes no Text pattern.

The Linux bridge is chosen by the build option `GUI_FORMS_LINUX_ACCESSIBILITY`:
`atk` (the default) publishes through ATK and atk-bridge; `atspi` publishes
the same tree through GUI.Forms' own AT-SPI bridge on STXlib's D-Bus client
(`stxlib::dbus`), with no ATK, GLib object system or libdbus. The `atspi`
bridge also publishes `required` (`REQUIRED` state), `described_by`
(`DESCRIBED_BY`), `error_by` (`ERROR_MESSAGE`), `controlled_nodes` and
`controlled_by` (`CONTROLLER_FOR`, `CONTROLLED_BY`), `language` (`Locale`),
`landmark` (`LANDMARK` or `FORM` role, `xml-roles` attribute), `shortcuts`
(the default action's key binding, `keyshortcuts` attribute), item status,
item type and length (description), custom actions (one Action entry each)
and `scroll` (scroll actions, `scroll-x` and `scroll-y` attributes).
`peripheral` has no AT-SPI field. Beside the `focused` state change it emits
`Event.Focus`, and on each window `Event.Window` `Create`, `Activate`,
`Deactivate` and `Destroy` with the `ACTIVE` state. Each key the window
receives is first sent to the registry's `DeviceEventController`
(`NotifyListenersSync`), as GTK does; the window receives the key whatever the
listeners answer. Every method it answers or calls, every signal and every
property, with its D-Bus signature, comes from one table
(`src/host/linux/accessibility/atspi_mapping.hpp`): calls and replies are
checked against it, `Introspect` answers from it, and the test
`gui_forms_atspi_introspection_tests` compares it with the registry's own
introspection.

## Host preferences

Capability `accessibility_preferences` feeds each window the user's motion and text
size ([GUI.Forms host capabilities](hosts-and-capabilities.md)). A change the host
reports replaces the window's `PresentationSettings::reduced_motion` and
`text_scale`; a setting the host did not change keeps what the program set.
macOS Increase Contrast is reported as `CompositorState::increased_contrast` and
never turns on `high_contrast`. A preference change restyles and repaints the
window; only `text_scale` and `minimum_content_scale` lay it out again.

`PresentationSettings::assistive_technology_active` says whether a screen
reader or another assistive client is attached: UI Automation's
`UiaClientsAreListening` on Windows (checked when a client asks for the
window's provider, and at most once a second while one listens), VoiceOver
(`NSWorkspace.voiceOverEnabled`, observed) on macOS, and `org.a11y.Status`
(`IsEnabled` or `ScreenReaderEnabled`, followed) on Linux. The host sets it;
a program's own setting does not change it.

### Text and size classes

`PresentationSettings::text_classes` (`TextClassFactors`) gives each class its own
factor, 1 by default and 0.5 to 4: titles (the theme's heading and title fonts),
captions, body (every other text), monospace, and minimum control sizes. The factor
multiplies the class's scaled lengths after `text_scale`. A user can enlarge captions
alone without changing the theme or the global scale. Physical lengths (`dpx`, whole
device pixels; [GUI.Forms theme values](theme-values.md)) are not affected: they follow
the display scale alone, as the focus ring's width and offset do. A font's class is the theme typography token it is: a control that
takes `product::typography(control).caption` through `text_font` or `effective_font` is
a caption reader, and so is one that reads a role's em (`text_role_em`). The minimum-size
factor scales the theme's control heights that read
`Control::effective_minimum_size_scale`; among the stock controls, only `Card`'s header
and footer read it.

A change reaches layout as a text-scale change does, but only the controls that read a
changed class are measured again (`Control::reads_text_class`). Windows has the single
text-size slider, and macOS Dynamic Type sizes text styles together; neither enlarges
one class alone.

### High-contrast palette

While Windows high contrast is on, GUI.Forms draws high contrast in the
active contrast theme's colors, a theme the user edited included. The
Windows host reads them with `GetSysColor` into
`SystemColourHints::high_contrast` (a `HighContrastPalette`: `window`,
`window_text`, `button_face`, `button_text`, `highlight`, `highlight_text`,
`gray_text`, `hot_light`) and reports them again on `WM_SYSCOLORCHANGE`,
`WM_THEMECHANGED` and `WM_SETTINGCHANGE`.

| Drawn as | Windows system color |
| --- | --- |
| paper, its ink and lines | `COLOR_WINDOW`, `COLOR_WINDOWTEXT` |
| chrome plates and their ink | `COLOR_BTNFACE`, `COLOR_BTNTEXT` |
| a selection, a pressed part | `COLOR_HIGHLIGHT`, `COLOR_HIGHLIGHTTEXT` |
| disabled ink | `COLOR_GRAYTEXT` |
| focus cue, hot and pending edges | `COLOR_HOTLIGHT` |

The pressed, disabled and invalid edges have no system color and stay
GUI.Forms' own. The palette is the resources' current state: each
control's visual context reads it when the control resolves, and a
theme's high-contrast records in it are made the first time a part asks
(`ApplicationResources::host_high_contrast`). A window, dialog or control
created or attached while high contrast is on draws in it at once. A
palette change drops the records and repaints every window without
laying it out. macOS, Linux and a Windows
session without high contrast report no palette; a window with
`high_contrast` set there draws in GUI.Forms' own palette
(`gui_forms_high_contrast_palette()`).

## Timing, motion and flashing

- A tooltip opened from the keyboard stays until focus moves or Escape closes it.
  A pointer tooltip stays while the pointer is over its control or the bubble; it
  closes after `ToolTipSettings::auto_pop_delay` only when the program sets one.
- A toast's duration stops while the pointer or focus is inside it, the window is
  inactive or a screen reader is attached (`PresentationSettings::
  assistive_technology_active`), and runs again with at least one second left. With a
  reader attached a timed toast stays until it is closed, replaced or acted on. F6 moves focus into the
  toast that shows and back; Escape closes a closable toast. A toast that would
  cover the focused control shows at the top of the client area.
- No library blink is faster than three flashes a second (`minimum_flash_phase`,
  167 ms a phase).
- Reduced motion settles animations at their end state.

## Focus after a removal

When the focused control is disabled, hidden, detached, made unfocusable or begins
initialization, focus moves at the next settle to the next Tab stop in the active focus
scope, else the previous one, and to the window only when the scope has none. A screen
reader then announces that control, not the whole window.
`Window::focus_successor_proposed` names the removed control and the proposal first; a
handler may choose another focusable control in the scope
([Input and focus](input-and-focus.md#focus)).

## Checks any window runs

Two audits run on any window, through MCP's `inspect` sections and as functions a test
calls.

- **Role contracts** (`audit_semantic_contracts`,
  `gui_forms/semantics/contracts/semantic_contracts.hpp`). One table,
  `semantic_role_contracts()`, holds every role's structural rules: a tab is selectable and
  sits in a tab list, and a controlled panel is a tab panel; rows, cells and headers sit in
  a table or tree grid within its counts; menu items sit in a menu or menu bar; radio
  buttons sit in a radio group; a slider, progress bar or meter has a value inside a
  minimum below a maximum. For every node, a position in a set comes with the set's size,
  and every stable identity is unique on its surface. A role absent from the table fails
  as `no_contract`. Builds without `NDEBUG` audit every semantic snapshot and write each
  defect once to standard error, with the node's stable ID. MCP section: `contracts`.
- **Guidelines** (`audit_window_guidelines`,
  `gui_forms/semantics/guidelines/window_guidelines.hpp`). Target size: a press or select
  target is 24 by 24 units, or smaller with no other target inside the 24-unit circle on
  its centre. Named actions: every node with an action has a name. Rendered text
  contrast: the window's raster inside a text node's bounds is split at the middle
  luminance, and the two groups' most frequent colours must reach 4.5:1, or 3:1 for text
  of 18 units or 14 units bold. The raster is the same on every host, so the result is
  too. MCP section: `guidelines`.

GUI.Forms Controls keeps both on every page, and GUI.Forms Graphics on each page that
shows a stock control: `gui_forms_semantic_gallery_tests` audits the contracts, the lints
check target size and names, and `gui_forms_window_guideline_gallery_tests` and
`gui_forms_window_guideline_graphics_tests` check text contrast in the stock theme, light
and dark.

## Program checklist

1. Give every operable control a name: its text, a `Label` that names it, or
   `accessible_name`. An icon-only button needs `accessible_name` or a tooltip.
2. Keep the visible text inside the accessible name when both are set.
3. Keep Tab order equal to reading order, and every control reachable by Tab.
   Declare F6 regions (`set_focus_regions`) for a window with panes.
4. Keep pointer targets at least 24 by 24 units, or keep every other target outside the
   24-unit circle on a smaller one's centre.
5. Run the window at `text_scale` 2 and check that nothing is cut off.
6. Give images and figures a description.
7. Use an error severity only for errors: an error toast interrupts.
8. Test with the platform's screen reader: Narrator or NVDA on Windows, VoiceOver
   on macOS, Orca on Linux.
9. Test with the platform's keyboard aids on: Sticky Keys and Mouse Keys on Windows,
   Sticky Keys and Mouse Keys on macOS, the GNOME equivalents on Linux. Every drag
   (docking, a node canvas move, a list reorder) needs a keyboard alternative.

The Gallery lints (`gui_forms_accessibility_gallery_lint_tests`) check items 1 to 5
for every stock control family.

## Conformance statement template

A program states its own conformance; GUI.Forms supplies the controls and the host
mapping. A statement in the VPAT 2.5 form names, for each WCAG 2.2 Level A and AA
criterion, one of Supports, Partially Supports, Does Not Support or Not Applicable,
with remarks.

```text
Product: <name> <version>
Platforms: <Windows 10 and later | macOS 14 and later | Linux X11 with AT-SPI>
Built on: GUI.Forms <version>
Evaluation: <screen readers and versions>, <date>
Standard: WCAG 2.2 Level AA

1.1.1 Non-text Content        <level>  <remarks>
1.3.1 Info and Relationships  <level>  <remarks>
1.4.3 Contrast (Minimum)      <level>  <remarks: theme and presentation>
1.4.4 Resize Text             <level>  <remarks: text_scale 2>
1.4.13 Content on Hover/Focus <level>  <remarks>
2.1.1 Keyboard                <level>  <remarks>
2.1.2 No Keyboard Trap        <level>  <remarks>
2.2.1 Timing Adjustable       <level>  <remarks: toasts>
2.3.1 Three Flashes           <level>  <remarks>
2.4.3 Focus Order             <level>  <remarks>
2.4.7 Focus Visible           <level>  <remarks>
2.5.3 Label in Name           <level>  <remarks>
2.5.8 Target Size (Minimum)   <level>  <remarks>
3.3.8 Accessible Authentication <level> <remarks: paste into password fields>
4.1.2 Name, Role, Value       <level>  <remarks>
4.1.3 Status Messages         <level>  <remarks: live regions>
```
