# Windows Forms types and members not in GUI.Forms

Generated from `manifests/members.json` by `python3 tools/control_registry.py render`. Do not edit.

Every Windows Forms (.NET 8 and later) type and member that GUI.Forms does not provide, by Windows Forms type, with the reason. **Excluded** means GUI.Forms leaves it out by design; the reason names what GUI.Forms uses instead where something stands for it. **Deferred** means a port may need it and GUI.Forms does not provide it. **Not decided** means no decision is recorded. Members GUI.Forms provides, under the Windows Forms name or another, are not listed here; the [member manifest](members.md) counts them, and each control's API reference page lists them.

## Totals

|  | Types | Their members | Members of other types |
|---|---|---|---|
| Excluded | 59 | 403 | 1189 |
| Deferred | 0 | 0 | 694 |
| Not decided | 1 | 13 | 6 |

## Types

Each type's members share its status and reason.

| Windows Forms type | Status | Members | Reason |
|---|---|---|---|
| `DataGridViewTextBoxEditingControl` | Excluded | 11 | The grid edits text in a plain hosted `TextBox` (`DataGridView::editing_control`); there is no editing-control interface or type. |
| `DataGridViewComboBoxEditingControl` | Excluded | 11 | A combo box cell chooses from the grid's own `ContextMenu` of its column's items; there is no editing control type. |
| `AxHost` | Excluded | 78 | GUI.Forms hosts no ActiveX controls. |
| `WebBrowserBase` | Excluded | 45 | GUI.Forms embeds no browser engine. |
| `WebBrowser` | Excluded | 59 | GUI.Forms embeds no browser engine. |
| `MdiClient` | Excluded | 3 | MDI is a presentation of the window's docking document area (`Window::mdi_children`); there is no MDI client control. |
| `PrintPreviewControl` | Excluded | 13 | GUI.Forms has no printing support. |
| `PrintPreviewDialog` | Excluded | 66 | GUI.Forms has no printing support. |
| `PageSetupDialog` | Excluded | 12 | GUI.Forms has no printing support. |
| `ComponentEditorPage` | Excluded | 0 | GUI.Forms has no designer host. |
| `NativeWindow` | Not decided | 13 | No decision recorded. |
| `DataGridViewHeaderCell` | Excluded | 2 | Headers are painted parts of the grid, not cell objects; column fields and `DataGridView::realized_columns` describe them. |
| `DataGridViewRowHeaderCell` | Excluded | 1 | Row headers are painted parts of the grid, not cell objects; `DataGridViewRow::header_text` gives a row header its text. |
| `AxHost.AboutBoxDelegate` | Excluded | 1 | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. |
| `AxHost.ActiveXInvokeKind` | Excluded | 0 | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. |
| `AxHost.AxComponentEditor` | Excluded | 1 | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. |
| `AxHost.ClsidAttribute` | Excluded | 2 | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. |
| `AxHost.ConnectionPointCookie` | Excluded | 2 | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. |
| `AxHost.InvalidActiveXStateException` | Excluded | 1 | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. |
| `AxHost.State` | Excluded | 2 | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. |
| `AxHost.StateConverter` | Excluded | 1 | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. |
| `AxHost.TypeLibraryTimeStampAttribute` | Excluded | 2 | Nested in `AxHost`: GUI.Forms hosts no ActiveX controls. |
| `ButtonBase.ButtonBaseAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `CheckBox.CheckBoxAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `ComboBox.ChildAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `Control.ControlAccessibleObject` | Excluded | 4 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DataGridView.DataGridViewAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DataGridView.DataGridViewControlCollection` | Excluded | 3 | The grid creates and owns its editor and scroll bars (`DataGridView::initialize_control_tree`); GUI.Forms has no per-control child collection type. |
| `DataGridView.DataGridViewTopRowAccessibleObject` | Excluded | 2 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DataGridViewButtonCell.DataGridViewButtonCellAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DataGridViewCell.DataGridViewCellAccessibleObject` | Excluded | 2 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DataGridViewCheckBoxCell.DataGridViewCheckBoxCellAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DataGridViewColumnHeaderCell.DataGridViewColumnHeaderCellAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DataGridViewComboBoxCell.DataGridViewComboBoxCellAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DataGridViewImageCell.DataGridViewImageCellAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DataGridViewLinkCell.DataGridViewLinkCellAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DataGridViewRow.DataGridViewRowAccessibleObject` | Excluded | 2 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DataGridViewRowHeaderCell.DataGridViewRowHeaderCellAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DataGridViewTextBoxCell.DataGridViewTextBoxCellAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DateTimePicker.DateTimePickerAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DomainUpDown.DomainItemAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `DomainUpDown.DomainUpDownAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `Form.ControlCollection` | Excluded | 1 | A Window holds one root control; children belong to controls (`Control::add_child`), so there is no window control collection. |
| `LinkLabel.LinkCollection` | Excluded | 15 | A `LinkLabel` is one link over its whole text, activated as a button, so there is no collection of links. |
| `ListBox.IntegerCollection` | Excluded | 11 | It exists only for `CustomTabOffsets`; `ListBox` does not expand tabs, so there are no offsets to hold. |
| `ListView.CheckedIndexCollection` | Excluded | 7 | Checked state is read per item with `ListView::item_checked` or each `ListViewItem::checked`; there is no collection of checked indices. |
| `ListView.CheckedListViewItemCollection` | Excluded | 10 | Checked state is read per item with `ListView::item_checked` or each `ListViewItem::checked`; there is no collection of checked items. |
| `MdiClient.ControlCollection` | Excluded | 1 | Nested in `MdiClient`: MDI is a presentation of the window's docking document area (`Window::mdi_children`); there is no MDI client control. |
| `MonthCalendar.HitArea` | Excluded | 0 | `MonthCalendar` reports its date cells (`MonthCalendar::realized_days`), not a hit-area enumeration. |
| `PropertyGrid.PropertyTabCollection` | Excluded | 6 | Property tabs are `System.Windows.Forms.Design` designer types; the GUI.Forms `PropertyGrid` shows one property view and excludes design-time services. |
| `RadioButton.RadioButtonAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `ScrollableControl.DockPaddingEdgesConverter` | Excluded | 1 | A designer type converter; GUI.Forms has no designer host. |
| `TabControl.ControlCollection` | Excluded | 1 | A TabControl takes its pages with `TabControl::add_page`; it has no control collection type. |
| `TabPage.TabPageControlCollection` | Excluded | 1 | A TabPage holds its children as any control does (`Control::add_child`); it has no collection type of its own. |
| `ToolStrip.ToolStripAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `ToolStripControlHost.ToolStripHostedControlAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `ToolStripDropDown.ToolStripDropDownAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `ToolStripItem.ToolStripItemAccessibleObject` | Excluded | 2 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `ToolStripSplitButton.ToolStripSplitButtonAccessibleObject` | Excluded | 1 | GUI.Forms publishes accessibility through each control's `SemanticDescriptor` and semantic nodes, not AccessibleObject classes. |
| `WebBrowser.WebBrowserSite` | Excluded | 1 | Nested in `WebBrowser`: GUI.Forms embeds no browser engine. |

## Members, by type

### `Control`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AccessibleDefaultActionDescription` | property | Deferred | The semantic tree publishes a control's actions without a description string. |
| `BindingContext` | property | Excluded | A BindingContext is made for a Window (`BindingContext(Window&)`); controls carry none. |
| `CanEnableIme` | property | Excluded | IME conversion control; the host owns the input method. |
| `CheckForIllegalCrossThreadCalls` | property | Excluded | A mutation of an attached control from another thread always throws; there is no switch. |
| `CompanyName` | property | Excluded | .NET assembly metadata, which a C++ program does not carry. |
| `ContainsFocus` | property | Deferred | No single query; test `Control::contains` against `SurfaceRoot::focused_control`. |
| `ContextMenu` | property | Excluded | Obsolete in Windows Forms (WFDEV006). |
| `Created` | property | Excluded | Controls own no native handle; `Control::attached` tells whether a control is in a window. |
| `CreateParams` | property | Excluded | Win32 window-creation parameters; controls are not native windows. |
| `DataContext` | property | Deferred | GUI.Forms has no ambient data context; each binding names its source. |
| `DefaultBackColor` | property | Excluded | Default colors come from the GUI.Forms theme. |
| `DefaultCursor` | property | Excluded | A control type writes its default `cursor` in its constructor; there is no default-value property. |
| `DefaultFont` | property | Excluded | Default fonts come from the GUI.Forms theme. |
| `DefaultForeColor` | property | Excluded | Default colors come from the GUI.Forms theme. |
| `DefaultImeMode` | property | Excluded | IME conversion modes; the host owns the input method. |
| `DefaultMargin` | property | Excluded | A control type sets its defaults in its constructor; `Control::property_descriptor` reports each default. |
| `DefaultMaximumSize` | property | Excluded | A control type sets its defaults in its constructor; `Control::property_descriptor` reports each default. |
| `DefaultMinimumSize` | property | Excluded | A control type sets its defaults in its constructor; `Control::property_descriptor` reports each default. |
| `DefaultPadding` | property | Excluded | A control type sets its defaults in its constructor; `Control::property_descriptor` reports each default. |
| `DefaultSize` | property | Excluded | A control type sets its defaults in its constructor; `Control::property_descriptor` reports each default. |
| `FontHeight` | property | Excluded | Fonts come from the GUI.Forms theme and each text control's `font`; Control has no font. |
| `Handle` | property | Excluded | Controls are not native windows; only the top-level window has a native handle. |
| `ImeMode` | property | Excluded | IME conversion modes; the host owns the input method. |
| `ImeModeBase` | property | Excluded | IME conversion modes; the host owns the input method. |
| `IsAccessible` | property | Deferred | Control has no property that removes it from the semantic tree. |
| `IsAncestorSiteInDesignMode` | property | Excluded | Design-time state; GUI.Forms has no designer host. |
| `IsHandleCreated` | property | Excluded | Controls are not native windows; only the top-level window has a native handle. |
| `MouseButtons` | property | Deferred | No query reports which mouse buttons are down; mouse event arguments carry `button`. |
| `ProductName` | property | Excluded | .NET assembly metadata, which a C++ program does not carry. |
| `ProductVersion` | property | Excluded | .NET assembly metadata, which a C++ program does not carry. |
| `PropagatingImeMode` | property | Excluded | IME conversion modes; the host owns the input method. |
| `RecreatingHandle` | property | Excluded | Controls are not native windows; only the top-level window has a native handle. |
| `Region` | property | Excluded | A Win32 window shape (HRGN); controls are not native windows. |
| `RenderRightToLeft` | property | Excluded | Obsolete in Windows Forms. |
| `ScaleChildren` | property | Excluded | Controls lay out in logical units at the window's scale (`SurfaceRoot::scale`); nothing is rescaled. |
| `ShowKeyboardCues` | property | Deferred | Control has no query of whether mnemonic underlines show. |
| `WindowTarget` | property | Excluded | Win32 message targets; controls receive no window messages. |
| `BackColorChanged` | event | Deferred | Control raises no back color change event; a control type overrides `Control::on_back_color_changed`. |
| `BackgroundImageChanged` | event | Deferred | Control raises no event when its authored surface material changes. |
| `BackgroundImageLayoutChanged` | event | Deferred | Control raises no event when its authored surface material changes. |
| `BindingContextChanged` | event | Excluded | Controls carry no BindingContext; one is made for a Window. |
| `ChangeUICues` | event | Deferred | Control raises no ChangeUICues event; a control type overrides `Control::on_change_ui_cues`. |
| `ContextMenuChanged` | event | Excluded | Obsolete in Windows Forms (WFDEV006). |
| `ContextMenuStripChanged` | event | Excluded | No menu is assigned to a control; `context_menu_requested` asks for one each time. |
| `ControlAdded` | event | Deferred | Control raises no event when a child is added; `children_revision` advances instead. |
| `ControlRemoved` | event | Deferred | Control raises no event when a child is removed; `children_revision` advances instead. |
| `CursorChanged` | event | Deferred | Control raises no cursor change event; a control type overrides `Control::on_cursor_changed`. |
| `DataContextChanged` | event | Deferred | GUI.Forms has no ambient data context; each binding names its source. |
| `DockChanged` | event | Deferred | Control raises no dock change event; a control type overrides `Control::on_dock_changed`. |
| `DpiChangedAfterParent` | event | Excluded | The window applies a scale change itself; `Control::on_scale_settled` lets a control rebake what it drew. |
| `DpiChangedBeforeParent` | event | Excluded | The window applies a scale change itself; `Control::on_scale_settled` lets a control rebake what it drew. |
| `DragDrop` | event | Deferred | Control raises no drag events; a control type overrides `Control::on_drag_drop`. |
| `DragEnter` | event | Deferred | Control raises no drag events; a control type overrides `Control::on_drag_enter`. |
| `DragLeave` | event | Deferred | Control raises no drag events; a control type overrides `Control::on_drag_leave`. |
| `DragOver` | event | Deferred | Control raises no drag events; a control type overrides `Control::on_drag_over`. |
| `Enter` | event | Deferred | Control raises no Enter event; a control type overrides `Control::on_enter`. |
| `FontChanged` | event | Deferred | Fonts belong to the text controls, which raise no font change event; a control type overrides its `on_font_changed`. |
| `ForeColorChanged` | event | Deferred | Control raises no fore color change event; a control type overrides `Control::on_fore_color_changed`. |
| `GiveFeedback` | event | Deferred | No host starts an outbound drag; in-window drags run on `DragTracker`. |
| `HandleCreated` | event | Excluded | Controls are not native windows; only the top-level window has a native handle. |
| `HandleDestroyed` | event | Excluded | Controls are not native windows; only the top-level window has a native handle. |
| `ImeModeChanged` | event | Excluded | IME conversion modes; the host owns the input method. |
| `Invalidated` | event | Deferred | Control raises no event when it is invalidated. |
| `Layout` | event | Deferred | Control raises no Layout event; a control type overrides `Control::on_layout`. |
| `Leave` | event | Deferred | Control raises no Leave event; a control type overrides `Control::on_leave`. |
| `MarginChanged` | event | Deferred | Control raises no margin change event; a control type overrides `Control::on_margin_changed`. |
| `PaddingChanged` | event | Deferred | Control raises no padding change event; a control type overrides `Control::on_padding_changed`. |
| `ParentChanged` | event | Deferred | Control raises no event when its parent changes; `on_attached_to_window` runs when it joins a window. |
| `QueryAccessibilityHelp` | event | Excluded | An MSAA help query; GUI.Forms publishes a control's help text in its semantic node (`Control::help_line`). |
| `QueryContinueDrag` | event | Deferred | No host starts an outbound drag; in-window drags run on `DragTracker`. |
| `RegionChanged` | event | Excluded | A Win32 window shape (HRGN); controls are not native windows. |
| `StyleChanged` | event | Excluded | Win32 window style bits; controls are not native windows. |
| `SystemColorsChanged` | event | Excluded | Colors come from the GUI.Forms theme, never from system colors; `SurfaceRoot::theme_changed` reports a theme change. |
| `TabIndexChanged` | event | Deferred | Control raises no tab index change event; a control type overrides `Control::on_tab_index_changed`. |
| `TabStopChanged` | event | Deferred | Control raises no tab stop change event; a control type overrides `Control::on_tab_stop_changed`. |
| `CreateControl` | method | Excluded | Controls are not native windows; attaching a control to a window makes it live. |
| `CreateControlsInstance` | method | Excluded | There is no ControlCollection object; a control holds its children itself. |
| `CreateGraphics` | method | Excluded | GDI+ drawing outside paint; a control draws with a Painter in `on_paint`. |
| `CreateHandle` | method | Excluded | Controls are not native windows; only the top-level window has a native handle. |
| `DefWndProc` | method | Excluded | Win32 message processing; controls receive no window messages. |
| `DestroyHandle` | method | Excluded | Controls are not native windows; only the top-level window has a native handle. |
| `DoDragDrop` | method | Deferred | No host starts an outbound drag; in-window drags run on `DragTracker`. |
| `EndInvoke` | method | Deferred | A DispatchOperation reports its state and exception but has no public wait; `Control::invoke` blocks instead. |
| `FromChildHandle` | method | Excluded | Controls are not native windows; only the top-level window has a native handle. |
| `FromHandle` | method | Excluded | Controls are not native windows; only the top-level window has a native handle. |
| `GetContainerControl` | method | Deferred | No query finds the nearest ContainerControl ancestor; walk `Control::parent`. |
| `GetScaledBounds` | method | Excluded | Controls lay out in logical units at the window's scale (`SurfaceRoot::scale`); nothing is rescaled. |
| `GetTopLevel` | method | Excluded | No control is top-level; the Window is. |
| `InitLayout` | method | Deferred | Control has no hook for a change of parent; `on_attached_to_window` runs when it joins a window. |
| `InvokeGotFocus` | method | Deferred | GUI.Forms has no protected path to raise another control's events. |
| `InvokeLostFocus` | method | Deferred | GUI.Forms has no protected path to raise another control's events. |
| `InvokeOnClick` | method | Deferred | GUI.Forms has no protected path to raise another control's events. |
| `InvokePaint` | method | Deferred | No protected call paints another control into a caller's painter; `Window::capture_control` returns its pixels. |
| `InvokePaintBackground` | method | Deferred | No protected call paints another control into a caller's painter; `Window::capture_control` returns its pixels. |
| `IsInputChar` | method | Deferred | Control has no hook that claims a character from dialog processing. |
| `IsKeyLocked` | method | Deferred | No call reports the Caps Lock, Num Lock or Scroll Lock state. |
| `LogicalToDeviceUnits` | method | Excluded | Controls lay out and paint in logical units; the window converts at its scale (`SurfaceRoot::scale`). |
| `NotifyInvalidate` | method | Deferred | Control raises no event when it is invalidated. |
| `OnBackgroundImageChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnBackgroundImageLayoutChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnBindingContextChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnClientSizeChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnContextMenuChanged` | method | Excluded | Obsolete in Windows Forms (WFDEV006). |
| `OnContextMenuStripChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnControlAdded` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnControlRemoved` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCreateControl` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDataContextChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDpiChangedAfterParent` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDpiChangedBeforeParent` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnGiveFeedback` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnHandleCreated` | method | Excluded | No window handle: GUI.Forms controls are not native windows. |
| `OnHandleDestroyed` | method | Excluded | No window handle: GUI.Forms controls are not native windows. |
| `OnImeModeChanged` | method | Excluded | ImeMode is IMM32 conversion-mode control; the host owns the IME. |
| `OnInvalidated` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnLocationChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnMove` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnNotifyMessage` | method | Excluded | Win32 message emulation is excluded. |
| `OnParentBackColorChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnParentBackgroundImageChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnParentBindingContextChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnParentChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnParentCursorChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnParentDataContextChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnParentEnabledChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnParentFontChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnParentForeColorChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnParentRightToLeftChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnParentVisibleChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnPrint` | method | Excluded | Printing is excluded. |
| `OnQueryContinueDrag` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRegionChanged` | method | Excluded | Region is an HRGN window shape; no Region property. |
| `OnResize` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSizeChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnStyleChanged` | method | Excluded | Win32 window style bits; no counterpart. |
| `OnSystemColorsChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `PreProcessControlMessage` | method | Excluded | Win32 message processing; controls receive no window messages. |
| `PreProcessMessage` | method | Excluded | Win32 message processing; controls receive no window messages. |
| `ProcessDialogKey` | method | Deferred | The window handles Tab, Return and Escape itself; a control type has no dialog-key hook. |
| `ProcessKeyEventArgs` | method | Excluded | Win32 message processing; controls receive no window messages. |
| `ProcessKeyMessage` | method | Excluded | Win32 message processing; controls receive no window messages. |
| `RaiseDragEvent` | method | Excluded | Events are typed members, not keys in an EventHandlerList. |
| `RaiseKeyEvent` | method | Excluded | Events are typed members, not keys in an EventHandlerList. |
| `RaiseMouseEvent` | method | Excluded | Events are typed members, not keys in an EventHandlerList. |
| `RaisePaintEvent` | method | Excluded | Events are typed members, not keys in an EventHandlerList. |
| `RecreateHandle` | method | Excluded | Controls are not native windows; only the top-level window has a native handle. |
| `ReflectMessage` | method | Excluded | Win32 message processing; controls receive no window messages. |
| `ResetImeMode` | method | Excluded | IME conversion modes; the host owns the input method. |
| `ResetMouseEventArgs` | method | Excluded | Win32 mouse-leave tracking; the window tracks hover itself. |
| `RtlTranslateAlignment` | method | Deferred | GUI.Forms has no alignment translation helpers; controls read `effective_layout_direction`. |
| `RtlTranslateContent` | method | Deferred | GUI.Forms has no alignment translation helpers; controls read `effective_layout_direction`. |
| `RtlTranslateHorizontal` | method | Deferred | GUI.Forms has no alignment translation helpers; controls read `effective_layout_direction`. |
| `RtlTranslateLeftRight` | method | Deferred | GUI.Forms has no alignment translation helpers; controls read `effective_layout_direction`. |
| `Scale` | method | Excluded | Obsolete in Windows Forms. |
| `ScaleBitmapLogicalToDevice` | method | Excluded | Images are drawn at the window's scale; a control rebakes them in `Control::on_scale_settled`. |
| `ScaleControl` | method | Excluded | Controls lay out in logical units at the window's scale (`SurfaceRoot::scale`); nothing is rescaled. |
| `ScaleCore` | method | Excluded | Controls lay out in logical units at the window's scale (`SurfaceRoot::scale`); nothing is rescaled. |
| `SetBoundsCore` | method | Deferred | Bounds writes have no overridable core; a control type limits its size with `minimum_size` and `maximum_size`. |
| `SetClientSizeCore` | method | Deferred | Control has no overridable client-size core; a control's client area is its whole size. |
| `SetTopLevel` | method | Excluded | No control is top-level; the Window is. |
| `SetVisibleCore` | method | Deferred | Visibility writes have no overridable core; `on_visible_changed` runs after a change. |
| `SizeFromClientSize` | method | Excluded | Controls have no non-client area; the client size is the size. |
| `Update` | method | Excluded | GUI.Forms never paints synchronously; the host paints the accumulated damage on its next frame. |
| `UpdateBounds` | method | Excluded | It reads bounds back from a native window; controls are not native windows. |
| `UpdateStyles` | method | Excluded | Win32 window styles; controls are not native windows. |
| `UpdateZOrder` | method | Excluded | Win32 window z-order; a control's order is its place among its parent's children. |
| `WndProc` | method | Excluded | Win32 message processing; controls receive no window messages. |

### `Component`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `CanRaiseEvents` | property | Excluded | A designer hook; GUI.Forms components always raise their events. |
| `Container` | property | Deferred | A component does not name the `ComponentContainer` that holds it. |
| `DesignMode` | property | Excluded | Design-time state; GUI.Forms has no designer host. |
| `Events` | property | Excluded | Events are typed members of each class, not entries in an EventHandlerList. |
| `Site` | property | Excluded | Design-time siting; GUI.Forms has no designer host. |
| `Disposed` | event | Deferred | Component raises no disposed event; a type overrides `Component::on_dispose`. |
| `GetService` | method | Excluded | A design-time service lookup through the site; GUI.Forms has no designer host. |

### `ButtonBase`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutoEllipsis` | property | Deferred | `ButtonBase` has no setting that ends cut-off text with an ellipsis. |
| `CommandParameter` | property | Deferred | A GUI.Forms `Command` takes no parameter; its `invoked` event carries the source ID. |
| `ImeMode` | property | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `UseCompatibleTextRendering` | property | Excluded | GUI.Forms draws all text with its own text engine, so there is no GDI or GDI+ rendering choice. |
| `UseVisualStyleBackColor` | property | Excluded | The GUI.Forms theme paints every button face; there are no system visual styles to follow. |
| `CommandChanged` | event | Deferred | GUI.Forms raises no event when `ButtonBase::bind` or `unbind_command` changes the bound command. |
| `CommandParameterChanged` | event | Deferred | A GUI.Forms `Command` takes no parameter. |
| `ImeModeChanged` | event | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `OnCommandCanExecuteChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCommandChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCommandParameterChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRequestCommandExecute` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `ResetFlagsandPaint` | method | Excluded | It resets Windows Forms' internal button state flags; GUI.Forms keeps a button's pressed and hover state in the framework and repaints through invalidation. |

