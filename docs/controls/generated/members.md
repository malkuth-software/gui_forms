# Member manifest

Generated from `manifests/members.json` by `python3 tools/control_registry.py render`. Do not edit.

Every GUI.Forms control and every property, event and method on each, against its Windows Forms (.NET 8 or later) counterpart: supported, deferred or excluded, or unclassified when no decision is recorded. Each control's API reference page lists its members; this page counts them. `python3 tools/control_registry.py members --check` fails when the manifest and the registry disagree.

## Totals

| Supported | Deferred | Excluded | Unclassified | GUI.Forms-only |
|---|---|---|---|---|
| 3813 | 694 | 1590 | 1000 | 2703 |

## GUI.Forms types

| Type | Windows Forms | Supported | Deferred | Excluded | Unclassified | GUI.Forms-only |
|---|---|---|---|---|---|---|
| `Control` | `Control` | 343 | 52 | 115 | 109 | 262 |
| `Component` | `Component` | 11 | 2 | 5 | 2 | 11 |
| `ButtonBase` | `ButtonBase` | 36 | 4 | 9 | 4 | 20 |
| `Button` | `Button` | 15 | 0 | 0 | 1 | 9 |
| `DropDownButton` | `ToolStripSplitButton` | 11 | 5 | 6 | 0 | 3 |
| `LinkLabel` | `LinkLabel` | 5 | 2 | 10 | 1 | 0 |
| `CommandBar` | `ToolStrip` | 9 | 32 | 22 | 15 | 3 |
| `WindowCapsule` | GUI.Forms-only | 7 | 0 | 0 | 1 | 8 |
| `TextBox` | `TextBox` | 36 | 4 | 1 | 14 | 35 |
| `TokenBox` | GUI.Forms-only | 12 | 0 | 0 | 2 | 14 |
| `SearchField` | GUI.Forms-only | 9 | 0 | 0 | 3 | 12 |
| `ButtonTextBox` | GUI.Forms-only | 12 | 0 | 0 | 4 | 16 |
| `MaskedTextBox` | `MaskedTextBox` | 29 | 9 | 11 | 4 | 5 |
| `RichTextBox` | `RichTextBox` | 29 | 26 | 20 | 6 | 18 |
| `Label` | `Label` | 18 | 5 | 11 | 10 | 9 |
| `TextBlock` | GUI.Forms-only | 7 | 0 | 0 | 3 | 10 |
| `Badge` | GUI.Forms-only | 7 | 0 | 0 | 0 | 7 |
| `IndicatorLamp` | GUI.Forms-only | 12 | 0 | 0 | 1 | 13 |
| `InfoBanner` | GUI.Forms-only | 8 | 0 | 0 | 0 | 8 |
| `EmptyState` | GUI.Forms-only | 5 | 0 | 0 | 0 | 5 |
| `Toast` | GUI.Forms-only | 4 | 0 | 0 | 1 | 5 |
| `PictureBox` | `PictureBox` | 11 | 2 | 19 | 9 | 7 |
| `SvgItem` | GUI.Forms-only | 5 | 0 | 0 | 2 | 7 |
| `ProgressBar` | `ProgressBar` | 20 | 2 | 11 | 10 | 11 |
| `ProgressRing` | GUI.Forms-only | 10 | 0 | 0 | 0 | 10 |
| `Spinner` | GUI.Forms-only | 4 | 0 | 0 | 0 | 4 |
| `SweepScope` | GUI.Forms-only | 4 | 0 | 0 | 1 | 5 |
| `Sparkline` | GUI.Forms-only | 9 | 0 | 0 | 1 | 10 |
| `PlotView` | GUI.Forms-only | 29 | 0 | 0 | 6 | 35 |
| `PieChart` | GUI.Forms-only | 14 | 0 | 0 | 2 | 16 |
| `Plot3DView` | GUI.Forms-only | 19 | 0 | 0 | 6 | 25 |
| `PlotAxisItem` | GUI.Forms-only | 9 | 0 | 0 | 1 | 10 |
| `PlotSeriesItem` | GUI.Forms-only | 15 | 0 | 0 | 14 | 29 |
| `PlotAnnotationItem` | GUI.Forms-only | 3 | 0 | 0 | 1 | 4 |
| `ListBox` | `ListBox` | 24 | 17 | 10 | 10 | 12 |
| `CheckedListBox` | `CheckedListBox` | 15 | 6 | 5 | 1 | 3 |
| `ComboBox` | `ComboBox` | 30 | 15 | 13 | 7 | 8 |
| `TreeView` | `TreeView` | 25 | 31 | 24 | 3 | 5 |
| `ObjectView` | `ListView` | 30 | 25 | 45 | 22 | 11 |
| `ListView` | `ListView` | 79 | 25 | 33 | 7 | 32 |
| `TreeListView` | GUI.Forms-only | 38 | 0 | 0 | 5 | 43 |
| `VirtualRowsView` | GUI.Forms-only | 46 | 0 | 0 | 2 | 48 |
| `DataGridView` | `DataGridView` | 219 | 63 | 139 | 32 | 72 |
| `ChoiceGroup` | GUI.Forms-only | 7 | 0 | 0 | 2 | 9 |
| `BreadcrumbTrail` | GUI.Forms-only | 12 | 0 | 0 | 3 | 15 |
| `CheckBox` | `CheckBox` | 11 | 2 | 0 | 5 | 3 |
| `RadioButton` | `RadioButton` | 9 | 3 | 0 | 4 | 4 |
| `ToggleSwitch` | GUI.Forms-only | 7 | 0 | 0 | 0 | 7 |
| `RangeControl` | GUI.Forms-only | 13 | 0 | 0 | 1 | 14 |
| `TrackBar` | `TrackBar` | 25 | 2 | 9 | 6 | 8 |
| `Rating` | GUI.Forms-only | 4 | 0 | 0 | 2 | 6 |
| `ValueBar` | GUI.Forms-only | 33 | 0 | 0 | 4 | 37 |
| `NumericUpDown` | `NumericUpDown` | 20 | 2 | 1 | 3 | 9 |
| `DomainUpDown` | `DomainUpDown` | 9 | 1 | 1 | 4 | 4 |
| `ColorPicker` | GUI.Forms-only | 6 | 0 | 0 | 3 | 9 |
| `ColorValueEditor` | GUI.Forms-only | 8 | 0 | 0 | 4 | 12 |
| `FlagsValueEditor` | GUI.Forms-only | 3 | 0 | 0 | 5 | 8 |
| `PropertyGrid` | `PropertyGrid` | 26 | 12 | 42 | 12 | 18 |
| `PropertyList` | GUI.Forms-only | 17 | 0 | 0 | 5 | 22 |
| `DateTimePicker` | `DateTimePicker` | 22 | 5 | 20 | 9 | 7 |
| `MonthCalendar` | `MonthCalendar` | 30 | 3 | 13 | 19 | 7 |
| `Panel` | `Panel` | 12 | 0 | 1 | 3 | 7 |
| `GroupBox` | `GroupBox` | 6 | 0 | 3 | 16 | 1 |
| `ScaledGroupBox` | GUI.Forms-only | 4 | 0 | 0 | 1 | 5 |
| `MaterialPanel` | GUI.Forms-only | 1 | 0 | 0 | 0 | 1 |
| `Card` | GUI.Forms-only | 10 | 0 | 0 | 1 | 11 |
| `ExpandableSections` | GUI.Forms-only | 7 | 0 | 0 | 0 | 7 |
| `ContainerControl` | `ContainerControl` | 18 | 0 | 8 | 5 | 15 |
| `UserControl` | `UserControl` | 5 | 1 | 2 | 3 | 3 |
| `CompositeControl` | GUI.Forms-only | 11 | 0 | 0 | 2 | 13 |
| `TabControl` | `TabControl` | 26 | 8 | 14 | 4 | 7 |
| `PageStrip` | GUI.Forms-only | 30 | 0 | 0 | 7 | 37 |
| `PageView` | GUI.Forms-only | 8 | 0 | 0 | 1 | 9 |
| `NavigationPane` | GUI.Forms-only | 19 | 0 | 0 | 2 | 21 |
| `DockSite` | GUI.Forms-only | 53 | 0 | 0 | 6 | 59 |
| `DockNavigator` | GUI.Forms-only | 10 | 0 | 0 | 4 | 14 |
| `TabPage` | `TabPage` | 8 | 2 | 7 | 6 | 2 |
| `FlexPanel` | GUI.Forms-only | 7 | 0 | 0 | 4 | 11 |
| `GridPanel` | GUI.Forms-only | 13 | 0 | 0 | 4 | 17 |
| `BlockPanel` | GUI.Forms-only | 9 | 0 | 0 | 6 | 15 |
| `FlowLayoutPanelCompat` | `FlowLayoutPanel` | 8 | 0 | 0 | 4 | 7 |
| `TableLayoutPanelCompat` | `TableLayoutPanel` | 20 | 2 | 1 | 12 | 9 |
| `ResponsiveTrackPanel` | GUI.Forms-only | 8 | 0 | 0 | 3 | 11 |
| `FormLayout` | GUI.Forms-only | 10 | 0 | 0 | 1 | 11 |
| `ScaledPanel` | GUI.Forms-only | 4 | 0 | 0 | 1 | 5 |
| `SplitContainer` | `SplitContainer` | 26 | 6 | 4 | 7 | 8 |
| `SplitterPanel` | `SplitterPanel` | 9 | 1 | 6 | 7 | 0 |
| `Splitter` | `Splitter` | 11 | 3 | 10 | 4 | 5 |
| `CommandOverflowPanel` | GUI.Forms-only | 3 | 0 | 0 | 3 | 6 |
| `MasterDetailView` | GUI.Forms-only | 11 | 0 | 0 | 1 | 12 |
| `ScrollableControl` | `ScrollableControl` | 28 | 0 | 1 | 10 | 20 |
| `ScrollBar` | `ScrollBar` | 20 | 2 | 10 | 6 | 8 |
| `HScrollBar` | `HScrollBar` | 1 | 0 | 0 | 0 | 0 |
| `VScrollBar` | `VScrollBar` | 1 | 0 | 0 | 1 | 0 |
| `TimelineStrip` | GUI.Forms-only | 7 | 0 | 0 | 0 | 7 |
| `MenuStrip` | `MenuStrip` | 14 | 4 | 2 | 0 | 9 |
| `ToolStrip` | `ToolStrip` | 30 | 22 | 22 | 18 | 17 |
| `RibbonFontControl` | GUI.Forms-only | 9 | 0 | 0 | 1 | 10 |
| `RibbonColorPicker` | GUI.Forms-only | 10 | 0 | 0 | 0 | 10 |
| `BackstageView` | GUI.Forms-only | 3 | 0 | 0 | 2 | 5 |
| `RibbonGallery` | GUI.Forms-only | 19 | 0 | 0 | 7 | 26 |
| `StatusStrip` | `StatusStrip` | 4 | 2 | 3 | 2 | 0 |
| `QuickAccessToolbar` | GUI.Forms-only | 10 | 0 | 0 | 0 | 10 |
| `ToolStripPanel` | `ToolStripPanel` | 9 | 3 | 7 | 7 | 5 |
| `ToolStripContainer` | `ToolStripContainer` | 22 | 0 | 6 | 9 | 12 |
| `BindingNavigator` | `BindingNavigator` | 11 | 2 | 2 | 4 | 1 |
| `Ribbon` | GUI.Forms-only | 50 | 0 | 0 | 5 | 55 |
| `ContextMenu` | `ContextMenuStrip` | 10 | 0 | 0 | 0 | 5 |
| `DockWorkspace` | GUI.Forms-only | 67 | 0 | 0 | 19 | 86 |
| `Command` | GUI.Forms-only | 15 | 0 | 0 | 4 | 19 |
| `FontCommand` | GUI.Forms-only | 6 | 0 | 0 | 1 | 7 |
| `ColorCommand` | GUI.Forms-only | 8 | 0 | 0 | 0 | 8 |
| `GalleryCommand` | GUI.Forms-only | 12 | 0 | 0 | 0 | 12 |
| `AnchoredOverlayLayer` | GUI.Forms-only | 3 | 0 | 0 | 1 | 4 |
| `FontDialog` | `FontDialog` | 19 | 1 | 13 | 2 | 15 |
| `TaskDialog` | `TaskDialog` | 23 | 0 | 1 | 1 | 21 |
| `ThreadExceptionDialog` | `ThreadExceptionDialog` | 7 | 0 | 1 | 1 | 3 |
| `LcdGauge` | GUI.Forms-only | 8 | 0 | 0 | 0 | 8 |
| `LcdPane` | GUI.Forms-only | 12 | 0 | 0 | 0 | 12 |
| `SevenSegmentDisplay` | GUI.Forms-only | 7 | 0 | 0 | 0 | 7 |
| `GaugeBase` | GUI.Forms-only | 8 | 0 | 0 | 1 | 9 |
| `LinearGauge` | GUI.Forms-only | 0 | 0 | 0 | 0 | 0 |
| `RadialGauge` | GUI.Forms-only | 0 | 0 | 0 | 0 | 0 |
| `Dial` | GUI.Forms-only | 3 | 0 | 0 | 2 | 5 |
| `StepIndicator` | GUI.Forms-only | 7 | 0 | 0 | 0 | 7 |
| `Wizard` | GUI.Forms-only | 19 | 0 | 0 | 6 | 25 |
| `WizardPage` | GUI.Forms-only | 3 | 0 | 0 | 1 | 4 |
| `Callout` | GUI.Forms-only | 13 | 0 | 0 | 2 | 15 |
| `ModalLayer` | GUI.Forms-only | 10 | 0 | 0 | 2 | 12 |
| `LookupComboBox` | GUI.Forms-only | 14 | 0 | 0 | 2 | 16 |
| `PopupContainerBox` | GUI.Forms-only | 9 | 0 | 0 | 2 | 11 |
| `CheckedComboBox` | GUI.Forms-only | 14 | 0 | 0 | 3 | 17 |
| `AboutDialog` | GUI.Forms-only | 5 | 0 | 0 | 1 | 6 |
| `FolderBrowserDialog` | `FolderBrowserDialog` | 9 | 7 | 5 | 0 | 3 |
| `ColorDialog` | `ColorDialog` | 6 | 6 | 2 | 0 | 2 |
| `ToolTip` | `ToolTip` | 15 | 11 | 5 | 2 | 6 |
| `RibbonToolTip` | GUI.Forms-only | 15 | 0 | 0 | 0 | 15 |
| `DrawingSurface` | GUI.Forms-only | 2 | 0 | 0 | 0 | 2 |
| `RasterCanvas` | GUI.Forms-only | 8 | 0 | 0 | 2 | 10 |
| `NodeCanvas` | GUI.Forms-only | 55 | 0 | 0 | 14 | 69 |
| `LiveSurface` | GUI.Forms-only | 12 | 0 | 0 | 1 | 13 |
| `SubSurfaceHost` | GUI.Forms-only | 15 | 0 | 0 | 1 | 16 |
| `ContentSurface` | GUI.Forms-only | 18 | 0 | 0 | 2 | 20 |
| `HostedDocument` | GUI.Forms-only | 19 | 0 | 0 | 12 | 31 |
| `ContentTextEditor` | GUI.Forms-only | 26 | 0 | 0 | 2 | 28 |
| `MetricsView` | GUI.Forms-only | 2 | 0 | 0 | 0 | 2 |
| `PlotLinkGroup` | GUI.Forms-only | 6 | 0 | 0 | 1 | 7 |
| `Timer` | `Timer` | 7 | 1 | 1 | 0 | 1 |
| `BackgroundWorker` | `BackgroundWorker` | 11 | 0 | 3 | 1 | 1 |
| `NotifyIcon` | `NotifyIcon` | 21 | 5 | 0 | 0 | 6 |
| `ToastNotification` | GUI.Forms-only | 9 | 0 | 0 | 0 | 9 |
| `OpenFileDialog` | `OpenFileDialog` | 12 | 3 | 2 | 0 | 4 |
| `SaveFileDialog` | `SaveFileDialog` | 11 | 1 | 2 | 0 | 4 |
| `ImageList` | `ImageList` | 18 | 0 | 6 | 5 | 18 |
| `ErrorProvider` | `ErrorProvider` | 21 | 0 | 1 | 6 | 6 |
| `HelpProvider` | `HelpProvider` | 18 | 0 | 0 | 1 | 6 |
| `HelpBook` | GUI.Forms-only | 21 | 0 | 0 | 14 | 35 |
| `HelpBookViewer` | GUI.Forms-only | 28 | 0 | 0 | 14 | 42 |
| `HelpBookSystem` | `Help` | 36 | 0 | 0 | 9 | 42 |
| `SemanticFeedback` | GUI.Forms-only | 7 | 0 | 0 | 1 | 8 |
| `Binding` | `Binding` | 17 | 0 | 4 | 5 | 3 |
| `BindingSource` | `BindingSource` | 58 | 2 | 20 | 18 | 21 |
| `BindingContext` | `BindingContext` | 11 | 0 | 3 | 0 | 1 |
| `TextBoxBase` | `TextBoxBase` | 21 | 19 | 3 | 6 | 2 |
| `ListControl` | `ListControl` | 2 | 23 | 8 | 2 | 1 |
| `UpDownBase` | `UpDownBase` | 11 | 3 | 12 | 6 | 2 |
| `BusinessCard` | GUI.Forms-only | 17 | 0 | 0 | 1 | 18 |
| `Window` | `Form` | 323 | 27 | 52 | 50 | 312 |

