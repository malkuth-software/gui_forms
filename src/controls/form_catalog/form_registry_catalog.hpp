// Generated from manifests/controls.json by `python3 tools/control_registry.py emit-forms`.
// Do not edit; `python3 tools/control_registry.py emit-forms --check` fails when stale.
// Included only by form_catalog.cpp: every registry type in registry order, with its
// C++ class, its public header, the recipe that adds it to the form schema, and its
// by-function category and purpose (the interface skill's control families).

#pragma once

#include "form_catalog.hpp"

#include "gui_forms/background_worker/background_worker.hpp"
#include "gui_forms/binding/binding/binding.hpp"
#include "gui_forms/binding/binding_context/binding_context.hpp"
#include "gui_forms/binding/binding_source/binding_source.hpp"
#include "gui_forms/commands/color_command/color_command.hpp"
#include "gui_forms/commands/command/command.hpp"
#include "gui_forms/commands/font_command/font_command.hpp"
#include "gui_forms/commands/gallery_command/gallery_command.hpp"
#include "gui_forms/components/about_dialog/about_dialog.hpp"
#include "gui_forms/components/business_card/business_card.hpp"
#include "gui_forms/components/color_dialog/color_dialog.hpp"
#include "gui_forms/components/context_menu/context_menu.hpp"
#include "gui_forms/components/error_provider/error_provider.hpp"
#include "gui_forms/components/folder_browser_dialog/folder_browser_dialog.hpp"
#include "gui_forms/components/help_provider/help_provider.hpp"
#include "gui_forms/components/notify_icon/notify_icon.hpp"
#include "gui_forms/components/open_file_dialog/open_file_dialog.hpp"
#include "gui_forms/components/print_dialog/print_dialog.hpp"
#include "gui_forms/components/ribbon_tool_tip/ribbon_tool_tip.hpp"
#include "gui_forms/components/save_file_dialog/save_file_dialog.hpp"
#include "gui_forms/components/thread_exception_dialog/thread_exception_dialog.hpp"
#include "gui_forms/components/toast_notification/toast_notification.hpp"
#include "gui_forms/components/tool_tip/tool_tip.hpp"
#include "gui_forms/composites/composite_control/composite_control.hpp"
#include "gui_forms/controls/anchored_overlay_layer.hpp"
#include "gui_forms/controls/backstage_view.hpp"
#include "gui_forms/controls/badge.hpp"
#include "gui_forms/controls/binding_navigator.hpp"
#include "gui_forms/controls/block_panel.hpp"
#include "gui_forms/controls/breadcrumb_trail.hpp"
#include "gui_forms/controls/button.hpp"
#include "gui_forms/controls/button_base.hpp"
#include "gui_forms/controls/button_text_box.hpp"
#include "gui_forms/controls/callout.hpp"
#include "gui_forms/controls/card.hpp"
#include "gui_forms/controls/check_box.hpp"
#include "gui_forms/controls/checked_combo_box.hpp"
#include "gui_forms/controls/checked_list_box.hpp"
#include "gui_forms/controls/choice_group.hpp"
#include "gui_forms/controls/color_picker.hpp"
#include "gui_forms/controls/color_value_editor.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/command_bar.hpp"
#include "gui_forms/controls/command_overflow_panel.hpp"
#include "gui_forms/controls/container_control.hpp"
#include "gui_forms/controls/content_surface.hpp"
#include "gui_forms/controls/content_text_editor.hpp"
#include "gui_forms/controls/data_grid_view.hpp"
#include "gui_forms/controls/date_time_picker.hpp"
#include "gui_forms/controls/dial.hpp"
#include "gui_forms/controls/dock_navigator.hpp"
#include "gui_forms/controls/dock_site.hpp"
#include "gui_forms/controls/dock_workspace.hpp"
#include "gui_forms/controls/domain_up_down.hpp"
#include "gui_forms/controls/drawing_surface.hpp"
#include "gui_forms/controls/drop_down_button.hpp"
#include "gui_forms/controls/empty_state.hpp"
#include "gui_forms/controls/expandable_sections.hpp"
#include "gui_forms/controls/flags_value_editor.hpp"
#include "gui_forms/controls/flex_panel.hpp"
#include "gui_forms/controls/flow_layout_panel_compat.hpp"
#include "gui_forms/controls/font_dialog.hpp"
#include "gui_forms/controls/form_layout.hpp"
#include "gui_forms/controls/gauge_base.hpp"
#include "gui_forms/controls/grid_panel.hpp"
#include "gui_forms/controls/group_box.hpp"
#include "gui_forms/controls/h_scroll_bar.hpp"
#include "gui_forms/controls/help_book.hpp"
#include "gui_forms/controls/help_book_system.hpp"
#include "gui_forms/controls/help_book_viewer.hpp"
#include "gui_forms/controls/hosted_document.hpp"
#include "gui_forms/controls/indicator_lamp.hpp"
#include "gui_forms/controls/info_banner.hpp"
#include "gui_forms/controls/label.hpp"
#include "gui_forms/controls/lcd_gauge.hpp"
#include "gui_forms/controls/lcd_pane.hpp"
#include "gui_forms/controls/linear_gauge.hpp"
#include "gui_forms/controls/link_label.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/controls/list_control.hpp"
#include "gui_forms/controls/list_view.hpp"
#include "gui_forms/controls/lookup_combo_box.hpp"
#include "gui_forms/controls/masked_text_box.hpp"
#include "gui_forms/controls/master_detail_view.hpp"
#include "gui_forms/controls/material_panel.hpp"
#include "gui_forms/controls/menu_strip.hpp"
#include "gui_forms/controls/metrics_view.hpp"
#include "gui_forms/controls/modal_layer.hpp"
#include "gui_forms/controls/month_calendar.hpp"
#include "gui_forms/controls/navigation_pane.hpp"
#include "gui_forms/controls/node_canvas.hpp"
#include "gui_forms/controls/numeric_up_down.hpp"
#include "gui_forms/controls/object_view.hpp"
#include "gui_forms/controls/page_strip.hpp"
#include "gui_forms/controls/page_view.hpp"
#include "gui_forms/controls/panel.hpp"
#include "gui_forms/controls/picture_box.hpp"
#include "gui_forms/controls/pie_chart.hpp"
#include "gui_forms/controls/plot3d_view.hpp"
#include "gui_forms/controls/plot_annotation_item.hpp"
#include "gui_forms/controls/plot_axis_item.hpp"
#include "gui_forms/controls/plot_series_item.hpp"
#include "gui_forms/controls/plot_view.hpp"
#include "gui_forms/controls/plot_view_links.hpp"
#include "gui_forms/controls/popup_container_box.hpp"
#include "gui_forms/controls/progress_bar.hpp"
#include "gui_forms/controls/progress_ring.hpp"
#include "gui_forms/controls/property_grid.hpp"
#include "gui_forms/controls/property_list.hpp"
#include "gui_forms/controls/quick_access_toolbar.hpp"
#include "gui_forms/controls/radial_gauge.hpp"
#include "gui_forms/controls/radio_button.hpp"
#include "gui_forms/controls/range_control.hpp"
#include "gui_forms/controls/raster_canvas.hpp"
#include "gui_forms/controls/rating.hpp"
#include "gui_forms/controls/responsive_track_panel.hpp"
#include "gui_forms/controls/ribbon.hpp"
#include "gui_forms/controls/ribbon_color_picker.hpp"
#include "gui_forms/controls/ribbon_font_control.hpp"
#include "gui_forms/controls/ribbon_gallery.hpp"
#include "gui_forms/controls/rich_text_box.hpp"
#include "gui_forms/controls/scaled_group_box.hpp"
#include "gui_forms/controls/scaled_panel.hpp"
#include "gui_forms/controls/scroll_bar.hpp"
#include "gui_forms/controls/scrollable_control.hpp"
#include "gui_forms/controls/search_field.hpp"
#include "gui_forms/controls/seven_segment_display.hpp"
#include "gui_forms/controls/sparkline.hpp"
#include "gui_forms/controls/spinner.hpp"
#include "gui_forms/controls/split_container.hpp"
#include "gui_forms/controls/splitter.hpp"
#include "gui_forms/controls/splitter_panel.hpp"
#include "gui_forms/controls/status_strip.hpp"
#include "gui_forms/controls/step_indicator.hpp"
#include "gui_forms/controls/svg_item.hpp"
#include "gui_forms/controls/sweep_scope.hpp"
#include "gui_forms/controls/tab_control.hpp"
#include "gui_forms/controls/tab_page.hpp"
#include "gui_forms/controls/table_layout_panel_compat.hpp"
#include "gui_forms/controls/task_dialog.hpp"
#include "gui_forms/controls/text_block.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/controls/text_box_base.hpp"
#include "gui_forms/controls/timeline_strip.hpp"
#include "gui_forms/controls/toast.hpp"
#include "gui_forms/controls/toggle_switch.hpp"
#include "gui_forms/controls/token_box.hpp"
#include "gui_forms/controls/tool_strip.hpp"
#include "gui_forms/controls/tool_strip_container.hpp"
#include "gui_forms/controls/tool_strip_panel.hpp"
#include "gui_forms/controls/track_bar.hpp"
#include "gui_forms/controls/tree_list_view.hpp"
#include "gui_forms/controls/tree_view.hpp"
#include "gui_forms/controls/up_down_base.hpp"
#include "gui_forms/controls/user_control.hpp"
#include "gui_forms/controls/v_scroll_bar.hpp"
#include "gui_forms/controls/value_bar.hpp"
#include "gui_forms/controls/virtual_rows_view.hpp"
#include "gui_forms/controls/window_capsule.hpp"
#include "gui_forms/controls/wizard.hpp"
#include "gui_forms/controls/wizard_page.hpp"
#include "gui_forms/feedback/semantic_feedback/semantic_feedback.hpp"
#include "gui_forms/image_list/image_list/image_list.hpp"
#include "gui_forms/live_surface/surface/live_surface.hpp"
#include "gui_forms/surface_root/sub_surface/sub_surface_host.hpp"
#include "gui_forms/timer/timer/timer.hpp"