### `ToolStripSplitButton` (GUI.Forms `DropDownButton`)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutoToolTip` | property | Deferred | Tooltips come only from `tool_tip_text`; the button's text is never shown as its tooltip. |
| `ButtonBounds` | property | Deferred | No member gives the primary region; it is the button's bounds less `drop_down_bounds`. |
| `DefaultItem` | property | Excluded | The button holds no menu items; its primary region runs its own command (`ButtonBase::bind`) or raises `clicked`. |
| `DropDownButtonSelected` | property | Deferred | No member reports hover over the disclosure region alone. |
| `SplitterBounds` | property | Deferred | No member gives the line between the primary and disclosure regions. |
| `ButtonDoubleClick` | event | Deferred | No event reports a double click on the primary region. |
| `DefaultItemChanged` | event | Excluded | The button holds no menu items, so there is no default item. |
| `OnButtonClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnButtonDoubleClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDefaultItemChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `ResetDropDownButtonWidth` | method | Excluded | A designer reset; write 16 to `drop_down_width`. |

### `LinkLabel`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ActiveLinkColor` | property | Excluded | The GUI.Forms theme colors links through its `link` and `visited_link` roles in each state; `ButtonBase::set_style` overrides them. |
| `DisabledLinkColor` | property | Excluded | The GUI.Forms theme colors links through its `link` and `visited_link` roles in each state; `ButtonBase::set_style` overrides them. |
| `FlatStyle` | property | Excluded | The GUI.Forms theme draws every control face, so there is no flat or system style. |
| `LinkArea` | property | Excluded | A `LinkLabel` is one link over its whole text, activated as a button. |
| `LinkBehavior` | property | Deferred | `LinkLabel` always underlines its link; there is no hover-only or no-underline setting. |
| `LinkColor` | property | Excluded | The GUI.Forms theme colors links through its `link` and `visited_link` roles in each state; `ButtonBase::set_style` overrides them. |
| `Links` | property | Excluded | A `LinkLabel` is one link over its whole text, activated as a button. |
| `UseCompatibleTextRendering` | property | Excluded | GUI.Forms draws all text with its own text engine, so there is no GDI or GDI+ rendering choice. |
| `VisitedLinkColor` | property | Excluded | The GUI.Forms theme colors links through its `link` and `visited_link` roles in each state; `ButtonBase::set_style` overrides them. |
| `TabStopChanged` | event | Deferred | GUI.Forms raises no tab stop change event; only an override of `Control::on_tab_stop_changed` observes the change. |
| `OnLinkClicked` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `PointInLink` | method | Excluded | A `LinkLabel` is one link over its whole text, activated as a button. |

### `ToolStrip` (GUI.Forms `CommandBar`)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AllowClickThrough` | property | Deferred | Strips have no setting that lets a click on an inactive window also click an item. |
| `AllowItemReorder` | property | Deferred | `CommandBar` items cannot be reordered by dragging. |
| `AllowMerge` | property | Deferred | `CommandBar` does not merge; `ToolStrip` merges through `merge_strips`. |
| `CanOverflow` | property | Deferred | `CommandBar` has no overflow menu; `ToolStrip` moves items that do not fit to one. |
| `DefaultDock` | property | Excluded | A designer default for subclasses; set `dock` on the control. |
| `DefaultDropDownDirection` | property | Deferred | `CommandBar` items open no drop-downs. |
| `DefaultGripMargin` | property | Deferred | `CommandBar` has no grip. |
| `DefaultShowItemToolTips` | property | Deferred | `CommandBar` has no switch for item tooltips. |
| `GripDisplayStyle` | property | Deferred | `CommandBar` has no grip; `ToolStrip` has one. |
| `GripMargin` | property | Deferred | `CommandBar` has no grip; `ToolStrip` has one. |
| `GripRectangle` | property | Deferred | `CommandBar` has no grip; `ToolStrip` has one. |
| `GripStyle` | property | Deferred | `CommandBar` has no grip; `ToolStrip` has one. |
| `ImageList` | property | Excluded | Items name a glyph (`CommandItem::glyph`); a command bar holds no image list. |
| `ImageScalingSize` | property | Deferred | The size of `CommandBar` item glyphs cannot be set. |
| `IsCurrentlyDragging` | property | Deferred | `CommandBar` cannot be dragged; a `ToolStrip` in a `ToolStripContainer` can. |
| `IsDropDown` | property | Excluded | A command bar is never a drop-down; menus are `ContextMenu`. |
| `LayoutSettings` | property | Deferred | `CommandBar` lays its buttons out in one row; there are no layout settings. |
| `LayoutStyle` | property | Deferred | `CommandBar` lays its buttons out in one row; there is no layout style. |
| `MaxItemSize` | property | Deferred | `CommandBar` has no maximum item size. |
| `Orientation` | property | Deferred | `CommandBar` is horizontal only; `ToolStrip` also runs vertically. |
| `OverflowButton` | property | Deferred | `CommandBar` has no overflow button. |
| `Renderer` | property | Excluded | ToolStripRenderer is replaced by the GUI.Forms theme; there is no renderer object. |
| `RenderMode` | property | Excluded | The GUI.Forms theme draws the bar; there is no render mode or renderer object. |
| `ShowItemToolTips` | property | Deferred | `CommandBar` has no switch for item tooltips. |
| `Stretch` | property | Deferred | `CommandBar` cannot join a `ToolStripPanel`, where stretching applies. |
| `TextDirection` | property | Deferred | `CommandBar` item text has no vertical direction. |
| `BeginDrag` | event | Deferred | `CommandBar` cannot be dragged. |
| `ControlAdded` | event | Deferred | No event reports a child added; `Control::children_revision` advances on every change of the children. |
| `ControlRemoved` | event | Deferred | No event reports a child removed; `Control::children_revision` advances on every change of the children. |
| `EndDrag` | event | Deferred | `CommandBar` cannot be dragged. |
| `ItemAdded` | event | Excluded | Items change only through `CommandBar::set_items`, so the caller already knows. |
| `ItemRemoved` | event | Excluded | Items change only through `CommandBar::set_items`, so the caller already knows. |
| `LayoutCompleted` | event | Deferred | No event follows a layout pass; `Control::on_layout` raises none. |
| `LayoutStyleChanged` | event | Deferred | `CommandBar` has no layout style. |
| `PaintGrip` | event | Deferred | `CommandBar` has no grip. |
| `RendererChanged` | event | Excluded | ToolStripRenderer is replaced by the GUI.Forms theme; there is no renderer object. |
| `CreateDefaultItem` | method | Excluded | Items are records (`CommandItem`); there is no item factory to override. |
| `CreateLayoutSettings` | method | Deferred | `CommandBar` has no layout settings. |
| `GetItemAt` | method | Deferred | No `CommandBar` method finds the item under a point. |
| `GetNextItem` | method | Deferred | No method returns the next item in tab or arrow-key order. |
| `OnBeginDrag` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnEndDrag` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemAdded` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemClicked` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemRemoved` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnLayoutCompleted` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnLayoutStyleChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnPaintGrip` | method | Excluded | The grip is painted by role; no renderer hook. |
| `OnRendererChanged` | method | Excluded | ToolStripRenderer is replaced by the theme engine; there is no renderer object. |
| `ResetMinimumSize` | method | Excluded | A designer reset; write `minimum_size`. |
| `RestoreFocus` | method | Deferred | No method gives the focus back to the control that had it before the bar. |
| `SetDisplayedItems` | method | Excluded | `CommandBar` is final; it lays out its buttons itself and offers no layout override. |
| `SetItemLocation` | method | Excluded | `CommandBar` is final; it places its buttons itself and offers no layout override. |
| `SetItemParent` | method | Excluded | Items are records (`CommandItem`) with no parent; replace both bars' items to move one. |

### `TextBox`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AcceptsReturn` | property | Deferred | A multiline `TextBox` always takes Enter; there is no setting that passes it to the accept button. |
| `CharacterCasing` | property | Deferred | `TextBox` does not change the case of typed text. |
| `ScrollBars` | property | Deferred | A multiline box's document extent drives its scroll bars; there is no setting that chooses them. |
| `TextAlignChanged` | event | Deferred | `TextBox` raises no text alignment change event. |
| `OnTextAlignChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `MaskedTextBox`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AcceptsTab` | property | Excluded | A `MaskedTextBox` is single-line; Windows Forms does not support this member on it either. |
| `BeepOnError` | property | Deferred | GUI.Forms plays no sound on refused input; `MaskedTextBox::mask_input_rejected` reports it. |
| `CutCopyMaskFormat` | property | Deferred | `MaskedTextBox` has no separate text format for the clipboard. |
| `FormatProvider` | property | Deferred | `MaskedTextBox` parses no value into a type, so it takes no format provider. |
| `HidePromptOnLeave` | property | Deferred | `MaskedTextBox` has no setting that hides its prompts when focus leaves. |
| `InsertKeyMode` | property | Deferred | The Insert key toggles `MaskedTextBox::overwrite_mode`; there is no fixed insert or overwrite mode. |
| `Lines` | property | Excluded | A `MaskedTextBox` is single-line; Windows Forms does not support this member on it either. |
| `PasswordChar` | property | Deferred | `MaskedTextBox` has no password masking. |
| `TextAlign` | property | Deferred | `MaskedTextBox` has no text alignment setting. |
| `UseSystemPasswordChar` | property | Deferred | `MaskedTextBox` has no password masking. |
| `WordWrap` | property | Excluded | A `MaskedTextBox` is single-line; Windows Forms does not support this member on it either. |
| `AcceptsTabChanged` | event | Excluded | A `MaskedTextBox` is single-line; Windows Forms does not support this member on it either. |
| `MultilineChanged` | event | Excluded | A `MaskedTextBox` is single-line; Windows Forms does not support this member on it either. |
| `TextAlignChanged` | event | Deferred | `MaskedTextBox` has no text alignment setting. |
| `ClearUndo` | method | Excluded | `MaskedTextBox` keeps no undo history, as in Windows Forms; `TextBoxBase::clear_undo_history` does nothing on it. |
| `GetFirstCharIndexFromLine` | method | Excluded | A `MaskedTextBox` is single-line; Windows Forms does not support this member on it either. |
| `GetFirstCharIndexOfCurrentLine` | method | Excluded | A `MaskedTextBox` is single-line; Windows Forms does not support this member on it either. |
| `OnIsOverwriteModeChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnTextAlignChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `ScrollToCaret` | method | Excluded | A `MaskedTextBox` is single-line; Windows Forms does not support this member on it either. |

### `RichTextBox`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutoWordSelection` | property | Deferred | `RichTextBox` has no automatic word selection setting. |
| `BulletIndent` | property | Excluded | The document is Markdown, which has no list indent setting. |
| `DetectUrls` | property | Deferred | `RichTextBox` does not turn typed addresses into links; links are Markdown links. |
| `EnableAutoDragDrop` | property | Deferred | `RichTextBox` has no drag-and-drop of text or objects. |
| `LanguageOption` | property | Excluded | These are RichEdit input-method and font-fallback switches; the host owns the input method and the GUI.Forms text engine chooses fonts. |
| `RedoActionName` | property | Deferred | `RichTextBox` does not name its undo and redo steps. |
| `RichTextShortcutsEnabled` | property | Deferred | `RichTextBox` has no switch that turns off its formatting shortcuts. |
| `RightMargin` | property | Deferred | Lines wrap at the box's width when `word_wrap` is on; there is no separate right margin. |
| `ScrollBars` | property | Deferred | The document's extent drives the scroll bars; there is no setting that chooses them. |
| `SelectedRtf` | property | Deferred | RTF converts only the whole document, through `RichTextBox::set_rtf` and `RichTextBox::rtf`. |
| `SelectionAlignment` | property | Deferred | `RichTextBox` formats the selection only through its control-bar commands: bold, italic, code, headings, lists and links. |
| `SelectionBackColor` | property | Deferred | `RichTextBox` formats the selection only through its control-bar commands: bold, italic, code, headings, lists and links. |
| `SelectionCharOffset` | property | Deferred | `RichTextBox` formats the selection only through its control-bar commands: bold, italic, code, headings, lists and links. |
| `SelectionColor` | property | Deferred | `RichTextBox` formats the selection only through its control-bar commands: bold, italic, code, headings, lists and links. |
| `SelectionFont` | property | Deferred | `RichTextBox` formats the selection only through its control-bar commands: bold, italic, code, headings, lists and links. |
| `SelectionHangingIndent` | property | Excluded | The document is Markdown, which has no paragraph indents; blocks are laid out by their Markdown kind. |
| `SelectionIndent` | property | Excluded | The document is Markdown, which has no paragraph indents; blocks are laid out by their Markdown kind. |
| `SelectionProtected` | property | Excluded | The Markdown document has no protected ranges. |
| `SelectionRightIndent` | property | Excluded | The document is Markdown, which has no paragraph indents; blocks are laid out by their Markdown kind. |
| `SelectionTabs` | property | Excluded | The document is Markdown, which has no tab stops; a tab advances four spaces. |
| `SelectionType` | property | Deferred | `RichTextBox` does not classify what its selection holds. |
| `ShowSelectionMargin` | property | Deferred | `RichTextBox` has no selection margin. |
| `UndoActionName` | property | Deferred | `RichTextBox` does not name its undo and redo steps. |
| `ZoomFactor` | property | Deferred | `RichTextBox` has no zoom of its own. |
| `BackgroundImageChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `BackgroundImageLayoutChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `ContentsResized` | event | Deferred | `RichTextBox` raises no event when its laid-out content changes size. |
| `DragDrop` | event | Deferred | GUI.Forms controls raise no drag-and-drop events; drops reach only `Control::on_drag_drop` overrides. |
| `DragEnter` | event | Deferred | GUI.Forms controls raise no drag-and-drop events; drags reach only `Control::on_drag_enter` overrides. |
| `DragLeave` | event | Deferred | GUI.Forms controls raise no drag-and-drop events; drags reach only `Control::on_drag_leave` overrides. |
| `DragOver` | event | Deferred | GUI.Forms controls raise no drag-and-drop events; drags reach only `Control::on_drag_over` overrides. |
| `GiveFeedback` | event | Deferred | No GUI.Forms host starts an outbound drag, so there is no drag source feedback. |
| `ImeChange` | event | Excluded | It is an IMM32 notification; the host owns the input method. |
| `Protected` | event | Excluded | The Markdown document has no protected ranges. |
| `QueryContinueDrag` | event | Deferred | No GUI.Forms host starts an outbound drag, so there is no drag source to query. |
| `CanPaste` | method | Deferred | `RichTextBox` has no paste query; `TextBoxBase::paste` returns whether it pasted. |
| `CreateRichEditOleCallback` | method | Excluded | It returns a COM OLE callback for the RichEdit control; GUI.Forms hosts no COM or OLE objects. |
| `DrawToBitmap` | method | Excluded | Windows Forms does not support DrawToBitmap on RichTextBox either, and GUI.Forms controls draw through `Painter`. |
| `Find` | method | Deferred | `RichTextBox` has no text search. |
| `OnContentsResized` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnHScroll` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnImeChange` | method | Excluded | IMM32 notification; the host owns the IME. |
| `OnLinkClicked` | method | Excluded | GUI.Forms raises `link_clicked` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnProtected` | method | Excluded | The markdown run model has no protected ranges. |
| `OnSelectionChanged` | method | Excluded | GUI.Forms raises `selection_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnVScroll` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `Label`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutoEllipsis` | property | Deferred | `Label::maximum_lines` cuts the text by lines, but no setting ends cut-off text with an ellipsis. |
| `BorderStyle` | property | Deferred | `Label` draws no border. |
| `FlatStyle` | property | Excluded | The GUI.Forms theme draws every control face, so there is no flat or system style. |
| `ImageAlign` | property | Deferred | `Label` shows no image, so it has no image alignment. |
| `ImeMode` | property | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `LiveSetting` | property | Deferred | `Label` has no live-region setting for assistive technology. |
| `RenderTransparent` | property | Excluded | Obsolete in Windows Forms. |
| `UseCompatibleTextRendering` | property | Excluded | GUI.Forms draws all text with its own text engine, so there is no GDI or GDI+ rendering choice. |
| `BackgroundImageChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `BackgroundImageLayoutChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `ImeModeChanged` | event | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `TabStopChanged` | event | Excluded | `Label` takes no focus, so its tab stop has no effect; Windows Forms hides this event too. |
| `TextAlignChanged` | event | Deferred | `Label` raises no alignment change event; only an override of `Label::on_alignment_changed` observes the change. |
| `CalcImageRenderBounds` | method | Excluded | It is a GDI+ image placement helper; `Label` shows no image, and GUI.Forms draws through `Painter`. |
| `DrawImage` | method | Excluded | It draws through a GDI+ `Graphics`; `Label` shows no image, and GUI.Forms draws through `Painter`. |
| `OnTextAlignChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `PictureBox`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ErrorImage` | property | Excluded | Images are PNG resources in the window's image registry; `PictureBox` loads nothing from a path or URL. |
| `ImageLocation` | property | Excluded | Images are PNG resources in the window's image registry; `PictureBox` loads nothing from a path or URL. |
| `ImeMode` | property | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `InitialImage` | property | Excluded | Images are PNG resources in the window's image registry; `PictureBox` loads nothing from a path or URL. |
| `WaitOnLoad` | property | Excluded | Images are PNG resources in the window's image registry; `PictureBox` loads nothing from a path or URL. |
| `Enter` | event | Excluded | `PictureBox` takes no focus, so it never enters or leaves; Windows Forms hides this event too. |
| `FontChanged` | event | Excluded | `PictureBox` shows no text and has no font; Windows Forms hides this event too. |
| `ForeColorChanged` | event | Deferred | GUI.Forms raises no fore color change event; only an override of `Control::on_fore_color_changed` observes the change. |
| `ImeModeChanged` | event | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `Leave` | event | Excluded | `PictureBox` takes no focus, so it never enters or leaves; Windows Forms hides this event too. |
| `LoadCompleted` | event | Excluded | Images are PNG resources in the window's image registry; `PictureBox` loads nothing from a path or URL. |
| `LoadProgressChanged` | event | Excluded | Images are PNG resources in the window's image registry; `PictureBox` loads nothing from a path or URL. |
| `SizeModeChanged` | event | Deferred | `PictureBox` raises no size mode change event; only an override of `PictureBox::on_size_mode_changed` observes the change. |
| `TabIndexChanged` | event | Excluded | `PictureBox` takes no focus, so its place in the tab order has no effect; Windows Forms hides this event too. |
| `TabStopChanged` | event | Excluded | `PictureBox` takes no focus, so its tab stop has no effect; Windows Forms hides this event too. |
| `TextChanged` | event | Excluded | `PictureBox` shows no text; Windows Forms hides this event too. |
| `CancelAsync` | method | Excluded | Images are PNG resources in the window's image registry; `PictureBox` loads nothing from a path or URL. |
| `Load` | method | Excluded | Images are PNG resources in the window's image registry; `PictureBox` loads nothing from a path or URL. |
| `LoadAsync` | method | Excluded | Images are PNG resources in the window's image registry; `PictureBox` loads nothing from a path or URL. |
| `OnLoadCompleted` | method | Excluded | No asynchronous URL loading: images are PNG resources. |
| `OnLoadProgressChanged` | method | Excluded | No asynchronous URL loading: images are PNG resources. |

### `ProgressBar`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ImeMode` | property | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `Step` | property | Deferred | `ProgressBar` keeps no step; pass the step to `RangeControl::increment`. |
| `BackgroundImageChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `BackgroundImageLayoutChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `Enter` | event | Excluded | `ProgressBar` never takes focus, so it never enters or leaves; Windows Forms hides this event too. |
| `FontChanged` | event | Excluded | `ProgressBar` shows no text and has no font; Windows Forms hides this event too. |
| `ImeModeChanged` | event | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `Leave` | event | Excluded | `ProgressBar` never takes focus, so it never enters or leaves; Windows Forms hides this event too. |
| `PaddingChanged` | event | Deferred | GUI.Forms raises no padding change event; only an override of `Control::on_padding_changed` observes the change. |
| `Paint` | event | Excluded | GUI.Forms controls raise no Paint event; a control paints in its `Control::on_paint` override, and Windows Forms hides this event here too. |
| `TabStopChanged` | event | Excluded | `ProgressBar` never takes focus, so its tab stop has no effect; Windows Forms hides this event too. |
| `TextChanged` | event | Excluded | `ProgressBar` shows no text; Windows Forms hides this event too. |
| `OnRightToLeftLayoutChanged` | method | Excluded | RightToLeftLayout folds into the control-wide right_to_left. |

