# GUI.Forms part differences

A control class that paints from its part declaration (`paint_declared_parts`) reads
each part's rectangle and states from the part's record:
`drawn_bounds()` and `drawn_state_set()`. Where the class's paint routine draws a part
somewhere other than where it publishes it, or in other states, the
declaration sets the record's `drawn` or `drawn_states`, and the routine
reads those. Nothing else reads them: tools, the semantic tree and hit
testing see the published rectangle and states.

This page lists every such part in the stock controls. Under
`GUI_FORMS_DIAGNOSTICS=published-checking` each entry a declaring class's
specification stores is compared with the declaration; a part listed here
is compared with its drawn facts.

Kinds:

- **DRAWN-DIFFERS**: the declaration sets `drawn`.
- **STATES-DIFFER**: the declaration sets `drawn_states`. "states" alone
  means the part is drawn with the control's (or the item's) states and
  published with none or fewer.

| Class | Part | Kind | Drawn, against the declaration |
|---|---|---|---|
| BackstageView | item_face | STATES-DIFFER | states |
| BackstageView | item_icon | STATES-DIFFER | states |
| BackstageView | item_label | STATES-DIFFER | states |
| BackstageView | item_focus | STATES-DIFFER | states |
| Badge | chip | STATES-DIFFER | states |
| Badge | label | STATES-DIFFER | states |
| BusinessCard | shadow | DRAWN-DIFFERS | drawn while turning |
| BusinessCard | stock | DRAWN-DIFFERS | drawn while turning |
| BusinessCard | vendor_name | DRAWN-DIFFERS | drawn while turning |
| BusinessCard | rule | DRAWN-DIFFERS | drawn while turning |
| BusinessCard | product | DRAWN-DIFFERS | drawn while turning |
| BusinessCard | website | DRAWN-DIFFERS | drawn while turning |
| BusinessCard | copyright | DRAWN-DIFFERS | drawn while turning |
| BusinessCard | close_mark | DRAWN-DIFFERS | drawn while turning |
| BusinessCard | every part | STATES-DIFFER | states |
| ButtonBase, Button, CheckBox (button appearance) | face, focus, preselect | DRAWN-DIFFERS+STATES-DIFFER | drawn at the recipe's visual offset, states |
| ButtonBase, Button, CheckBox (button appearance) | icon, label | DRAWN-DIFFERS+STATES-DIFFER | drawn offset when pressed, states |
| Button (flat) | icon, label | DRAWN-DIFFERS+STATES-DIFFER | drawn laid out unselected and not command-aligned, states |
| Button (flat) | focus | STATES-DIFFER | states |
| DropDownButton | disclosure | DRAWN-DIFFERS+STATES-DIFFER | drawn 8 by 8 at the press offset, states |
| CheckBox | well, indicator, focus, icon, label | STATES-DIFFER | states |
| ChoiceButton (segment) | face, label, focus | DRAWN-DIFFERS+STATES-DIFFER | drawn over the segment (focus inset 1.5, with focus_visible), states |
| LinkLabel | label | DRAWN-DIFFERS+STATES-DIFFER | drawn as the measured line box, states |
| LinkLabel | underline | STATES-DIFFER | states |
| LinkLabel | focus | STATES-DIFFER | states (with focus_visible) |
| RadioButton | well | STATES-DIFFER | states |
| RadioButton | indicator | STATES-DIFFER | states |
| RadioButton | focus | STATES-DIFFER | states |
| RadioButton | icon | STATES-DIFFER | states |
| RadioButton | label | STATES-DIFFER | states |
| ToggleSwitch | track | STATES-DIFFER | states |
| ToggleSwitch | thumb | STATES-DIFFER | states |
| ToggleSwitch | label | STATES-DIFFER | states |
| ToggleSwitch | state | STATES-DIFFER | states |
| ToggleSwitch | focus | STATES-DIFFER | states |
| ButtonTextBox | well | STATES-DIFFER | states |
| ButtonTextBox | focus | STATES-DIFFER | states |
| Callout | face | STATES-DIFFER | states |
| Callout | beak | STATES-DIFFER | states |
| Callout | close | STATES-DIFFER | states (control states added) |
| CheckedComboBox | well | STATES-DIFFER | states |
| CheckedComboBox | label | STATES-DIFFER | states |
| CheckedComboBox | actuator | STATES-DIFFER | states |
| CheckedComboBox | glyph | STATES-DIFFER | states |
| CheckedComboBox | focus | STATES-DIFFER | states |
| ChoiceGroup | track | STATES-DIFFER | states |
| ChoiceGroup | selection | STATES-DIFFER | states (selected added) |
| ColorPicker | field | STATES-DIFFER | states |
| ColorPicker | hue_track | STATES-DIFFER | states |
| ColorPicker | alpha_track | STATES-DIFFER | states |
| ColorPicker | swatch | STATES-DIFFER | states |
| ColorPicker | focus | STATES-DIFFER | states |
| ColorPicker | field_thumb | DRAWN-DIFFERS+STATES-DIFFER | states (all thumbs drawn pressed while one is dragged) |
| ColorPicker | hue_thumb | DRAWN-DIFFERS+STATES-DIFFER | states (all thumbs drawn pressed while one is dragged) |
| ColorPicker | alpha_thumb | DRAWN-DIFFERS+STATES-DIFFER | states (all thumbs drawn pressed while one is dragged) |
| CompositeControl | every part | STATES-DIFFER | states (the control's states with the part's own hot/pressed and disabled) |
| CompositeControl | focus | DRAWN-DIFFERS | drawn over the visible_cue part |
| ContentSurface | content | STATES-DIFFER | states |
| ContentSurface | veil | STATES-DIFFER | states |
| ContentSurface | caption | STATES-DIFFER | states |
| ContentTextEditor | content | STATES-DIFFER | states |
| ContentTextEditor | caret | STATES-DIFFER | states |
| ContentTextEditor | selection | DRAWN-DIFFERS+STATES-DIFFER | drawn as line plates inside the published union, states |
| DataGridView | row items (row_header, row_header_label, row_glyph, row_error, row_rule) | STATES-DIFFER | states |
| DataGridView | column items (column_header, column_label, sort_glyph, column_divider) | STATES-DIFFER | states |
| DataGridView | cell items (cell, cell_selection, cell_content, cell_image, cell_link, cell_link_underline, cell_check_well, cell_check_indicator, cell_button_face) | STATES-DIFFER | states, from the cell layout the row keeps until the next prepare |
| DockNavigator | entry_face | STATES-DIFFER | states |
| DockNavigator | entry_label | STATES-DIFFER | states |
| DockSite | seam_bar | STATES-DIFFER | states |
| DockSite | seam_grip | STATES-DIFFER | states |
| DockSite | stack caption parts | DRAWN-DIFFERS+STATES-DIFFER | drawn from the cached pin/close flags, states unfiltered |
| DockSite | flyout_shadow | DRAWN-DIFFERS+STATES-DIFFER | drawn in the flyout's coordinates, grip states unfiltered |
| DockSite | flyout_face | DRAWN-DIFFERS+STATES-DIFFER | drawn in the flyout's coordinates, grip states unfiltered |
| DockSite | flyout_grip | DRAWN-DIFFERS+STATES-DIFFER | drawn in the flyout's coordinates, grip states unfiltered |
| DockSite | drag_stamp_image | DRAWN-DIFFERS | drawn as a stand-in well without a picture |
| DockSite | tile | STATES-DIFFER | states |
| DockSite | tile_glyph | STATES-DIFFER | states |
| EmptyState | icon | STATES-DIFFER | states |
| EmptyState | caption | STATES-DIFFER | states |
| EmptyState | label | STATES-DIFFER | states |
| HelpBook | close | STATES-DIFFER | states |
| HelpBook | card (first, when hovered) | STATES-DIFFER | states |
| HelpBook | find_match | STATES-DIFFER | states |
| HelpBook | topic_bar | STATES-DIFFER | states |
| HelpBook | expander | STATES-DIFFER | states |
| HelpBook | link_text | STATES-DIFFER | states |
| HelpBook | focus | DRAWN-DIFFERS+STATES-DIFFER | drawn inset ring, states |
| IndicatorLamp | bezel | STATES-DIFFER | states |
| IndicatorLamp | label | STATES-DIFFER | states |
| IndicatorLamp | lens | STATES-DIFFER | states (dark, or lit when baked and lit) |
| InfoBanner | face | STATES-DIFFER | states (custom severity state added) |
| InfoBanner | keyline | STATES-DIFFER | states (custom severity state added) |
| InfoBanner | icon | STATES-DIFFER | states (custom severity state added) |
| InfoBanner | caption | STATES-DIFFER | states (custom severity state added) |
| InfoBanner | label | STATES-DIFFER | states (custom severity state added) |
| InfoBanner | actuator | STATES-DIFFER | states |
| Dial | track | STATES-DIFFER | states |
| Dial | graticule | STATES-DIFFER | states |
| Dial | thumb | STATES-DIFFER | states |
| Dial | value_arc | STATES-DIFFER | states (selected) |
| Dial | needle | STATES-DIFFER | states (selected) |
| Dial | focus | STATES-DIFFER | states (focus_visible) |
| LinearGauge | plot | STATES-DIFFER | states |
| LinearGauge | graticule | STATES-DIFFER | states |
| LinearGauge | caption | STATES-DIFFER | states |
| LinearGauge | alarm_zone | STATES-DIFFER | states (invalid) |
| LinearGauge | trace | STATES-DIFFER | states (reading) |
| RadialGauge | plot | STATES-DIFFER | states |
| RadialGauge | track | STATES-DIFFER | states |
| RadialGauge | graticule | STATES-DIFFER | states |
| RadialGauge | caption | STATES-DIFFER | states |
| RadialGauge | alarm_arc | STATES-DIFFER | states (invalid) |
| RadialGauge | value_arc | STATES-DIFFER | states (reading) |
| RadialGauge | needle | STATES-DIFFER | states (reading) |
| LcdGauge | face | STATES-DIFFER | states |
| LcdGauge | needle | DRAWN-DIFFERS+STATES-DIFFER | drawn as the sprite box at the surface scale, states |
| LcdPane | backing | STATES-DIFFER | states |
| SevenSegmentDisplay | plot | STATES-DIFFER | states |
| SevenSegmentDisplay | graticule | STATES-DIFFER | states |
| SevenSegmentDisplay | trace | STATES-DIFFER | states (selected) |
| Sparkline | plot | STATES-DIFFER | states |
| SweepScope | plot | STATES-DIFFER | states |
| SweepScope | graticule | STATES-DIFFER | states |
| SweepScope | caption | STATES-DIFFER | states |
| LookupComboBox | well | STATES-DIFFER | states |
| LookupComboBox | label | STATES-DIFFER | states |
| LookupComboBox | actuator | STATES-DIFFER | states |
| LookupComboBox | glyph | STATES-DIFFER | states |
| LookupComboBox | focus | STATES-DIFFER | states (focus_visible) |
| MenuStrip | menu_item | STATES-DIFFER | states |
| MenuStrip | menu_label | STATES-DIFFER | states |
| MenuStrip | menu_label | DRAWN-DIFFERS | drawn as the baseline line box |
| MenuStrip | menu_focus | DRAWN-DIFFERS+STATES-DIFFER | drawn inset by two, states |
| ModalLayer | scrim | STATES-DIFFER | states |
| ModalLayer | shadow | STATES-DIFFER | states |
| NavigationPane | grip_bar | STATES-DIFFER | states unfiltered |
| NavigationPane | grip | STATES-DIFFER | states unfiltered |
| NavigationPane | collapse_button | STATES-DIFFER | states unfiltered |
| NavigationPane | collapse_glyph | STATES-DIFFER | states unfiltered |
| NavigationPane | configure_button | STATES-DIFFER | states unfiltered |
| NavigationPane | configure_glyph | STATES-DIFFER | states unfiltered |
| NavigationPane | collapsed_label | STATES-DIFFER | states unfiltered |
| NavigationPane | focus | STATES-DIFFER | states |
| NavigationPane | overlay_shadow | DRAWN-DIFFERS | drawn in the flyout's coordinates |
| NavigationPane | overlay_face | DRAWN-DIFFERS | drawn in the flyout's coordinates |
| NavigationPane | overlay_header | DRAWN-DIFFERS | drawn in the flyout's coordinates |
| NavigationPane | overlay_label | DRAWN-DIFFERS | drawn in the flyout's coordinates |
| NavigationPane | overlay_content | DRAWN-DIFFERS | drawn in the flyout's coordinates |
| NavigationPane | tab items (nav_page_*, nav_overflow_*) | STATES-DIFFER | states |
| PageStrip | tab | STATES-DIFFER | states |
| PageStrip | tab_icon | STATES-DIFFER | states |
| PageStrip | tab_label | STATES-DIFFER | states |
| PageStrip | tab_modified | STATES-DIFFER | states |
| PageStrip | tab_seam | STATES-DIFFER | states |
| PageStrip | tab_focus | STATES-DIFFER | states |
| BreadcrumbTrail | segment | STATES-DIFFER | states |
| BreadcrumbTrail | segment_label | DRAWN-DIFFERS+STATES-DIFFER | drawn as the baseline line box (mirrored; raised: up to the shoulder), states |
| BreadcrumbTrail | segment_cap | DRAWN-DIFFERS+STATES-DIFFER | drawn as the 8-unit chevron square (flat), states |
| BreadcrumbTrail | segment_focus | DRAWN-DIFFERS+STATES-DIFFER | drawn inset (flat) or as the reading ring (raised), states |
| Card | face | STATES-DIFFER | states |
| Card | focus | DRAWN-DIFFERS+STATES-DIFFER | drawn inset 2.5, states |
| ColorValueEditor | swatch | STATES-DIFFER | states |
| ComboBox | well | STATES-DIFFER | states |
| ComboBox | drop_down | STATES-DIFFER | states |
| ComboBox | divider | STATES-DIFFER | states |
| ComboBox | disclosure | DRAWN-DIFFERS+STATES-DIFFER | drawn as the 8-unit square, states |
| ComboBox | content | DRAWN-DIFFERS+STATES-DIFFER | drawn as the field's line box, states |
| ComboBox | focus | STATES-DIFFER | states (focus_visible) |
| DateTimePicker | increment_arrow | STATES-DIFFER | states |
| DateTimePicker | decrement_arrow | STATES-DIFFER | states |
| DateTimePicker | drop_down | STATES-DIFFER | states |
| DateTimePicker | well | STATES-DIFFER | states |
| DateTimePicker | disclosure | DRAWN-DIFFERS+STATES-DIFFER | drawn as the 8-unit square, states |
| DateTimePicker | indicator | DRAWN-DIFFERS+STATES-DIFFER | drawn over the box, states |
| DateTimePicker | content | DRAWN-DIFFERS+STATES-DIFFER | drawn as the line box, states |
| DateTimePicker | focus | STATES-DIFFER | states |
| FlagsValueEditor | drop_down | STATES-DIFFER | states |
| FlagsValueEditor | divider | STATES-DIFFER | states |
| FlagsValueEditor | disclosure | DRAWN-DIFFERS+STATES-DIFFER | drawn as the 8-unit square, states |
| FlagsValueEditor | content | DRAWN-DIFFERS+STATES-DIFFER | drawn as the line box, states |
| FlagsValueEditor | focus | STATES-DIFFER | states |
| GroupBox | face | DRAWN-DIFFERS | drawn below the rule |
| GroupBox | caption | DRAWN-DIFFERS+STATES-DIFFER | drawn as the line box, states |
| The ListBox family: ListBox, CheckedListBox, DropDownList | ListBox well | STATES-DIFFER | states |
| The ListBox family: ListBox, CheckedListBox, DropDownList | row | DRAWN-DIFFERS+STATES-DIFFER | drawn uncut, states |
| The ListBox family: ListBox, CheckedListBox, DropDownList | label | DRAWN-DIFFERS+STATES-DIFFER | drawn as the line box, states |
| The ListBox family: ListBox, CheckedListBox, DropDownList | row_focus | DRAWN-DIFFERS+STATES-DIFFER | drawn inset, states. CheckedListBox check_well, check: drawn from the uncut row, states. DropDownList match: drawn uncut |
| ListView | focus | STATES-DIFFER | states |
| ListView | rows (cell, item_face, check_well, check, icon, text, cell_focus) | DRAWN-DIFFERS+STATES-DIFFER | drawn clipped to the row's cell, states |
| ListView | sub-items | DRAWN-DIFFERS+STATES-DIFFER | drawn clipped to their cell, states |
| ListView | column headers | DRAWN-DIFFERS+STATES-DIFFER | drawn clipped to their cell, states |
| ListView | group_caption | STATES-DIFFER | states |
| ListView | group_divider | STATES-DIFFER | states |
| MonthCalendar | day_face | STATES-DIFFER | states |
| MonthCalendar | day_text | STATES-DIFFER | states |
| MonthCalendar | day_marker | STATES-DIFFER | states |
| MonthCalendar | day_focus | STATES-DIFFER | states |
| ObjectView | header | STATES-DIFFER | states |
| ObjectView | cell, glyph, cell_focus | DRAWN-DIFFERS+STATES-DIFFER | drawn as the plate, glyph slot and ring the routine lays out, states |
| ObjectView | name, secondary | DRAWN-DIFFERS | drawn as the text's line boxes |
| ObjectView | column_divider, sort_glyph | DRAWN-DIFFERS+STATES-DIFFER | drawn as the 1-unit rule and the 8-unit glyph square, states |
| ScrollableControl | face (ground) | STATES-DIFFER | states |
| ScrollableControl | horizontal/vertical tracks | STATES-DIFFER | states (the axis' enabled state added, press and hover moved onto the part) |
| ScrollableControl | arrows and thumbs | STATES-DIFFER | states (the axis' enabled state added, press and hover moved onto the part) |
| ScrollBar | track | STATES-DIFFER | states |
| ScrollBar | decrement_arrow | STATES-DIFFER | states |
| ScrollBar | increment_arrow | STATES-DIFFER | states |
| ScrollBar | decrement_glyph | STATES-DIFFER | states |
| ScrollBar | increment_glyph | STATES-DIFFER | states |
| ScrollBar | thumb | STATES-DIFFER | states |
| ScrollBar | focus | DRAWN-DIFFERS+STATES-DIFFER | drawn on the track when there is no thumb, states |
| PropertyList | face | STATES-DIFFER | states |
| PropertyList | group_header, group_expander, group_title | DRAWN-DIFFERS+STATES-DIFFER | drawn as the band, the expander square and the title's line box, states |
| PropertyList | row_expander, property_name, property_value, validation | DRAWN-DIFFERS+STATES-DIFFER | drawn as the expander square and the texts' line boxes, states |
| RichTextBox | well | STATES-DIFFER | states |
| RichTextBox | focus | DRAWN-DIFFERS+STATES-DIFFER | drawn inset 1, states |
| RichTextBox | caret | DRAWN-DIFFERS+STATES-DIFFER | drawn uncut and whenever the caret is drawn, states |
| RichTextBox | selection | STATES-DIFFER | states |
| RichTextBox | bar items (button, button_label, button_glyph) | STATES-DIFFER | states |
| TextBox | well | STATES-DIFFER | states |
| TextBox | selection | DRAWN-DIFFERS+STATES-DIFFER | drawn uncut (single line), states |
| TextBox | caret | DRAWN-DIFFERS+STATES-DIFFER | drawn uncut and whenever drawn (multiline), states |
| TextBox | focus | DRAWN-DIFFERS+STATES-DIFFER | drawn inset 1, states |
| TokenBox | well | STATES-DIFFER | states (focus_visible) |
| TokenBox | focus | STATES-DIFFER | states (focus_visible) |
| TokenBox | token_face | STATES-DIFFER | states |
| TokenBox | token_label | STATES-DIFFER | states |
| TokenBox | token_focus | STATES-DIFFER | states |
| TreeListView | focus | STATES-DIFFER | states |
| TreeListView | rows (row, row_face, expander, check_well, check, icon, text, row_focus) | DRAWN-DIFFERS+STATES-DIFFER | drawn clipped to the row, states |
| TreeListView | cells (cell, cell_text) | DRAWN-DIFFERS+STATES-DIFFER | drawn clipped to the row, states |
| TreeListView | columns (column_header, column_label, sort_glyph, column_divider) | DRAWN-DIFFERS+STATES-DIFFER | drawn clipped to the column, states |
| TreeView | row | DRAWN-DIFFERS+STATES-DIFFER | drawn uncut, states |
| TreeView | expander | DRAWN-DIFFERS+STATES-DIFFER | drawn as the 12-unit square, states (open added) |
| TreeView | icon | DRAWN-DIFFERS+STATES-DIFFER | drawn fitted to the image, states |
| TreeView | label | DRAWN-DIFFERS+STATES-DIFFER | drawn as the line box, states |
| TreeView | row_focus | DRAWN-DIFFERS+STATES-DIFFER | drawn inset, states |
| PieChart | plot | STATES-DIFFER | states |
| PieChart | legend | STATES-DIFFER | states |
| PieChart | focus | STATES-DIFFER | states |
| PieChart | slice_label | STATES-DIFFER | states |
| PieChart | legend_swatch | STATES-DIFFER | states |
| PieChart | legend_label | STATES-DIFFER | states |
| Plot3DView | plot | STATES-DIFFER | states |
| Plot3DView | picture | STATES-DIFFER | states |
| Plot3DView | readout | STATES-DIFFER | states |
| Plot3DView | focus | STATES-DIFFER | states |
| PlotView | title | STATES-DIFFER | states |
| PlotView | plot | STATES-DIFFER | states |
| PlotView | crosshair | STATES-DIFFER | states |
| PlotView | focus | STATES-DIFFER | states |
| PlotView | x_axis | DRAWN-DIFFERS+STATES-DIFFER | drawn as the edge line, states |
| PlotView | y_axis | DRAWN-DIFFERS+STATES-DIFFER | drawn as the edge line, states |
| PlotView | legend | DRAWN-DIFFERS+STATES-DIFFER | drawn at the legend frame the plot engine keeps, states |
| PopupContainerBox | well | STATES-DIFFER | states |
| PopupContainerBox | label | STATES-DIFFER | states |
| PopupContainerBox | actuator | STATES-DIFFER | states |
| PopupContainerBox | glyph | STATES-DIFFER | states |
| PopupContainerBox | focus | STATES-DIFFER | states |
| ProgressRing | arc_track | STATES-DIFFER | states |
| ProgressRing | track | STATES-DIFFER | states |
| ProgressRing | value_arc | STATES-DIFFER | states (selected) |
| ProgressRing | fill | STATES-DIFFER | states (selected) |
| ProgressRing | activity | STATES-DIFFER | states (selected) |
| ProgressBar | track | STATES-DIFFER | states |
| ProgressBar | fill | STATES-DIFFER | states (selected) |
| ProgressBar | fill | DRAWN-DIFFERS | drawn over the indicator in marquee (published absent there) |
| TrackBar | track | DRAWN-DIFFERS+STATES-DIFFER | drawn over the value span (classic), states |
| TrackBar | fill | STATES-DIFFER | states (selected) |
| TrackBar | ticks | STATES-DIFFER | states |
| TrackBar | thumb | STATES-DIFFER | states |
| TrackBar | focus | STATES-DIFFER | states (focus_visible) |
| ValueBar | track | STATES-DIFFER | states |
| ValueBar | label | STATES-DIFFER | states |
| ValueBar | value | STATES-DIFFER | states |
| ValueBar | decrement_arrow | STATES-DIFFER | states |
| ValueBar | increment_arrow | STATES-DIFFER | states |
| ValueBar | decrement_glyph | STATES-DIFFER | states |
| ValueBar | increment_glyph | STATES-DIFFER | states |
| ValueBar | overrange | STATES-DIFFER | states |
| ValueBar | validation | STATES-DIFFER | states |
| ValueBar | fill | STATES-DIFFER | states (selected) |
| ValueBar | focus | STATES-DIFFER | states (focus_visible) |
| Ribbon | tab | STATES-DIFFER | states |
| Ribbon | tab_label | STATES-DIFFER | states |
| Ribbon | tab_focus | STATES-DIFFER | states |
| Ribbon | tab_hover | DRAWN-DIFFERS+STATES-DIFFER | drawn short of the taper, states |
| Ribbon | group_button | STATES-DIFFER | states (pressed while open) |
| Ribbon | group_button_icon | STATES-DIFFER | states (pressed while open) |
| Ribbon | group_button_label | STATES-DIFFER | states (pressed while open) |
| Ribbon | group_button_glyph | STATES-DIFFER | states (pressed while open) |
| Ribbon | group_button_focus | STATES-DIFFER | states (pressed while open) |
| Ribbon | command_label | STATES-DIFFER | states |
| Ribbon | command_face | DRAWN-DIFFERS+STATES-DIFFER | drawn over the whole split command while held, states |
| Ribbon | command_icon | STATES-DIFFER | states |
| Ribbon | command_arrow_glyph | STATES-DIFFER | states |
| Ribbon | command_focus | STATES-DIFFER | states |
| RibbonColorPicker | focus | STATES-DIFFER | states |
| RibbonGallery | item_face | STATES-DIFFER | states |
| RibbonGallery | item_selection | STATES-DIFFER | states |
| RibbonGallery | item_icon | STATES-DIFFER | states |
| RibbonGallery | item_label | STATES-DIFFER | states |
| RibbonGallery | item_focus | STATES-DIFFER | states |
| RibbonGallery | scroll_up_glyph | STATES-DIFFER | states (the face's) |
| RibbonGallery | scroll_down_glyph | STATES-DIFFER | states (the face's) |
| RibbonGallery | more_glyph | STATES-DIFFER | states (the face's) |
| RibbonGallery | more_button | DRAWN-DIFFERS | drawn while blanked in the drop-down form |
| RibbonGallery | more_glyph | DRAWN-DIFFERS | drawn while blanked in the drop-down form |
| SearchField | well | STATES-DIFFER | states |
| SearchField | icon | STATES-DIFFER | states |
| SearchField | activity | STATES-DIFFER | states |
| SearchField | focus | STATES-DIFFER | states |
| SearchField | actuator | STATES-DIFFER | states (control states added) |
| Spinner | activity | STATES-DIFFER | states (selected) |
| StepIndicator | chip, glyph, divider, caption | STATES-DIFFER | states per piece: each piece is keyed with its index and drawn with its step's states |
| Toast | face | STATES-DIFFER | states (severity custom state added) |
| Toast | icon | STATES-DIFFER | states (severity custom state added) |
| Toast | label | STATES-DIFFER | states (severity custom state added) |
| Toast | close | STATES-DIFFER | states |
| ToolStrip | item_face | STATES-DIFFER | states |
| ToolStrip | item_arrow | STATES-DIFFER | states |
| ToolStrip | item_icon | STATES-DIFFER | states |
| ToolStrip | item_label | STATES-DIFFER | states |
| ToolStrip | item_arrow_glyph | STATES-DIFFER | states |
| ToolStrip | item_focus | STATES-DIFFER | states |
| ToolStripContainer | drop_marker | STATES-DIFFER | states (drop_accepted) |
| VirtualRowsView | row | DRAWN-DIFFERS+STATES-DIFFER | drawn uncut, states |
| VirtualRowsView | row_face | DRAWN-DIFFERS+STATES-DIFFER | drawn uncut, states |
| VirtualRowsView | row_focus | DRAWN-DIFFERS+STATES-DIFFER | drawn uncut, states |
| VirtualRowsView | column_header | STATES-DIFFER | states |
| VirtualRowsView | column_label | STATES-DIFFER | states |
| VirtualRowsView | sort_glyph | STATES-DIFFER | states |
| VirtualRowsView | column_divider | STATES-DIFFER | states |
| VirtualRowsView | focus | STATES-DIFFER | states |
| WindowCapsule | face | STATES-DIFFER | states |
| WindowCapsule | left_half | DRAWN-DIFFERS | drawn reaching into the middle (or the whole when armed as close) |
| WindowCapsule | right_half | DRAWN-DIFFERS | drawn reaching into the middle (or the whole when armed as close) |
| WindowCapsule | help | STATES-DIFFER | states |
| WindowCapsule | glyph | DRAWN-DIFFERS | drawn as the moved left mark |
| WindowCapsule | focus | DRAWN-DIFFERS+STATES-DIFFER | drawn over the whole when armed as close, states |
| Wizard | caption | STATES-DIFFER | states |
| Wizard | label | STATES-DIFFER | states |
| Wizard | divider | STATES-DIFFER | states |

## Parts drawn with no states

Grounds, frames and static headings are drawn with an empty state set, so
that they do not react to the pointer over their children:

- containers' grounds and frames: Panel face and edge keylines, GroupBox
  ground, face and rules, SplitterPanel ground, TableLayoutPanelCompat cell
  rules, ListView and TreeListView well, header and corner, TabControl face
  and display, FontDialog face and preview well, MonthCalendar face,
  CalendarOverlay shadow, face and rule, DataGridView well and bands,
  VirtualRowsView well and header band, PageStrip rail, PageView content,
  DockSite document area, Ribbon tab rail, plane and group divider and
  caption, RibbonGallery well, NavigationPane header, content, button and
  overflow areas and collapsed bar, DockNavigator face;
- static headings and labels: FontDialog title, MonthCalendar titles, day
  names, week numbers and today line, CalendarOverlay title, day names and
  hint, ListView and TreeListView group captions (disabled only), RibbonGallery
  category captions, DockNavigator headings, Label and TextBlock lines,
  WindowCapsule fills and help label, MenuStrip divider, ToolStrip grips,
  HelpBook content;
- transient drag furniture: DockSite and ToolStripContainer drag stamps;
- values: RibbonColorPicker color bar and sample (a swatch shows the
  value; dimming it would misreport it);
- images that react only to availability (disabled alone): the ButtonBase
  family's icon, ErrorGlyph's icon.

## Keys outside the anatomy

Pieces a paint routine draws that its part declaration (anatomy) does not declare carry keys of
their own, so that theme rules reach them; the comparison skips them.
Pieces of one declared part (marks, ticks, bars, label lines, dots) are
keyed by the part's name and an index.

| Class | Key (item or index) | What it draws |
|---|---|---|
| BusinessCard | picture | the turned card's picture |
| BusinessCard | earlier_remark (index: place in the remarks) | older, fading remarks |
| ButtonBase family | leading_mark | the danger warning glyph |
| ButtonBase family | joined_preselect, joined_focus | a joined segment's preselect and focus cues |
| Callout | shadow | the card's drop shadow |
| ColorPicker | hsv_pixels (index 0 field, 1 hue strip) | the HSV pixel images |
| ColorValueEditor | checker (index 0 to 3), value_fill | the checker squares and the value color over them |
| DataGridView | cells_ground, row_overlay (item overlay, index) | the well under the cells, a row's overlay |
| DateTimePicker | divider (index 0 the button divider, 1 the up-down rule), arrow_mark (items up, down) | the dividers and the up-down arrow marks |
| DockSite | stamp_plate, stamp_well | the drag stamp's label plate and its stand-in well |
| DropDownButton | split_divider, open_seam | the split divider and the seam while open |
| frame chrome (MenuStrip, TaskDialog) | frame_face, frame_edge, frame_caption, frame_accent, frame_title, frame_button and frame_glyph (index: the mark) | in-window frame chrome and MDI caption buttons |
| GroupBox | ground | an override's fill below the rule |
| HelpBook | stop_ring (items topic, link), match_ring (index: find mark) | focus rings and the current match ring |
| HelpBook | heading_rule, callout, divider, picture (index: block) | heading rules, callout faces, rule blocks, images |
| HelpBook | highlight, link_underline, run_line (index: piece) | highlight markers, link underlines, run lines |
| LcdGauge, LcdPane | reading_text, plain_text | the plain look's text |
| ListView | tile_line (item, index: column) | the tile view's extra text lines |
| MenuStrip | cue_underline (item) | the keyboard-cue underline |
| PieChart | swatch_fill | the legend swatch's fill |
| Plot3DView | axis_label (items tick, title) | axis labels |
| PlotView | face, annotation (item note), crosshair_label, secondary_axis (items top, right), tick_label (item tick), axis_title (item axis) | the plot engine's pieces |
| PropertyList | group_rule (group, index), overlay_thumb | the rule under a group header, the inline scroll thumb |
| Ribbon | application_focus | the File tab's focus ring |
| RichTextBox | bar_divider, code_shade and run_ground (item row, index), text_rule (item run), hint | the bar divider, code and run grounds, underline and strike, the empty field's cue |
| ScrollBar, ScrollableControl | trough (items horizontal, vertical; none for ScrollBar) | the bar's trough |
| Spinner | track (index: dot) | unlit dots |
| StepIndicator | step_number (index: step) | step numbers |
| SweepScope | face | the region's ground |
| TextBox | hint | the empty field's cue |
| Toast | shadow | the drop shadow |
| ToolStripContainer | stamp_well | a stamp's stand-in well without a picture |

## Classes that do not declare

A class that hands its painter to application code cannot promise keyed
parts, and does not declare `paint_declared_parts`: CompositeControl (a
definition's paint hook), DrawingSurface (its paint callback) and NodeCanvas
(a node's body delegate). Their parts are drawn as their routines draw them
and are not compared.