#include <array>

namespace gui_forms::form_catalog {

inline constexpr std::array<FormCatalogEntry, 166> form_catalog{{
    {"button_base", "ButtonBase", "gui_forms/controls/button_base.hpp", &add_catalog_type<ButtonBase>, CatalogConstruction::stable_id, "Commands", "Shared retained command state machine for pointer, keyboard, mnemonic, semantic, and dialog activation that Button, CheckBox, RadioButton, and LinkLabel specialize."},
    {"button", "Button", "gui_forms/controls/button.hpp", &add_catalog_type<Button>, CatalogConstruction::stable_id, "Commands", "Push button with accept/cancel dialog results, default-button state, and four visual policies."},
    {"drop_down_button", "DropDownButton", "gui_forms/controls/drop_down_button.hpp", &add_catalog_type<DropDownButton>, CatalogConstruction::stable_id, "Commands", "Command button with an explicit disclosure actuator that either routes the whole button to an owned overlay menu or keeps a primary click region beside a trailing split region."},
    {"link_label", "LinkLabel", "gui_forms/controls/link_label.hpp", &add_catalog_type<LinkLabel>, CatalogConstruction::stable_id, "Commands", "Command presented as underlined link text with retained visited state and link semantics."},
    {"command_bar", "CommandBar", "gui_forms/controls/command_bar.hpp", &add_catalog_type<CommandBar>, CatalogConstruction::stable_id, "Commands", "Horizontal row of retained item buttons built from a replaceable CommandItem list that raises one group notification per replacement."},
    {"window_capsule", "WindowCapsule", "gui_forms/controls/window_capsule.hpp", &add_catalog_type<WindowCapsule>, CatalogConstruction::stable_id, "Commands", "A window's controls as one capsule worked by gestures: double click or drag down the left half to maximize or minimize, the question mark for help, drag the right half to move, three clicks to close; the surface window manager's title bar controls and a program's own corner controls."},
    {"text_box", "TextBox", "gui_forms/controls/text_box.hpp", &add_catalog_type<TextBox>, CatalogConstruction::stable_id, "Text editing", "Single- or multiline Unicode editor with directional selection, clipboard and history commands, password projection, bounded input length, suggest and append auto-complete, and ordered text/selection events."},
    {"token_box", "TokenBox", "gui_forms/controls/token_box.hpp", &add_catalog_type<TokenBox>, CatalogConstruction::stable_id, "Text editing", "Text entry whose accepted entries (Enter, a delimiter or an accepted completion) become removable tokens with stable identities, with keyboard selection and removal, a close glyph per token and suggestions from auto-complete."},
    {"search_field", "SearchField", "gui_forms/controls/search_field.hpp", &add_catalog_type<SearchField>, CatalogConstruction::stable_id, "Text editing", "Query field: a search mark, an inner TextBox, a clear mark and a busy strip; raises search_requested after typing pauses or on Enter; a search box to assistive technology."},
    {"button_text_box", "ButtonTextBox", "gui_forms/controls/button_text_box.hpp", &add_catalog_type<ButtonTextBox>, CatalogConstruction::stable_id, "Text editing", "Text field with buttons in its frame at either end (ellipsis, drop-down, close, search or caption): an inner TextBox, buttons kept by stable ID raising button_clicked on click, F4 or Alt+Down; a text box with button children to assistive technology."},
    {"masked_text_box", "MaskedTextBox", "gui_forms/controls/masked_text_box.hpp", &add_catalog_type<MaskedTextBox>, CatalogConstruction::stable_id, "Text editing", "Text box that takes input through a mask (digits, letters, literals, case shifts, culture separators); refused input is reported with its position and reason."},
    {"rich_text_box", "RichTextBox", "gui_forms/controls/rich_text_box.hpp", &add_catalog_type<RichTextBox>, CatalogConstruction::stable_id, "Text editing", "Rich text field whose document is markdown, shown styled in place with its markup dimmed, edited like a multiline text box, formatted from a control bar, and read and written as RTF."},
    {"label", "Label", "gui_forms/controls/label.hpp", &add_catalog_type<Label>, CatalogConstruction::stable_id, "Information display", "Noninteractive text primitive with inherited typography roles, alignment, word wrapping, a bounded line count, and mnemonics."},
    {"text_block", "TextBlock", "gui_forms/controls/text_block.hpp", &add_catalog_type<TextBlock>, CatalogConstruction::stable_id, "Information display", "CSS text leaf for the layout panels: white space collapsing, UAX #14 line breaking, line-height: normal or a set line height, text-align in both directions, no inset, and first and last baselines for flex, grid and block alignment."},
    {"badge", "Badge", "gui_forms/controls/badge.hpp", &add_catalog_type<Badge>, CatalogConstruction::stable_id, "Information display", "Small count or dot: the count, or its maximum and + past it, in an accent pill; a zero count hides unless show_zero; dot mode marks something new without a number."},
    {"indicator_lamp", "IndicatorLamp", "gui_forms/controls/indicator_lamp.hpp", &add_catalog_type<IndicatorLamp>, CatalogConstruction::stable_id, "Information display", "Round lens in a bezel showing off, on or error, with an optional legend; warms up and cools down (at once under reduced motion), lights only its own lens and is never clickable; every theme can show it."},
    {"info_banner", "InfoBanner", "gui_forms/controls/info_banner.hpp", &add_catalog_type<InfoBanner>, CatalogConstruction::stable_id, "Information display", "Message strip across a form or page: a severity icon and keyline, a title and a message, an optional action and a close actuator; a live region to assistive technology."},
    {"empty_state", "EmptyState", "gui_forms/controls/empty_state.hpp", &add_catalog_type<EmptyState>, CatalogConstruction::stable_id, "Information display", "What a list, page or search shows when it has nothing: a picture, a title, a description and an optional action in a centered column; a group to assistive technology."},
    {"toast", "Toast", "gui_forms/controls/toast.hpp", &add_catalog_type<Toast>, CatalogConstruction::stable_id, "Information display", "Brief notice above the bottom of a window: a severity mark, a message, an optional action and a close mark, shown by Window::show_toast for a while; a live region to assistive technology."},
    {"picture_box", "PictureBox", "gui_forms/controls/picture_box.hpp", &add_catalog_type<PictureBox>, CatalogConstruction::stable_id, "Information display", "Noninteractive image presenter over Window-owned generational image resources with the five PictureBoxSizeMode policies and bounded opacity."},
    {"svg_item", "SvgItem", "gui_forms/controls/svg_item.hpp", &add_catalog_type<SvgItem>, CatalogConstruction::stable_id, "Information display", "Displays a retained SVG drawing, or one item of an SVG document at the item's own geometry."},
    {"progress_bar", "ProgressBar", "gui_forms/controls/progress_bar.hpp", &add_catalog_type<ProgressBar>, CatalogConstruction::stable_id, "Information display", "Noninteractive range visualization with continuous, segmented, and marquee modes whose motion follows the Window frame scheduler and reduced-motion policy."},
    {"progress_ring", "ProgressRing", "gui_forms/controls/progress_ring.hpp", &add_catalog_type<ProgressRing>, CatalogConstruction::stable_id, "Information display", "Circular progress indicator of forty dots: lit in proportion to value over maximum, or a turning run while indeterminate, on the window's frame clock with reduced motion honored."},
    {"spinner", "Spinner", "gui_forms/controls/spinner.hpp", &add_catalog_type<Spinner>, CatalogConstruction::stable_id, "Information display", "Indeterminate busy indicator: a ring of twelve dots, three lit, turning while active on the window's frame clock; still under reduced motion; busy to assistive technology."},
    {"sweep_scope", "SweepScope", "gui_forms/controls/sweep_scope.hpp", &add_catalog_type<SweepScope>, CatalogConstruction::stable_id, "Information display", "Read-only level scope from the instruments package: the level drawn as a trace on a graticule, crossed by a sweep line that is a verified effect program on the window's motion clock."},
    {"sparkline", "Sparkline", "gui_forms/controls/sparkline.hpp", &add_catalog_type<Sparkline>, CatalogConstruction::stable_id, "Information display", "Read-only word-sized trend line from the instruments package: the newest values of a ring drawn through the plot primitives, with an optional shaded band and a dot on the newest value."},
    {"plot_view", "PlotView", "gui_forms/controls/plot_view.hpp", &add_catalog_type<PlotView>, CatalogConstruction::stable_id, "Information display", "Retained declarative plot from the plots package: axes, series and annotations declared as item children, with pan, zoom, box zoom, query and point picking, a keyboard point cursor, a figure node with a summary and a table view, and an optional live sub-surface."},
    {"pie_chart", "PieChart", "gui_forms/controls/pie_chart.hpp", &add_catalog_type<PieChart>, CatalogConstruction::stable_id, "Information display", "Pie and doughnut chart from the plots package: slices kept by stable ID in theme series colors, share labels inside or outside, a legend, selection by click or keyboard and a list for accessibility."},
    {"plot3d_view", "Plot3DView", "gui_forms/controls/plot3d_view.hpp", &add_catalog_type<Plot3DView>, CatalogConstruction::stable_id, "Information display", "Retained 3D plot from the plots package: surfaces (CONV-interpolated or as gridded), lines and scatters in a box with back panes, grid, ticks and themed overlay labels, drawn on the CPU by stx_raster3d with a per-pixel depth; turntable rotation, zoom and pan by pointer, wheel and keyboard, and exact per-pixel picking with a coordinate readout."},
    {"plot_axis_item", "PlotAxisItem", "gui_forms/controls/plot_axis_item.hpp", &add_catalog_type<PlotAxisItem>, CatalogConstruction::stable_id, "Information display", "Item child of a PlotView declaring one axis: direction, scale, initial range, title, fitting and following."},
    {"plot_series_item", "PlotSeriesItem", "gui_forms/controls/plot_series_item.hpp", &add_catalog_type<PlotSeriesItem>, CatalogConstruction::stable_id, "Information display", "Item child of a PlotView declaring one series: its kind, legend label, axes and data (copied, a ring, borrowed views, a signal program or a producer's ring channel)."},
    {"plot_annotation_item", "PlotAnnotationItem", "gui_forms/controls/plot_annotation_item.hpp", &add_catalog_type<PlotAnnotationItem>, CatalogConstruction::stable_id, "Information display", "Item child of a PlotView declaring a text label anchored at a data point."},
    {"list_box", "ListBox", "gui_forms/controls/list_box.hpp", &add_catalog_type<ListBox>, CatalogConstruction::stable_id, "Selection from a list", "Virtual-row selector with single, multi-simple, and multi-extended selection policies, stable item identities, and scroll-window projection."},
    {"checked_list_box", "CheckedListBox", "gui_forms/controls/checked_list_box.hpp", &add_catalog_type<CheckedListBox>, CatalogConstruction::stable_id, "Selection from a list", "ListBox with an independently retained three-state check model, cancellable pre-change events, and optional check-on-click."},
    {"combo_box", "ComboBox", "gui_forms/controls/combo_box.hpp", &add_catalog_type<ComboBox>, CatalogConstruction::stable_id, "Selection from a list", "Choice field, noneditable or with an editor (drop_down style), with placeholder projection, keyboard cycling, a transient ListBox overlay, and auto-complete from its items or a custom list."},
    {"tree_view", "TreeView", "gui_forms/controls/tree_view.hpp", &add_catalog_type<TreeView>, CatalogConstruction::stable_id, "Selection from a list", "Flat-model retained tree that paints and publishes only visible rows while item identity and expansion state stay stable for unrealized descendants."},
    {"object_view", "ObjectView", "gui_forms/controls/object_view.hpp", &add_catalog_type<ObjectView>, CatalogConstruction::stable_id, "Selection from a list", "Stable-ID virtual object collection with icon and details projections that owns no per-item controls."},
    {"list_view", "ListView", "gui_forms/controls/list_view.hpp", &add_catalog_type<ListView>, CatalogConstruction::stable_id, "Selection from a list", "Item list with details, list, small-icon and large-icon views, check boxes, column headers that report clicks and resize, and a virtual mode that realizes only visible items."},
    {"tree_list_view", "TreeListView", "gui_forms/controls/tree_list_view.hpp", &add_catalog_type<TreeListView>, CatalogConstruction::stable_id, "Selection from a list", "Tree with tabular columns: nodes kept by stable ID, expand and collapse, sorting within siblings, resizable and movable columns, and only visible rows realized."},
    {"virtual_rows_view", "VirtualRowsView", "gui_forms/controls/virtual_rows_view.hpp", &add_catalog_type<VirtualRowsView>, CatalogConstruction::stable_id, "Selection from a list", "A very large number of owner-drawn rows of varying height on a height index: estimated heights refined lazily as rows are shown, scroll anchoring, only visible rows measured, painted and described."},
    {"data_grid_view", "DataGridView", "gui_forms/controls/data_grid_view.hpp", &add_catalog_type<DataGridView>, CatalogConstruction::stable_id, "Selection from a list", "Grid of text, check box, combo box, button, image and link columns over unbound, virtual or BindingSource rows identified by stable row IDs, with cell or row selection kept by ID, in-place editing and only visible rows realized."},
    {"choice_group", "ChoiceGroup", "gui_forms/controls/choice_group.hpp", &add_catalog_type<ChoiceGroup>, CatalogConstruction::stable_id, "Selection from a list", "Row of retained item buttons that selects exactly one ChoiceItem and exposes the selection as a bindable Value."},
    {"breadcrumb_trail", "BreadcrumbTrail", "gui_forms/controls/breadcrumb_trail.hpp", &add_catalog_type<BreadcrumbTrail>, CatalogConstruction::stable_id, "Selection from a list", "Location instrument whose logical path segments are virtual semantic children and whose exact-path TextBox occupies the row only while editing."},
    {"check_box", "CheckBox", "gui_forms/controls/check_box.hpp", &add_catalog_type<CheckBox>, CatalogConstruction::stable_id, "Value setting", "Two- or three-state selection control with optional automatic cycling, three indicator families, and ordered state events."},
    {"radio_button", "RadioButton", "gui_forms/controls/radio_button.hpp", &add_catalog_type<RadioButton>, CatalogConstruction::stable_id, "Value setting", "Retained checked state with container-scoped named exclusion groups, optional automatic checking, and radio semantics."},
    {"toggle_switch", "ToggleSwitch", "gui_forms/controls/toggle_switch.hpp", &add_catalog_type<ToggleSwitch>, CatalogConstruction::stable_id, "Value setting", "On/off switch for a setting that takes effect at once: a rounded track and thumb, a label and optional state text; a switch to assistive technology."},
    {"range_control", "RangeControl", "gui_forms/controls/range_control.hpp", &add_catalog_type<RangeControl>, CatalogConstruction::stable_id, "Value setting", "Nonvisual retained authority for ordered bounds, a constrained value, small/large changes, and orientation that TrackBar, ProgressBar, and ScrollBar specialize."},
    {"track_bar", "TrackBar", "gui_forms/controls/track_bar.hpp", &add_catalog_type<TrackBar>, CatalogConstruction::stable_id, "Value setting", "Slider over RangeControl with bounded tick frequency, absolute pointer positioning, keyboard movement, and slider semantics."},
    {"rating", "Rating", "gui_forms/controls/rating.hpp", &add_catalog_type<Rating>, CatalogConstruction::stable_id, "Value setting", "Row of stars or pips over RangeControl: a press, drag or the arrow keys set whole or half items, hovering previews, pressing the reached item clears it; a slider with value, minimum and maximum to assistive technology."},
    {"value_bar", "ValueBar", "gui_forms/controls/value_bar.hpp", &add_catalog_type<ValueBar>, CatalogConstruction::stable_id, "Value setting", "Blender-style value bar over RangeControl: a fill or field style, drag-to-scrub within a soft range, click-to-type bounded arithmetic with units within the hard range, snapping and step arrows."},
    {"numeric_up_down", "NumericUpDown", "gui_forms/controls/numeric_up_down.hpp", &add_catalog_type<NumericUpDown>, CatalogConstruction::stable_id, "Value setting", "Composite numeric editor over an owned TextBox and source-private spin buttons with ordered ranges, bounded step and precision, and decimal or hexadecimal formatting."},
    {"domain_up_down", "DomainUpDown", "gui_forms/controls/domain_up_down.hpp", &add_catalog_type<DomainUpDown>, CatalogConstruction::stable_id, "Value setting", "Text field with up and down arrows stepping through an ordered string list; the selection follows the text, with optional wrapping, sorting and a read-only field."},
    {"color_picker", "ColorPicker", "gui_forms/controls/color_picker.hpp", &add_catalog_type<ColorPicker>, CatalogConstruction::stable_id, "Value setting", "Color picker with a saturation-brightness field, a hue track, an optional alpha track and a swatch, picked by pointer drags or the keyboard."},
    {"color_value_editor", "ColorValueEditor", "gui_forms/controls/color_value_editor.hpp", &add_catalog_type<ColorValueEditor>, CatalogConstruction::stable_id, "Value setting", "Compound editor that delegates editing to a real TextBox and adds a checker-backed swatch with canonical #RRGGBBAA conversion."},
    {"flags_value_editor", "FlagsValueEditor", "gui_forms/controls/flags_value_editor.hpp", &add_catalog_type<FlagsValueEditor>, CatalogConstruction::stable_id, "Value setting", "Compact editor for independent-bit enumeration values that opens a real CheckedListBox overlay under Window overlay and focus-scope leases."},
    {"property_grid", "PropertyGrid", "gui_forms/controls/property_grid.hpp", &add_catalog_type<PropertyGrid>, CatalogConstruction::stable_id, "Value setting", "Metadata-driven inspector and editor over one or more selected Controls that projects descriptors into a PropertyList."},
    {"property_list", "PropertyList", "gui_forms/controls/property_list.hpp", &add_catalog_type<PropertyList>, CatalogConstruction::stable_id, "Value setting", "Settings surface over caller-authored stable groups and rows that owns stock or replacement child editors, reset buttons, and one vertical scroll plane."},
    {"date_time_picker", "DateTimePicker", "gui_forms/controls/date_time_picker.hpp", &add_catalog_type<DateTimePicker>, CatalogConstruction::stable_id, "Date setting", "Civil date/time field with validated bounds, four formatting policies, optional check state, and calendar or spin presentation."},
    {"month_calendar", "MonthCalendar", "gui_forms/controls/month_calendar.hpp", &add_catalog_type<MonthCalendar>, CatalogConstruction::stable_id, "Date setting", "One or more month pages for selecting a date or a run of dates, with a date range, today marker, bold dates, week numbers and keyboard navigation."},
    {"panel", "Panel", "gui_forms/controls/panel.hpp", &add_catalog_type<Panel>, CatalogConstruction::stable_id, "Grouping", "Scroll-capable surface primitive with theme-role rendering, explicit background and border overrides, and optional named-group semantics."},
    {"group_box", "GroupBox", "gui_forms/controls/group_box.hpp", &add_catalog_type<GroupBox>, CatalogConstruction::stable_id, "Grouping", "Titled Panel with mnemonic focus routing, caption-aware border painting, and group semantics."},
    {"scaled_group_box", "ScaledGroupBox", "gui_forms/controls/scaled_group_box.hpp", &add_catalog_type<ScaledGroupBox>, CatalogConstruction::stable_id, "Grouping", "GroupBox whose children occupy stable design-space slots arranged proportionally to the current content bounds."},
    {"material_panel", "MaterialPanel", "gui_forms/controls/material_panel.hpp", &add_catalog_type<MaterialPanel>, CatalogConstruction::stable_id, "Grouping", "Content-agnostic container painted with a SurfaceMaterial."},
    {"card", "Card", "gui_forms/controls/card.hpp", &add_catalog_type<Card>, CatalogConstruction::stable_id, "Grouping", "Header/body/footer composition that owns each installed section as an ordinary visual child and returns the detached predecessor on replacement."},
    {"expandable_sections", "ExpandableSections", "gui_forms/controls/expandable_sections.hpp", &add_catalog_type<ExpandableSections>, CatalogConstruction::stable_id, "Grouping", "Stack of captioned sections whose content controls expand and collapse individually or in single-open mode."},
    {"container_control", "ContainerControl", "gui_forms/controls/container_control.hpp", &add_catalog_type<ContainerControl>, CatalogConstruction::stable_id, "Grouping", "ScrollableControl with descendant-scoped active-control authority and inherited validation policy."},
    {"user_control", "UserControl", "gui_forms/controls/user_control.hpp", &add_catalog_type<UserControl>, CatalogConstruction::stable_id, "Grouping", "Authored-container base that distinguishes current attachment from first committed load and counts attachment epochs."},
    {"composite_control", "CompositeControl", "gui_forms/composites/composite_control/composite_control.hpp", &add_catalog_type<CompositeControl>, CatalogConstruction::definition, "Grouping", "A control described by a .control document, made only from its compiled definition, whose parts, properties, rules, children and events the definition declares."},
    {"tab_control", "TabControl", "gui_forms/controls/tab_control.hpp", &add_catalog_type<TabControl>, CatalogConstruction::stable_id, "Grouping", "Owner of TabPage lifetime and selection with per-page focus restoration, tabs on an internal PageStrip (caption-sized, fill or fixed by size mode, scroll and list buttons when they overflow), four header alignments, three appearances, tab images from an ImageList by key or index, and virtual tab semantics."},
    {"page_strip", "PageStrip", "gui_forms/controls/page_strip.hpp", &add_catalog_type<PageStrip>, CatalogConstruction::stable_id, "Grouping", "The tab headers of a borrowed PageSet in one row on any edge (turned labels on the sides): content-sized, fixed or fill tabs with minimum and maximum widths, scroll and list buttons or shrink then a counted list when they overflow, close buttons with frozen widths, modified dots, icon-only pinned tabs, live drag reorder with a claimable drag start, automatic or manual keyboard selection, mnemonics, and tab-list semantics without press."},
    {"page_view", "PageView", "gui_forms/controls/page_view.hpp", &add_catalog_type<PageView>, CatalogConstruction::stable_id, "Grouping", "A PageStrip over the view's own PageSet with the selected page's control below it, in the strip or document preset: per-page focus memory, late content requested on first selection, close requests decided by the owner with Ctrl+F4 and middle click, Ctrl+PageDown and a Ctrl+Tab policy for nesting and docking, optional F6 region, and tab panels linked from their tabs."},
    {"navigation_pane", "NavigationPane", "gui_forms/controls/navigation_pane.hpp", &add_catalog_type<NavigationPane>, CatalogConstruction::stable_id, "Grouping", "Outlook-style navigation pane over its own PageSet: header with collapse, the selected page's control, a grip stepping the large buttons, an overflow icon strip with a configure menu (more, fewer, hidden pages, options event), a collapsed bar with a turned caption opening the content in an overlay, and a state record the program saves."},
    {"dock_site", "DockSite", "gui_forms/controls/dock_site.hpp", &add_catalog_type<DockSite>, CatalogConstruction::stable_id, "Layout", "The docked part of a DockWorkspace in one window: binary splits with 3-unit seams moved by pointer and keyboard within minimums, captioned tool stacks and the document area built from PageView, root-level pins that auto-hide a stack to side tabs on the window's edges with sliding in-window flyouts, the position menu, F6 regions, the Ctrl+Tab navigator, Escape and Shift+Escape, a maximized document area, tool stacks collapsing by priority behind side tabs when the window is too small, and dragging in one window: caption and tab drags with a postage-stamp miniature, position-sensitive targets with quiet tiles over the hovered pane and global edge targets, Ctrl suppression, snap-back, and the keyboard move mode."},
    {"dock_navigator", "DockNavigator", "gui_forms/controls/dock_navigator.hpp", &add_catalog_type<DockNavigator>, CatalogConstruction::stable_id, "Layout", "The two-list Ctrl+Tab switcher of docking: active tool windows beside active files in most-recently-active order, stepping with Tab and the arrows and choosing on the modifier's release, Enter or a press."},
    {"tab_page", "TabPage", "gui_forms/controls/tab_page.hpp", &add_catalog_type<TabPage>, CatalogConstruction::stable_id, "Grouping", "Panel surface owned by a TabControl with bounded caption text and page semantics."},
    {"flex_panel", "FlexPanel", "gui_forms/controls/flex_panel.hpp", &add_catalog_type<FlexPanel>, CatalogConstruction::stable_id, "Layout", "CSS Flexbox container: rows or columns, wrapping lines, grow and shrink with frozen minimums and maximums, justify and align, auto margins, order and right-to-left mirroring."},
    {"grid_panel", "GridPanel", "gui_forms/controls/grid_panel.hpp", &add_catalog_type<GridPanel>, CatalogConstruction::stable_id, "Layout", "CSS Grid container: explicit and implicit tracks, line-based and automatic placement with dense packing, named areas, intrinsic, fixed and flexible track sizing, auto-fill and auto-fit repeats, gaps, box alignment with baselines, and right-to-left mirroring."},
    {"block_panel", "BlockPanel", "gui_forms/controls/block_panel.hpp", &add_catalog_type<BlockPanel>, CatalogConstruction::stable_id, "Layout", "CSS block formatting context: block items stacked with collapsing margins and auto horizontal margins, and runs of inline items broken into line boxes with text-align, a line strut and vertical-align, nested panels sharing margins, and right-to-left lines."},
    {"flow_layout_panel_compat", "FlowLayoutPanelCompat", "gui_forms/controls/flow_layout_panel_compat.hpp", &add_catalog_type<FlowLayoutPanelCompat>, CatalogConstruction::stable_id, "Layout", "For Windows Forms migration, the Windows Forms FlowLayoutPanel: four flow directions, optional wrapping, bounded spacing, per-child margins and stable flow breaks; use FlexPanel for new work."},
    {"table_layout_panel_compat", "TableLayoutPanelCompat", "gui_forms/controls/table_layout_panel_compat.hpp", &add_catalog_type<TableLayoutPanelCompat>, CatalogConstruction::stable_id, "Layout", "For Windows Forms migration, the Windows Forms TableLayoutPanel: bounded rows and columns, absolute/percent/auto tracks, explicit or automatic placement and row/column spans; use GridPanel for new work."},
    {"responsive_track_panel", "ResponsiveTrackPanel", "gui_forms/controls/responsive_track_panel.hpp", &add_catalog_type<ResponsiveTrackPanel>, CatalogConstruction::stable_id, "Layout", "Track-based container that places each child in one authored track and collapses tracks as an effective-layout state without changing author visibility."},
    {"form_layout", "FormLayout", "gui_forms/controls/form_layout.hpp", &add_catalog_type<FormLayout>, CatalogConstruction::stable_id, "Layout", "Panel of labeled rows: a caption column sized to the widest caption (or a fixed width) beside a column of controls, with captions naming their controls."},
    {"scaled_panel", "ScaledPanel", "gui_forms/controls/scaled_panel.hpp", &add_catalog_type<ScaledPanel>, CatalogConstruction::stable_id, "Layout", "Panel that maps caller-authored design-space child rectangles into the current content bounds while retaining slot identity independently of child order."},
    {"split_container", "SplitContainer", "gui_forms/controls/split_container.hpp", &add_catalog_type<SplitContainer>, CatalogConstruction::stable_id, "Layout", "Two-pane allocation container with bounded splitter distance, fixed-pane resize preservation, pointer and keyboard seam input, and collapse."},
    {"splitter_panel", "SplitterPanel", "gui_forms/controls/splitter_panel.hpp", &add_catalog_type<SplitterPanel>, CatalogConstruction::stable_id, "Layout", "Allocated pane surface owned by SplitContainer that paints its own background from committed bounds."},
    {"splitter", "Splitter", "gui_forms/controls/splitter.hpp", &add_catalog_type<Splitter>, CatalogConstruction::stable_id, "Layout", "Windows Forms migration facade: a bar docked after a docked sibling that resizes it by dragging, within MinSize and MinExtra, over the dock layout; new code uses SplitContainer."},
    {"command_overflow_panel", "CommandOverflowPanel", "gui_forms/controls/command_overflow_panel.hpp", &add_catalog_type<CommandOverflowPanel>, CatalogConstruction::stable_id, "Layout", "Horizontal command-group container that owns only layout collapse and the overflow actuator's availability while command authority stays with the consumer."},
    {"master_detail_view", "MasterDetailView", "gui_forms/controls/master_detail_view.hpp", &add_catalog_type<MasterDetailView>, CatalogConstruction::stable_id, "Layout", "Content-agnostic master/detail shell with responsive presentation, a draggable and keyboard-operable splitter, and focus transfer on collapse."},
    {"scrollable_control", "ScrollableControl", "gui_forms/controls/scrollable_control.hpp", &add_catalog_type<ScrollableControl>, CatalogConstruction::stable_id, "Scrolling", "Retained scrolling state machine with overflow discovery, viewport rectangles, two axis policies, wheel/track/thumb interaction, and virtual scrollbar semantics."},
    {"scroll_bar", "ScrollBar", "gui_forms/controls/scroll_bar.hpp", &add_catalog_type<ScrollBar>, CatalogConstruction::stable_id, "Scrolling", "RangeControl with bounded button and thumb geometry, proportional thumb allocation, drag and track interaction, and retained auto-repeat."},
    {"h_scroll_bar", "HScrollBar", "gui_forms/controls/h_scroll_bar.hpp", &add_catalog_type<HScrollBar>, CatalogConstruction::stable_id, "Scrolling", "Explicit horizontal ScrollBar leaf type."},
    {"v_scroll_bar", "VScrollBar", "gui_forms/controls/v_scroll_bar.hpp", &add_catalog_type<VScrollBar>, CatalogConstruction::stable_id, "Scrolling", "Explicit vertical ScrollBar leaf type."},
    {"timeline_strip", "TimelineStrip", "gui_forms/controls/timeline_strip.hpp", &add_catalog_type<TimelineStrip>, CatalogConstruction::stable_id, "Scrolling", "Labels beside a scroll bar at their content positions (dates, section names), pushed by the subject; follows only the bar's range and value, and shows the section at the thumb while dragging."},
    {"menu_strip", "MenuStrip", "gui_forms/controls/menu_strip.hpp", &add_catalog_type<MenuStrip>, CatalogConstruction::stable_id, "Menus and commands", "Top-level application menu bar whose active menu is presented by ContextMenu as a separate overlay root bound to shared Command instances."},
    {"tool_strip", "ToolStrip", "gui_forms/controls/tool_strip.hpp", &add_catalog_type<ToolStrip>, CatalogConstruction::stable_id, "Menus and commands", "Command strip of buttons, labels, separators, drop-down and split buttons laid out as an item system, with an overflow menu for items that do not fit."},
    {"ribbon_font_control", "RibbonFontControl", "gui_forms/controls/ribbon_font_control.hpp", &add_catalog_type<RibbonFontControl>, CatalogConstruction::stable_id, "Menus and commands", "Ribbon font control: a family list and a size list choosing one font through a FontCommand, hosted in a Ribbon or standalone."},
    {"ribbon_color_picker", "RibbonColorPicker", "gui_forms/controls/ribbon_color_picker.hpp", &add_catalog_type<RibbonColorPicker>, CatalogConstruction::stable_id, "Menus and commands", "Ribbon drop-down color picker: a split button that applies its color, and a palette overlay of Automatic, palette and recent colors, through a ColorCommand."},
    {"backstage_view", "BackstageView", "gui_forms/controls/backstage_view.hpp", &add_catalog_type<BackstageView>, CatalogConstruction::stable_id, "Menus and commands", "The File tab's full page: a column of fast commands and topics beside the selected topic's page, opened by a Ribbon over everything below its tab row."},
    {"ribbon_gallery", "RibbonGallery", "gui_forms/controls/ribbon_gallery.hpp", &add_catalog_type<RibbonGallery>, CatalogConstruction::stable_id, "Menus and commands", "Ribbon gallery of image items in categories, in the ribbon with scroll and more buttons or as a drop-down overlay, with live preview through a GalleryCommand and only visible rows realized."},
    {"status_strip", "StatusStrip", "gui_forms/controls/status_strip.hpp", &add_catalog_type<StatusStrip>, CatalogConstruction::stable_id, "Menus and commands", "Status bar laid out as a ToolStrip that never overflows, with spring labels sharing the free width and a sizing grip."},
    {"quick_access_toolbar", "QuickAccessToolbar", "gui_forms/controls/quick_access_toolbar.hpp", &add_catalog_type<QuickAccessToolbar>, CatalogConstruction::stable_id, "Menus and commands", "Ribbon Quick Access Toolbar: a ToolStrip of flat command buttons with a customize menu that shows or hides each declared command and records the toolbar's placement above or below the ribbon."},
    {"tool_strip_panel", "ToolStripPanel", "gui_forms/controls/tool_strip_panel.hpp", &add_catalog_type<ToolStripPanel>, CatalogConstruction::stable_id, "Menus and commands", "Band along one edge that stacks joined ToolStrips in rows (top, bottom) or vertical columns (left, right), as thick as its strips."},
    {"tool_strip_container", "ToolStripContainer", "gui_forms/controls/tool_strip_container.hpp", &add_catalog_type<ToolStripContainer>, CatalogConstruction::stable_id, "Menus and commands", "Four ToolStripPanels around a content panel; the edge panels take the room their strips need and the content takes the rest."},
    {"binding_navigator", "BindingNavigator", "gui_forms/controls/binding_navigator.hpp", &add_catalog_type<BindingNavigator>, CatalogConstruction::stable_id, "Menus and commands", "ToolStrip that moves through a BindingSource with first, previous, position, count, next, last, add and delete, each a shared Command enabled by the source's position, count and permissions."},
    {"ribbon", "Ribbon", "gui_forms/controls/ribbon.hpp", &add_catalog_type<Ribbon>, CatalogConstruction::stable_id, "Menus and commands", "Office 2010-style ribbon: File tab and core tabs over a command plane of captioned groups with dialog launchers and command records bound to shared Commands, hosted editors and galleries, adaptive scaling by group layouts and a reduction order (collapsed groups open in an overlay, scrolling below the narrowest layout), the document-area hide rule, contextual tab sets tinted from the accent ramp with built-in selection rules, application modes, and minimizing by a click on the selected tab."},
    {"context_menu", "ContextMenu", "gui_forms/components/context_menu/context_menu.hpp", &add_catalog_type<ContextMenu>, CatalogConstruction::stable_id, "Menus and commands", "Overlay-menu controller whose rows are temporary overlay presentations over stable MenuItemSpec identities and bound Commands."},
    {"dock_workspace", "DockWorkspace", "gui_forms/controls/dock_workspace.hpp", &add_catalog_type<DockWorkspace>, CatalogConstruction::stable_id, "Components", "Docking workspace component: owns the DockLayout, the panel registrations with lazy factories and their content, and the active panel and active document tracks with their histories, named on the window's command routing chain; asks the program before documents close at the user's request (each or combined, cancellable and deferrable); saves and restores the layout on live windows, and keeps named layouts for the program to save."},
    {"command", "Command", "gui_forms/commands/command/command.hpp", &add_catalog_type<Command>, CatalogConstruction::stable_id, "Menus and commands", "Shared retained authority for menu, shortcut, context, semantic, and test surfaces with validated UTF-8 state and enabled-only invocation."},
    {"font_command", "FontCommand", "gui_forms/commands/font_command/font_command.hpp", &add_catalog_type<FontCommand>, CatalogConstruction::stable_id, "Menus and commands", "Value command of a font control: shares identity and state with a Command and carries a font family and size."},
    {"color_command", "ColorCommand", "gui_forms/commands/color_command/color_command.hpp", &add_catalog_type<ColorCommand>, CatalogConstruction::stable_id, "Menus and commands", "Value command of a color picker: shares identity and state with a Command and carries a color, or Automatic, and the recent colors."},
    {"gallery_command", "GalleryCommand", "gui_forms/commands/gallery_command/gallery_command.hpp", &add_catalog_type<GalleryCommand>, CatalogConstruction::stable_id, "Menus and commands", "Value command of a gallery: shares identity and state with a Command, carries the chosen item, and raises preview and cancel-preview events."},
    {"anchored_overlay_layer", "AnchoredOverlayLayer", "gui_forms/controls/anchored_overlay_layer.hpp", &add_catalog_type<AnchoredOverlayLayer>, CatalogConstruction::stable_id, "Dialogs and overlays", "Full-client overlay that owns one retained overlay content subtree, re-resolves anchored bounds on resize, and reports click-away and Escape requests."},
    {"font_dialog", "FontDialog", "gui_forms/controls/font_dialog.hpp", &add_catalog_type<FontDialog>, CatalogConstruction::stable_id, "Dialogs and overlays", "In-window owned dialog choosing a bundled face by role, a style the face has, and a size, with a preview and Apply, OK and Cancel; returns a FontSpec."},
    {"print_dialog", "PrintDialog", "gui_forms/components/print_dialog/print_dialog.hpp", &add_catalog_type<PrintDialog>, CatalogConstruction::stable_id, "Dialogs and overlays", "Printing for every program: prints a program's sheets through the host's print facility, with the host's native dialog where it has one and GUI.Forms' in-window print settings panel (paper, margins, orientation, printer, copies) where it does not; reports the result through closed."},
    {"task_dialog", "TaskDialog", "gui_forms/controls/task_dialog.hpp", &add_catalog_type<TaskDialog>, CatalogConstruction::stable_id, "Dialogs and overlays", "In-window owned message dialog of TaskDialogPage pages: heading, text, icon, standard and custom buttons, radio buttons, a verification check box, an expander, a footnote and a progress bar, with navigation between pages."},
    {"thread_exception_dialog", "ThreadExceptionDialog", "gui_forms/components/thread_exception_dialog/thread_exception_dialog.hpp", &add_catalog_type<ThreadExceptionDialog>, CatalogConstruction::stable_id, "Dialogs and overlays", "The dialog for an exception the application did not handle: a TaskDialog preset with the error icon, the message, details behind an expander, and Continue and Quit, returned as cancel and abort."},
    {"lcd_gauge", "LcdGauge", "gui_forms/controls/lcd_gauge.hpp", &add_catalog_type<LcdGauge>, CatalogConstruction::stable_id, "Information display", "Needle gauge on an LCD's pearly film: a smooth liquid-crystal scale with its close shadow and a full pressure-gauge needle casting tight and long shadows, under scattered window glass; its lamp adds light on the film (off, on, timed, slow blink, flash; reduced motion steadies it), all numbers the theme's."},
    {"lcd_pane", "LcdPane", "gui_forms/controls/lcd_pane.hpp", &add_catalog_type<LcdPane>, CatalogConstruction::stable_id, "Information display", "Reflective dot-matrix LCD pane, as on a pager: text set onto a dot grid in Portsmouth Mono by the over-half rule, icon and bar dots under it, dots shadowing a pearly film behind glass; its lamp adds light on the film (off, on, timed, slow blink, flash; reduced motion steadies it), all numbers the theme's."},
    {"seven_segment_display", "SevenSegmentDisplay", "gui_forms/controls/seven_segment_display.hpp", &add_catalog_type<SevenSegmentDisplay>, CatalogConstruction::stable_id, "Information display", "Read-only seven-segment readout from the instruments package: digits, hexadecimal and the letters a cell can form, decimal points and colons, right-aligned in a fixed or fitted number of cells, unlit segments drawn faintly."},
    {"gauge_base", "GaugeBase", "gui_forms/controls/gauge_base.hpp", &add_catalog_type<GaugeBase>, CatalogConstruction::stable_id, "Information display", "Shared read-only gauge authority from the instruments package: a RangeControl value with scale marks, units, decimals and low and high alarm limits, a meter to assistive technology, that LinearGauge and RadialGauge draw."},
    {"linear_gauge", "LinearGauge", "gui_forms/controls/linear_gauge.hpp", &add_catalog_type<LinearGauge>, CatalogConstruction::stable_id, "Information display", "Bar gauge from the instruments package: the value filling a horizontal or vertical scale with marks, alarm segments along it and the value as text at its end."},
    {"radial_gauge", "RadialGauge", "gui_forms/controls/radial_gauge.hpp", &add_catalog_type<RadialGauge>, CatalogConstruction::stable_id, "Information display", "Dial gauge from the instruments package: the value lighting a 270-degree scale arc with marks, alarm segments and a needle, the value as text below the center."},
    {"dial", "Dial", "gui_forms/controls/dial.hpp", &add_catalog_type<Dial>, CatalogConstruction::stable_id, "Value setting", "Rotary knob from the instruments package: a RangeControl value set by turning, dragging or the TrackBar keys over a 270-degree scale, a slider to assistive technology."},
    {"step_indicator", "StepIndicator", "gui_forms/controls/step_indicator.hpp", &add_catalog_type<StepIndicator>, CatalogConstruction::stable_id, "Information display", "Row of numbered steps joined by connectors, completed steps checked and the current step highlighted, a press on a completed step reported for going back."},
    {"wizard", "Wizard", "gui_forms/controls/wizard.hpp", &add_catalog_type<Wizard>, CatalogConstruction::stable_id, "Grouping", "Guided sequence of WizardPage children shown one at a time, with the page's title and description, a step indicator, Back, Next or Finish and Cancel, and a cancellable page_changing."},
    {"wizard_page", "WizardPage", "gui_forms/controls/wizard_page.hpp", &add_catalog_type<WizardPage>, CatalogConstruction::stable_id, "Grouping", "One page of a Wizard: a Panel with the title and description the wizard shows and can_advance, the gate on its Next button."},
    {"callout", "Callout", "gui_forms/controls/callout.hpp", &add_catalog_type<Callout>, CatalogConstruction::stable_id, "Dialogs and overlays", "Non-modal teaching callout at a target control: a card with a beak pointing at the target, a title, wrapped text, a close mark and an optional action, placed below or above the target in an overlay, with optional light dismiss."},
    {"modal_layer", "ModalLayer", "gui_forms/controls/modal_layer.hpp", &add_catalog_type<ModalLayer>, CatalogConstruction::stable_id, "Dialogs and overlays", "In-window modal layer: any control shown centered over a scrim dimming its owner's window, taking every press outside it and holding focus, closed with a DialogResult through a cancellable closing."},
    {"lookup_combo_box", "LookupComboBox", "gui_forms/controls/lookup_combo_box.hpp", &add_catalog_type<LookupComboBox>, CatalogConstruction::stable_id, "Selection from a list", "Multi-column lookup: a drop-down field choosing a row by key and showing one of its cells, with a headed list of every column filtered by typing."},
    {"popup_container_box", "PopupContainerBox", "gui_forms/controls/popup_container_box.hpp", &add_catalog_type<PopupContainerBox>, CatalogConstruction::stable_id, "Selection from a list", "Drop-down field whose popup is any control the application gives it (a calendar, a tree, a small form) in an anchored overlay; closed as accepted or cancelled by the application, a click away or Escape; a combo box to assistive technology."},
    {"checked_combo_box", "CheckedComboBox", "gui_forms/controls/checked_combo_box.hpp", &add_catalog_type<CheckedComboBox>, CatalogConstruction::stable_id, "Selection from a list", "Drop-down field whose list has a tick box on each item: items kept by stable ID, the checked items' texts joined in the field, each change applied at once; a combo box over a check list to assistive technology."},
    {"about_dialog", "AboutDialog", "gui_forms/components/about_dialog/about_dialog.hpp", &add_catalog_type<AboutDialog>, CatalogConstruction::stable_id, "Dialogs and overlays", "An application's About box: a TaskDialog preset with the information icon, the product and version, description and copyright, credits behind an expander, and OK."},
    {"folder_browser_dialog", "FolderBrowserDialog", "gui_forms/components/folder_browser_dialog/folder_browser_dialog.hpp", &add_catalog_type<FolderBrowserDialog>, CatalogConstruction::stable_id, "Dialogs and overlays", "The host's dialog for choosing a folder, with a description and a starting folder, shown modally through HostServices."},
    {"color_dialog", "ColorDialog", "gui_forms/components/color_dialog/color_dialog.hpp", &add_catalog_type<ColorDialog>, CatalogConstruction::stable_id, "Dialogs and overlays", "The host's dialog for choosing a color, opaque unless alpha is allowed, shown modally through HostServices."},
    {"tool_tip", "ToolTip", "gui_forms/components/tool_tip/tool_tip.hpp", &add_catalog_type<ToolTip>, CatalogConstruction::stable_id, "Dialogs and overlays", "Nonvisual provider that maps Controls to tooltip text and presents a retained, input-transparent overlay owned by each target."},
    {"ribbon_tool_tip", "RibbonToolTip", "gui_forms/components/ribbon_tool_tip/ribbon_tool_tip.hpp", &add_catalog_type<RibbonToolTip>, CatalogConstruction::stable_id, "Dialogs and overlays", "Nonvisual provider of enhanced tooltips on controls and ToolStrip items: title, description, shortcut, image, a disabled command's reason, and an F1 help topic reported as an event."},
    {"drawing_surface", "DrawingSurface", "gui_forms/controls/drawing_surface.hpp", &add_catalog_type<DrawingSurface>, CatalogConstruction::stable_id, "Drawing", "Owner-render surface configured through the renderer-neutral Painter vocabulary without a Control subclass."},
    {"raster_canvas", "RasterCanvas", "gui_forms/controls/raster_canvas.hpp", &add_catalog_type<RasterCanvas>, CatalogConstruction::stable_id, "Drawing", "Viewport over an owned GUI.Drawing bitmap that handles presentation, coordinate transforms, resource synchronization, and local invalidation."},
    {"node_canvas", "NodeCanvas", "gui_forms/controls/node_canvas.hpp", &add_catalog_type<NodeCanvas>, CatalogConstruction::stable_id, "Drawing", "Pannable, deeply zoomable editor over a node graph: level of detail, the grid, nodes with ports and lamps, magnetic soft or routed links, marquee and keyboard selection, grid-snapped moves as single undo steps, and an application-hosted editor."},
    {"live_surface", "LiveSurface", "gui_forms/live_surface/surface/live_surface.hpp", &add_catalog_type<LiveSurface>, CatalogConstruction::stable_id, "Drawing", "Latest-frame surface where a producer publishes complete frame candidates and painters acquire only the newest immutable one."},
    {"sub_surface_host", "SubSurfaceHost", "gui_forms/surface_root/sub_surface/sub_surface_host.hpp", &add_catalog_type<SubSurfaceHost>, CatalogConstruction::stable_id, "Drawing", "Region control that runs one threaded sub-surface with its own retained tree, sizes and reconfigures it, composes its LiveSurface frames into the window, and forwards input and keyboard focus to it."},
    {"content_surface", "ContentSurface", "gui_forms/controls/content_surface.hpp", &add_catalog_type<ContentSurface>, CatalogConstruction::stable_id, "Drawing", "Region whose finished frames a consumer renders and publishes from its own execution context; every frame is validated, a missed-frame watchdog marks it stale while the last good frame stays, and the consumer supplies its semantic text."},
    {"hosted_document", "HostedDocument", "gui_forms/controls/hosted_document.hpp", &add_catalog_type<HostedDocument>, CatalogConstruction::stable_id, "Drawing", "Document of a frame program that is another GUI.Forms program in its own process: shows its primary window as content and its popups, menus and modal windows as the frame's overlays and sheets; forwards keys in order with unhandled ones returned, answers its requests, stitches its semantic trees and menu, and ends only that program on a crash, hang or breach."},
    {"content_text_editor", "ContentTextEditor", "gui_forms/controls/content_text_editor.hpp", &add_catalog_type<ContentTextEditor>, CatalogConstruction::stable_id, "Drawing", "Editable text a consumer lays out and renders with its own engine and fonts, while GUI.Forms keeps the caret, selection, keys, input methods, undo, clipboard and accessibility; every layout and frame is validated."},
    {"metrics_view", "MetricsView", "gui_forms/controls/metrics_view.hpp", &add_catalog_type<MetricsView>, CatalogConstruction::stable_id, "Diagnostics", "View over the structured Window metrics snapshot."},
    {"plot_link_group", "PlotLinkGroup", "gui_forms/controls/plot_view_links.hpp", &add_catalog_type<PlotLinkGroup>, CatalogConstruction::stable_id, "Components", "Component that keeps the x, y or both axes of its member PlotViews on one range, following each member's pan and zoom."},
    {"timer", "Timer", "gui_forms/timer/timer/timer.hpp", &add_catalog_type<Timer>, CatalogConstruction::stable_id, "Components", "Timer whose callbacks are serialized with input, layout, and paint on the owning Window's UI thread and whose late ticks are coalesced."},
    {"background_worker", "BackgroundWorker", "gui_forms/background_worker/background_worker.hpp", &add_catalog_type<BackgroundWorker>, CatalogConstruction::stable_id, "Components", "Runs one work function at a time on a gui_forms Worker thread and delivers progress and completion on its window's UI thread through the dispatcher, with cooperative cancellation."},
    {"notify_icon", "NotifyIcon", "gui_forms/components/notify_icon/notify_icon.hpp", &add_catalog_type<NotifyIcon>, CatalogConstruction::stable_id, "Components", "Icon in the desktop's notification area (Windows tray, macOS status item, X11 system tray) with a tooltip, clicks, a native context menu and notification text, each refused explicitly where the host lacks the capability."},
    {"toast_notification", "ToastNotification", "gui_forms/components/toast_notification/toast_notification.hpp", &add_catalog_type<ToastNotification>, CatalogConstruction::stable_id, "Components", "Desktop notification shown by the platform's own notification service (macOS UNUserNotificationCenter, Windows toasts, freedesktop notifications) with activated, dismissed and failed events, refused explicitly where the host lacks the capability and compiled out of high-integrity builds."},
    {"open_file_dialog", "OpenFileDialog", "gui_forms/components/open_file_dialog/open_file_dialog.hpp", &add_catalog_type<OpenFileDialog>, CatalogConstruction::stable_id, "Components", "The host's dialog for choosing existing files, with a Windows Forms filter string, multiple selection and a cancellable file_ok, shown modally through HostServices."},
    {"save_file_dialog", "SaveFileDialog", "gui_forms/components/save_file_dialog/save_file_dialog.hpp", &add_catalog_type<SaveFileDialog>, CatalogConstruction::stable_id, "Dialogs and overlays", "The host's dialog for choosing where to save a file, with a Windows Forms filter string, a default extension, an overwrite prompt and a cancellable file_ok, shown modally through HostServices."},
    {"image_list", "ImageList", "gui_forms/image_list/image_list/image_list.hpp", &add_catalog_type<ImageList>, CatalogConstruction::stable_id, "Components", "Ordered, keyed collection of PNG-sourced Window image resources with density and state variants and atomic mutation."},
    {"error_provider", "ErrorProvider", "gui_forms/components/error_provider/error_provider.hpp", &add_catalog_type<ErrorProvider>, CatalogConstruction::stable_id, "Components", "Validation adornment provider that projects error text onto the target semantic node and gives each visible target an independent overlay glyph."},
    {"help_provider", "HelpProvider", "gui_forms/components/help_provider/help_provider.hpp", &add_catalog_type<HelpProvider>, CatalogConstruction::stable_id, "Components", "Policy-free help provider that retains authored metadata and routes F1 and pointer help requests to the consumer."},
    {"help_book", "HelpBook", "gui_forms/controls/help_book.hpp", &add_catalog_type<HelpBook>, CatalogConstruction::stable_id, "Information display", "Paper pane showing one help page: title, markdown body with callouts and collapsible sections, topic, popup and external links, keyboard link stops, and a print layout."},
    {"help_book_viewer", "HelpBookViewer", "gui_forms/controls/help_book_viewer.hpp", &add_catalog_type<HelpBookViewer>, CatalogConstruction::stable_id, "Information display", "Three-pane help viewer: toolbar, Contents, Index, Search and Bookmarks tabs and a HelpBook, with history and contents sync, over one compiled helpbook section."},
    {"help_book_system", "HelpBookSystem", "gui_forms/controls/help_book_system.hpp", &add_catalog_type<HelpBookSystem>, CatalogConstruction::stable_id, "Components", "The program's help: catalog of help fields, helpbook compile, F1 walking up to the window page, What's This, window cards, paper popups and the help window; external links go to the program."},
    {"semantic_feedback", "SemanticFeedback", "gui_forms/feedback/semantic_feedback/semantic_feedback.hpp", &add_catalog_type<SemanticFeedback>, CatalogConstruction::stable_id, "Components", "Turns one-shot application transitions into bounded, traceable host cues."},
    {"binding", "Binding", "gui_forms/binding/binding/binding.hpp", &add_catalog_type<Binding>, CatalogConstruction::stable_id, "Components", "Connects one Control property to one BindingSource field with validated conversion, update timing, and error routing."},
    {"binding_source", "BindingSource", "gui_forms/binding/binding_source/binding_source.hpp", &add_catalog_type<BindingSource>, CatalogConstruction::stable_id, "Components", "Owns stable rows, currency, edit snapshots, list and error events, and the active Bindings for one Window."},
    {"binding_context", "BindingContext", "gui_forms/binding/binding_context/binding_context.hpp", &add_catalog_type<BindingContext>, CatalogConstruction::stable_id, "Components", "Window-scoped weak membership and disposal subscriptions for BindingSources."},
    {"text_box_base", "TextBoxBase", "gui_forms/controls/text_box_base.hpp", &add_catalog_type<TextBoxBase>, CatalogConstruction::stable_id, "Text editing", "Abstract base of the text-editing controls (TextBox, MaskedTextBox, RichTextBox), as Windows Forms names it; it adds nothing to Panel until a member is common to all three."},
    {"list_control", "ListControl", "gui_forms/controls/list_control.hpp", &add_catalog_type<ListControl>, CatalogConstruction::stable_id, "Selection from a list", "Abstract base of the list controls (ListBox, CheckedListBox, ComboBox), as Windows Forms names it; it adds nothing to Panel until a member is common to them."},
    {"up_down_base", "UpDownBase", "gui_forms/controls/up_down_base.hpp", &add_catalog_type<UpDownBase>, CatalogConstruction::stable_id, "Value setting", "Abstract base of the up-down controls (NumericUpDown, DomainUpDown), as Windows Forms names it: the edit field and spin column both own."},
    {"business_card", "BusinessCard", "gui_forms/components/business_card/business_card.hpp", &add_catalog_type<BusinessCard>, CatalogConstruction::stable_id, "Dialogs and overlays", "The program's business card, one for every GUI.Forms program: the identity's vendor, product, version and website on a flat themed card, lying on a page or held in the hand over the window; D held with a secondary press on the vendor name toggles the diagnostic overlay."},
}};

} // namespace gui_forms::form_catalog