### `ListBox`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ColumnWidth` | property | Deferred | `ListBox` shows one column; there is no multicolumn layout. |
| `CustomTabOffsets` | property | Deferred | `ListBox` does not expand tab characters to tab stops. |
| `DrawMode` | property | Deferred | `ListBox` has no owner drawing; GUI.Forms offers content-only owner drawing on `ListView`, `TabControl` and `DataGridView`. |
| `HorizontalExtent` | property | Deferred | `ListBox` has no horizontal scroll extent setting. |
| `HorizontalScrollbar` | property | Deferred | `ListBox` has no setting that shows a horizontal scroll bar. |
| `IntegralHeight` | property | Deferred | `ListBox` has no setting that sizes it to whole rows. |
| `MultiColumn` | property | Deferred | `ListBox` shows one column; there is no multicolumn layout. |
| `PreferredHeight` | property | Deferred | `ListBox` computes no preferred height from its rows; `Control::get_preferred_size` returns its requested size. |
| `ScrollAlwaysVisible` | property | Deferred | `ListBox` has no setting that keeps its scroll bar shown. |
| `Sorted` | property | Deferred | `ListBox` does not sort its items. |
| `UseCustomTabOffsets` | property | Deferred | `ListBox` does not expand tab characters to tab stops. |
| `UseTabStops` | property | Deferred | `ListBox` does not expand tab characters to tab stops. |
| `BackgroundImageChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `BackgroundImageLayoutChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `DrawItem` | event | Deferred | `ListBox` has no owner drawing; GUI.Forms offers content-only owner drawing on `ListView`, `TabControl` and `DataGridView`. |
| `MeasureItem` | event | Excluded | Per-item measuring is not part of GUI.Forms' content-only owner drawing; every row has the same height. |
| `PaddingChanged` | event | Deferred | GUI.Forms raises no padding change event; only an override of `Control::on_padding_changed` observes the change. |
| `Paint` | event | Excluded | GUI.Forms controls raise no Paint event; a control paints in its `Control::on_paint` override, and Windows Forms hides this event here too. |
| `TextChanged` | event | Excluded | `ListBox` has no text of its own, and Windows Forms hides this event too; observe the selection through `ListBox::selection_changed`. |
| `AddItemsCore` | method | Excluded | Obsolete in Windows Forms. |
| `CreateItemCollection` | method | Excluded | The items are a `CollectionCell` the `ListBox` owns; there is no collection object to create. |
| `FindString` | method | Deferred | `ListBox` has no prefix search over its items. |
| `FindStringExact` | method | Deferred | `ListBox` has no exact-match search over its items. |
| `OnDrawItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnMeasureItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `Sort` | method | Deferred | `ListBox` does not sort its items. |
| `WmReflectCommand` | method | Excluded | It handles a reflected Win32 message; GUI.Forms controls are not native windows. |

### `CheckedListBox`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DataSource` | property | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `DisplayMember` | property | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `ThreeDCheckBoxes` | property | Excluded | The GUI.Forms theme draws the check boxes; there is no flat or 3D choice. |
| `UseCompatibleTextRendering` | property | Excluded | GUI.Forms draws all text with its own text engine, so there is no GDI or GDI+ rendering choice. |
| `ValueMember` | property | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `DataSourceChanged` | event | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `DisplayMemberChanged` | event | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `DrawItem` | event | Excluded | Windows Forms does not support owner drawing in `CheckedListBox` either; the GUI.Forms theme draws its rows. |
| `MeasureItem` | event | Excluded | Windows Forms does not support owner drawing in `CheckedListBox` either; the GUI.Forms theme draws its rows. |
| `ValueMemberChanged` | event | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `OnItemCheck` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `ComboBox`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DataSource` | property | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `DrawMode` | property | Deferred | `ComboBox` has no owner drawing; GUI.Forms offers content-only owner drawing on `ListView`, `TabControl` and `DataGridView`. |
| `DropDownHeight` | property | Deferred | The open list's height follows `ComboBox::maximum_drop_down_items` in rows; there is no height in pixels. |
| `FlatStyle` | property | Excluded | The GUI.Forms theme draws every control face, so there is no flat or system style. |
| `IntegralHeight` | property | Deferred | The open list is sized in whole rows by `ComboBox::maximum_drop_down_items`; there is no switch. |
| `ItemHeight` | property | Deferred | `ComboBox` has no row height setting. |
| `PreferredHeight` | property | Deferred | `ComboBox` computes no font-based preferred height; `Control::get_preferred_size` returns its requested size. |
| `Sorted` | property | Deferred | `ComboBox` does not sort its items. |
| `BackgroundImageChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `BackgroundImageLayoutChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `DrawItem` | event | Deferred | `ComboBox` has no owner drawing; GUI.Forms offers content-only owner drawing on `ListView`, `TabControl` and `DataGridView`. |
| `DropDownStyleChanged` | event | Deferred | `ComboBox` raises no drop-down style change event. |
| `MeasureItem` | event | Excluded | Per-item measuring is not part of GUI.Forms' content-only owner drawing; every row has the same height. |
| `PaddingChanged` | event | Deferred | GUI.Forms raises no padding change event; only an override of `Control::on_padding_changed` observes the change. |
| `Paint` | event | Excluded | GUI.Forms controls raise no Paint event; a control paints in its `Control::on_paint` override, and Windows Forms hides this event here too. |
| `SelectionChangeCommitted` | event | Deferred | `ComboBox` raises `selected_index_changed` for every change and does not single out the user's committed choice. |
| `TextUpdate` | event | Deferred | `ComboBox` raises `text_changed` after each change; there is no event before typed text shows. |
| `AddItemsCore` | method | Excluded | Obsolete in Windows Forms. |
| `FindString` | method | Deferred | `ComboBox` has no prefix search over its items. |
| `FindStringExact` | method | Deferred | `ComboBox` has no exact-match search over its items. |
| `GetItemHeight` | method | Deferred | `ComboBox` has no row height setting. |
| `OnDrawItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDropDown` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDropDownClosed` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnMeasureItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSelectedItemChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSelectionChangeCommitted` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnTextUpdate` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `TreeView`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `CheckBoxes` | property | Deferred | Tree items have no check boxes. |
| `DrawMode` | property | Deferred | `TreeView` paints its rows by role only; `ListView::draw_mode` offers content-only owner drawing. |
| `FullRowSelect` | property | Deferred | A row's selection plate always spans the full row; it cannot be narrowed to the label. |
| `HideSelection` | property | Deferred | The selection stays shown when the view loses focus; it cannot be hidden. |
| `HotTracking` | property | Excluded | The row under the pointer always takes the hot state, drawn by the GUI.Forms theme. |
| `ImageIndex` | property | Deferred | There is no default image for items; each `TreeViewItem::image_key` names its own. |
| `ImageKey` | property | Deferred | There is no default image for items; each `TreeViewItem::image_key` names its own. |
| `LabelEdit` | property | Deferred | Tree items cannot be edited in place; `ListView::label_edit` offers label editing. |
| `LineColor` | property | Excluded | Colors come from the GUI.Forms theme. |
| `PathSeparator` | property | Deferred | Items have no full path; they are identified by stable ID. |
| `RightToLeftLayout` | property | Excluded | GUI.Forms mirrors the tree through the control-wide `right_to_left` property (`Control::layout_direction`); there is no separate layout switch. |
| `Scrollable` | property | Deferred | `TreeView` has no property that turns its scrolling off. |
| `ShowLines` | property | Deferred | The tree draws no lines between items. |
| `ShowNodeToolTips` | property | Excluded | Data items have no tooltips; the tree reveals cut-off text in place. |
| `ShowRootLines` | property | Deferred | The tree draws no lines between items. |
| `Sorted` | property | Deferred | The tree shows its items in the order given to `TreeView::set_items`; it does not sort them. |
| `StateImageList` | property | Deferred | Tree items show no state images. |
| `TreeViewNodeSorter` | property | Deferred | The tree shows its items in the order given to `TreeView::set_items`; it does not sort them. |
| `VisibleCount` | property | Deferred | The view does not report how many rows fit. |
| `AfterCheck` | event | Deferred | Tree items have no check boxes. |
| `AfterLabelEdit` | event | Deferred | Tree items cannot be edited in place; `ListView` offers label editing. |
| `BackgroundImageChanged` | event | Deferred | GUI.Forms controls have no background image. |
| `BackgroundImageLayoutChanged` | event | Deferred | GUI.Forms controls have no background image. |
| `BeforeCheck` | event | Deferred | Tree items have no check boxes. |
| `BeforeCollapse` | event | Deferred | No cancelable event comes before an item collapses; `TreeView::expansion_changed` follows the change. |
| `BeforeExpand` | event | Deferred | No cancelable event comes before an item expands; `TreeView::expansion_changed` follows the change. |
| `BeforeLabelEdit` | event | Deferred | Tree items cannot be edited in place; `ListView` offers label editing. |
| `BeforeSelect` | event | Deferred | No cancelable event comes before the selection changes; `TreeView::selection_changed` follows the change. |
| `DrawNode` | event | Deferred | `TreeView` paints its rows by role only; `ListView::draw_item_content` offers content-only owner drawing. |
| `ItemDrag` | event | Deferred | The view raises no event when the user begins dragging an item. |
| `NodeMouseClick` | event | Deferred | The view raises no event naming the item clicked; a click that changes the selection raises `TreeView::selection_changed`. |
| `NodeMouseHover` | event | Deferred | The view raises no event for the pointer resting on an item. |
| `Paint` | event | Excluded | `TreeView` paints its parts through the GUI.Forms theme and is final, so it raises no paint event. |
| `RightToLeftLayoutChanged` | event | Excluded | Mirroring follows the control-wide `right_to_left` property; `Control::right_to_left_changed` reports its changes. |
| `TextChanged` | event | Excluded | The view has no text of its own. |
| `GetItemRenderStyles` | method | Excluded | Item colors and fonts come from the GUI.Forms theme. |
| `GetNodeAt` | method | Deferred | `TreeView` has no public hit test for the item under a point. |
| `HitTest` | method | Deferred | `TreeView` has no public hit test for the item under a point. |
| `OnAfterCheck` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnAfterCollapse` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnAfterExpand` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnAfterLabelEdit` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnAfterSelect` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnBeforeCheck` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnBeforeCollapse` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnBeforeExpand` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnBeforeLabelEdit` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnBeforeSelect` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDrawNode` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemDrag` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnNodeMouseClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnNodeMouseDoubleClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnNodeMouseHover` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRightToLeftLayoutChanged` | method | Excluded | RightToLeftLayout folds into the control-wide right_to_left. |
| `Sort` | method | Deferred | The tree shows its items in the order given to `TreeView::set_items`; it does not sort them. |

### `ListView` (GUI.Forms `ObjectView`)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Alignment` | property | Deferred | The icons mode always fills left to right, then in further rows; items cannot be aligned to an edge or snapped to a grid. |
| `AllowColumnReorder` | property | Deferred | Columns cannot be reordered by dragging their headers. |
| `AutoArrange` | property | Deferred | The icons mode always arranges its items; items have no free positions. |
| `BackgroundImageTiled` | property | Deferred | GUI.Forms controls have no background image. |
| `CheckedIndices` | property | Excluded | `ObjectView` items have no check boxes; `ListView` provides them (`ListView::item_checked`). |
| `CheckedItems` | property | Excluded | `ObjectView` items have no check boxes; `ListView` provides them (`ListViewItem::checked`). |
| `GridLines` | property | Deferred | The details mode draws no grid lines between rows and columns. |
| `GroupImageList` | property | Deferred | `ObjectView` has no groups, and `ListView` group headers show text only. |
| `HideSelection` | property | Deferred | The selection stays shown when the view loses focus; it cannot be hidden. |
| `HotTracking` | property | Excluded | `ObjectView` has no activation setting; `ListView::activation` offers single-click activation. |
| `HoverSelection` | property | Deferred | Resting the pointer on an item does not select it. |
| `LabelWrap` | property | Deferred | Names in the icons mode always wrap onto at most two lines; wrapping cannot be turned off. |
| `ListViewItemSorter` | property | Excluded | Sorting is the application's work: `ObjectView::sort_requested` asks for an order, and `set_details_model` passes the sorted items with their indicator. |
| `OwnerDraw` | property | Excluded | `ObjectView` paints by role only; `ListView::draw_mode` offers content-only owner drawing. |
| `RightToLeftLayout` | property | Excluded | GUI.Forms mirrors the view through the control-wide `right_to_left` property (`Control::layout_direction`); there is no separate layout switch. |
| `Scrollable` | property | Deferred | `ObjectView` has no property that turns its scrolling off. |
| `ShowItemToolTips` | property | Excluded | Data items have no tooltips; the list reveals cut-off text in place. |
| `Sorting` | property | Excluded | The view does not sort: the application orders its items, and `ObjectView::details_sort` shows the accepted order. |
| `StateImageList` | property | Deferred | Items show no state images. |
| `UseCompatibleStateImageBehavior` | property | Excluded | A compatibility switch of the native Windows list view control; GUI.Forms draws the view itself. |
| `VirtualListSize` | property | Excluded | `ObjectView` holds its items; `ListView` provides the virtual mode (`ListView::set_virtual_source`). |
| `BackgroundImageLayoutChanged` | event | Deferred | GUI.Forms controls have no background image. |
| `CacheVirtualItems` | event | Deferred | No GUI.Forms view sends a prefetch hint; `ListView`'s virtual source is asked only for the items it shows. |
| `ColumnReordered` | event | Deferred | Columns cannot be reordered by dragging their headers. |
| `ColumnWidthChanging` | event | Deferred | `ObjectView` raises no event while a column is resized. |
| `DrawColumnHeader` | event | Excluded | Column headers are drawn by the GUI.Forms theme. |
| `DrawItem` | event | Excluded | `ObjectView` paints by role only; `ListView::draw_item_content` offers content-only owner drawing. |
| `DrawSubItem` | event | Excluded | `ObjectView` paints by role only; `ListView::draw_item_content` offers content-only owner drawing. |
| `GroupCollapsedStateChanged` | event | Deferred | `ObjectView` has no groups, and `ListView` groups do not collapse. |
| `GroupTaskLinkClick` | event | Deferred | `ObjectView` has no groups, and `ListView` group headers have no task links. |
| `ItemCheck` | event | Excluded | `ObjectView` items have no check boxes; `ListView::item_checking` provides the event. |
| `ItemDrag` | event | Deferred | The view raises no event when the user begins dragging an item. |
| `ItemMouseHover` | event | Deferred | The view raises no event for the pointer resting on an item. |
| `Paint` | event | Excluded | `ObjectView` paints its parts through the GUI.Forms theme and is final, so it raises no paint event. |
| `RetrieveVirtualItem` | event | Excluded | `ObjectView` holds its items; `ListView` provides the virtual mode (`ListViewItemSource::retrieve_item`). |
| `RightToLeftLayoutChanged` | event | Excluded | Mirroring follows the control-wide `right_to_left` property; `Control::right_to_left_changed` reports its changes. |
| `SearchForVirtualItem` | event | Deferred | No GUI.Forms view asks an item source to search. |
| `TextChanged` | event | Excluded | The view has no text of its own. |
| `VirtualItemsSelectionRangeChanged` | event | Excluded | `ObjectView` holds its items; `ListView` provides the virtual mode, whose range changes `ListView::selection_changed` reports. |
| `ArrangeIcons` | method | Deferred | The icons mode always arranges its items; items have no free positions to rearrange. |
| `AutoResizeColumn` | method | Deferred | Columns are not sized to their content; set widths with `ObjectView::set_details_column_width`. |
| `AutoResizeColumns` | method | Deferred | Columns are not sized to their content; set widths with `ObjectView::set_details_column_width`. |
| `FindItemWithText` | method | Deferred | The view does not search its items by text. |
| `FindNearestItem` | method | Deferred | The view does not search for the nearest item in a direction. |
| `OnAfterLabelEdit` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnBeforeLabelEdit` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCacheVirtualItems` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnReordered` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnWidthChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnWidthChanging` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDrawColumnHeader` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDrawItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDrawSubItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnGroupCollapsedStateChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnGroupTaskLinkClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemActivate` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemCheck` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemChecked` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemDrag` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemMouseHover` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemSelectionChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRetrieveVirtualItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRightToLeftLayoutChanged` | method | Excluded | RightToLeftLayout folds into the control-wide right_to_left. |
| `OnSearchForVirtualItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSelectedIndexChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnVirtualItemsSelectionRangeChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `RealizeProperties` | method | Excluded | Pushes properties to the native Win32 control; GUI.Forms has no native control per view. |
| `Sort` | method | Excluded | The view does not sort: the application orders its items and passes them with `ObjectView::set_details_model`. |
| `UpdateExtendedStyles` | method | Excluded | Sets the native control's extended Win32 styles; GUI.Forms has no native control per view. |