## Windows Forms types without a GUI.Forms type

| Windows Forms | Type status | Note | Supported | Deferred | Excluded | Unclassified | GUI.Forms-only |
|---|---|---|---|---|---|---|---|
| `ColumnHeader` | supported | `ListViewColumn` (struct in list_view.hpp) | 6 | 5 | 3 | 0 | 0 |
| `DataGridViewTextBoxColumn` | supported | `DataGridViewColumn` with `DataGridViewColumnKind::text` | 2 | 0 | 0 | 1 | 0 |
| `DataGridViewCheckBoxColumn` | supported | `DataGridViewColumn` with `DataGridViewColumnKind::check_box` | 2 | 3 | 1 | 0 | 0 |
| `DataGridViewComboBoxColumn` | supported | `DataGridViewColumn` with `DataGridViewColumnKind::combo_box` | 4 | 7 | 1 | 0 | 0 |
| `DataGridViewButtonColumn` | supported | `DataGridViewColumn` with `DataGridViewColumnKind::button` | 3 | 0 | 1 | 0 | 0 |
| `DataGridViewImageColumn` | supported | `DataGridViewColumn` with `DataGridViewColumnKind::image` | 3 | 1 | 2 | 0 | 0 |
| `DataGridViewLinkColumn` | supported | `DataGridViewColumn` with `DataGridViewColumnKind::link` | 4 | 1 | 3 | 0 | 0 |
| `DataGridViewTextBoxEditingControl` | excluded | The grid edits text in a plain hosted `TextBox` (`DataGridView::editing_control`); there is no editing-control interface or type. | 0 | 0 | 11 | 0 | 0 |
| `DataGridViewComboBoxEditingControl` | excluded | A combo box cell chooses from the grid's own `ContextMenu` of its column's items; there is no editing control type. | 0 | 0 | 11 | 0 | 0 |
| `ToolStripDropDown` | supported | `ContextMenu` for menus; other content opens as an overlay or Popup window (`SurfaceRoot::open_overlay`) | 4 | 17 | 32 | 3 | 0 |
| `ToolStripDropDownMenu` | supported | `ContextMenu` (class in context_menu.hpp) | 0 | 1 | 2 | 1 | 0 |
| `ToolStripContentPanel` | supported | `ToolStripContainer::content_panel` (a `Panel`) | 11 | 2 | 5 | 2 | 0 |
| `ToolStripPanelRow` | supported | one entry of `ToolStripPanel::rows` (the strips of a row, in order) | 3 | 8 | 6 | 0 | 0 |
| `ToolStripItem` | supported | `ToolStripItemSpec` (struct in tool_strip.hpp), laid out as `ToolStrip::realized_items` | 11 | 25 | 56 | 67 | 0 |
| `ToolStripDropDownItem` | supported | `ToolStripItemSpec::drop_down` (a `MenuItemSpec` list) with `ToolStrip::show_drop_down` and `drop_down_item_invoked` | 6 | 5 | 6 | 2 | 0 |
| `ToolStripButton` | supported | `ToolStripItemSpec` with `ToolStripItemKind::button` (struct in tool_strip.hpp) | 3 | 1 | 2 | 3 | 0 |
| `ToolStripLabel` | supported | `ToolStripItemSpec` with `ToolStripItemKind::label` (struct in tool_strip.hpp) | 0 | 3 | 3 | 1 | 0 |
| `ToolStripSeparator` | supported | `ToolStripItemSpec` with `ToolStripItemKind::separator` (struct in tool_strip.hpp) | 0 | 0 | 15 | 1 | 0 |
| `ToolStripDropDownButton` | supported | `ToolStripItemSpec` with `ToolStripItemKind::drop_down_button` (struct in tool_strip.hpp) | 0 | 2 | 0 | 1 | 0 |
| `ToolStripControlHost` | supported | the hosted `ToolStripItemKind` items (`combo_box`, `text_box`, `progress_bar`), their controls from `ToolStrip::combo_box`, `text_box` and `progress_bar` | 13 | 2 | 21 | 0 | 0 |
| `ToolStripComboBox` | supported | `ToolStripItemSpec` with `ToolStripItemKind::combo_box`; its `ComboBox` from `ToolStrip::combo_box` | 24 | 5 | 9 | 1 | 0 |
| `ToolStripTextBox` | supported | `ToolStripItemSpec` with `ToolStripItemKind::text_box`; its `TextBox` from `ToolStrip::text_box` | 30 | 14 | 6 | 3 | 0 |
| `ToolStripProgressBar` | supported | `ToolStripItemSpec` with `ToolStripItemKind::progress_bar`; its `ProgressBar` from `ToolStrip::progress_bar` | 15 | 2 | 3 | 1 | 0 |
| `ToolStripStatusLabel` | supported | `ToolStripItemSpec` with `ToolStripItemKind::label` on a `StatusStrip` | 2 | 1 | 2 | 1 | 0 |
| `ToolStripMenuItem` | supported | `MenuItemSpec` (struct in context_menu.hpp); a menu strip's top level is `MenuStripItemSpec` | 4 | 3 | 3 | 3 | 0 |
| `ToolStripOverflow` | supported | the strip's overflow menu (`ToolStrip::show_overflow`, `ToolStrip::overflow_item_ids`) | 0 | 0 | 1 | 0 | 0 |
| `CommonDialog` | supported | The dialog components (`ColorDialog`, `FolderBrowserDialog`, `FontDialog`, `OpenFileDialog`, `SaveFileDialog`), with no shared base | 0 | 3 | 3 | 3 | 0 |
| `FileDialog` | supported | `OpenFileDialog` and `SaveFileDialog`, which each declare the file dialog members, with no shared base | 7 | 1 | 8 | 7 | 0 |
| `MessageBox` | supported | `show_message_box` (free function in components/message_box/message_box.hpp) with `MessageBoxRequest` and `MessageBoxResult` | 0 | 0 | 0 | 1 | 0 |
| `AxHost` | excluded | GUI.Forms hosts no ActiveX controls. | 0 | 0 | 78 | 0 | 0 |
| `WebBrowserBase` | excluded | GUI.Forms embeds no browser engine. | 0 | 0 | 45 | 0 | 0 |
| `WebBrowser` | excluded | GUI.Forms embeds no browser engine. | 0 | 0 | 59 | 0 | 0 |
| `MdiClient` | excluded | MDI is a presentation of the window's docking document area (`Window::mdi_children`); there is no MDI client control. | 0 | 0 | 3 | 0 | 0 |
| `PrintPreviewControl` | excluded | GUI.Forms has no printing support. | 0 | 0 | 13 | 0 | 0 |
| `PrintPreviewDialog` | excluded | GUI.Forms has no printing support. | 0 | 0 | 66 | 0 | 0 |
| `PrintDialog` | excluded | GUI.Forms has no printing support. | 0 | 0 | 11 | 0 | 0 |
| `PageSetupDialog` | excluded | GUI.Forms has no printing support. | 0 | 0 | 12 | 0 | 0 |
| `ComponentEditorPage` | excluded | GUI.Forms has no designer host. | 0 | 0 | 0 | 0 | 0 |
| `NativeWindow` | unclassified | w-review: a platform-extension review row under ADR-001 | 0 | 0 | 0 | 13 | 0 |
| `ListViewItem` | supported | `ListViewItem` (struct in list_view.hpp) | 15 | 5 | 10 | 2 | 0 |
| `ListViewGroup` | supported | `ListViewGroup` (struct in list_view.hpp) | 5 | 7 | 2 | 0 | 0 |
| `TreeNode` | supported | `TreeViewItem` (struct in tree_view.hpp), records of a flat list with depths | 27 | 9 | 11 | 0 | 0 |
| `DataGridViewBand` | supported | `DataGridViewColumn` and `DataGridViewRow` values with the `DataGridView` row and column methods | 8 | 0 | 6 | 1 | 0 |
| `DataGridViewRow` | supported | `DataGridViewRow` (struct in data_grid_view_rows.hpp) with the `DataGridView` row methods | 12 | 2 | 6 | 3 | 0 |
| `DataGridViewColumn` | supported | `DataGridViewColumn` (struct in data_grid_view.hpp) | 14 | 1 | 2 | 4 | 0 |
| `DataGridViewCell` | supported | `DataGridView` cell methods by row position and column index (`DataGridViewCellAddress`) | 53 | 4 | 36 | 2 | 0 |
| `DataGridViewCellStyle` | supported | `DataGridViewCellStyle` (struct in data_grid_view_types.hpp) | 12 | 3 | 2 | 2 | 0 |
| `DataGridViewTextBoxCell` | supported | Cells of a `DataGridViewColumnKind::text` column, addressed through `DataGridView` | 1 | 0 | 1 | 0 | 0 |
| `DataGridViewCheckBoxCell` | supported | Cells of a `DataGridViewColumnKind::check_box` column, addressed through `DataGridView` | 1 | 3 | 6 | 0 | 0 |
| `DataGridViewComboBoxCell` | supported | Cells of a `DataGridViewColumnKind::combo_box` column, addressed through `DataGridView` | 3 | 7 | 2 | 0 | 0 |
| `DataGridViewButtonCell` | supported | Cells of a `DataGridViewColumnKind::button` column, addressed through `DataGridView` | 1 | 0 | 2 | 0 | 0 |
| `DataGridViewImageCell` | supported | Cells of a `DataGridViewColumnKind::image` column, addressed through `DataGridView` | 2 | 0 | 2 | 0 | 0 |
| `DataGridViewLinkCell` | supported | Cells of a `DataGridViewColumnKind::link` column, addressed through `DataGridView` | 3 | 1 | 4 | 0 | 0 |
| `DataGridViewHeaderCell` | excluded | Headers are painted parts of the grid, not cell objects; column fields and `DataGridView::realized_columns` describe them. | 0 | 0 | 2 | 0 | 0 |
| `DataGridViewColumnHeaderCell` | supported | The header fields of `DataGridViewColumn` (`header_text`, `header_cell_style`, `sort_glyph`) | 0 | 0 | 1 | 1 | 0 |
| `DataGridViewRowHeaderCell` | excluded | Row headers are painted parts of the grid, not cell objects; `DataGridViewRow::header_text` gives a row header its text. | 0 | 0 | 1 | 0 | 0 |
| `AxHost.AboutBoxDelegate` | excluded | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. | 0 | 0 | 1 | 0 | 0 |
| `AxHost.ActiveXInvokeKind` | excluded | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. | 0 | 0 | 0 | 0 | 0 |
| `AxHost.AxComponentEditor` | excluded | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. | 0 | 0 | 1 | 0 | 0 |
| `AxHost.ClsidAttribute` | excluded | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. | 0 | 0 | 2 | 0 | 0 |
| `AxHost.ConnectionPointCookie` | excluded | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. | 0 | 0 | 2 | 0 | 0 |
| `AxHost.InvalidActiveXStateException` | excluded | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. | 0 | 0 | 1 | 0 | 0 |
| `AxHost.State` | excluded | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. | 0 | 0 | 2 | 0 | 0 |
| `AxHost.StateConverter` | excluded | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. | 0 | 0 | 1 | 0 | 0 |
| `AxHost.TypeLibraryTimeStampAttribute` | excluded | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. | 0 | 0 | 2 | 0 | 0 |
| `ButtonBase.ButtonBaseAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `CheckBox.CheckBoxAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `CheckedListBox.CheckedIndexCollection` | supported | `CheckedListBox::checked_indices` (a `std::vector` of indices) | 6 | 0 | 1 | 0 | 0 |
| `CheckedListBox.CheckedItemCollection` | supported | `CheckedListBox::checked_indices` read with `items` | 6 | 0 | 1 | 0 | 0 |
| `CheckedListBox.ObjectCollection` | supported | `CheckedListBox::items` and `CheckedListBox::add_item` | 1 | 0 | 1 | 0 | 0 |
| `ComboBox.ChildAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `ComboBox.ObjectCollection` | supported | `ComboBox::items` (a `CollectionCell` of strings) | 3 | 0 | 2 | 9 | 0 |
| `Control.ControlAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 4 | 0 | 0 |
| `Control.ControlCollection` | supported | `Control` child methods (`children`, `child_at`, `add_child`, `insert_child`, `remove_child`, `clear_children`) | 12 | 2 | 2 | 0 | 0 |
| `DataGridView.DataGridViewAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `DataGridView.DataGridViewControlCollection` | excluded | The grid creates and owns its editor and scroll bars (`DataGridView::initialize_control_tree`); GUI.Forms has no per-control child collection type. | 0 | 0 | 3 | 0 | 0 |
| `DataGridView.DataGridViewTopRowAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 2 | 0 | 0 |
| `DataGridView.HitTestInfo` | supported | `DataGridViewHitTestInfo` (struct in data_grid_view.hpp) | 2 | 0 | 0 | 4 | 0 |
| `DataGridViewButtonCell.DataGridViewButtonCellAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `DataGridViewCell.DataGridViewCellAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 2 | 0 | 0 |
| `DataGridViewCheckBoxCell.DataGridViewCheckBoxCellAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `DataGridViewColumnHeaderCell.DataGridViewColumnHeaderCellAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `DataGridViewComboBoxCell.DataGridViewComboBoxCellAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `DataGridViewComboBoxCell.ObjectCollection` | supported | `DataGridViewColumn::items` (a `std::vector<std::string>`) | 14 | 0 | 0 | 0 | 0 |
| `DataGridViewImageCell.DataGridViewImageCellAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `DataGridViewLinkCell.DataGridViewLinkCellAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `DataGridViewRow.DataGridViewRowAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 2 | 0 | 0 |
| `DataGridViewRowHeaderCell.DataGridViewRowHeaderCellAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `DataGridViewTextBoxCell.DataGridViewTextBoxCellAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `DateTimePicker.DateTimePickerAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `DomainUpDown.DomainItemAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `DomainUpDown.DomainUpDownAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `DomainUpDown.DomainUpDownItemCollection` | supported | `DomainUpDown::items` (a `CollectionCell` of strings) | 0 | 0 | 0 | 0 | 0 |
| `Form.ControlCollection` | excluded | A Window holds one root control; children belong to controls (`Control::add_child`), so there is no window control collection. | 0 | 0 | 1 | 0 | 0 |
| `ImageList.ImageCollection` | supported | `ImageList` members (the list holds its images itself) | 8 | 2 | 5 | 3 | 0 |
| `LinkLabel.Link` | supported | `LinkLabel` itself (one link over its whole text) | 6 | 0 | 3 | 0 | 0 |
| `LinkLabel.LinkCollection` | excluded | A `LinkLabel` is one link over its whole text, activated as a button, so there is no collection of links. | 0 | 0 | 15 | 0 | 0 |
| `ListBox.IntegerCollection` | excluded | It exists only for `CustomTabOffsets`; `ListBox` does not expand tabs, so there are no offsets to hold. | 0 | 0 | 11 | 0 | 0 |
| `ListBox.ObjectCollection` | supported | `ListBox::items` (a `CollectionCell` of strings) | 3 | 0 | 2 | 9 | 0 |
| `ListBox.SelectedIndexCollection` | supported | `ListBox::selected_indices` (a span of indices) | 9 | 0 | 2 | 0 | 0 |
| `ListBox.SelectedObjectCollection` | supported | `ListBox::selected_indices` read with `items` | 9 | 0 | 2 | 0 | 0 |
| `ListView.CheckedIndexCollection` | excluded | Checked state is read per item with `ListView::item_checked` or each `ListViewItem::checked`; there is no collection of checked indices. | 1 | 0 | 6 | 0 | 0 |
| `ListView.CheckedListViewItemCollection` | excluded | Checked state is read per item with `ListView::item_checked` or each `ListViewItem::checked`; there is no collection of checked items. | 0 | 0 | 9 | 1 | 0 |
| `ListView.ColumnHeaderCollection` | supported | `ListView::columns` and `ListView::set_columns` (a vector of `ListViewColumn` records) | 14 | 0 | 2 | 0 | 0 |
| `ListView.ListViewItemCollection` | supported | `ListView::items` and `ListView::set_items` (a vector of `ListViewItem` records) | 16 | 0 | 2 | 0 | 0 |
| `ListView.SelectedIndexCollection` | supported | `ListView::selected_indices` and the `ListView` selection methods | 8 | 0 | 2 | 1 | 0 |
| `ListView.SelectedListViewItemCollection` | supported | `ListView::selected_indices` and the `ListView` selection methods | 8 | 0 | 2 | 1 | 0 |
| `ListViewItem.ListViewSubItem` | supported | the `std::string` entries of `ListViewItem::sub_items` | 2 | 0 | 6 | 1 | 0 |
| `ListViewItem.ListViewSubItemCollection` | supported | `ListViewItem::sub_items` (a `std::vector<std::string>`) | 2 | 0 | 4 | 10 | 0 |
| `MdiClient.ControlCollection` | excluded | Nested in `MdiClient`: MDI is a presentation of the window's docking document area (`Window::mdi_children`); there is no MDI client control. | 0 | 0 | 1 | 0 | 0 |
| `MonthCalendar.HitArea` | excluded | `MonthCalendar` reports its date cells (`MonthCalendar::realized_days`), not a hit-area enumeration. | 0 | 0 | 0 | 0 | 0 |
| `MonthCalendar.HitTestInfo` | supported | `MonthCalendar::Day` records from `MonthCalendar::realized_days` | 1 | 1 | 1 | 0 | 0 |
| `PropertyGrid.PropertyTabCollection` | excluded | Property tabs are `System.Windows.Forms.Design` designer types; the GUI.Forms `PropertyGrid` shows one property view and excludes design-time services. | 0 | 0 | 6 | 0 | 0 |
| `RadioButton.RadioButtonAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `ScrollableControl.DockPaddingEdges` | supported | `Insets` (struct in types/geometry), the value of `Control::padding` | 4 | 1 | 0 | 0 | 0 |
| `ScrollableControl.DockPaddingEdgesConverter` | excluded | A designer type converter; GUI.Forms has no designer host. | 0 | 0 | 1 | 0 | 0 |
| `TabControl.ControlCollection` | excluded | A TabControl takes its pages with `TabControl::add_page`; it has no control collection type. | 0 | 0 | 1 | 0 | 0 |
| `TabControl.TabPageCollection` | supported | `TabControl` page methods (`pages`, `page_count`, `page_at`, `add_page`, `remove_page`) | 7 | 7 | 2 | 0 | 0 |
| `TabPage.TabPageControlCollection` | excluded | A TabPage holds its children as any control does (`Control::add_child`); it has no collection type of its own. | 0 | 0 | 1 | 0 | 0 |
| `ToolStrip.ToolStripAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `ToolStripControlHost.ToolStripHostedControlAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `ToolStripDropDown.ToolStripDropDownAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `ToolStripItem.ToolStripItemAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 2 | 0 | 0 |
| `ToolStripPanel.ToolStripPanelRowCollection` | supported | `ToolStripPanel::rows` with `join`, `insert`, `join_row` and `remove` | 7 | 3 | 1 | 0 | 0 |
| `ToolStripSplitButton.ToolStripSplitButtonAccessibleObject` | excluded | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. | 0 | 0 | 1 | 0 | 0 |
| `WebBrowser.WebBrowserSite` | excluded | Nested in `WebBrowser`: GUI.Forms embeds no browser engine. | 0 | 0 | 1 | 0 | 0 |

## Unclassified members, by question

| Question | Members |
|---|---|
| `carried` | 125 |
| `open` | 1 |
| `review` | 13 |
| `untested` | 747 |
| `untested-mapped` | 109 |
| `w-open` | 5 |

Every Windows Forms type and member GUI.Forms does not provide is listed, with its reason, in [Windows Forms types and members not in GUI.Forms](not-covered.md).