### `ListView`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Alignment` | property | Deferred | The icon views always fill left to right, then in further rows; items cannot be aligned to an edge or snapped to a grid. |
| `AllowColumnReorder` | property | Deferred | Columns cannot be reordered by dragging their headers. |
| `AutoArrange` | property | Deferred | The icon views always arrange their items; items have no free positions. |
| `BackgroundImageTiled` | property | Deferred | GUI.Forms controls have no background image. |
| `GridLines` | property | Deferred | The details view draws no grid lines between rows and columns. |
| `GroupImageList` | property | Deferred | Group headers show text only, without images. |
| `HideSelection` | property | Deferred | The selection stays shown when the view loses focus; it cannot be hidden. |
| `HoverSelection` | property | Deferred | Resting the pointer on an item does not select it. |
| `LabelWrap` | property | Deferred | Item labels show on one line, elided to the cell's width. |
| `ListViewItemSorter` | property | Excluded | The view does not sort: the application orders its items and passes them to `ListView::set_items`; `ListView::sort_items` sorts by one column's text. |
| `RightToLeftLayout` | property | Excluded | GUI.Forms mirrors the view through the control-wide `right_to_left` property (`Control::layout_direction`); there is no separate layout switch. |
| `Scrollable` | property | Deferred | The scroll bars always appear when the items or columns do not fit; they cannot be turned off. |
| `ShowItemToolTips` | property | Excluded | Data items have no tooltips; the list reveals cut-off text in place. |
| `StateImageList` | property | Deferred | Items show no state images; check boxes are drawn by the GUI.Forms theme. |
| `UseCompatibleStateImageBehavior` | property | Excluded | A compatibility switch of the native Windows list view control; GUI.Forms draws the view itself. |
| `BackgroundImageLayoutChanged` | event | Deferred | GUI.Forms controls have no background image. |
| `CacheVirtualItems` | event | Deferred | The virtual source gets no prefetch hint; the view asks `ListViewItemSource::retrieve_item` only for the items it shows. |
| `ColumnReordered` | event | Deferred | Columns cannot be reordered by dragging their headers. |
| `ColumnWidthChanging` | event | Deferred | No event comes during a divider drag; `ListView::column_width_changed` reports the width once the drag ends. |
| `DrawColumnHeader` | event | Excluded | Column headers are drawn by the GUI.Forms theme; content-only owner drawing (`ListView::draw_item_content`) covers items and sub-items. |
| `GroupCollapsedStateChanged` | event | Deferred | Groups do not collapse. |
| `GroupTaskLinkClick` | event | Deferred | Group headers have no task links. |
| `ItemDrag` | event | Deferred | The view raises no event when the user begins dragging an item. |
| `ItemMouseHover` | event | Deferred | The view raises no event for the pointer resting on an item. |
| `Paint` | event | Excluded | `ListView` paints its parts through the GUI.Forms theme and is final; `ListView::draw_item_content` draws item content. |
| `RightToLeftLayoutChanged` | event | Excluded | Mirroring follows the control-wide `right_to_left` property; `Control::right_to_left_changed` reports its changes. |
| `SearchForVirtualItem` | event | Deferred | `ListViewItemSource` only counts and retrieves items; it has no search hook. |
| `TextChanged` | event | Excluded | The view has no text of its own. |
| `ArrangeIcons` | method | Deferred | The icon views always arrange their items; items have no free positions to rearrange. |
| `AutoResizeColumn` | method | Deferred | Columns are not sized to their content or header; set widths with `ListView::set_column_width`. |
| `AutoResizeColumns` | method | Deferred | Columns are not sized to their content or header; set widths with `ListView::set_column_width`. |
| `FindItemWithText` | method | Deferred | The view finds items by stable ID (`ListView::index_of`), not by text. |
| `FindNearestItem` | method | Deferred | The view does not search for the nearest item in a direction. |
| `OnAfterLabelEdit` | method | Excluded | GUI.Forms raises `after_label_edit` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnBeforeLabelEdit` | method | Excluded | GUI.Forms raises `before_label_edit` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCacheVirtualItems` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnClick` | method | Excluded | GUI.Forms raises `column_click` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnReordered` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnWidthChanged` | method | Excluded | GUI.Forms raises `column_width_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnWidthChanging` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDrawColumnHeader` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDrawItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDrawSubItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnGroupCollapsedStateChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnGroupTaskLinkClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemActivate` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemCheck` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemChecked` | method | Excluded | GUI.Forms raises `item_checked` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemDrag` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemMouseHover` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemSelectionChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRetrieveVirtualItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRightToLeftLayoutChanged` | method | Excluded | RightToLeftLayout folds into the control-wide right_to_left. |
| `OnSearchForVirtualItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSelectedIndexChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnVirtualItemsSelectionRangeChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `RealizeProperties` | method | Excluded | Pushes properties to the native Win32 control; GUI.Forms has no native control per view. |
| `UpdateExtendedStyles` | method | Excluded | Sets the native control's extended Win32 styles; GUI.Forms has no native control per view. |

### `DataGridView`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AdjustedTopLeftHeaderBorderStyle` | property | Deferred | Per-side (Custom) border styles are not provided; lines follow `DataGridView::cell_border_style` and the header border styles. |
| `AdvancedCellBorderStyle` | property | Deferred | Per-side (Custom) border styles are not provided; lines follow `DataGridView::cell_border_style` and the header border styles. |
| `AdvancedColumnHeadersBorderStyle` | property | Deferred | Per-side (Custom) border styles are not provided; lines follow `DataGridView::cell_border_style` and the header border styles. |
| `AdvancedRowHeadersBorderStyle` | property | Deferred | Per-side (Custom) border styles are not provided; lines follow `DataGridView::cell_border_style` and the header border styles. |
| `DataMember` | property | Excluded | The grid binds one `BindingSource`, whose records are its rows, so there is no list member within a data source to choose. |
| `EditingPanel` | property | Excluded | The grid lays its hosted editor directly over the current cell; there is no editing panel. |
| `RowHeadersWidthSizeMode` | property | Deferred | The row header band keeps the width `DataGridView::row_headers_width` gives it; it neither sizes itself nor takes the user's resize. |
| `ScrollBars` | property | Deferred | The grid shows each scroll bar as its content needs; a program cannot turn either bar off. |
| `TopLeftHeaderCell` | property | Deferred | The top-left header is a painted part (`DataGridView::Parts::top_left_header`) with no text or style of its own. |
| `UserSetCursor` | property | Deferred | The grid writes its own `Control::cursor` for resize and link hovers, so a cursor the program sets is not kept apart. |
| `VerticalScrollingOffset` | property | Deferred | Rows scroll by whole rows from `DataGridView::first_displayed_row`; no vertical offset in units is exposed. |
| `AllowUserToAddRowsChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `AllowUserToDeleteRowsChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `AllowUserToOrderColumnsChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `AllowUserToResizeColumnsChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `AllowUserToResizeRowsChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `AlternatingRowsDefaultCellStyleChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `AutoGenerateColumnsChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `AutoSizeColumnModeChanged` | event | Deferred | DataGridView raises no event when a column's auto-size mode changes. |
| `AutoSizeColumnsModeChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `AutoSizeRowsModeChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `BackColorChanged` | event | Excluded | Windows Forms hides this event on DataGridView, which does not use the property; the grid is colored by `DataGridView::background_color`, cell styles and the theme. |
| `BackgroundColorChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `BackgroundImageChanged` | event | Excluded | Windows Forms hides this event on DataGridView, and GUI.Forms controls have no background image; the theme paints the grid's ground. |
| `BackgroundImageLayoutChanged` | event | Excluded | Windows Forms hides this event on DataGridView, and GUI.Forms controls have no background image; the theme paints the grid's ground. |
| `BorderStyleChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `CellBorderStyleChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `CellContentDoubleClick` | event | Deferred | The grid raises `DataGridView::cell_double_click` for the whole cell, not for a double click on its content alone. |
| `CellContextMenuStripChanged` | event | Excluded | GUI.Forms shows context menus from `Control::context_menu_requested`; cells hold no context menu to change. |
| `CellStateChanged` | event | Deferred | There is no per-cell state event; `DataGridView::selection_changed` reports selection changes. |
| `CellStyleChanged` | event | Deferred | DataGridView raises no event when a cell style changes. |
| `CellStyleContentChanged` | event | Deferred | DataGridView raises no event when a cell style changes; styles are values the grid copies. |
| `CellToolTipTextChanged` | event | Excluded | Cell tooltips are asked for on demand through `DataGridView::cell_tool_tip_text_needed`, so no stored tooltip changes. |
| `ColumnContextMenuStripChanged` | event | Excluded | GUI.Forms shows context menus from `Control::context_menu_requested`; columns hold no context menu to change. |
| `ColumnDataPropertyNameChanged` | event | Deferred | DataGridView raises no event when a column's field changes. |
| `ColumnDefaultCellStyleChanged` | event | Deferred | DataGridView raises no event when a column's cell style changes. |
| `ColumnDividerDoubleClick` | event | Deferred | The grid raises no event for a double click on a column divider. |
| `ColumnDividerWidthChanged` | event | Deferred | Columns have no divider width of their own, so none changes. |
| `ColumnHeaderCellChanged` | event | Excluded | Headers are painted parts of the grid, not cell objects; a column's `header_text` and `header_cell_style` describe its header. |
| `ColumnHeadersBorderStyleChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `ColumnHeadersDefaultCellStyleChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `ColumnHeadersHeightChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `ColumnHeadersHeightSizeModeChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `ColumnMinimumWidthChanged` | event | Deferred | DataGridView raises no event when a column's minimum width changes. |
| `ColumnNameChanged` | event | Deferred | DataGridView raises no event when a column's name changes. |
| `ColumnSortModeChanged` | event | Deferred | DataGridView raises no event when a column's sort mode changes. |
| `ColumnStateChanged` | event | Deferred | There is no per-column state event; `DataGridView::selection_changed` reports selection changes. |
| `ColumnToolTipTextChanged` | event | Deferred | DataGridView raises no event when a column's tooltip changes. |
| `DataBindingComplete` | event | Deferred | DataGridView raises no event when binding to its data source completes. |
| `DataMemberChanged` | event | Excluded | The grid binds one `BindingSource`, whose records are its rows, so there is no data member to change. |
| `DataSourceChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `DefaultCellStyleChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `EditModeChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `FontChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `ForeColorChanged` | event | Excluded | Windows Forms hides this event on DataGridView, which does not use the property; text colors come from cell styles and the theme. |
| `GridColorChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `MultiSelectChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `PaddingChanged` | event | Excluded | Windows Forms hides this event on DataGridView, which does not use the property; cell padding comes from `DataGridViewCellStyle::padding`. |
| `ReadOnlyChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `RowContextMenuStripChanged` | event | Excluded | GUI.Forms shows context menus from `Control::context_menu_requested`; rows hold no context menu to change. |
| `RowDefaultCellStyleChanged` | event | Deferred | DataGridView raises no event when a row's cell style changes. |
| `RowDirtyStateNeeded` | event | Excluded | The grid tracks the current row's changes itself (`DataGridView::is_current_row_dirty`), so it never asks the program. |
| `RowDividerDoubleClick` | event | Deferred | The grid raises no event for a double click on a row divider. |
| `RowDividerHeightChanged` | event | Deferred | Rows have no divider height of their own, so none changes. |
| `RowHeaderCellChanged` | event | Excluded | Row headers are painted parts of the grid, not cell objects; `DataGridViewRow::header_text` gives a row header its text. |
| `RowHeadersBorderStyleChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `RowHeadersDefaultCellStyleChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `RowHeadersWidthChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `RowHeadersWidthSizeModeChanged` | event | Deferred | The row header band has no width size mode, so none changes. |
| `RowHeightInfoNeeded` | event | Excluded | The grid keeps each row's own height by row ID for every row source (`DataGridView::set_row_height_at`), so it never asks the program. |
| `RowMinimumHeightChanged` | event | Deferred | DataGridView raises no event when the minimum row height changes. |
| `RowsDefaultCellStyleChanged` | event | Deferred | DataGridView raises no change event for this property. |
| `RowStateChanged` | event | Deferred | There is no per-row state event; `DataGridView::selection_changed` reports selection changes. |
| `RowUnshared` | event | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `Scroll` | event | Deferred | DataGridView raises no scroll event of its own. |
| `StyleChanged` | event | Deferred | GUI.Forms raises no event when a control's styles change. |
| `TextChanged` | event | Excluded | Windows Forms hides this event on DataGridView, which shows no text of its own; GUI.Forms gives the grid no text property. |
| `AccessibilityNotifyCurrentCellChanged` | method | Excluded | The grid publishes its current cell to the GUI.Forms semantic tree itself; there are no accessibility notifications to raise. |
| `AdjustColumnHeaderBorderStyle` | method | Deferred | Per-side (Custom) border styles are not provided; lines follow `DataGridView::cell_border_style` and the header border styles. |
| `AreAllCellsSelected` | method | Deferred | There is no single call; `DataGridView::selected_cells` lists the selected cells. |
| `AutoResizeRowHeadersWidth` | method | Deferred | The row header band keeps the width `DataGridView::row_headers_width` gives it and never sizes itself. |
| `CreateColumnsInstance` | method | Excluded | Columns are `DataGridViewColumn` values and rows a collection cell, so there is no collection object to create; DataGridView is final. |
| `CreateRowsInstance` | method | Excluded | Rows are a collection cell of `DataGridViewRow` values (`DataGridView::rows`), so there is no collection object to create; DataGridView is final. |
| `GetCellCount` | method | Deferred | There is no count of cells by state; `DataGridView::selected_cells` lists the selected cells. |
| `OnAllowUserToAddRowsChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnAutoGenerateColumnsChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnAutoSizeColumnModeChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCancelRowEdit` | method | Excluded | GUI.Forms raises `cancel_row_edit` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellBeginEdit` | method | Excluded | GUI.Forms raises `cell_begin_edit` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellClick` | method | Excluded | GUI.Forms raises `cell_click` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellContentClick` | method | Excluded | GUI.Forms raises `cell_content_click` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellContentDoubleClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellContextMenuStripChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellContextMenuStripNeeded` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellDoubleClick` | method | Excluded | GUI.Forms raises `cell_double_click` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellEndEdit` | method | Excluded | GUI.Forms raises `cell_end_edit` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellEnter` | method | Excluded | GUI.Forms raises `cell_enter` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellErrorTextChanged` | method | Excluded | GUI.Forms raises `cell_error_text_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellErrorTextNeeded` | method | Excluded | GUI.Forms raises `cell_error_text_needed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellFormatting` | method | Excluded | GUI.Forms raises `cell_formatting` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellLeave` | method | Excluded | GUI.Forms raises `cell_leave` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellMouseClick` | method | Excluded | GUI.Forms raises `cell_mouse_click` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellMouseDoubleClick` | method | Excluded | GUI.Forms raises `cell_mouse_double_click` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellMouseDown` | method | Excluded | GUI.Forms raises `cell_mouse_down` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellMouseEnter` | method | Excluded | GUI.Forms raises `cell_mouse_enter` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellMouseLeave` | method | Excluded | GUI.Forms raises `cell_mouse_leave` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellMouseMove` | method | Excluded | GUI.Forms raises `cell_mouse_move` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellMouseUp` | method | Excluded | GUI.Forms raises `cell_mouse_up` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellPainting` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellParsing` | method | Excluded | GUI.Forms raises `cell_parsing` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellStateChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellStyleChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellStyleContentChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellToolTipTextChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellToolTipTextNeeded` | method | Excluded | GUI.Forms raises `cell_tool_tip_text_needed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellValidated` | method | Excluded | GUI.Forms raises `cell_validated` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellValidating` | method | Excluded | GUI.Forms raises `cell_validating` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellValueChanged` | method | Excluded | GUI.Forms raises `cell_value_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellValueNeeded` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCellValuePushed` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnAdded` | method | Excluded | GUI.Forms raises `column_added` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnContextMenuStripChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnDataPropertyNameChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnDefaultCellStyleChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnDisplayIndexChanged` | method | Excluded | GUI.Forms raises `column_display_index_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnDividerDoubleClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnDividerWidthChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnHeaderCellChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnHeaderMouseClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnHeaderMouseDoubleClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnHeadersHeightSizeModeChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnMinimumWidthChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnNameChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnRemoved` | method | Excluded | GUI.Forms raises `column_removed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnSortModeChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnStateChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnToolTipTextChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnColumnWidthChanged` | method | Excluded | GUI.Forms raises `column_width_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCurrentCellChanged` | method | Excluded | GUI.Forms raises `current_cell_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCurrentCellDirtyStateChanged` | method | Excluded | GUI.Forms raises `current_cell_dirty_state_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDataBindingComplete` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDataError` | method | Excluded | GUI.Forms raises `data_error` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDataMemberChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDataSourceChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDefaultValuesNeeded` | method | Excluded | GUI.Forms raises `default_values_needed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnEditingControlShowing` | method | Excluded | GUI.Forms raises `editing_control_showing` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnNewRowNeeded` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowContextMenuStripChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowContextMenuStripNeeded` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowDefaultCellStyleChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowDirtyStateNeeded` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowDividerDoubleClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowDividerHeightChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowEnter` | method | Excluded | GUI.Forms raises `row_enter` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowErrorTextChanged` | method | Excluded | GUI.Forms raises `row_error_text_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowErrorTextNeeded` | method | Excluded | GUI.Forms raises `row_error_text_needed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowHeaderCellChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowHeaderMouseClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowHeaderMouseDoubleClick` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowHeadersWidthSizeModeChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowHeightChanged` | method | Excluded | GUI.Forms raises `row_height_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowHeightInfoNeeded` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowHeightInfoPushed` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowLeave` | method | Excluded | GUI.Forms raises `row_leave` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowMinimumHeightChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowPostPaint` | method | Excluded | GUI.Forms raises `row_post_paint` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowPrePaint` | method | Excluded | GUI.Forms raises `row_pre_paint` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowsAdded` | method | Excluded | GUI.Forms raises `rows_added` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowsRemoved` | method | Excluded | GUI.Forms raises `rows_removed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowStateChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowUnshared` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowValidated` | method | Excluded | GUI.Forms raises `row_validated` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRowValidating` | method | Excluded | GUI.Forms raises `row_validating` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnScroll` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSelectionChanged` | method | Excluded | GUI.Forms raises `selection_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSortCompare` | method | Excluded | GUI.Forms raises `sort_compare` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSorted` | method | Excluded | GUI.Forms raises `sorted` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnUserAddedRow` | method | Excluded | GUI.Forms raises `user_added_row` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnUserDeletedRow` | method | Excluded | GUI.Forms raises `user_deleted_row` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnUserDeletingRow` | method | Excluded | GUI.Forms raises `user_deleting_row` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `PaintBackground` | method | Excluded | DataGridView is final and the GUI.Forms theme paints its ground, colored by `DataGridView::background_color`; there is no paint override. |
| `ProcessAKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessControlShiftF10Keys` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessDataGridViewKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessDeleteKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessDownKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessEndKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessEnterKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessEscapeKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessF2Key` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessF3Key` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessHomeKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessInsertKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessLeftKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessNextKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessPriorKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessRightKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessSpaceKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessTabKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessUpKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `ProcessZeroKey` | method | Excluded | DataGridView is final and handles its own keys; a window rule (`trigger::key_pressed`) takes a key before the grid does. |
| `UpdateRowHeightInfo` | method | Excluded | The grid keeps each row's own height by row ID (`DataGridView::set_row_height_at`), so there is no height information to ask for again. |

### `CheckBox`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `CheckAlign` | property | Deferred | `CheckBox` has no setting for where its mark sits. |
| `AppearanceChanged` | event | Deferred | `CheckBox` raises no appearance change event; only an override of `CheckBox::on_appearance_changed` observes the change. |

### `RadioButton`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Appearance` | property | Deferred | `RadioButton` has no button appearance; `RadioButton::indicator_style` chooses among classic, modern, toggle and lamp marks. |
| `CheckAlign` | property | Deferred | `RadioButton` has no setting for where its mark sits. |
| `AppearanceChanged` | event | Deferred | `RadioButton` has no appearance property, so it raises no appearance change event. |

### `TrackBar`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ImeMode` | property | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `BackgroundImageChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `BackgroundImageLayoutChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `FontChanged` | event | Excluded | `TrackBar` shows no text and has no font; Windows Forms hides this event too. |
| `ForeColorChanged` | event | Deferred | GUI.Forms raises no fore color change event; only an override of `Control::on_fore_color_changed` observes the change. |
| `ImeModeChanged` | event | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `PaddingChanged` | event | Deferred | GUI.Forms raises no padding change event; only an override of `Control::on_padding_changed` observes the change. |
| `Paint` | event | Excluded | GUI.Forms controls raise no Paint event; a control paints in its `Control::on_paint` override, and Windows Forms hides this event here too. |
| `TextChanged` | event | Excluded | `TrackBar` shows no text; Windows Forms hides this event too. |
| `OnRightToLeftLayoutChanged` | method | Excluded | RightToLeftLayout folds into the control-wide right_to_left. |
| `OnScroll` | method | Excluded | GUI.Forms raises `scroll` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `NumericUpDown`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Accelerations` | property | Deferred | `NumericUpDown` has no step accelerations; each step moves by `increment`. |
| `PaddingChanged` | event | Deferred | GUI.Forms raises no padding change event; only an override of `Control::on_padding_changed` observes the change. |
| `ParseEditText` | method | Excluded | `NumericUpDown` is final and commits its editor's text itself; there is no parsing hook. |

### `DomainUpDown`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `PaddingChanged` | event | Deferred | GUI.Forms raises no padding change event; only an override of `Control::on_padding_changed` observes the change. |
| `OnSelectedItemChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `PropertyGrid`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `BrowsableAttributes` | property | Excluded | A .NET attribute filter; the grid shows the property descriptors marked browsable. |
| `CanShowCommands` | property | Excluded | The commands pane shows designer verbs, a design-time service GUI.Forms excludes. |
| `CanShowVisualStyleGlyphs` | property | Excluded | The GUI.Forms theme draws the expander glyphs; there are no visual-style glyphs. |
| `CategoryForeColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `CategorySplitterColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `CommandsActiveLinkColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `CommandsBackColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `CommandsBorderColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `CommandsDisabledLinkColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `CommandsForeColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `CommandsLinkColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `CommandsVisible` | property | Excluded | The commands pane shows designer verbs, a design-time service GUI.Forms excludes. |
| `CommandsVisibleIfAvailable` | property | Excluded | The commands pane shows designer verbs, a design-time service GUI.Forms excludes. |
| `ContextMenuDefaultLocation` | property | Deferred | The grid shows no context menu of its own. |
| `DefaultTabType` | property | Excluded | Property tabs are `System.Windows.Forms.Design` designer types; the GUI.Forms grid shows one property view. |
| `DisabledItemForeColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `DrawFlatToolbar` | property | Deferred | The grid has no toolbar; set `property_sort` from code. |
| `HelpBackColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `HelpBorderColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `HelpForeColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `HelpVisible` | property | Deferred | The grid has no description pane; a row's description is its editor's accessible description. |
| `LargeButtons` | property | Deferred | The grid has no toolbar; set `property_sort` from code. |
| `LineColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `PropertyTabs` | property | Excluded | Property tabs are `System.Windows.Forms.Design` designer types; the GUI.Forms grid shows one property view. |
| `SelectedGridItem` | property | Deferred | The grid has no selected-row object; a row's editor takes focus as an ordinary control. |
| `SelectedItemWithFocusBackColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `SelectedItemWithFocusForeColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `SelectedTab` | property | Excluded | Property tabs are `System.Windows.Forms.Design` designer types; the GUI.Forms grid shows one property view. |
| `ShowPropertyPageImage` | property | Deferred | The grid has no toolbar, so it shows no toolbar images. |
| `SortByCategoryImage` | property | Deferred | The grid has no toolbar, so it shows no toolbar images. |
| `SortByPropertyImage` | property | Deferred | The grid has no toolbar, so it shows no toolbar images. |
| `ToolbarVisible` | property | Deferred | The grid has no toolbar; set `property_sort` from code. |
| `ToolStripRenderer` | property | Excluded | The GUI.Forms theme engine replaces ToolStripRenderer; there is no renderer object. |
| `UseCompatibleTextRendering` | property | Excluded | Chooses between GDI and GDI+ text; GUI.Forms shapes and draws all text itself. |
| `ViewBackColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `ViewBorderColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `ViewForeColor` | property | Excluded | Colors of the grid's parts come from the GUI.Forms theme. |
| `BackgroundImageChanged` | event | Excluded | Windows Forms hides it on PropertyGrid, which has no background image; the grid's look comes from the GUI.Forms theme. |
| `BackgroundImageLayoutChanged` | event | Excluded | Windows Forms hides it on PropertyGrid, which has no background image; the grid's look comes from the GUI.Forms theme. |
| `PropertyTabChanged` | event | Excluded | Property tabs are `System.Windows.Forms.Design` designer types; the GUI.Forms grid shows one property view. |
| `SelectedGridItemChanged` | event | Deferred | The grid has no selected-row object; a row's editor takes focus as an ordinary control. |
| `TextChanged` | event | Excluded | Windows Forms hides it on PropertyGrid, which shows no text of its own. |
| `CollapseAllGridItems` | method | Deferred | `set_property_expanded` expands or collapses one property; no call covers every row. |
| `CreatePropertyTab` | method | Excluded | Property tabs are `System.Windows.Forms.Design` designer types; the GUI.Forms grid shows one property view. |
| `ExpandAllGridItems` | method | Deferred | `set_property_expanded` expands or collapses one property; no call covers every row. |
| `OnComComponentNameChanged` | method | Excluded | COM interop is excluded. |
| `OnNotifyPropertyValueUIItemsChanged` | method | Excluded | Design-time IPropertyValueUIService is excluded. |
| `OnPropertySortChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnPropertyTabChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnPropertyValueChanged` | method | Excluded | GUI.Forms raises `property_value_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSelectedGridItemChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSelectedObjectsChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `RefreshTabs` | method | Excluded | Property tabs are `System.Windows.Forms.Design` designer types; the GUI.Forms grid shows one property view. |
| `ShowEventsButton` | method | Excluded | The events tab is a designer property tab; GUI.Forms excludes design-time services. |

### `DateTimePicker`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `CalendarFont` | property | Excluded | Fonts come from the GUI.Forms theme; the drop-down calendar takes the theme's typography. |
| `CalendarForeColor` | property | Excluded | The GUI.Forms theme colors the drop-down calendar. |
| `CalendarMonthBackground` | property | Excluded | The GUI.Forms theme colors the drop-down calendar. |
| `CalendarTitleBackColor` | property | Excluded | The GUI.Forms theme colors the drop-down calendar. |
| `CalendarTitleForeColor` | property | Excluded | The GUI.Forms theme colors the drop-down calendar. |
| `CalendarTrailingForeColor` | property | Excluded | The GUI.Forms theme colors the drop-down calendar. |
| `MaximumDateTime` | property | Excluded | These are the native Windows date control's limits; the GUI.Forms picker takes any valid date, and its `minimum` and `maximum` default to them. |
| `MinimumDateTime` | property | Excluded | These are the native Windows date control's limits; the GUI.Forms picker takes any valid date, and its `minimum` and `maximum` default to them. |
| `PreferredHeight` | property | Deferred | `DateTimePicker` computes no font-based preferred height; `Control::get_preferred_size` returns its requested size. |
| `BackColorChanged` | event | Deferred | GUI.Forms raises no back color change event; only an override of `Control::on_back_color_changed` observes the change. |
| `BackgroundImageChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `BackgroundImageLayoutChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `ForeColorChanged` | event | Deferred | GUI.Forms raises no fore color change event; only an override of `Control::on_fore_color_changed` observes the change. |
| `FormatChanged` | event | Deferred | `DateTimePicker` raises no format change event. |
| `PaddingChanged` | event | Deferred | GUI.Forms raises no padding change event; only an override of `Control::on_padding_changed` observes the change. |
| `Paint` | event | Excluded | GUI.Forms controls raise no Paint event; a control paints in its `Control::on_paint` override, and Windows Forms hides this event here too. |
| `OnCloseUp` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDropDown` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRightToLeftLayoutChanged` | method | Excluded | RightToLeftLayout folds into the control-wide right_to_left. |
| `DefaultMonthBackColor` | field | Excluded | Default colors come from the GUI.Forms theme. |
| `DefaultTitleBackColor` | field | Excluded | Default colors come from the GUI.Forms theme. |
| `DefaultTitleForeColor` | field | Excluded | Default colors come from the GUI.Forms theme. |
| `DefaultTrailingForeColor` | field | Excluded | Default colors come from the GUI.Forms theme. |
| `MaxDateTime` | field | Excluded | These are the native Windows date control's limits; the GUI.Forms picker takes any valid date, and its `minimum` and `maximum` default to them. |
| `MinDateTime` | field | Excluded | These are the native Windows date control's limits; the GUI.Forms picker takes any valid date, and its `minimum` and `maximum` default to them. |

### `MonthCalendar`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ImeMode` | property | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `SingleMonthSize` | property | Deferred | `MonthCalendar` reports no single-month size; `MonthCalendar::measure` gives the size of all its months. |
| `Size` | property | Deferred | The bounds do not change how many months show; `calendar_dimensions` sets that and `MonthCalendar::measure` gives their size. |
| `TitleBackColor` | property | Excluded | The GUI.Forms theme colors the month titles. |
| `TitleForeColor` | property | Excluded | The GUI.Forms theme colors the month titles. |
| `TrailingForeColor` | property | Excluded | `MonthCalendar` does not show the days of neighboring months. |
| `BackgroundImageChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `BackgroundImageLayoutChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `ImeModeChanged` | event | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `PaddingChanged` | event | Deferred | GUI.Forms raises no padding change event; only an override of `Control::on_padding_changed` observes the change. |
| `Paint` | event | Excluded | GUI.Forms controls raise no Paint event; a control paints in its `Control::on_paint` override, and Windows Forms hides this event here too. |
| `TextChanged` | event | Excluded | `MonthCalendar` has no text of its own; Windows Forms hides this event too. |
| `OnDateChanged` | method | Excluded | GUI.Forms raises `date_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDateSelected` | method | Excluded | GUI.Forms raises `date_selected` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRightToLeftLayoutChanged` | method | Excluded | RightToLeftLayout folds into the control-wide right_to_left. |
| `UpdateBoldedDates` | method | Excluded | Bolded-date edits repaint at the next frame on their own, as every retained change does; there is no update call. |

### `Panel`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `TextChanged` | event | Excluded | A Panel shows no text. |

### `GroupBox`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `FlatStyle` | property | Excluded | The GUI.Forms theme draws the group frame; there is no flat or system style switch. |
| `UseCompatibleTextRendering` | property | Excluded | A choice between GDI+ and GDI text; GUI.Forms draws all text with its own text engine. |
| `TabStopChanged` | event | Excluded | A GroupBox takes no focus; its access key moves focus to its first focusable child. |

### `ContainerControl`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutoScaleDimensions` | property | Excluded | Controls lay out in logical units at the window's scale (`SurfaceRoot::scale`); containers rescale nothing. |
| `AutoScaleFactor` | property | Excluded | Controls lay out in logical units at the window's scale (`SurfaceRoot::scale`); containers rescale nothing. |
| `AutoScaleMode` | property | Excluded | Controls lay out in logical units at the window's scale (`SurfaceRoot::scale`); containers rescale nothing. |
| `CurrentAutoScaleDimensions` | property | Excluded | Controls lay out in logical units at the window's scale (`SurfaceRoot::scale`); containers rescale nothing. |
| `OnAutoValidateChanged` | method | Excluded | GUI.Forms raises `auto_validate_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `PerformAutoScale` | method | Excluded | Controls lay out in logical units at the window's scale (`SurfaceRoot::scale`); containers rescale nothing. |
| `ScaleMinMaxSize` | method | Excluded | Controls lay out in logical units at the window's scale (`SurfaceRoot::scale`); containers rescale nothing. |
| `UpdateDefaultButton` | method | Excluded | The window moves the default-button cue itself from `SurfaceRoot::accept_button` and focus; containers have no hook. |

### `UserControl`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `BorderStyle` | property | Deferred | UserControl has no border style; a Panel's `border_style` draws one. |
| `TextChanged` | event | Excluded | A UserControl shows no text of its own. |
| `OnLoad` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `TabControl`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `HotTrack` | property | Excluded | Tabs always show the hot state the GUI.Forms theme draws. |
| `Multiline` | property | Deferred | Tabs do not wrap to more rows; tabs that do not fit scroll. |
| `RightToLeftLayout` | property | Excluded | RightToLeftLayout folds into the control-wide `right_to_left`. |
| `RowCount` | property | Deferred | The tabs sit in one row, which scrolls when they do not fit; multiline tabs are not provided. |
| `ShowToolTips` | property | Excluded | A TabPage's own tooltip text shows over its header; there is no switch. |
| `BackColorChanged` | event | Deferred | Control raises no back color change event; a control type overrides `Control::on_back_color_changed`. |
| `BackgroundImageChanged` | event | Deferred | Control raises no event when its authored surface material changes. |
| `BackgroundImageLayoutChanged` | event | Deferred | Control raises no event when its authored surface material changes. |
| `ForeColorChanged` | event | Deferred | Control raises no fore color change event; a control type overrides `Control::on_fore_color_changed`. |
| `Paint` | event | Excluded | The tabs are painted by role from the GUI.Forms theme; owner drawing goes through `TabControl::draw_item_content`. |
| `RightToLeftLayoutChanged` | event | Excluded | RightToLeftLayout folds into the control-wide `right_to_left`. |
| `TextChanged` | event | Excluded | A TabControl shows no text of its own. |
| `DeselectTab` | method | Deferred | TabControl has no deselect call; write `selected_index` to choose another page. |
| `OnDeselected` | method | Excluded | GUI.Forms raises `deselected` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDeselecting` | method | Excluded | GUI.Forms raises `deselecting` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDrawItem` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRightToLeftLayoutChanged` | method | Excluded | RightToLeftLayout folds into the control-wide right_to_left. |
| `OnSelected` | method | Excluded | GUI.Forms raises `selected` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSelectedIndexChanged` | method | Excluded | GUI.Forms raises `selected_index_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSelecting` | method | Excluded | GUI.Forms raises `selecting` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `RemoveAll` | method | Deferred | Pages are removed one at a time with `remove_page`. |
| `UpdateTabSelection` | method | Excluded | TabControl shows the selected page itself when the selection changes; there is no protected refresh. |

### `TabPage`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Location` | property | Excluded | The TabControl places its pages; their position, size, dock and tab order are not set by the program. |
| `PreferredSize` | property | Excluded | The TabControl places its pages; their position, size, dock and tab order are not set by the program. |
| `UseVisualStyleBackColor` | property | Excluded | The GUI.Forms theme paints the page ground; there are no visual styles to opt into. |
| `DockChanged` | event | Excluded | The TabControl places its pages; their position, size, dock and tab order are not set by the program. |
| `LocationChanged` | event | Excluded | The TabControl places its pages; their position, size, dock and tab order are not set by the program. |
| `TabIndexChanged` | event | Excluded | The TabControl places its pages; their position, size, dock and tab order are not set by the program. |
| `TabStopChanged` | event | Excluded | The TabControl places its pages; their position, size, dock and tab order are not set by the program. |
| `TextChanged` | event | Deferred | TabPage raises no text change event; a write to its `text` updates its tab. |
| `GetTabPageOfComponent` | method | Deferred | No query finds the TabPage that holds a control; walk `Control::parent`. |

### `TableLayoutPanel` (GUI.Forms `TableLayoutPanelCompat`)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `BorderStyle` | property | Deferred | TableLayoutPanelCompat has no border style; `cell_border_style` draws the cell lines. |
| `CellPaint` | event | Deferred | The panel raises no per-cell paint event; `cell_border_style` draws the cell lines. |
| `OnCellPaint` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `SplitContainer`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `BorderStyle` | property | Deferred | SplitContainer has no border style; a Panel's `border_style` draws one. |
| `Controls` | property | Excluded | A SplitContainer holds its two panels only; content goes in `first_panel` and `second_panel`. |
| `BackgroundImageChanged` | event | Deferred | Control raises no event when its authored surface material changes. |
| `BackgroundImageLayoutChanged` | event | Deferred | Control raises no event when its authored surface material changes. |
| `ControlAdded` | event | Deferred | Control raises no event when a child is added; `children_revision` advances instead. |
| `ControlRemoved` | event | Deferred | Control raises no event when a child is removed; `children_revision` advances instead. |
| `PaddingChanged` | event | Deferred | Control raises no padding change event; a control type overrides `Control::on_padding_changed`. |
| `TextChanged` | event | Excluded | A SplitContainer shows no text. |
| `OnSplitterMoved` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSplitterMoving` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `SplitterPanel`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `BorderStyle` | property | Deferred | SplitterPanel has no border style; a Panel's `border_style` draws one. |
| `Location` | property | Excluded | The SplitContainer places its panels; their position, size, dock and tab order are not set by the program. |
| `Size` | property | Excluded | The SplitContainer places its panels; their position, size, dock and tab order are not set by the program. |
| `DockChanged` | event | Excluded | The SplitContainer places its panels; their position, size, dock and tab order are not set by the program. |
| `LocationChanged` | event | Excluded | The SplitContainer places its panels; their position, size, dock and tab order are not set by the program. |
| `TabIndexChanged` | event | Excluded | The SplitContainer places its panels; their position, size, dock and tab order are not set by the program. |
| `TabStopChanged` | event | Excluded | The SplitContainer places its panels; their position, size, dock and tab order are not set by the program. |

### `Splitter`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `BorderStyle` | property | Deferred | Splitter has no border style; its bar is painted by role. |
| `ImeMode` | property | Excluded | IME conversion modes; the host owns the input method. |
| `BackgroundImageChanged` | event | Deferred | Control raises no event when its authored surface material changes. |
| `BackgroundImageLayoutChanged` | event | Deferred | Control raises no event when its authored surface material changes. |
| `Enter` | event | Excluded | The Splitter takes no focus. |
| `FontChanged` | event | Excluded | The Splitter draws no text. |
| `ForeColorChanged` | event | Excluded | The Splitter draws no text; its bar is painted by role. |
| `ImeModeChanged` | event | Excluded | IME conversion modes; the host owns the input method. |
| `Leave` | event | Excluded | The Splitter takes no focus. |
| `TabStopChanged` | event | Excluded | The Splitter takes no focus. |
| `TextChanged` | event | Excluded | The Splitter draws no text. |
| `OnSplitterMoved` | method | Excluded | GUI.Forms raises `splitter_moved` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSplitterMoving` | method | Excluded | GUI.Forms raises `splitter_moving` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `ScrollableControl`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `OnScroll` | method | Excluded | GUI.Forms raises `scroll` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `ScrollBar`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ImeMode` | property | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `ScaleScrollBarForDpiChange` | property | Excluded | The window's scale sizes every control for its display; there is no per-control DPI scaling. |
| `BackColorChanged` | event | Deferred | GUI.Forms raises no back color change event; only an override of `Control::on_back_color_changed` observes the change. |
| `BackgroundImageChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `BackgroundImageLayoutChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `FontChanged` | event | Excluded | `ScrollBar` shows no text and has no font; Windows Forms hides this event too. |
| `ForeColorChanged` | event | Deferred | GUI.Forms raises no fore color change event; only an override of `Control::on_fore_color_changed` observes the change. |
| `ImeModeChanged` | event | Excluded | IME conversion modes belong to the host's input method; GUI.Forms controls have no ImeMode. |
| `Paint` | event | Excluded | GUI.Forms controls raise no Paint event; a control paints in its `Control::on_paint` override, and Windows Forms hides this event here too. |
| `TextChanged` | event | Excluded | `ScrollBar` shows no text; Windows Forms hides this event too. |
| `OnScroll` | method | Excluded | GUI.Forms raises `scroll` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `UpdateScrollInfo` | method | Excluded | It sends scroll information to the native Win32 scroll bar; GUI.Forms scroll bars are drawn controls, not native windows. |

### `MenuStrip`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `CanOverflow` | property | Deferred | `MenuStrip` items do not move to an overflow menu. |
| `GripStyle` | property | Deferred | `MenuStrip` shows no grip and cannot join a `ToolStripPanel`. |
| `ShowItemToolTips` | property | Deferred | `MenuStrip` items have no tooltips. |
| `Stretch` | property | Deferred | `MenuStrip` cannot join a `ToolStripPanel`, where stretching applies. |
| `OnMenuActivate` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnMenuDeactivate` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `ToolStrip`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AllowClickThrough` | property | Deferred | Strips have no setting that lets a click on an inactive window also click an item. |
| `AllowItemReorder` | property | Deferred | Strip items cannot be reordered by dragging. |
| `DefaultDock` | property | Excluded | A designer default for subclasses; set `dock` on the strip. |
| `DefaultDropDownDirection` | property | Deferred | The direction an item's drop-down opens in cannot be chosen. |
| `DefaultGripMargin` | property | Deferred | The grip's margin cannot be set. |
| `DefaultShowItemToolTips` | property | Deferred | Each item shows its `tool_tip_text` when set; there is no strip-wide switch. |
| `GripMargin` | property | Deferred | The grip's margin cannot be set. |
| `ImageList` | property | Excluded | Items name their image by `ImageId` from the window's image registry (`ToolStripItemSpec::image`); a strip holds no image list. |
| `ImageScalingSize` | property | Deferred | Item images draw at 16 logical units, scaled with the text scale; the size cannot be set. |
| `IsDropDown` | property | Excluded | A `ToolStrip` is never a drop-down; menus are `ContextMenu`. |
| `LayoutSettings` | property | Deferred | Strips stack horizontally or vertically; there are no flow or table layout settings. |
| `MaxItemSize` | property | Deferred | No member gives the largest item size the strip allows. |
| `Renderer` | property | Excluded | ToolStripRenderer is replaced by the GUI.Forms theme; there is no renderer object. |
| `RenderMode` | property | Excluded | The GUI.Forms theme draws the strip; there is no render mode or renderer object. |
| `ShowItemToolTips` | property | Deferred | Each item shows its `tool_tip_text` when set; there is no strip-wide switch. |
| `Stretch` | property | Deferred | In a `ToolStripPanel` the last strip of a row takes the rest of the row; no strip setting changes that. |
| `TextDirection` | property | Deferred | Strip item text has no vertical direction. |
| `BeginDrag` | event | Deferred | No event marks the start of a strip drag; `ToolStripContainer::drag_phase` reports it. |
| `ControlAdded` | event | Deferred | No event reports a child added; `Control::children_revision` advances on every change of the children. |
| `ControlRemoved` | event | Deferred | No event reports a child removed; `Control::children_revision` advances on every change of the children. |
| `EndDrag` | event | Deferred | No event marks the end of a strip drag; `ToolStripContainer::strip_moved` follows a drag that moves the strip. |
| `ItemAdded` | event | Excluded | Items change only through `ToolStrip::set_items`, so the caller already knows. |
| `ItemRemoved` | event | Excluded | Items change only through `ToolStrip::set_items`, so the caller already knows. |
| `LayoutCompleted` | event | Deferred | No event follows a layout pass; `Control::on_layout` raises none. |
| `PaintGrip` | event | Excluded | The GUI.Forms theme paints the grip by role; there is no paint hook. |
| `RendererChanged` | event | Excluded | ToolStripRenderer is replaced by the GUI.Forms theme; there is no renderer object. |
| `CreateDefaultItem` | method | Excluded | Items are records (`ToolStripItemSpec`); there is no item factory to override. |
| `CreateLayoutSettings` | method | Deferred | Strips have no layout settings. |
| `GetNextItem` | method | Deferred | No method returns the next item in arrow-key order; `ToolStrip::focused_item_id` reports the current one. |
| `OnBeginDrag` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnEndDrag` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemAdded` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemClicked` | method | Excluded | GUI.Forms raises `item_clicked` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnItemRemoved` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnLayoutCompleted` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnLayoutStyleChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnPaintGrip` | method | Excluded | The grip is painted by role; no renderer hook. |
| `OnRendererChanged` | method | Excluded | ToolStripRenderer is replaced by the theme engine; there is no renderer object. |
| `ResetMinimumSize` | method | Excluded | A designer reset; write `minimum_size`. |
| `RestoreFocus` | method | Deferred | No method gives the focus back to the control that had it before the strip. |
| `SetAutoScrollMargin` | method | Excluded | `ToolStrip` does not scroll; items that do not fit move to the overflow menu. |
| `SetDisplayedItems` | method | Deferred | A derived strip cannot replace the item layout. |
| `SetItemLocation` | method | Deferred | Item positions come from the strip's layout and cannot be set. |
| `SetItemParent` | method | Excluded | Items are records with no parent; move one by editing both strips' items, or with `merge_strips`. |

### `StatusStrip`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `CanOverflow` | property | Excluded | `StatusStrip` items never overflow; spring labels share the free width. |
| `LayoutStyle` | property | Excluded | `StatusStrip` is always horizontal (a vertical `orientation` throws), with spring labels sharing the free width. |
| `ShowItemToolTips` | property | Deferred | Each item shows its `tool_tip_text` when set; there is no strip-wide switch. |
| `Stretch` | property | Deferred | In a `ToolStripPanel` the last strip of a row takes the rest of the row; no strip setting changes that. |
| `OnSpringTableLayoutCore` | method | Excluded | StatusStrip layout internals; not a public extension point here. |

### `ToolStripPanel`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutoScrollMargin` | property | Excluded | A `ToolStripPanel` does not scroll; it grows with its rows. |
| `AutoScrollMinSize` | property | Excluded | A `ToolStripPanel` does not scroll; it grows with its rows. |
| `Locked` | property | Deferred | A panel cannot refuse strips dragged into it or keep its strips from being dragged out. |
| `Renderer` | property | Excluded | ToolStripRenderer is replaced by the GUI.Forms theme; there is no renderer object. |
| `RenderMode` | property | Excluded | The GUI.Forms theme draws the panel; there is no render mode or renderer object. |
| `RowMargin` | property | Deferred | A panel's rows have no margin setting. |
| `RendererChanged` | event | Excluded | ToolStripRenderer is replaced by the GUI.Forms theme; there is no renderer object. |
| `TextChanged` | event | Excluded | A `ToolStripPanel` shows no text. |
| `OnRendererChanged` | method | Excluded | ToolStripRenderer is replaced by the theme engine; there is no renderer object. |
| `PointToRow` | method | Deferred | No method finds the row under a point; during a drag `ToolStripContainer::drag_target` names the target row. |

### `ToolStripContainer`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutoScrollMargin` | property | Excluded | The container does not scroll; its content panel (`ToolStripContainer::content_panel`) does. |
| `AutoScrollMinSize` | property | Excluded | The container does not scroll; its content panel (`ToolStripContainer::content_panel`) does. |
| `BackgroundImage` | property | Excluded | Backgrounds come from the GUI.Forms theme; a control has no background image. |
| `BackgroundImageChanged` | event | Excluded | Backgrounds come from the GUI.Forms theme; a control has no background image. |
| `BackgroundImageLayoutChanged` | event | Excluded | Backgrounds come from the GUI.Forms theme; a control has no background image. |
| `ContextMenuStripChanged` | event | Excluded | There is no menu property to change; `Control::context_menu_requested` asks for a menu each time. |

### `BindingNavigator`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `CountItemFormat` | property | Deferred | The count label always reads `of n`; no format string changes it. |
| `RefreshItems` | event | Deferred | No event reports the navigator's refresh of its items; the commands' enabled state follows the source. |
| `OnRefreshItems` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `RefreshItemsCore` | method | Excluded | `BindingNavigator` is final, so its item refresh is private and has no override point. |

### `FontDialog`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AllowScriptChange` | property | Excluded | `FontRole` faces cover their scripts through fallback faces, so the dialog has no script list. |
| `AllowSimulations` | property | Excluded | The dialog offers only the styles each bundled face has; no GDI style simulation applies. |
| `AllowVectorFonts` | property | Excluded | The dialog offers GUI.Forms' bundled faces only, never host fonts, so there are no font kinds to filter. |
| `AllowVerticalFonts` | property | Excluded | The dialog offers GUI.Forms' bundled faces only, never host fonts, so there are no GDI vertical fonts to filter. |
| `Color` | property | Excluded | Text color belongs to the GUI.Forms theme, not to a `FontSpec`. |
| `FixedPitchOnly` | property | Excluded | The dialog offers bundled faces by `FontRole`, whose monospace face is the fixed-pitch choice, so there is no filter. |
| `FontMustExist` | property | Excluded | The dialog chooses only among bundled faces, so every choice exists. |
| `Options` | property | Excluded | Win32 `ChooseFont` flags; the dialog's settings are typed properties. |
| `ScriptsOnly` | property | Excluded | `FontRole` faces cover their scripts through fallback faces, so the dialog has no script filter. |
| `ShowColor` | property | Excluded | Text color belongs to the GUI.Forms theme, so the dialog offers no color choice. |
| `ShowEffects` | property | Excluded | `FontSpec` has no strikeout or underline, so the dialog offers no effects. |
| `ShowHelp` | property | Deferred | The in-window font dialog has no Help button. |
| `OnApply` | method | Excluded | GUI.Forms raises `apply` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `EventApply` | field | Excluded | A key into the .NET component event list; `FontDialog::apply` is a typed event. |

### `PrintDialog`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `PrintDialog` | constructor | Excluded | GUI.Forms has no printing support. |
| `AllowCurrentPage` | property | Excluded | GUI.Forms has no printing support. |
| `AllowPrintToFile` | property | Excluded | GUI.Forms has no printing support. |
| `AllowSelection` | property | Excluded | GUI.Forms has no printing support. |
| `AllowSomePages` | property | Excluded | GUI.Forms has no printing support. |
| `Document` | property | Excluded | GUI.Forms has no printing support. |
| `PrinterSettings` | property | Excluded | GUI.Forms has no printing support. |
| `PrintToFile` | property | Excluded | GUI.Forms has no printing support. |
| `ShowHelp` | property | Excluded | GUI.Forms has no printing support. |
| `ShowNetwork` | property | Excluded | GUI.Forms has no printing support. |
| `UseEXDialog` | property | Excluded | GUI.Forms has no printing support. |

### `TaskDialog`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Handle` | property | Excluded | GUI.Forms controls are not native windows, so the dialog has no window handle. |

### `ThreadExceptionDialog`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutoSizeChanged` | event | Excluded | The dialog is a `TaskDialog` preset, not a `Form`, and has no auto-size property to change. |

### `FolderBrowserDialog`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AddToRecent` | property | Excluded | An option of the Windows `IFileDialog` only, with no counterpart in the other hosts' dialogs. |
| `AutoUpgradeEnabled` | property | Excluded | An option of the Windows `IFileDialog` only, with no counterpart in the other hosts' dialogs. |
| `ClientGuid` | property | Excluded | An option of the Windows `IFileDialog` only, with no counterpart in the other hosts' dialogs. |
| `Multiselect` | property | Deferred | The host folder dialog request chooses one folder. |
| `OkRequiresInteraction` | property | Excluded | An option of the Windows `IFileDialog` only, with no counterpart in the other hosts' dialogs. |
| `RootFolder` | property | Deferred | The host folder dialog request has no field for a root folder. |
| `SelectedPaths` | property | Deferred | The host folder dialog request chooses one folder, which `selected_path` holds. |
| `ShowHiddenFiles` | property | Deferred | The hosts apply their own rule for hidden files; the dialog request has no field for it. |
| `ShowNewFolderButton` | property | Deferred | The host folder dialog request has no field for hiding the new-folder button; the Windows dialog always offers it. |
| `ShowPinnedPlaces` | property | Excluded | An option of the Windows `IFileDialog` only, with no counterpart in the other hosts' dialogs. |
| `UseDescriptionForTitle` | property | Deferred | The Windows host always shows `description` above the folder tree and the other hosts use it as the title; there is no choice. |
| `HelpRequest` | event | Deferred | Waits for a host help button, which no host dialog has. |

### `ColorDialog`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AllowFullOpen` | property | Deferred | The host color dialog request has no field for refusing the full picker. |
| `AnyColor` | property | Deferred | The host color dialog request has no field for the basic color set. |
| `CustomColors` | property | Deferred | The host color dialog request has no field for custom colors. |
| `FullOpen` | property | Deferred | The host color dialog request has no field for opening the full picker. |
| `Instance` | property | Excluded | A Win32 module handle for dialog templates; the host draws its own dialog. |
| `Options` | property | Excluded | Win32 `ChooseColor` flags; the dialog's settings are typed properties. |
| `ShowHelp` | property | Deferred | Waits for a host help button, which no host dialog has. |
| `SolidColorOnly` | property | Deferred | The host color dialog request has no field for limiting the choice to solid colors. |

### `ToolTip`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutomaticDelay` | property | Deferred | No single value derives the delays; set `initial_delay`, `reshow_delay` and `auto_pop_delay`. |
| `BackColor` | property | Excluded | Tooltip colors come from the GUI.Forms theme, which styles the window's one tooltip presenter. |
| `CreateParams` | property | Excluded | Win32 window creation parameters; the tooltip is drawn in a window overlay, not a native window. |
| `ForeColor` | property | Excluded | Tooltip colors come from the GUI.Forms theme, which styles the window's one tooltip presenter. |
| `IsBalloon` | property | Excluded | A Win32 tooltip window style; the GUI.Forms theme shapes the window's tooltip presenter. |
| `OwnerDraw` | property | Deferred | The window's tooltip presenter draws every tooltip; no handler draws one. |
| `ShowAlways` | property | Not decided | No decision recorded. |
| `StripAmpersands` | property | Deferred | The tooltip shows its text as written; no switch removes ampersands. |
| `Tag` | property | Deferred | `ToolTip` has no `tag` for application metadata. |
| `ToolTipIcon` | property | Deferred | The window's tooltip presenter shows plain text, with no icon. |
| `ToolTipTitle` | property | Deferred | The window's tooltip presenter shows plain text, with no title. |
| `UseAnimation` | property | Deferred | The window's tooltip presenter has no per-`ToolTip` animation switch. |
| `UseFading` | property | Deferred | The window's tooltip presenter has no per-`ToolTip` fade switch. |
| `Draw` | event | Deferred | The window's tooltip presenter draws every tooltip; no handler draws one. |
| `Popup` | event | Deferred | No event comes before a tooltip shows; `visibility_changed` reports it once shown. |
| `CanExtend` | method | Deferred | `ToolTip` has no `can_extend`; `set_tool_tip` refuses a target it cannot take with `std::invalid_argument`. |
| `StopTimer` | method | Excluded | The window's one tooltip presenter owns the timers; no `ToolTip` runs one. |

### `Timer`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Tag` | property | Deferred | `Timer` has no `tag` for application metadata. |
| `OnTick` | method | Excluded | GUI.Forms raises `tick` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `BackgroundWorker`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `OnDoWork` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnProgressChanged` | method | Excluded | GUI.Forms raises `progress_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRunWorkerCompleted` | method | Excluded | GUI.Forms raises `run_worker_completed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `NotifyIcon`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Tag` | property | Deferred | `NotifyIcon` has no `tag` for application metadata. |
| `BalloonTipShown` | event | Deferred | The hosts report a notification's click and close, not its showing. |
| `MouseDown` | event | Deferred | The hosts report clicks, double clicks and the context gesture on a tray icon, not presses, releases or movement. |
| `MouseMove` | event | Deferred | The hosts report clicks, double clicks and the context gesture on a tray icon, not presses, releases or movement. |
| `MouseUp` | event | Deferred | The hosts report clicks, double clicks and the context gesture on a tray icon, not presses, releases or movement. |

### `OpenFileDialog`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ReadOnlyChecked` | property | Deferred | The open dialog has no read-only check box; the host dialog request has no field for one. |
| `SelectReadOnly` | property | Deferred | The host open dialog request has no field for refusing read-only files. |
| `ShowPreview` | property | Excluded | An option of the Windows `IFileDialog` only, with no counterpart in the other hosts' dialogs. |
| `ShowReadOnly` | property | Deferred | The open dialog has no read-only check box; the host dialog request has no field for one. |
| `OpenFile` | method | Excluded | GUI.Forms reads no files for the program; open the chosen path with the program's own file code. |

### `SaveFileDialog`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `CheckWriteAccess` | property | Deferred | The host save dialog request has no field for a write-access test. |
| `ExpandedMode` | property | Excluded | An option of the Windows `IFileDialog` only, with no counterpart in the other hosts' dialogs. |
| `OpenFile` | method | Excluded | GUI.Forms writes no files for the program; create the chosen file with the program's own file code. |

### `ImageList`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ColorDepth` | property | Excluded | Images are full-color rasters with alpha in the window's resources; there is no GDI color depth to choose. |
| `Handle` | property | Excluded | The Win32 image list handle; GUI.Forms images live in the window's resources and are named by `ImageId`. |
| `HandleCreated` | property | Excluded | GUI.Forms creates no Win32 image list handle; images live in the window's resources. |
| `ImageStream` | property | Excluded | Designer serialization of the images; GUI.Forms adds images from PNG data with `ImageList::add_png`. |
| `TransparentColor` | property | Excluded | Transparency comes from each PNG's alpha channel; there is no GDI color key. |
| `RecreateHandle` | event | Excluded | GUI.Forms has no Win32 image list handle to recreate; `ImageList::changed` reports changes to the images. |

### `ErrorProvider`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `OnRightToLeftChanged` | method | Excluded | GUI.Forms raises `right_to_left_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `Binding`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `FormatInfo` | property | Excluded | Binding formats numbers in the invariant culture on every host, so no format provider applies. |
| `OnBindingComplete` | method | Excluded | GUI.Forms raises `binding_complete` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnFormat` | method | Excluded | GUI.Forms raises `format` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnParse` | method | Excluded | GUI.Forms raises `parse` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |

### `BindingSource`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `IsSynchronized` | property | Excluded | The source belongs to its window's UI thread; other threads report changes through a `BindingProviderLink`, never by locking the list. |
| `SupportsAdvancedSorting` | property | Excluded | Every source sorts on several keys, through its provider or its own view index, so there is nothing to ask. |
| `SupportsChangeNotification` | property | Excluded | Every provider reports its changes through its `BindingProviderLink`, so there is nothing to ask. |
| `SupportsFiltering` | property | Excluded | Every source filters, through its provider or its own view index, so there is nothing to ask. |
| `SupportsSearching` | property | Excluded | Every source searches with `find` and `find_stable_id`, so there is nothing to ask. |
| `SupportsSorting` | property | Excluded | Every source sorts, through its provider or its own view index, so there is nothing to ask. |
| `SyncRoot` | property | Excluded | The source belongs to its window's UI thread and offers no lock object. |
| `AddingNew` | event | Excluded | `BindingSource::add` takes the new row's values, so no event supplies an item; `BindingNavigator::adding_new` asks for the navigator's row. |
| `CopyTo` | method | Excluded | The source holds no item objects to copy; rows are read cell by cell with `value` or `field`. |
| `GetEnumerator` | method | Excluded | The source holds no item objects to enumerate; rows are read by position up to `count`. |
| `GetListName` | method | Deferred | Related lists are not provided, so a source publishes no list names. |
| `GetRelatedCurrencyManager` | method | Deferred | Related (master-detail) lists reached through a data member are not provided; each `BindingSource` has one `CurrencyManager`. |
| `OnAddingNew` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnBindingComplete` | method | Excluded | GUI.Forms raises `binding_complete` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCurrentChanged` | method | Excluded | GUI.Forms raises `current_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnCurrentItemChanged` | method | Excluded | GUI.Forms raises `current_item_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDataError` | method | Excluded | GUI.Forms raises `data_error` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDataMemberChanged` | method | Excluded | GUI.Forms raises `data_member_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDataSourceChanged` | method | Excluded | GUI.Forms raises `data_source_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnListChanged` | method | Excluded | GUI.Forms raises `list_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnPositionChanged` | method | Excluded | GUI.Forms raises `position_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `ResetAllowNew` | method | Excluded | A designer reset; write `allow_new` to change the setting. |

### `BindingContext`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `IsReadOnly` | property | Excluded | A .NET collection flag that is always false; the context changes through `add`, `remove` and `clear`. |
| `OnCollectionChanged` | method | Excluded | GUI.Forms raises `collection_changed` without an overridable raiser; subscribe to the event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `UpdateBinding` | method | Excluded | A `Binding` follows its own `BindingSource`'s `CurrencyManager`, so no binding moves between contexts. |

### `TextBoxBase`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `HideSelection` | property | Deferred | The text editing controls have no setting that hides the selection when focus leaves. |
| `Lines` | property | Deferred | The text editing controls give no lines array; the text holds its line endings. |
| `Modified` | property | Deferred | The text editing controls keep no modified flag. |
| `PreferredHeight` | property | Deferred | The text editing controls compute no font-based preferred height; `Control::get_preferred_size` returns the requested size. |
| `ShortcutsEnabled` | property | Deferred | The text editing controls have no switch that turns off their editing shortcuts. |
| `AcceptsTabChanged` | event | Deferred | The text editing controls raise no accepts-tab change event. |
| `BackgroundImageChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `BackgroundImageLayoutChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `BorderStyleChanged` | event | Deferred | GUI.Forms raises no border style change event. |
| `HideSelectionChanged` | event | Deferred | The text editing controls have no hide-selection setting. |
| `ModifiedChanged` | event | Deferred | The text editing controls keep no modified flag. |
| `MultilineChanged` | event | Deferred | `TextBox` raises no multiline change event. |
| `PaddingChanged` | event | Deferred | GUI.Forms raises no padding change event; only an override of `Control::on_padding_changed` observes the change. |
| `Paint` | event | Excluded | GUI.Forms controls raise no Paint event; a control paints in its `Control::on_paint` override, and Windows Forms hides this event here too. |
| `AppendText` | method | Deferred | The text editing controls have no append call; write `text`, or `replace_selection` at the end. |
| `GetCharFromPosition` | method | Deferred | The text editing controls give no public mapping between points and text positions. |
| `GetCharIndexFromPosition` | method | Deferred | The text editing controls give no public mapping between points and text positions. |
| `GetFirstCharIndexFromLine` | method | Deferred | The text editing controls give no public mapping between lines and text offsets. |
| `GetFirstCharIndexOfCurrentLine` | method | Deferred | The text editing controls give no public mapping between lines and text offsets. |
| `GetLineFromCharIndex` | method | Deferred | The text editing controls give no public mapping between lines and text offsets. |
| `GetPositionFromCharIndex` | method | Deferred | The text editing controls give no public mapping between points and text positions. |
| `ScrollToCaret` | method | Deferred | `TextBoxBase::select` shows the caret; there is no separate call that scrolls to it. |

### `ListControl`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AllowSelection` | property | Deferred | `ListSelectionMode` has no mode without selection. |
| `DataManager` | property | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `DataSource` | property | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `DisplayMember` | property | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `FormatInfo` | property | Deferred | `ListControl` has no display formatting; items are plain strings. |
| `FormatString` | property | Deferred | `ListControl` has no display formatting; items are plain strings. |
| `FormattingEnabled` | property | Deferred | `ListControl` has no display formatting; items are plain strings. |
| `SelectedValue` | property | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `ValueMember` | property | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `DataSourceChanged` | event | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `DisplayMemberChanged` | event | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `Format` | event | Deferred | `ListControl` has no display formatting; items are plain strings. |
| `FormatInfoChanged` | event | Deferred | `ListControl` has no display formatting; items are plain strings. |
| `FormatStringChanged` | event | Deferred | `ListControl` has no display formatting; items are plain strings. |
| `FormattingEnabledChanged` | event | Deferred | `ListControl` has no display formatting; items are plain strings. |
| `SelectedValueChanged` | event | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `ValueMemberChanged` | event | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `FilterItemOnProperty` | method | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `GetItemText` | method | Deferred | Items are strings, so an item's text is the item itself; there is no display-member lookup. |
| `OnDataSourceChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDisplayMemberChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnFormat` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnFormatInfoChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnFormatStringChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnFormattingEnabledChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnSelectedValueChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnValueMemberChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `RefreshItem` | method | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `RefreshItems` | method | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `SetItemCore` | method | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |
| `SetItemsCore` | method | Deferred | `ListControl` has no data source; the list controls hold their items as strings. |

### `UpDownBase`

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ChangingText` | property | Excluded | It is a flag of Windows Forms' text update; each `UpDownBase` subclass watches and writes its own editor's text. |
| `InterceptArrowKeys` | property | Deferred | The up-down controls have no setting that stops the arrow keys from stepping. |
| `PreferredHeight` | property | Deferred | The up-down controls compute no font-based preferred height; `Control::get_preferred_size` returns the requested size. |
| `UpDownAlign` | property | Deferred | The up-down controls have no setting for the side of their arrows. |
| `UserEdit` | property | Excluded | It is a flag of Windows Forms' text update; each `UpDownBase` subclass watches and writes its own editor's text. |
| `BackgroundImageChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `BackgroundImageLayoutChanged` | event | Excluded | GUI.Forms controls have no background image; the GUI.Forms theme paints their backgrounds, and Windows Forms hides this event here too. |
| `OnChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnTextBoxKeyDown` | method | Excluded | Relay of UpDownBase's inner text box; editor() is public, subscribe to it. |
| `OnTextBoxKeyPress` | method | Excluded | Relay of UpDownBase's inner text box; editor() is public, subscribe to it. |
| `OnTextBoxLostFocus` | method | Excluded | Relay of UpDownBase's inner text box; editor() is public, subscribe to it. |
| `OnTextBoxResize` | method | Excluded | Relay of UpDownBase's inner text box; editor() is public, subscribe to it. |
| `OnTextBoxTextChanged` | method | Excluded | Relay of UpDownBase's inner text box; editor() is public, subscribe to it. |
| `UpdateEditText` | method | Excluded | Each derived class writes its editor's text itself; `UpDownBase` declares only `up_button` and `down_button`. |
| `ValidateEditText` | method | Excluded | Each derived class checks its editor's text itself; `UpDownBase` declares only `up_button` and `down_button`. |

### `Form` (GUI.Forms `Window`)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ActiveForm` | property | Deferred | No call names the active window; each Window reports its own `active()`. |
| `AutoScale` | property | Excluded | Obsolete in Windows Forms. |
| `AutoScaleBaseSize` | property | Excluded | Controls lay out in logical units at the window's scale (`SurfaceRoot::scale`); nothing is rescaled. |
| `AutoSizeMode` | property | Deferred | A Window does not size itself to its content; `ApplicationWindowHandle::request_client_size` asks for a size. |
| `FormCaptionBackColor` | property | Deferred | Window colors only the system border (`Window::set_system_border_colour`); the native caption keeps the system's colors. |
| `FormCaptionTextColor` | property | Deferred | Window colors only the system border (`Window::set_system_border_colour`); the native caption keeps the system's colors. |
| `FormScreenCaptureMode` | property | Deferred | Window has no protection against screen capture. |
| `HelpButton` | property | Deferred | The title bar offers no help button. |
| `IsMdiChild` | property | Excluded | An MDI child is a document of the window's docking document area, named by its DockPanelId, never a second Window, so no window is an MDI child or has an MDI parent (`Window::mdi_children`). |
| `IsRestrictedWindow` | property | Excluded | .NET partial-trust state; no GUI.Forms window is restricted. |
| `Margin` | property | Excluded | A Window is not placed by a parent's layout, so it has no margin. |
| `MaximizedBounds` | property | Excluded | Window placement belongs to the host. |
| `MdiParent` | property | Excluded | An MDI child is a document of the window's docking document area, named by its DockPanelId, never a second Window, so no window is an MDI child or has an MDI parent (`Window::mdi_children`). |
| `Menu` | property | Excluded | Obsolete in Windows Forms (WFDEV006). |
| `MergedMenu` | property | Excluded | Obsolete in Windows Forms (WFDEV006). |
| `Modal` | property | Deferred | A Window does not report whether `ApplicationWindows::show_modal` opened it. |
| `OwnedForms` | property | Deferred | No call lists the windows a window owns. |
| `RestoreBounds` | property | Deferred | The host does not report a window's restored bounds. |
| `RightToLeftLayout` | property | Excluded | RightToLeftLayout folds into the control-wide `right_to_left`. |
| `ShowIcon` | property | Deferred | Window has no switch that hides its title-bar icon. |
| `ShowWithoutActivation` | property | Deferred | Window has no switch that shows it without activating it. |
| `SizeGripStyle` | property | Deferred | A Window draws no sizing grip; a `StatusStrip` shows one. |
| `TabIndex` | property | Excluded | A Window is not a control in a tab order. |
| `TabStop` | property | Excluded | A Window is not a control in a tab order. |
| `TopLevel` | property | Excluded | A Window is always top-level, and a control never is. |
| `TransparencyKey` | property | Excluded | Color-key transparency is a Win32 layered-window feature; a non-opaque window (`declare_non_opaque`) shows its backdrop instead. |
| `AutoSizeChanged` | event | Deferred | A Window does not size itself to its content. |
| `DpiChanged` | event | Excluded | The window applies a scale change itself; `Control::on_scale_settled` lets a control rebake what it drew. |
| `FormBorderColorChanged` | event | Deferred | Window raises no event when its system border color changes. |
| `FormCaptionBackColorChanged` | event | Deferred | Window does not color the native caption. |
| `FormCaptionTextColorChanged` | event | Deferred | Window does not color the native caption. |
| `FormCornerPreferenceChanged` | event | Deferred | Window raises no event when its corner preference changes. |
| `HelpButtonClicked` | event | Deferred | The title bar offers no help button. |
| `InputLanguageChanged` | event | Excluded | A Win32 keyboard-layout notification; no portable host reports it. |
| `InputLanguageChanging` | event | Excluded | A Win32 keyboard-layout notification; no portable host reports it. |
| `MarginChanged` | event | Excluded | A Window is not placed by a parent's layout, so it has no margin. |
| `MaximizedBoundsChanged` | event | Excluded | Window placement belongs to the host. |
| `MaximumSizeChanged` | event | Deferred | Window has no maximum size and raises no size-limit events. |
| `MenuComplete` | event | Deferred | Window raises no event when a menu closes. |
| `MinimumSizeChanged` | event | Deferred | Window raises no event when `minimum_size` changes. |
| `ResizeBegin` | event | Deferred | Window raises no event at the start of a user resize. |
| `ResizeEnd` | event | Deferred | Window raises no event at the end of a user resize. |
| `RightToLeftLayoutChanged` | event | Excluded | RightToLeftLayout folds into the control-wide `right_to_left`. |
| `TabIndexChanged` | event | Excluded | A Window is not a control in a tab order. |
| `TabStopChanged` | event | Excluded | A Window is not a control in a tab order. |
| `Activate` | method | Deferred | No call activates a window; `ApplicationWindowHandle::bring_to_front` orders it above the run's other windows without activating it. |
| `ApplyAutoScaling` | method | Excluded | Obsolete in Windows Forms. |
| `CenterToParent` | method | Deferred | Centering applies at first show through `Window::start_position`; afterwards a program computes a frame for `request_frame`. |
| `CenterToScreen` | method | Deferred | Centering applies at first show through `Window::start_position`; afterwards a program computes a frame for `request_frame`. |
| `GetAutoScaleSize` | method | Excluded | Obsolete in Windows Forms. |
| `OnActivated` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnClosed` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnClosing` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDeactivate` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnDpiChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnFormBorderColorChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnFormCaptionBackColorChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnFormCaptionTextColorChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnFormClosed` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnFormClosing` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnFormCornerPreferenceChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnGetDpiScaledSize` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnHelpButtonClicked` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnInputLanguageChanged` | method | Excluded | Win32 keyboard-layout notification; no portable host capability. |
| `OnInputLanguageChanging` | method | Excluded | Win32 keyboard-layout notification; no portable host capability. |
| `OnLoad` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnMaximizedBoundsChanged` | method | Excluded | Window placement belongs to the host. |
| `OnMaximumSizeChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnMdiChildActivate` | method | Excluded | The document area raises mdi_child_activate; Window has no overridable raiser. |
| `OnMenuComplete` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnMenuStart` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnMinimumSizeChanged` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnResizeBegin` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnResizeEnd` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `OnRightToLeftLayoutChanged` | method | Excluded | RightToLeftLayout folds into the control-wide right_to_left. |
| `OnShown` | method | Excluded | GUI.Forms has no overridable raiser for this event. The class tables (`gf_abi_classes.h`, `GuiForms.Forms`) let C and C# override only the raisers GUI.Forms declares. |
| `RemoveOwnedForm` | method | Excluded | Ownership is fixed when a window opens (`ApplicationWindow::owner_id`). |
| `ShowDialogAsync` | method | Deferred | `ApplicationWindows::show_modal` runs a nested loop; there is no awaitable form. |
| `Control.Scale` | method | Excluded | Obsolete in Windows Forms. |

### `ColumnHeader` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DisplayIndex` | property | Deferred | Columns show in the order given to `ListView::set_columns` and cannot be reordered by the user. |
| `ImageIndex` | property | Deferred | Column headers show no images. |
| `ImageKey` | property | Deferred | Column headers show no images. |
| `ImageList` | property | Deferred | Column headers show no images. |
| `ListView` | property | Excluded | A `ListViewColumn` is a value record held by its view; it has no link back to the view. |
| `Tag` | property | Excluded | Value records carry no application data; key it by the column's `stable_id`. |
| `AutoResize` | method | Deferred | Columns are not sized to their content or header; set widths with `ListView::set_column_width`. |
| `Clone` | method | Excluded | A `ListViewColumn` is a value record and copies by assignment. |

### `DataGridViewCheckBoxColumn` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `FalseValue` | property | Deferred | Check box cells hold boolean values, empty for indeterminate; other values do not stand for checked or unchecked. |
| `FlatStyle` | property | Excluded | The GUI.Forms theme draws the cells' check boxes; there is no flat style. |
| `IndeterminateValue` | property | Deferred | Check box cells hold boolean values, empty for indeterminate; other values do not stand for checked or unchecked. |
| `TrueValue` | property | Deferred | Check box cells hold boolean values, empty for indeterminate; other values do not stand for checked or unchecked. |

### `DataGridViewComboBoxColumn` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutoComplete` | property | Deferred | A combo box cell chooses from a list of its column's items; there is no typed entry to complete. |
| `DataSource` | property | Deferred | A combo box column's choices are text items (`DataGridViewColumn::items`), not a bound list. |
| `DisplayMember` | property | Deferred | A combo box column's choices are text items (`DataGridViewColumn::items`), not a bound list. |
| `DropDownWidth` | property | Deferred | The choice list takes its own width; a column cannot set it. |
| `FlatStyle` | property | Excluded | The GUI.Forms theme draws the cells' drop-down buttons; there is no flat style. |
| `MaxDropDownItems` | property | Deferred | The choice list's length cannot be limited per column. |
| `Sorted` | property | Deferred | The choices show in the order of `DataGridViewColumn::items`; the grid does not sort them. |
| `ValueMember` | property | Deferred | A combo box column's choices are text items (`DataGridViewColumn::items`), not a bound list. |

### `DataGridViewButtonColumn` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `FlatStyle` | property | Excluded | The GUI.Forms theme draws the cells' button faces; there is no flat style. |

### `DataGridViewImageColumn` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Icon` | property | Excluded | Icons are a GDI-era type; image cells hold `ImageId` values of the grid's window. |
| `Image` | property | Deferred | An image column has no default image; a cell whose value is empty shows nothing. |
| `ValuesAreIcons` | property | Excluded | Icons are a GDI-era type; image cells hold `ImageId` values of the grid's window. |

### `DataGridViewLinkColumn` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ActiveLinkColor` | property | Excluded | Link colors come from the GUI.Forms theme's `link` and `visited_link` families. |
| `LinkBehavior` | property | Deferred | A link cell's link is always underlined. |
| `LinkColor` | property | Excluded | Link colors come from the GUI.Forms theme's `link` and `visited_link` families. |
| `VisitedLinkColor` | property | Excluded | Link colors come from the GUI.Forms theme's `link` and `visited_link` families. |

### `ToolStripDropDown` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AllowItemReorder` | property | Deferred | Menu rows cannot be reordered by dragging. |
| `AllowTransparency` | property | Deferred | A menu has no window opacity setting. |
| `AutoClose` | property | Deferred | A `ContextMenu` always closes on a click away or Escape; that cannot be turned off. |
| `CanOverflow` | property | Excluded | A menu has no overflow menu of its own. |
| `ContextMenuStrip` | property | Deferred | A menu shows no context menu of its own. |
| `DropShadowEnabled` | property | Excluded | The GUI.Forms theme draws the menu's shadow. |
| `GripDisplayStyle` | property | Excluded | A menu has no grip. |
| `GripMargin` | property | Excluded | A menu has no grip. |
| `GripRectangle` | property | Excluded | A menu has no grip. |
| `GripStyle` | property | Excluded | A menu has no grip. |
| `IsAutoGenerated` | property | Excluded | Strips make their drop-down and overflow menus from item records; the application never holds those menus. |
| `Opacity` | property | Deferred | A menu has no window opacity setting. |
| `OverflowButton` | property | Excluded | A menu has no overflow button. |
| `OwnerItem` | property | Deferred | A `ContextMenu` does not record an item that opened it; a strip names the item in `drop_down_item_invoked`. |
| `Region` | property | Excluded | A GDI+ region; the GUI.Forms theme gives the menu its shape. |
| `Stretch` | property | Excluded | A menu never joins a `ToolStripPanel`, where stretching applies. |
| `TabIndex` | property | Excluded | A menu is not in the window's tab order. |
| `TopLevel` | property | Excluded | A menu opens as a Popup window, or as an overlay where none can open; the host's capabilities decide. |
| `TopMost` | property | Excluded | A menu opens as a Popup window owned by its window, or as an overlay inside it. |
| `BackgroundImageChanged` | event | Excluded | The GUI.Forms theme paints the menu; it has no background image. |
| `BackgroundImageLayoutChanged` | event | Excluded | The GUI.Forms theme paints the menu; it has no background image. |
| `BindingContextChanged` | event | Excluded | A menu holds no data bindings; its rows follow their `Command` objects. |
| `ChangeUICues` | event | Excluded | A Win32 UI-state message; GUI.Forms shows keyboard cues from the window's own state. |
| `Closing` | event | Deferred | No cancelable event precedes closing; `open_changed` follows it. |
| `ContextMenuStripChanged` | event | Deferred | A menu shows no context menu of its own. |
| `DockChanged` | event | Excluded | A menu is never docked. |
| `Enter` | event | Deferred | `ContextMenu` raises no focus events; `open_changed` reports opening and closing. |
| `FontChanged` | event | Excluded | The GUI.Forms theme sets the menu's font. |
| `ForeColorChanged` | event | Excluded | The GUI.Forms theme sets the menu's colors. |
| `GiveFeedback` | event | Deferred | No host starts an outbound drag. |
| `HelpRequested` | event | Deferred | `ContextMenu` raises no help request. |
| `ImeModeChanged` | event | Excluded | IME conversion modes are left to the host's input method. |
| `KeyDown` | event | Deferred | `ContextMenu` raises no key events; it handles its own keys. |
| `KeyPress` | event | Deferred | `ContextMenu` raises no key events; it handles its own keys. |
| `KeyUp` | event | Deferred | `ContextMenu` raises no key events; it handles its own keys. |
| `Leave` | event | Deferred | `ContextMenu` raises no focus events; `open_changed` reports opening and closing. |
| `Opening` | event | Deferred | No cancelable event precedes opening; set the items before calling `show`. |
| `RegionChanged` | event | Excluded | A GDI+ region; the GUI.Forms theme gives the menu its shape. |
| `Scroll` | event | Deferred | `ContextMenu` raises no scroll event. |
| `StyleChanged` | event | Excluded | A Win32 window-style change; menus have no native window styles. |
| `TabIndexChanged` | event | Excluded | A menu is not in the window's tab order. |
| `TabStopChanged` | event | Excluded | A menu is not in the window's tab order. |
| `TextChanged` | event | Excluded | A menu shows no text of its own; its rows carry the text. |
| `Validated` | event | Excluded | A menu takes no part in validation. |
| `Validating` | event | Excluded | A menu takes no part in validation. |
| `OnClosed` | method | Excluded | `ContextMenu` is final; subscribe to `open_changed` instead. |
| `OnClosing` | method | Excluded | `ContextMenu` is final and raises no closing event. |
| `OnOpened` | method | Excluded | `ContextMenu` is final; subscribe to `open_changed` instead. |
| `OnOpening` | method | Excluded | `ContextMenu` is final and raises no opening event. |

### `ToolStripDropDownMenu` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `LayoutStyle` | property | Deferred | A `ContextMenu` stacks its rows vertically; there is no other layout. |
| `ShowCheckMargin` | property | Excluded | The menu's gutter always holds icons and check marks; the GUI.Forms theme paints it. |
| `ShowImageMargin` | property | Excluded | The menu's gutter always holds icons and check marks; the GUI.Forms theme paints it. |

### `ToolStripContentPanel` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Location` | property | Excluded | The container places its content panel (`ToolStripContainer::arrange`). |
| `Renderer` | property | Excluded | ToolStripRenderer is replaced by the GUI.Forms theme; there is no renderer object. |
| `RenderMode` | property | Excluded | The GUI.Forms theme draws the panel; there is no render mode or renderer object. |
| `Load` | event | Deferred | The content panel raises no load event. |
| `RendererChanged` | event | Excluded | ToolStripRenderer is replaced by the GUI.Forms theme; there is no renderer object. |
| `OnLoad` | method | Deferred | The content panel raises no load event. |
| `OnRendererChanged` | method | Excluded | ToolStripRenderer is replaced by the GUI.Forms theme; there is no renderer object. |

### `ToolStripPanelRow` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Bounds` | property | Deferred | No member gives a row's bounds; its strips' bounds span it. |
| `DefaultMargin` | property | Deferred | A panel row has no margin or padding setting. |
| `DefaultPadding` | property | Deferred | A panel row has no margin or padding setting. |
| `DisplayRectangle` | property | Deferred | No member gives a row's bounds; its strips' bounds span it. |
| `LayoutEngine` | property | Deferred | The panel lays out its rows itself; a row's layout cannot be replaced. |
| `Margin` | property | Deferred | A panel row has no margin or padding setting. |
| `Padding` | property | Deferred | A panel row has no margin or padding setting. |
| `ToolStripPanel` | property | Excluded | Rows are read from their panel's `ToolStripPanel::rows`, so the panel is known. |
| `CanMove` | method | Deferred | No method asks whether a strip can move within a row. |
| `OnBoundsChanged` | method | Excluded | Rows are lists of strips, not objects; there is no row raiser to override. |
| `OnControlAdded` | method | Excluded | Rows are lists of strips, not objects; there is no row raiser to override. |
| `OnControlRemoved` | method | Excluded | Rows are lists of strips, not objects; there is no row raiser to override. |
| `OnLayout` | method | Excluded | Rows are lists of strips, not objects; there is no row raiser to override. |
| `OnOrientationChanged` | method | Excluded | Rows are lists of strips, not objects; there is no row raiser to override. |

### `ToolStripItem` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AccessibleDefaultActionDescription` | property | Deferred | An item's semantic node carries no default action description. |
| `AccessibleRole` | property | Deferred | An item's semantic role follows its `ToolStripItemKind` and cannot be overridden. |
| `AutoToolTip` | property | Deferred | Item tooltips come only from `tool_tip_text`; the item's text is never shown as its tooltip. |
| `BackgroundImage` | property | Excluded | The GUI.Forms theme paints item faces; an item has no background image. |
| `BackgroundImageLayout` | property | Excluded | The GUI.Forms theme paints item faces; an item has no background image. |
| `CanSelect` | property | Deferred | No member reports whether an item can take the keyboard. |
| `CommandParameter` | property | Deferred | A `Command` takes no parameter; `execute` passes only a source ID. |
| `DefaultAutoToolTip` | property | Excluded | A default for item subclasses; items are records whose defaults are their field initializers. |
| `DefaultDisplayStyle` | property | Excluded | A default for item subclasses; items are records whose defaults are their field initializers. |
| `DefaultMargin` | property | Excluded | A default for item subclasses; items are records whose defaults are their field initializers. |
| `DefaultPadding` | property | Excluded | A default for item subclasses; items are records whose defaults are their field initializers. |
| `DefaultSize` | property | Excluded | A default for item subclasses; items are records whose defaults are their field initializers. |
| `DismissWhenClicked` | property | Excluded | A hook for item subclasses; items are records (`ToolStripItemSpec`), not classes. |
| `DoubleClickEnabled` | property | Deferred | Strip items raise no double click. |
| `ImageAlign` | property | Deferred | The strip's layout places an item's image; its alignment cannot be set. |
| `ImageScaling` | property | Deferred | Item images draw at 16 logical units, scaled with the text scale; the size cannot be set. |
| `ImageTransparentColor` | property | Excluded | A GDI color key; images are PNG with their own alpha. |
| `IsDisposed` | property | Excluded | Items are records with no lifetime of their own. |
| `IsOnDropDown` | property | Excluded | Drop-down rows are `MenuItemSpec` records and strip items `ToolStripItemSpec`, so the record type tells where an item sits. |
| `Owner` | property | Excluded | An item record holds no back link; it belongs to the strip whose `set_items` took it. |
| `OwnerItem` | property | Excluded | An item record holds no back link; it belongs to the strip whose `set_items` took it. |
| `Renderer` | property | Excluded | ToolStripRenderer is replaced by the GUI.Forms theme; there is no renderer object. |
| `RightToLeftAutoMirrorImage` | property | Deferred | An item's image cannot be set to mirror in right-to-left layout. |
| `ShowKeyboardCues` | property | Deferred | No item member reports whether keyboard cues show. |
| `Tag` | property | Deferred | Item records carry no application value; key application data by `stable_id`. |
| `TextAlign` | property | Deferred | The strip's layout places an item's text; its alignment cannot be set. |
| `TextDirection` | property | Deferred | Strip item text has no vertical direction. |
| `TextImageRelation` | property | Deferred | An item's image always precedes its text; their relation cannot be set. |
| `AvailableChanged` | event | Excluded | Item records change only through `ToolStrip::set_items`, so the caller already knows. |
| `BackColorChanged` | event | Excluded | Item colors come from the GUI.Forms theme. |
| `CommandChanged` | event | Excluded | Item records change only through `ToolStrip::set_items`, so the caller already knows. |
| `CommandParameterChanged` | event | Deferred | A `Command` takes no parameter. |
| `DisplayStyleChanged` | event | Excluded | Item records change only through `ToolStrip::set_items`, so the caller already knows. |
| `DragDrop` | event | Deferred | Strip items are not drop targets. |
| `DragEnter` | event | Deferred | Strip items are not drop targets. |
| `DragLeave` | event | Deferred | Strip items are not drop targets. |
| `DragOver` | event | Deferred | Strip items are not drop targets. |
| `ForeColorChanged` | event | Excluded | Item colors come from the GUI.Forms theme. |
| `GiveFeedback` | event | Deferred | No host starts an outbound drag. |
| `LocationChanged` | event | Deferred | No event reports an item moving; read positions from `ToolStrip::realized_items`. |
| `OwnerChanged` | event | Excluded | An item record holds no back link; it belongs to the strip whose `set_items` took it. |
| `Paint` | event | Excluded | The GUI.Forms theme paints items by role; there is no paint hook. |
| `QueryAccessibilityHelp` | event | Deferred | Item semantic nodes answer no accessibility help query. |
| `QueryContinueDrag` | event | Deferred | No host starts an outbound drag. |
| `CreateAccessibilityInstance` | method | Excluded | Items are records, not classes; the strip publishes each item's semantic node (`ToolStrip::semantic_virtual_children`). |
| `DoDragDrop` | method | Deferred | No host starts an outbound drag. |
| `GetCurrentParent` | method | Excluded | An item record holds no back link; it belongs to the strip whose `set_items` took it. |
| `IsInputChar` | method | Excluded | Items are records, not classes; the strip takes the keys. |
| `IsInputKey` | method | Excluded | Items are records, not classes; the strip takes the keys. |
| `OnAvailableChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnBoundsChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnCommandCanExecuteChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnCommandChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnCommandParameterChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnDisplayStyleChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnGiveFeedback` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnLocationChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnOwnerChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnOwnerFontChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnParentBackColorChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnParentChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnParentEnabledChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnParentForeColorChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnParentRightToLeftChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnQueryContinueDrag` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnRequestCommandExecute` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnSelectedChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `ProcessCmdKey` | method | Excluded | Items are records, not classes; the strip takes the keys. |
| `ProcessDialogKey` | method | Excluded | Items are records, not classes; the strip takes the keys. |
| `ResetBackColor` | method | Excluded | A designer reset; items are records rebuilt with `ToolStrip::set_items`. |
| `ResetDisplayStyle` | method | Excluded | A designer reset; items are records rebuilt with `ToolStrip::set_items`. |
| `ResetFont` | method | Excluded | A designer reset; items are records rebuilt with `ToolStrip::set_items`. |
| `ResetForeColor` | method | Excluded | A designer reset; items are records rebuilt with `ToolStrip::set_items`. |
| `ResetImage` | method | Excluded | A designer reset; items are records rebuilt with `ToolStrip::set_items`. |
| `ResetMargin` | method | Excluded | A designer reset; items are records rebuilt with `ToolStrip::set_items`. |
| `ResetPadding` | method | Excluded | A designer reset; items are records rebuilt with `ToolStrip::set_items`. |
| `ResetRightToLeft` | method | Excluded | A designer reset; items are records rebuilt with `ToolStrip::set_items`. |
| `ResetTextDirection` | method | Excluded | A designer reset; items are records rebuilt with `ToolStrip::set_items`. |
| `Select` | method | Deferred | No method moves the keyboard to an item; `ToolStrip::focused_item_id` reports where it is. |
| `SetBounds` | method | Excluded | Items are records laid out by their strip; an item has no bounds of its own to set. |
| `SetVisibleCore` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; write `visible` and call `ToolStrip::set_items`. |

### `ToolStripDropDownItem` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DropDownDirection` | property | Deferred | The direction an item's drop-down opens in cannot be chosen. |
| `DropDownLocation` | property | Deferred | No member gives where an item's drop-down opens. |
| `DropDownClosed` | event | Deferred | `ToolStrip` raises no event when an item's menu closes; `drop_down_open` reports the state. |
| `DropDownOpened` | event | Deferred | `ToolStrip` raises no event when an item's menu opens; `drop_down_open` reports the state. |
| `DropDownOpening` | event | Deferred | No event precedes an item's menu opening. |
| `CreateDefaultDropDown` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no drop-down factory to override. |
| `OnDropDownClosed` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnDropDownHide` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnDropDownItemClicked` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnDropDownOpened` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnDropDownShow` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |

### `ToolStripButton` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutoToolTip` | property | Deferred | Item tooltips come only from `tool_tip_text`; the item's text is never shown as its tooltip. |
| `OnCheckedChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |
| `OnCheckStateChanged` | method | Excluded | Items are records (`ToolStripItemSpec`), not classes; there is no item raiser to override. |

### `ToolStripLabel` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ActiveLinkColor` | property | Excluded | Item colors come from the GUI.Forms theme. |
| `IsLink` | property | Deferred | A strip label is plain text; it cannot show as a link. |
| `LinkBehavior` | property | Deferred | A strip label is plain text; it cannot show as a link. |
| `LinkColor` | property | Excluded | Item colors come from the GUI.Forms theme. |
| `LinkVisited` | property | Deferred | A strip label is plain text; it cannot show as a link. |
| `VisitedLinkColor` | property | Excluded | Item colors come from the GUI.Forms theme. |

### `ToolStripSeparator` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutoToolTip` | property | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |
| `DisplayStyle` | property | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |
| `DoubleClickEnabled` | property | Excluded | A separator takes no clicks. |
| `ImageAlign` | property | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |
| `ImageIndex` | property | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |
| `ImageKey` | property | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |
| `ImageScaling` | property | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |
| `ImageTransparentColor` | property | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |
| `RightToLeftAutoMirrorImage` | property | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |
| `TextAlign` | property | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |
| `TextImageRelation` | property | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |
| `ToolTipText` | property | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |
| `DisplayStyleChanged` | event | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |
| `EnabledChanged` | event | Excluded | A separator takes no input, so it has no enabled state to change. |
| `TextChanged` | event | Excluded | A separator draws only a rule; it shows no text, image or tooltip. |

### `ToolStripDropDownButton` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AutoToolTip` | property | Deferred | Item tooltips come only from `tool_tip_text`; the item's text is never shown as its tooltip. |
| `ShowDropDownArrow` | property | Deferred | A drop-down button item always shows its arrow. |

### `ToolStripControlHost` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ToolStripControlHost` | constructor | Deferred | A strip hosts only a combo box, text box or progress bar; an arbitrary control cannot be hosted. |
| `ControlAlign` | property | Deferred | The strip places a hosted control at its item's bounds; its alignment cannot be set. |
| `DisplayStyle` | property | Excluded | A hosted item shows its control, not an item image or text. |
| `DoubleClickEnabled` | property | Excluded | A hosted item shows its control, which takes its own clicks. |
| `ImageAlign` | property | Excluded | A hosted item shows its control, not an item image or text. |
| `ImageScaling` | property | Excluded | A hosted item shows its control, not an item image or text. |
| `ImageTransparentColor` | property | Excluded | A hosted item shows its control, not an item image or text. |
| `RightToLeftAutoMirrorImage` | property | Excluded | A hosted item shows its control, not an item image or text. |
| `TextAlign` | property | Excluded | A hosted item shows its control, not an item image or text. |
| `TextImageRelation` | property | Excluded | A hosted item shows its control, not an item image or text. |
| `DisplayStyleChanged` | event | Excluded | A hosted item shows its control, not an item image or text. |
| `OnEnter` | method | Excluded | Items are records, not classes; subscribe to the hosted control's events instead. |
| `OnGotFocus` | method | Excluded | Items are records, not classes; subscribe to the hosted control's events instead. |
| `OnHostedControlResize` | method | Excluded | Items are records, not classes; the strip sizes and places the hosted control itself. |
| `OnKeyDown` | method | Excluded | Items are records, not classes; subscribe to the hosted control's events instead. |
| `OnKeyPress` | method | Excluded | Items are records, not classes; subscribe to the hosted control's events instead. |
| `OnKeyUp` | method | Excluded | Items are records, not classes; subscribe to the hosted control's events instead. |
| `OnLeave` | method | Excluded | Items are records, not classes; subscribe to the hosted control's events instead. |
| `OnLostFocus` | method | Excluded | Items are records, not classes; subscribe to the hosted control's events instead. |
| `OnSubscribeControlEvents` | method | Excluded | Items are records, not classes; subscribe to the hosted control's events instead. |
| `OnUnsubscribeControlEvents` | method | Excluded | Items are records, not classes; subscribe to the hosted control's events instead. |
| `OnValidated` | method | Excluded | Items are records, not classes; subscribe to the hosted control's events instead. |
| `OnValidating` | method | Excluded | Items are records, not classes; subscribe to the hosted control's events instead. |

### `ToolStripComboBox` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `FlatStyle` | property | Excluded | The GUI.Forms theme draws the field; there is no flat style. |
| `IntegralHeight` | property | Deferred | The open list's height is set in rows (`ComboBox::maximum_drop_down_items`); there is no integral-height switch. |
| `Sorted` | property | Deferred | `ComboBox` does not sort its items; sort them before writing `items`. |
| `BeginUpdate` | method | Excluded | Invalidation never paints; edits made in one turn reach the screen together on the next frame. |
| `EndUpdate` | method | Excluded | Invalidation never paints; edits made in one turn reach the screen together on the next frame. |
| `FindString` | method | Deferred | `ComboBox` has no prefix search; search `items` directly. |
| `FindStringExact` | method | Deferred | `ComboBox` has no exact-match search; search `items` directly. |
| `GetItemHeight` | method | Deferred | No member gives the open list's row height. |
| `OnDropDown` | method | Excluded | Items are records, not classes; subscribe to the hosted `ComboBox`'s events instead. |
| `OnDropDownClosed` | method | Excluded | Items are records, not classes; subscribe to the hosted `ComboBox`'s events instead. |
| `OnDropDownStyleChanged` | method | Excluded | Items are records, not classes; subscribe to the hosted `ComboBox`'s events instead. |
| `OnSelectedIndexChanged` | method | Excluded | Items are records, not classes; subscribe to the hosted `ComboBox`'s events instead. |
| `OnSelectionChangeCommitted` | method | Excluded | Items are records, not classes; subscribe to the hosted `ComboBox`'s events instead. |
| `OnTextUpdate` | method | Excluded | Items are records, not classes; subscribe to the hosted `ComboBox`'s events instead. |

### `ToolStripTextBox` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `CharacterCasing` | property | Deferred | `TextBox` has no casing option; an edit filter (`TextBox::set_edit_filter`) can change typed text. |
| `HideSelection` | property | Deferred | Whether the selection shows without focus cannot be set. |
| `Modified` | property | Deferred | `TextBox` keeps no modified flag. |
| `ShortcutsEnabled` | property | Deferred | The editing shortcuts of a `TextBox` cannot be turned off. |
| `HideSelectionChanged` | event | Deferred | Whether the selection shows without focus cannot be set. |
| `ModifiedChanged` | event | Deferred | `TextBox` keeps no modified flag. |
| `AppendText` | method | Deferred | No append method; write the whole `text`, or select the end and call `TextBox::replace_selection`. |
| `GetCharFromPosition` | method | Deferred | No public method maps a point to a text offset. |
| `GetCharIndexFromPosition` | method | Deferred | No public method maps a point to a text offset. |
| `GetFirstCharIndexFromLine` | method | Deferred | No public method maps between lines and text offsets. |
| `GetFirstCharIndexOfCurrentLine` | method | Deferred | No public method maps between lines and text offsets. |
| `GetLineFromCharIndex` | method | Deferred | No public method maps between lines and text offsets. |
| `GetPositionFromCharIndex` | method | Deferred | No public method maps a text offset to a point. |
| `OnAcceptsTabChanged` | method | Excluded | Items are records, not classes; subscribe to the hosted `TextBox`'s events or property changes instead. |
| `OnBorderStyleChanged` | method | Excluded | Items are records, not classes; subscribe to the hosted `TextBox`'s events or property changes instead. |
| `OnHideSelectionChanged` | method | Excluded | Items are records, not classes; subscribe to the hosted `TextBox`'s events or property changes instead. |
| `OnModifiedChanged` | method | Excluded | Items are records, not classes; subscribe to the hosted `TextBox`'s events or property changes instead. |
| `OnMultilineChanged` | method | Excluded | Items are records, not classes; subscribe to the hosted `TextBox`'s events or property changes instead. |
| `OnReadOnlyChanged` | method | Excluded | Items are records, not classes; subscribe to the hosted `TextBox`'s events or property changes instead. |
| `ScrollToCaret` | method | Deferred | No public method scrolls the caret into view. |

### `ToolStripProgressBar` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Step` | property | Deferred | There is no stored step; pass the amount to `RangeControl::increment`. |
| `LocationChanged` | event | Deferred | No event reports an item moving; read positions from `ToolStrip::realized_items`. |
| `OwnerChanged` | event | Excluded | An item record holds no back link; it belongs to the strip whose `set_items` took it. |
| `TextChanged` | event | Excluded | An item's text changes only through `ToolStrip::set_item_text` or `set_items`, so the caller already knows. |
| `OnRightToLeftLayoutChanged` | method | Excluded | RightToLeftLayout folds into the control-wide right-to-left setting; there is no separate raiser. |

### `ToolStripStatusLabel` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `BorderSides` | property | Excluded | Item borders come from the GUI.Forms theme; a label has no border setting. |
| `BorderStyle` | property | Excluded | Item borders come from the GUI.Forms theme; a label has no border setting. |
| `LiveSetting` | property | Deferred | A status label is not published as a live region. |

### `ToolStripMenuItem` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `CheckOnClick` | property | Deferred | A check item does not toggle itself; update `checked`, or the command's state, from `item_invoked`. |
| `IsMdiWindowListEntry` | property | Excluded | Window-list rows (`MenuStripItemSpec::window_list`) are made as the menu opens and never reach the application as items. |
| `Overflow` | property | Deferred | `MenuStrip` items do not move to an overflow menu. |
| `ShowShortcutKeys` | property | Deferred | A menu row shows its command's shortcut text whenever the command has one. |
| `OnCheckedChanged` | method | Excluded | Menu items are records (`MenuItemSpec`), not classes; there is no item raiser to override. |
| `OnCheckStateChanged` | method | Excluded | Menu items are records (`MenuItemSpec`), not classes; there is no item raiser to override. |

### `ToolStripOverflow` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ToolStripOverflow` | constructor | Excluded | The strip makes its own overflow menu; `ToolStrip::show_overflow` opens it. |

### `CommonDialog` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Tag` | property | Deferred | The dialog components have no `tag` for application metadata. |
| `HelpRequest` | event | Deferred | Waits for a host help button, which no host dialog has. |
| `HookProc` | method | Excluded | A Win32 dialog hook. |
| `OnHelpRequest` | method | Deferred | Waits for a host help button, which no host dialog has. |
| `OwnerWndProc` | method | Excluded | A Win32 dialog hook. |
| `RunDialog` | method | Excluded | A Win32 dialog hook. |

### `FileDialog` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AddToRecent` | property | Excluded | An IFileDialog-only option. |
| `AutoUpgradeEnabled` | property | Excluded | An IFileDialog-only option. |
| `CheckFileExists` | property | Not decided | No decision recorded. |
| `CheckPathExists` | property | Not decided | No decision recorded. |
| `ClientGuid` | property | Excluded | An IFileDialog-only option. |
| `CustomPlaces` | property | Excluded | An IFileDialog-only option. |
| `DereferenceLinks` | property | Not decided | No decision recorded. |
| `OkRequiresInteraction` | property | Excluded | An IFileDialog-only option. |
| `RestoreDirectory` | property | Excluded | No dialog changes the working directory. |
| `ShowHelp` | property | Deferred | Waits for a host help button, which no host dialog has. |
| `ShowHiddenFiles` | property | Not decided | No decision recorded. |
| `ShowPinnedPlaces` | property | Excluded | An IFileDialog-only option. |
| `SupportMultiDottedExtensions` | property | Excluded | Filters always take multi-dotted extensions (`*.tar.gz` filters as `tar.gz`), so there is no switch. |
| `ValidateNames` | property | Not decided | No decision recorded. |

### `ListViewItem` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `BackColor` | property | Excluded | Item colors come from the GUI.Forms theme. |
| `Font` | property | Excluded | Item text uses the view's `font` and the GUI.Forms theme; items have no font of their own. |
| `ForeColor` | property | Excluded | Item colors come from the GUI.Forms theme. |
| `IndentCount` | property | Deferred | Items are not indented in the details view. |
| `ListView` | property | Excluded | A `ListViewItem` is a value record held by its view; it has no link back to the view. |
| `Position` | property | Deferred | The icon views always arrange their items; items have no free positions. |
| `StateImageIndex` | property | Deferred | Items show no state images; check boxes are drawn by the GUI.Forms theme. |
| `Tag` | property | Excluded | Value records carry no application data; key it by the item's `stable_id`. |
| `ToolTipText` | property | Excluded | Data items have no tooltips; the view shows an item's cut-off text in place while the pointer is over it. |
| `UseItemStyleForSubItems` | property | Excluded | Items and sub-items have no styles of their own; the GUI.Forms theme draws them. |
| `Clone` | method | Excluded | A `ListViewItem` is a value record and copies by assignment. |
| `Deserialize` | method | Excluded | .NET binary serialization; GUI.Forms items are plain value records. |
| `FindNearestItem` | method | Deferred | The view does not search for the nearest item in a direction. |
| `GetSubItemAt` | method | Deferred | The view reports the item under a point (`ListView::item_index_at`), not its sub-item. |
| `Serialize` | method | Excluded | .NET binary serialization; GUI.Forms items are plain value records. |

### `ListViewGroup` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `CollapsedState` | property | Deferred | Groups do not collapse. |
| `Footer` | property | Deferred | Groups have a header only, no footer. |
| `FooterAlignment` | property | Deferred | Groups have a header only, no footer. |
| `ListView` | property | Excluded | A `ListViewGroup` is a value record held by its view; it has no link back to the view. |
| `Subtitle` | property | Deferred | Group headers show one line of text, without a subtitle. |
| `Tag` | property | Excluded | Value records carry no application data; key it by the group's `stable_id`. |
| `TaskLink` | property | Deferred | Group headers have no task links. |
| `TitleImageIndex` | property | Deferred | Group headers show text only, without images. |
| `TitleImageKey` | property | Deferred | Group headers show text only, without images. |

### `TreeNode` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `BackColor` | property | Excluded | Item colors come from the GUI.Forms theme. |
| `Checked` | property | Deferred | Tree items have no check boxes. |
| `ContextMenuStrip` | property | Deferred | Items carry no menu, and the view's `Control::context_menu_requested` does not name the item under the pointer. |
| `ForeColor` | property | Excluded | Item colors come from the GUI.Forms theme. |
| `FullPath` | property | Deferred | Items have no full path; they are identified by stable ID. |
| `Handle` | property | Excluded | The native Win32 tree item handle; GUI.Forms identifies items by stable ID. |
| `IsEditing` | property | Deferred | Tree items cannot be edited in place. |
| `NodeFont` | property | Excluded | Item text uses the view's `font` and the GUI.Forms theme; items have no font of their own. |
| `StateImageIndex` | property | Deferred | Tree items show no state images. |
| `StateImageKey` | property | Deferred | Tree items show no state images. |
| `Tag` | property | Excluded | Value records carry no application data; key it by the item's `stable_id`. |
| `ToolTipText` | property | Excluded | Data items have no tooltips; the tree shows an item's cut-off text in place while the pointer is over it. |
| `TreeView` | property | Excluded | A `TreeViewItem` is a value record held by its view; it has no link back to the view. |
| `BeginEdit` | method | Deferred | Tree items cannot be edited in place. |
| `Clone` | method | Excluded | A `TreeViewItem` is a value record and copies by assignment. |
| `Deserialize` | method | Excluded | .NET binary serialization; GUI.Forms items are plain value records. |
| `EndEdit` | method | Deferred | Tree items cannot be edited in place. |
| `ExpandAll` | method | Deferred | `TreeView::expand_all` expands the whole tree; there is no call for one item's subtree. |
| `FromHandle` | method | Excluded | Looks an item up by its native Win32 handle; GUI.Forms identifies items by stable ID. |
| `Serialize` | method | Excluded | .NET binary serialization; GUI.Forms items are plain value records. |

### `DataGridViewBand` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ContextMenuStrip` | property | Excluded | GUI.Forms shows context menus from `Control::context_menu_requested`; `DataGridView::hit_test_at` finds the row or column under the request. |
| `DefaultHeaderCellType` | property | Excluded | Headers are painted parts of the grid, not cell objects, so there is no header cell type to choose. |
| `HasDefaultCellStyle` | property | Excluded | Cell styles are values whose properties are all optional, so an unset style is an empty `DataGridViewCellStyle`. |
| `Tag` | property | Excluded | Rows and columns are records keyed by row ID and column name, which index the program's own data; they carry no tag. |
| `Clone` | method | Excluded | Columns and rows are values (`DataGridViewColumn`, `DataGridViewRow`) that copy by assignment. |
| `Dispose` | method | Excluded | Columns and rows are values that hold no resources to release. |

### `DataGridViewRow` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `AccessibilityObject` | property | Excluded | The grid publishes each row as a `row` node of the GUI.Forms semantic tree (`DataGridView::semantic_virtual_children`); there are no accessible objects. |
| `DividerHeight` | property | Deferred | Rows draw the theme's divider between them; a row has no divider height of its own. |
| `AdjustRowHeaderBorderStyle` | method | Deferred | Per-side (Custom) border styles are not provided; lines follow `DataGridView::cell_border_style` and the header border styles. |
| `CreateAccessibilityInstance` | method | Excluded | The grid publishes each row as a `row` node of the GUI.Forms semantic tree (`DataGridView::semantic_virtual_children`); there are no accessible objects. |
| `CreateCellsInstance` | method | Excluded | A row's cells are a vector of values (`DataGridViewRow::cells`), so there is no cell collection object to create. |
| `DrawFocus` | method | Excluded | The GUI.Forms theme draws the focus cue; `DataGridViewRowPrePaintEvent::parts` can leave it out. |
| `GetContextMenuStrip` | method | Excluded | GUI.Forms shows context menus from `Control::context_menu_requested`; `DataGridView::hit_test_at` finds the row under the request. |
| `PaintHeader` | method | Excluded | The GUI.Forms theme draws row headers; `DataGridViewRowPaintParts::row_header` can leave one out. |

### `DataGridViewColumn` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DividerWidth` | property | Deferred | Columns draw the theme's divider between them; a column has no divider width of its own. |
| `Site` | property | Excluded | A designer site; GUI.Forms has no design-time component sites. |
| `Disposed` | event | Excluded | A column is a value with no lifetime of its own; `DataGridView::column_removed` reports its removal. |

### `DataGridViewCell` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DataGridViewCell` | constructor | Excluded | Cells are records, not objects; a column's `DataGridViewColumn::kind` gives its cells their kind. |
| `AccessibilityObject` | property | Excluded | The grid publishes each cell as a `cell` node of the GUI.Forms semantic tree (`DataGridView::semantic_virtual_children`); there are no accessible objects. |
| `ContextMenuStrip` | property | Excluded | GUI.Forms shows context menus from `Control::context_menu_requested`; `DataGridView::hit_test_at` finds the cell under the request. |
| `EditType` | property | Excluded | Each cell kind edits in the grid's own editor (`DataGridView::editing_control` or the choice list), so there is no editor type to choose. |
| `FormattedValueType` | property | Excluded | A cell's formatted value is always UTF-8 text (`DataGridView::cell_text`). |
| `HasStyle` | property | Excluded | Cell styles are values whose properties are all optional, so an unset style is an empty `DataGridViewCellStyle`. |
| `ReadOnly` | property | Deferred | Read-only is set per column, row or grid (`DataGridViewColumn::read_only`, `DataGridViewRow::read_only`, `DataGridView::read_only`), not per cell. |
| `Tag` | property | Excluded | Cells are records keyed by row ID and column name, which index the program's own data; they carry no tag. |
| `AdjustCellBorderStyle` | method | Deferred | Per-side (Custom) border styles are not provided; lines follow `DataGridView::cell_border_style` and the header border styles. |
| `BorderWidths` | method | Deferred | Per-side (Custom) border styles are not provided; lines follow `DataGridView::cell_border_style` and the header border styles. |
| `ClickUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `Clone` | method | Excluded | Cells are records, not objects; a cell's value and style copy as values. |
| `ContentClickUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `ContentDoubleClickUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `CreateAccessibilityInstance` | method | Excluded | The grid publishes each cell as a `cell` node of the GUI.Forms semantic tree (`DataGridView::semantic_virtual_children`); there are no accessible objects. |
| `DetachEditingControl` | method | Excluded | The grid owns and places its hosted editor itself; cells do not attach or detach it. |
| `Dispose` | method | Excluded | Cells are records that hold no resources to release. |
| `DoubleClickUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `EnterUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `GetInheritedContextMenuStrip` | method | Excluded | GUI.Forms shows context menus from `Control::context_menu_requested`; no context menu is inherited by cells. |
| `KeyDownUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `KeyPressUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `KeyUpUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `LeaveUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `MeasureTextHeight` | method | Excluded | A GDI+ `Graphics` text measurement helper; GUI.Forms measures text through its text engine (`Control::measure_text_extent_utf8`). |
| `MeasureTextPreferredSize` | method | Excluded | A GDI+ `Graphics` text measurement helper; GUI.Forms measures text through its text engine (`Control::measure_text_extent_utf8`). |
| `MeasureTextSize` | method | Excluded | A GDI+ `Graphics` text measurement helper; GUI.Forms measures text through its text engine (`Control::measure_text_extent_utf8`). |
| `MeasureTextWidth` | method | Excluded | A GDI+ `Graphics` text measurement helper; GUI.Forms measures text through its text engine (`Control::measure_text_extent_utf8`). |
| `MouseClickUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `MouseDoubleClickUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `MouseDownUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `MouseEnterUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `MouseLeaveUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `MouseMoveUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `MouseUpUnsharesRow` | method | Excluded | GUI.Forms keeps no row objects to share or unshare; `DataGridView::shared_row` makes a row value on demand. |
| `OnContentDoubleClick` | method | Deferred | The grid raises `DataGridView::cell_double_click` for the whole cell, not for a double click on its content alone. |
| `PaintBorder` | method | Excluded | Cell lines are painted by role through the GUI.Forms theme, not by overridable cell classes. |
| `PaintErrorIcon` | method | Excluded | The error glyph is a theme glyph mark (`cell_error` part) painted by the GUI.Forms theme, not by overridable cell classes. |
| `PositionEditingControl` | method | Excluded | The grid lays its hosted editor over the current cell itself; cells do not place it. |
| `PositionEditingPanel` | method | Excluded | The grid lays its hosted editor over the current cell itself; there is no editing panel. |

### `DataGridViewCellStyle` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `FormatProvider` | property | Deferred | A cell style takes no culture format provider; `DataGridViewCellStyle::format` applies the standard numeric formats. |
| `IsFormatProviderDefault` | property | Deferred | A cell style takes no culture format provider; `DataGridViewCellStyle::format` applies the standard numeric formats. |
| `Tag` | property | Excluded | A cell style is a plain value the grid copies; it carries no program data. |
| `ApplyStyle` | method | Deferred | There is no style merge call; `DataGridView::inherited_cell_style` resolves a cell's chain of styles. |
| `Clone` | method | Excluded | `DataGridViewCellStyle` is a value that copies by assignment. |

### `DataGridViewTextBoxCell` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DataGridViewTextBoxCell` | constructor | Excluded | Cells are records, not objects; a column's `DataGridViewColumn::kind` gives its cells their kind. |

### `DataGridViewCheckBoxCell` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DataGridViewCheckBoxCell` | constructor | Excluded | Cells are records, not objects; a column's `DataGridViewColumn::kind` gives its cells their kind. |
| `EditingCellFormattedValue` | property | Excluded | A check box cell toggles its value in place through the grid; there is no editing-cell interface. |
| `EditingCellValueChanged` | property | Excluded | A check box cell toggles its value in place through the grid; there is no editing-cell interface. |
| `FalseValue` | property | Deferred | Check box cells hold boolean values, empty for indeterminate; other values do not stand for checked or unchecked. |
| `FlatStyle` | property | Excluded | The GUI.Forms theme draws the cell's check box; there is no flat style. |
| `IndeterminateValue` | property | Deferred | Check box cells hold boolean values, empty for indeterminate; other values do not stand for checked or unchecked. |
| `TrueValue` | property | Deferred | Check box cells hold boolean values, empty for indeterminate; other values do not stand for checked or unchecked. |
| `GetEditingCellFormattedValue` | method | Excluded | A check box cell toggles its value in place through the grid; there is no editing-cell interface. |
| `PrepareEditingCellForEdit` | method | Excluded | A check box cell toggles its value in place through the grid; there is no editing-cell interface. |

### `DataGridViewComboBoxCell` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DataGridViewComboBoxCell` | constructor | Excluded | Cells are records, not objects; a column's `DataGridViewColumn::kind` gives its cells their kind. |
| `AutoComplete` | property | Deferred | A combo box cell chooses from a list of its column's items; there is no typed entry to complete. |
| `DataSource` | property | Deferred | A combo box cell's choices are its column's text items (`DataGridViewColumn::items`), not a bound list. |
| `DisplayMember` | property | Deferred | A combo box cell's choices are its column's text items (`DataGridViewColumn::items`), not a bound list. |
| `DropDownWidth` | property | Deferred | The choice list takes its own width; a cell cannot set it. |
| `FlatStyle` | property | Excluded | The GUI.Forms theme draws the cell's drop-down button; there is no flat style. |
| `MaxDropDownItems` | property | Deferred | The choice list's length cannot be limited per cell. |
| `Sorted` | property | Deferred | The choices show in the order of `DataGridViewColumn::items`; the grid does not sort them. |
| `ValueMember` | property | Deferred | A combo box cell's choices are its column's text items (`DataGridViewColumn::items`), not a bound list. |

### `DataGridViewButtonCell` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DataGridViewButtonCell` | constructor | Excluded | Cells are records, not objects; a column's `DataGridViewColumn::kind` gives its cells their kind. |
| `FlatStyle` | property | Excluded | The GUI.Forms theme draws the cell's button face; there is no flat style. |

### `DataGridViewImageCell` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DataGridViewImageCell` | constructor | Excluded | Cells are records, not objects; a column's `DataGridViewColumn::kind` gives its cells their kind. |
| `ValueIsIcon` | property | Excluded | Icons are a GDI-era type; image cells hold `ImageId` values of the grid's window. |

### `DataGridViewLinkCell` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DataGridViewLinkCell` | constructor | Excluded | Cells are records, not objects; a column's `DataGridViewColumn::kind` gives its cells their kind. |
| `ActiveLinkColor` | property | Excluded | Link colors come from the GUI.Forms theme's `link` and `visited_link` families. |
| `LinkBehavior` | property | Deferred | A link cell's link is always underlined. |
| `LinkColor` | property | Excluded | Link colors come from the GUI.Forms theme's `link` and `visited_link` families. |
| `VisitedLinkColor` | property | Excluded | Link colors come from the GUI.Forms theme's `link` and `visited_link` families. |

### `DataGridViewColumnHeaderCell` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `DataGridViewColumnHeaderCell` | constructor | Excluded | Headers are painted parts of the grid, not cell objects; a column's header fields describe its header. |

### `CheckedListBox.CheckedIndexCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `IsReadOnly` | property | Excluded | `checked_indices` returns a copy; checks change through `set_item_checked`. |

### `CheckedListBox.CheckedItemCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `IsReadOnly` | property | Excluded | `checked_indices` returns a copy; checks change through `set_item_checked`. |

### `CheckedListBox.ObjectCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ObjectCollection` | constructor | Excluded | The items are part of their `CheckedListBox`; the collection is never constructed on its own. |

### `ComboBox.ObjectCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ObjectCollection` | constructor | Excluded | The items are part of their `ComboBox`; the collection is never constructed on its own. |
| `IsReadOnly` | property | Excluded | The items collection is always writable, so there is nothing to report. |

### `Control.ControlCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ControlCollection` | constructor | Excluded | No collection object is made; a control holds its children itself. |
| `Owner` | property | Excluded | The children belong to the control itself; there is no separate collection object. |
| `IndexOfKey` | method | Deferred | Children are not looked up by name; `SurfaceRoot::find` finds a control by stable ID. |
| `RemoveByKey` | method | Deferred | Children are not looked up by name; `SurfaceRoot::find` finds a control by stable ID. |

### `ImageList.ImageCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `IsReadOnly` | property | Excluded | An `ImageList` is always writable; there is no read-only state to report. |
| `AddRange` | method | Deferred | Images are added one at a time with `ImageList::add_png` or `ImageList::add_image`. |
| `AddStrip` | method | Deferred | `ImageList` does not split a strip into several images; add each image with `ImageList::add_png`. |
| `Contains` | method | Excluded | Takes a GDI+ `Image`, which GUI.Forms does not have; look images up by key with `ImageList::contains_key`. |
| `GetEnumerator` | method | Excluded | A .NET enumeration interface; iterate by index with `ImageList::count` and `ImageList::resolve`. |
| `IndexOf` | method | Excluded | Takes a GDI+ `Image`, which GUI.Forms does not have; look images up by key with `ImageList::index_of_key`. |
| `Remove` | method | Excluded | Takes a GDI+ `Image`, which GUI.Forms does not have; remove images by key with `ImageList::remove_by_key`. |

### `LinkLabel.Link` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `Link` | constructor | Excluded | A `LinkLabel` is itself its one link, so there is no link object to construct. |
| `Length` | property | Excluded | The link covers the whole text of its `LinkLabel`. |
| `Start` | property | Excluded | The link covers the whole text of its `LinkLabel`. |

### `ListBox.ObjectCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ObjectCollection` | constructor | Excluded | The items are part of their `ListBox`; the collection is never constructed on its own. |
| `IsReadOnly` | property | Excluded | The items collection is always writable, so there is nothing to report. |

### `ListBox.SelectedIndexCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `SelectedIndexCollection` | constructor | Excluded | The selected indices are a view the `ListBox` lends; nothing constructs them. |
| `IsReadOnly` | property | Excluded | The span is read-only; the selection changes through `select_index` and `clear_selection`. |

### `ListBox.SelectedObjectCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `SelectedObjectCollection` | constructor | Excluded | The selected indices are a view the `ListBox` lends; nothing constructs them. |
| `IsReadOnly` | property | Excluded | The span is read-only; the selection changes through `select_index` and `clear_selection`. |

### `ListView.ColumnHeaderCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ColumnHeaderCollection` | constructor | Excluded | The columns are a vector the application builds and passes to `ListView::set_columns`; there is no collection object. |
| `IsReadOnly` | property | Excluded | The columns are replaced whole with `ListView::set_columns`; there is no read-only state to report. |

### `ListView.ListViewItemCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ListViewItemCollection` | constructor | Excluded | The items are a vector the application builds and passes to `ListView::set_items`; there is no collection object. |
| `IsReadOnly` | property | Excluded | The items are replaced whole with `ListView::set_items`; there is no read-only state to report. |

### `ListView.SelectedIndexCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `SelectedIndexCollection` | constructor | Excluded | The selection is read with `ListView::selected_indices` and changed with the view's selection methods; there is no collection object. |
| `IsReadOnly` | property | Excluded | The selection is always writable through `ListView::set_selected`; there is no read-only state to report. |

### `ListView.SelectedListViewItemCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `SelectedListViewItemCollection` | constructor | Excluded | The selection is read with `ListView::selected_indices` and changed with the view's selection methods; there is no collection object. |
| `IsReadOnly` | property | Excluded | The selection is always writable through `ListView::set_selected`; there is no read-only state to report. |

### `ListViewItem.ListViewSubItem` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `BackColor` | property | Excluded | Sub-item colors come from the GUI.Forms theme. |
| `Font` | property | Excluded | Sub-item text uses the view's `font` and the GUI.Forms theme. |
| `ForeColor` | property | Excluded | Sub-item colors come from the GUI.Forms theme. |
| `Name` | property | Excluded | Sub-items are plain strings addressed by column; their identity comes from the item's and the column's stable IDs. |
| `Tag` | property | Excluded | Sub-items are plain strings with no application data; key it by the item's and column's stable IDs. |
| `ResetStyle` | method | Excluded | Sub-items have no style of their own; the GUI.Forms theme draws them. |

### `ListViewItem.ListViewSubItemCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `IsReadOnly` | property | Excluded | A `std::vector` the application edits; there is no read-only state to report. |
| `ContainsKey` | method | Excluded | Sub-items are plain strings without names; they are addressed by column. |
| `IndexOfKey` | method | Excluded | Sub-items are plain strings without names; they are addressed by column. |
| `RemoveByKey` | method | Excluded | Sub-items are plain strings without names; they are addressed by column. |

### `MonthCalendar.HitTestInfo` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `HitArea` | property | Deferred | A day record has no hit-area kind; `MonthCalendar` gives no hit-area classification. |
| `Point` | property | Excluded | The caller holds the point it tests; a day record carries its parts' geometry instead. |

### `ScrollableControl.DockPaddingEdges` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `All` | property | Deferred | Insets has no single value for all four edges; each field is set. |

### `TabControl.TabPageCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `TabPageCollection` | constructor | Excluded | No collection object is made; the TabControl holds its pages itself. |
| `IsReadOnly` | property | Excluded | The pages are always editable through `TabControl::add_page` and `remove_page`. |
| `Clear` | method | Deferred | Pages are removed one at a time with `TabControl::remove_page`. |
| `Contains` | method | Deferred | TabControl has no membership test; search the list `pages()` returns. |
| `ContainsKey` | method | Deferred | Pages are not looked up by name. |
| `IndexOf` | method | Deferred | TabControl has no public index lookup; search the list `pages()` returns. |
| `IndexOfKey` | method | Deferred | Pages are not looked up by name. |
| `Insert` | method | Deferred | Pages are appended with `TabControl::add_page`; there is no insert at an index. |
| `RemoveByKey` | method | Deferred | Pages are not looked up by name. |

### `ToolStripPanel.ToolStripPanelRowCollection` (no GUI.Forms type)

| Member | Kind | Status | Reason |
|---|---|---|---|
| `ToolStripPanelRowCollection` | constructor | Excluded | The panel keeps its rows; `ToolStripPanel::rows` reads them. |
| `Clear` | method | Deferred | No method empties a panel; remove each strip with `ToolStripPanel::remove`. |
| `Contains` | method | Deferred | Rows are not objects to look up; search `ToolStripPanel::rows` for a strip. |
| `IndexOf` | method | Deferred | Rows are not objects to look up; search `ToolStripPanel::rows` for a strip. |
