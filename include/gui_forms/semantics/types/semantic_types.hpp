#pragma once

#include "gui_forms/detail/lifetime_attributes.hpp"
#include "gui_forms/events/input_events/input_events.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/text/types/text_types.hpp"
#include "gui_forms/types.hpp"

#include <stxlib/optional.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// Semantic roles (design language 8.5). split_button (a button with a
// separate menu arrow) and menu_button (a button that opens a menu) were
// admitted with the ribbon plan; pane (a tool
// panel or another F6 region) and tab_panel (the content a tab shows) with
// the docking plan. The stage A
// vocabulary admitted tree and tree_item (a
// hierarchy of items), table, row, cell, column_header and row_header (a
// grid of cells), tree_grid (a table whose rows are tree items), dialog,
// status_bar, and live_region (a region whose changes are announced, owner
// decision DK-51). meter (W-5; the 0.5 closure's ruling 2 admits the
// instrument vocabulary only) is a read-only reading within a known range,
// such as a level, a gauge or a scope: unlike progress_bar it measures, it
// does not report a task's progress. toggle_switch (W-4; a ToggleSwitch,
// on or off at once, named so because `switch` is a C++ keyword) and
// search_box (W-4; a SearchField, a text box whose text is a query) are
// specializations: a host without a mapping of its own publishes them as
// their fallbacks, check_box and text_box (semantic_role_fallback), and
// both act as their fallbacks do. figure (IMGUI_IMPLOT_STUDY B.4) is a
// plot or chart: an image whose description summarizes the data it shows,
// with a keyboard point cursor and a table companion; its fallback is
// image. `count` is not a role; it sizes tables over the roles.
enum class SemanticRole : std::uint8_t {
    generic, group, static_text, button, check_box, radio_button, link,
    text_box, list, list_item, check_list_item, combo_box, slider,
    scroll_bar, progress_bar, image, tab_group, tab, split_pane,
    numeric_field, tool_tip, date_picker, calendar, date_cell, property_grid,
    property_group, property_row, menu_bar, menu_bar_item, menu, menu_item,
    separator, toolbar, radio_group, split_button, menu_button, pane,
    tab_panel, tree, tree_item, table, row, cell, column_header, row_header,
    tree_grid, dialog, status_bar, live_region, meter, toggle_switch, search_box,
    figure, document, heading, count,
};

inline constexpr std::size_t semantic_role_count = static_cast<std::size_t>(SemanticRole::count);

// The role `role` specializes, which a host without a mapping for `role`
// publishes, and whose behavior (patterns, interfaces, checked value and
// text) `role` shares: check_box for toggle_switch, text_box for
// search_box, image for figure, pane for document (a read-only page of
// text, such as a help page) and static_text for heading (a heading in a
// document, with its level in SemanticNode::level). Every other role is its
// own fallback.
[[nodiscard]] constexpr SemanticRole semantic_role_fallback(SemanticRole role) noexcept {
    if (role == SemanticRole::toggle_switch) {
        return SemanticRole::check_box;
    }
    if (role == SemanticRole::search_box) {
        return SemanticRole::text_box;
    }
    if (role == SemanticRole::figure) {
        return SemanticRole::image;
    }
    if (role == SemanticRole::document) {
        return SemanticRole::pane;
    }
    if (role == SemanticRole::heading) {
        return SemanticRole::static_text;
    }
    // Every other role is its own fallback.
    return role;
}

enum class SemanticState : std::uint32_t {
    none = 0,
    enabled = 1U << 0U,
    visible = 1U << 1U,
    // The node's control can take focus, or a control the node hides (one
    // that publishes no node of its own, such as a composite's inner editor)
    // can; focused likewise covers focus on such a hidden control.
    focusable = 1U << 2U,
    focused = 1U << 3U,
    selected = 1U << 4U,
    checked = 1U << 5U,
    mixed = 1U << 6U,
    read_only = 1U << 7U,
    expanded = 1U << 8U,
    busy = 1U << 9U,
    protected_content = 1U << 10U,
    invalid = 1U << 11U,
    // Admitted with the stage A vocabulary (12.13): the node can be checked
    // (a check box, a toggle button, a checkable menu item, a docking pin),
    // whether or not it is now; it selects more than one of its items at a
    // time.
    checkable = 1U << 12U,
    multiselectable = 1U << 13U,
    // A form field the user must fill in before the form is accepted
    // (gui-study item 5). invalid says the value is wrong; required says a
    // value is wanted, whether or not one is there.
    required = 1U << 14U,
};

// Every semantic state, in bit order, for tables and the schema export.
inline constexpr SemanticState semantic_states[] = {
    SemanticState::enabled, SemanticState::visible, SemanticState::focusable,
    SemanticState::focused, SemanticState::selected, SemanticState::checked,
    SemanticState::mixed, SemanticState::read_only, SemanticState::expanded,
    SemanticState::busy, SemanticState::protected_content, SemanticState::invalid,
    SemanticState::checkable, SemanticState::multiselectable, SemanticState::required,
};

[[nodiscard]] constexpr SemanticState operator|(
    SemanticState left, SemanticState right) noexcept {
    return static_cast<SemanticState>(static_cast<std::uint32_t>(left) |
                                      static_cast<std::uint32_t>(right));
}
constexpr SemanticState& operator|=(SemanticState& left,
                                    SemanticState right) noexcept {
    left = left | right;
    return left;
}
[[nodiscard]] constexpr bool has_semantic_state(
    SemanticState states, SemanticState requested) noexcept {
    return (static_cast<std::uint32_t>(states) &
            static_cast<std::uint32_t>(requested)) != 0U;
}

// Semantic actions. close (a document tab's or a panel's close, owner
// decision DK-35, 12.10) was admitted with the docking plan; tabs publish
// select and, where they can be closed, close, but not press.
//
// scroll and custom were admitted with the gui-study handoff (items 13 and
// 11). scroll moves a scrollable node's content; its value is a scroll
// request in the text semantic_scroll_request_text writes. custom runs one
// of the node's custom actions; its value is the action's ID
// (SemanticCustomAction::id), and an ID the node no longer lists is
// refused. The window publishes both itself: scroll on a node whose
// `scroll` has an axis that scrolls, custom on a node with custom actions.
// `count` is not an action; it sizes tables over the actions.
enum class SemanticAction : std::uint8_t {
    focus, press, select, increment, decrement, expand, collapse, show_menu,
    set_value, close, scroll, custom,
    count,
};

inline constexpr std::size_t semantic_action_count = static_cast<std::size_t>(SemanticAction::count);

// Whether a tab list's tabs run in a row or a column (owner decision
// DK-40).
enum class SemanticOrientation : std::uint8_t { horizontal, vertical };

// A container assistive technology can jump to (gui-study item 8): the
// window's main content, a navigation region, a search region, a form, or
// another region worth naming. none for every other node. A host publishes
// it as UI Automation's LandmarkType, AppKit's landmark subroles and
// AT-SPI's LANDMARK and FORM roles.
enum class SemanticLandmark : std::uint8_t { none, main, navigation, search, form, region };

// How the keyboard reaches the controls a control holds, its documented
// keys (Control::keyboard_navigation), for checks such as the Gallery's
// keyboard reach lint:
// - tab_stops: Tab reaches each of them;
// - roving: the container is one Tab stop and the arrow keys along
//   KeyboardNavigation::axis move the focus between its items (a toolbar,
//   a choice group);
// - selection: the container is one Tab stop; Up, Down, Home, End and the
//   page keys move its selected item, and Tab from the container enters
//   the selected item's controls only (Windows Forms' PropertyGrid rows,
//   PropertyList); a key that moves no item is left unhandled.
enum class KeyboardNavigationModel : std::uint8_t { tab_stops, roving, selection };

// The arrows a roving or selection container moves with: Left and Right,
// Up and Down, or all four (a grid). Right to left, Left moves on along a
// horizontal axis.
enum class ArrowAxis : std::uint8_t { horizontal, vertical, both };

// A control's keyboard model and its arrow axis (KeyboardNavigationModel).
struct GUI_FORMS_API KeyboardNavigation final {
    KeyboardNavigationModel model{KeyboardNavigationModel::tab_stops};
    ArrowAxis axis{ArrowAxis::horizontal};
};

// One custom semantic action a node offers (gui-study item 11), besides the
// fixed SemanticActions: "Archive", "Reply", "Pin". `id` is stable across
// snapshots and follows the StableId segment rule ("archive",
// "mark-read"); `label` is the localizable text assistive technology
// speaks. Performed as SemanticAction::custom with the ID as its value.
struct GUI_FORMS_API SemanticCustomAction final {
    std::string id;
    std::string label;
    friend bool operator==(const SemanticCustomAction& left, const SemanticCustomAction& right) noexcept {
        const bool same = left.id == right.id && left.label == right.label;
        return same;
    }
};

// One axis of a scrollable node (gui-study item 13): whether the content
// scrolls along it now, the position as a percentage of the scroll range
// (0 at the start, 100 at the end) and the share of the content the view
// shows, as a percentage (100 when it shows it all). A host publishes them
// as UI Automation's ScrollPattern, AppKit's scroll actions and AT-SPI's
// scroll methods.
struct GUI_FORMS_API SemanticScrollAxis final {
    bool scrolls{};
    double position{};
    double view_size{100.0};
    friend bool operator==(const SemanticScrollAxis& left, const SemanticScrollAxis& right) noexcept {
        const bool same =
            left.scrolls == right.scrolls && left.position == right.position && left.view_size == right.view_size;
        return same;
    }
};

struct GUI_FORMS_API SemanticScroll final {
    SemanticScrollAxis horizontal{};
    SemanticScrollAxis vertical{};
    friend bool operator==(const SemanticScroll& left, const SemanticScroll& right) noexcept {
        const bool same = left.horizontal == right.horizontal && left.vertical == right.vertical;
        return same;
    }
};

// How far a scroll request moves one axis: a large step (a page) or a small
// one (a line) back or forward, or not at all.
enum class SemanticScrollAmount : std::uint8_t {
    large_decrement, small_decrement, none, small_increment, large_increment,
};

// One scroll a host asks of a node (SemanticAction::scroll): per axis an
// amount, or a percentage of the range to scroll to, which wins over the
// amount. A percentage lies in [0, 100].
struct GUI_FORMS_API SemanticScrollRequest final {
    SemanticScrollAmount horizontal{SemanticScrollAmount::none};
    SemanticScrollAmount vertical{SemanticScrollAmount::none};
    stxlib::Optional<double> horizontal_percent;
    stxlib::Optional<double> vertical_percent;
};

// A button's part in its dialog (the MCP dialogs design, M9 (b)): accept is
// the button Enter presses (a default button, the window's accept button),
// cancel the one Escape presses (a button whose dialog result is cancel,
// the window's cancel button). Hosts publish them as the dialog's default
// and cancel buttons; a model answers a dialog by them.
enum class SemanticDialogButton : std::uint8_t { none, accept, cancel };

// The selection and caret of a node's text, as
// UTF-8 byte offsets into the node's value, on grapheme boundaries; with
// nothing selected the anchor and the caret are the same offset.
struct GUI_FORMS_API SemanticTextSelection final {
    Utf8Offset anchor{};
    Utf8Offset caret{};
    friend constexpr bool operator==(const SemanticTextSelection& left,
                                     const SemanticTextSelection& right) noexcept {
        const bool same = left.anchor == right.anchor && left.caret == right.caret;
        return same;
    }
};

// One visual line of a text node's layout: the UTF-8 range of the node's
// value it shows (without the line break that ends it) and its box. Boxes
// are in window client coordinates, as node bounds are, and may lie outside
// the node's bounds when the text is scrolled.
struct GUI_FORMS_API SemanticTextLine final {
    TextRange<Utf8Offset> range{};
    Rect bounds{};
};

// One grapheme of a text node's layout: its UTF-8 range in the node's value,
// the index of its visual line in SemanticTextLayout::lines, and its box. A
// line break is not a grapheme of any line.
struct GUI_FORMS_API SemanticTextGrapheme final {
    TextRange<Utf8Offset> range{};
    LineIndex line{};
    Rect bounds{};
};

// The layout of a text node, built only when a
// host asks through Window::semantic_text_layout. Lines and graphemes are in
// text order. `word_starts` are the offsets at which the control's own word
// rule stops (its Ctrl+Left and Ctrl+Right), ascending: 0, each word start,
// and the end of the text; empty for empty text. Sentences are not reported
// (A-T2).
struct GUI_FORMS_API SemanticTextLayout final {
    std::vector<SemanticTextLine> lines;
    std::vector<SemanticTextGrapheme> graphemes;
    std::vector<Utf8Offset> word_starts;
    // Empties the three lists and keeps their storage for the next query.
    void clear() noexcept {
        lines.clear();
        graphemes.clear();
        word_starts.clear();
    }
};

// What a text query or a selection change did (Window::semantic_text_layout
// and Window::set_semantic_text_selection). Every result except `done`
// leaves the control as it was and the caller's layout empty.
enum class SemanticTextResult : std::uint8_t {
    done,
    // No attached control has that runtime identity: it was disposed,
    // detached or replaced (interview GF017).
    stale_identity,
    // The query arrived while the window paints; the host asks again later.
    during_paint,
    // The control lies outside the active focus scope (a selection change
    // only; a layout may be read anywhere).
    outside_focus_scope,
    // The node publishes no text a host may read or select: a control
    // without editable text, or a password box (A-T2).
    no_text,
    // An offset past the end of the value or inside a grapheme, such as
    // within a combining sequence (A-T2).
    off_boundary,
};

// The units a host moves through a text node by (A-T2): a grapheme, a word
// by the control's own rule, a visual line, a paragraph (a logical line with
// its break) and the whole text. Sentences are not supported.
enum class SemanticTextUnit : std::uint8_t {
    character,
    word,
    line,
    paragraph,
    document,
};

// The position of an element among its siblings of one set (a list's items,
// a strip's buttons) and the set's size, both counting from one, and whether
// the element opens an overlay (a menu, a list or a dialog) when activated.
// These node fields were admitted with the ribbon plan (owner decision
// RB-22); a position is published with its set size or not at all.
//
// `controlled_panel` and `orientation` were admitted with the docking plan
// (owner decision DK-40). On a tab, `controlled_panel` is the stable
// identity of the tab_panel node the tab shows (the tab-to-panel
// relation), or empty; the panel need not be in the same snapshot, since a
// hidden page's panel is not. On a tab list (tab_group), `orientation` says
// whether its tabs run in a row or a column; other nodes leave it empty.
//
// The stage A vocabulary admitted these fields:
// - `level`: a tree item's depth, counting from one at the top level;
// - `modal`: a dialog blocks the rest of its window while it is open;
// - `row_index` and `column_index`: a row's, cell's or header's place in its
//   table, counting from one; `row_count` and `column_count`: a table's size
//   (all rows and columns, realized or not);
// - `access_key`: the character of the control's mnemonic, as UTF-8 (the
//   host adds its modifier, Alt on Windows and Linux); empty without one;
// - `small_step` and `large_step`: how far a range node's value moves for a
//   small change (an arrow key) and a large one (a page key);
// - `text_selection` and `multiline`: a text node's selection and caret
//   (absent for protected content) and whether its text runs over several
//   lines.
//
// The form fields (the MCP dialogs design, M9 (b): one source for screen
// readers and models):
// - `unit`: what a number or range counts in ("px", "%", "pt"), as the
//   control shows it beside the value; empty for none;
// - `labelled_by`: the stable identity of the node that labels this one (a
//   label beside a field), when the node's own name is not its label;
// - `validation_message`: why the node is invalid, with
//   SemanticState::invalid; hosts give it as the node's help text;
// - `dialog_button`: a button's part in its dialog (SemanticDialogButton).
//
// The relation and announcement fields (accessibility fit for 1.0.9):
// - `label_for`: on a label, the stable identity of the control it labels
//   (Label::labelled_control: its explicit target, else the control its
//   mnemonic focuses); empty for none. The window turns it into the
//   target's `labelled_by` when it assembles the snapshot, and a target
//   with an empty name takes the label's name.
// - `placeholder`: a text field's hint text shown while it is empty
//   (TextBox::placeholder_text); hosts publish it as the placeholder
//   (AppKit) or the help text (UI Automation, AT-SPI description).
// - `assertive`: a live region whose announcements interrupt (urgent
//   status, an error toast) rather than wait; hosts publish it as UI
//   Automation's Assertive live setting and Notification event, AppKit's
//   high announcement priority and AT-SPI's live "assertive".
//
// The node facts of the gui-study handoff (items 3 to 11 and 13). Every
// stable identity they hold names another node of the same snapshot; the
// window drops one that names no node there (a hidden page's), so a host
// never meets a dangling relation:
// - `shortcuts`: the chords that invoke the node's command, as text in the
//   platform's convention ("Ctrl+S"; "⌘S" on macOS), primary first; empty
//   for none. Distinct from `access_key`, the mnemonic.
// - `language`: the node's language, a BCP 47 tag. A control sets its own
//   or leaves it empty; the snapshot gives every node its own or its
//   parent's, and the roots the window's locale ("und" leaves it empty).
// - `current_length` and `maximum_length`: a text field's length and its
//   limit, in Unicode scalars, while it has a limit.
// - `described_by`: the nodes whose text describes this one, in order;
//   `error_by` the node whose text says why this one is invalid, which is
//   also among `described_by` (an ErrorProvider's message, for one).
// - `labelled_by` (above) is general: any node may name any other.
// - `controlled_nodes`: the nodes this one drives (a search field's results,
//   a drop-down's list), beside the tab-to-panel `controlled_panel`.
// - `item_status` and `item_type`: short status text on an item ("unsaved",
//   "3 new") and what the item is ("PDF document").
// - `landmark`: a container assistive technology can jump to.
// - `peripheral`: side UI outside the main flow (a toast, a callout).
// - `custom_actions`: the node's own named actions (SemanticAction::custom).
// - `scroll`: a scrollable node's position and view per axis.
//
// `announces_on_appearance` (owner ruling, 2026-11-08: a toast is a polite
// live region): a live region whose name is spoken when its node first
// appears, not only when its name changes later (semantic_announcement_due).
// A live region present from the start (a dock site's announcements, a
// banner) leaves it false, so a page that shows one announces nothing.
struct GUI_FORMS_API SemanticDescriptor final {
    SemanticRole role{SemanticRole::generic};
    std::string name;
    std::string value;
    std::string description;
    stxlib::Optional<double> numeric_value;
    stxlib::Optional<double> minimum_value;
    stxlib::Optional<double> maximum_value;
    stxlib::Optional<std::size_t> position_in_set;
    stxlib::Optional<std::size_t> set_size;
    bool has_popup{};
    std::string controlled_panel;
    stxlib::Optional<SemanticOrientation> orientation;
    stxlib::Optional<std::size_t> level;
    bool modal{};
    stxlib::Optional<std::size_t> row_index;
    stxlib::Optional<std::size_t> column_index;
    stxlib::Optional<std::size_t> row_count;
    stxlib::Optional<std::size_t> column_count;
    std::string access_key;
    stxlib::Optional<double> small_step;
    stxlib::Optional<double> large_step;
    stxlib::Optional<SemanticTextSelection> text_selection;
    bool multiline{};
    bool announces_on_appearance{};
    std::string unit;
    std::string labelled_by;
    std::string validation_message;
    SemanticDialogButton dialog_button{SemanticDialogButton::none};
    std::string label_for;
    std::string placeholder;
    bool assertive{};
    std::vector<std::string> shortcuts;
    std::string language;
    stxlib::Optional<std::size_t> current_length;
    stxlib::Optional<std::size_t> maximum_length;
    std::vector<std::string> described_by;
    std::string error_by;
    std::vector<std::string> controlled_nodes;
    std::string item_status;
    std::string item_type;
    SemanticLandmark landmark{SemanticLandmark::none};
    bool peripheral{};
    std::vector<SemanticCustomAction> custom_actions;
    stxlib::Optional<SemanticScroll> scroll;
    SemanticState states{SemanticState::none};
    std::vector<SemanticAction> actions;
    bool exposed{};
    bool include_descendants{true};
};

// The deepest a control's virtual semantic children may nest below the
// control's own node: a child the control publishes directly is at level
// one. The window refuses a control's virtual children that nest deeper
// (std::invalid_argument naming the control, as it refuses an invalid
// virtual stable ID) before they join a snapshot. The stock controls nest
// at most four levels (a ribbon's tab, group and items; a grid's row, cell
// and error glyph).
//
// With the control nesting limit (64 levels), every snapshot is at most
// 64 + 16 levels deep, so the walks over it (the snapshot's JSON, the
// tool-tip and sub-surface lookups, the hosts' accessibility trees) may
// recurse once per level and a SemanticNode tree is destroyed recursively:
// at a few hundred bytes per level, at most about 40 KiB of stack.
inline constexpr std::size_t maximum_virtual_semantic_depth = 16U;

struct GUI_FORMS_API SemanticNode final {
    std::uint64_t runtime_id{};
    std::string stable_id;
    SemanticRole role{SemanticRole::generic};
    std::string name;
    std::string value;
    std::string description;
    stxlib::Optional<double> numeric_value;
    stxlib::Optional<double> minimum_value;
    stxlib::Optional<double> maximum_value;
    stxlib::Optional<std::size_t> position_in_set;
    stxlib::Optional<std::size_t> set_size;
    bool has_popup{};
    std::string controlled_panel;
    stxlib::Optional<SemanticOrientation> orientation;
    stxlib::Optional<std::size_t> level;
    bool modal{};
    stxlib::Optional<std::size_t> row_index;
    stxlib::Optional<std::size_t> column_index;
    stxlib::Optional<std::size_t> row_count;
    stxlib::Optional<std::size_t> column_count;
    std::string access_key;
    stxlib::Optional<double> small_step;
    stxlib::Optional<double> large_step;
    stxlib::Optional<SemanticTextSelection> text_selection;
    bool multiline{};
    bool announces_on_appearance{};
    std::string unit;
    std::string labelled_by;
    std::string validation_message;
    SemanticDialogButton dialog_button{SemanticDialogButton::none};
    std::string label_for;
    std::string placeholder;
    bool assertive{};
    std::vector<std::string> shortcuts;
    std::string language;
    stxlib::Optional<std::size_t> current_length;
    stxlib::Optional<std::size_t> maximum_length;
    std::vector<std::string> described_by;
    std::string error_by;
    std::vector<std::string> controlled_nodes;
    std::string item_status;
    std::string item_type;
    SemanticLandmark landmark{SemanticLandmark::none};
    bool peripheral{};
    std::vector<SemanticCustomAction> custom_actions;
    stxlib::Optional<SemanticScroll> scroll;
    // The nodes whose `controlled_nodes` or `controlled_panel` name this one,
    // in tree order, filled by the snapshot (AT-SPI's CONTROLLED_BY).
    std::vector<std::string> controlled_by;
    // In debug builds, where the node's control was made (make_control's
    // caller: Control::creation_file and creation_line); empty and 0 in
    // release builds and for virtual children (gui-study item 17).
    std::string source_file;
    std::uint32_t source_line{};
    // The node's bounds lie wholly outside what its ancestors show: a row
    // scrolled out of its list, a control scrolled out of its panel. Hosts
    // publish it as off screen (UI Automation IsOffscreen, AT-SPI without
    // SHOWING); the node stays in the tree.
    bool clipped{};
    // The thing's plain tooltip text: a control's
    // Control::tool_tip_text, or an authored part's, such as a strip item's
    // or a tab header's. Data items never carry one. Empty for none.
    std::string tool_tip;
    // In window coordinates, as the node is seen: under a contain or cover
    // above it, the scaled rectangle.
    Rect bounds{};
    // The scale the node is seen at (its control's Control::window_frame
    // scale): 1 outside every contain or cover; below 1 its targets are
    // that much smaller than authored.
    double effective_scale{1.0};
    SemanticState states{SemanticState::none};
    std::vector<SemanticAction> actions;
    // How many descendants this snapshot leaves out below the node, which
    // then has no children here: a frame's document whose program nests
    // deeper than the virtual depth bound (HostedDocument). They are in
    // the document's own snapshot, which a path through the document
    // reaches. 0 for none.
    std::size_t omitted_descendants{};
    std::vector<SemanticNode> children;
};

// Whether a node's value is editable text a host publishes with text ranges
// (UIA's Text pattern, AppKit's text attributes, ATK's Text): a text box, or
// an editable combo box, whose editor's text and selection it publishes.
// Hosts add their own conditions (a control's own node, no protected
// content).
[[nodiscard]] inline bool semantic_node_edits_text(const SemanticNode& node) noexcept {
    const bool text_box = semantic_role_fallback(node.role) == SemanticRole::text_box;
    const bool editable_combo = node.role == SemanticRole::combo_box && node.text_selection.present();
    return text_box || editable_combo;
}

struct GUI_FORMS_API SemanticSnapshot final {
    std::uint64_t generation{};
    std::size_t node_count{};
    std::vector<SemanticNode> roots;
    [[nodiscard]] std::string to_json() const;
};

[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* semantic_role_name(SemanticRole role) noexcept;
[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* semantic_action_name(SemanticAction action) noexcept;
[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* semantic_orientation_name(
    SemanticOrientation orientation) noexcept;
[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* semantic_dialog_button_name(
    SemanticDialogButton button) noexcept;
[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* semantic_landmark_name(
    SemanticLandmark landmark) noexcept;
[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* semantic_scroll_amount_name(
    SemanticScrollAmount amount) noexcept;
// The value of a SemanticAction::scroll that asks for `request`: per axis
// "h=" and "v=" with an amount's name or a percentage ("h=none;v=50%").
// Throws std::bad_alloc when memory runs out.
[[nodiscard]] GUI_FORMS_API std::string semantic_scroll_request_text(const SemanticScrollRequest& request);
// Reads the text semantic_scroll_request_text writes into `request`. False,
// leaving `request` unchanged, for any other text: an unknown amount, a
// percentage that is not a finite number in [0, 100], a missing axis.
[[nodiscard]] GUI_FORMS_API bool parse_semantic_scroll_request(std::string_view text,
                                                               SemanticScrollRequest& request) noexcept;
// Whether a host publishes `node` as scrollable: its `scroll` has an axis
// that scrolls.
[[nodiscard]] GUI_FORMS_API bool semantic_node_scrolls(const SemanticNode& node) noexcept;
// The custom action `id` among `node`'s, or null. Borrowed from `node`.
[[nodiscard]] GUI_FORMS_API const SemanticCustomAction* find_semantic_custom_action(const SemanticNode& node,
                                                                                    std::string_view id) noexcept;
const SemanticCustomAction* find_semantic_custom_action(SemanticNode&&, std::string_view) = delete;
// The text a host whose platform has no field for item status, item type
// or a length appends to a node's description (gui-study items 5 and 8):
// the description, then each of item status, item type and "n of m
// characters" that the node has, joined by ", ". Throws std::bad_alloc
// when memory runs out.
[[nodiscard]] GUI_FORMS_API std::string semantic_extended_description(const SemanticNode& node);
// The text of a key chord for assistive technology and menus, in the
// platform's convention: "Ctrl+Shift+S" (Windows, Linux), "⇧⌘S" (macOS,
// where meta is Command and control is ⌃). Empty for an empty chord.
// Throws std::bad_alloc when memory runs out.
[[nodiscard]] GUI_FORMS_API std::string semantic_shortcut_text(std::uint32_t physical_key, Modifier modifiers);
// The help text a host publishes for `node`: its validation message while it
// is invalid and has one, else its description. Borrowed from `node`.
[[nodiscard]] GUI_FORMS_API const std::string& semantic_help_text(const SemanticNode& node) noexcept;
[[nodiscard]] GUI_FORMS_API const char* semantic_text_result_name(SemanticTextResult result) noexcept;
[[nodiscard]] GUI_FORMS_API const char* semantic_text_unit_name(SemanticTextUnit unit) noexcept;

// Fills `boundaries` with the offsets in `value` at which `unit` starts or
// ends, ascending and distinct, from `layout` (Window::semantic_text_layout
// of the node whose value is `value`): always 0 and the end of the text,
// which coincide for empty text (one boundary). Characters are bounded by
// each grapheme's start and end, so a line break, which is no grapheme,
// counts as one character; words by the layout's word starts; lines by each
// visual line's start (a line runs to the next line's start, so it holds
// its break); paragraphs after each line feed. The text between two
// adjacent boundaries is one unit. Replaces what `boundaries` held, reusing
// its storage. Throws std::bad_alloc when memory runs out, leaving
// `boundaries` unspecified.
GUI_FORMS_API void fill_semantic_text_boundaries(const SemanticTextLayout& layout, std::string_view value,
                                   SemanticTextUnit unit, std::vector<Utf8Offset>& boundaries);
// The name of one state bit (`state` holds exactly one of semantic_states).
[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* semantic_state_name(SemanticState state) noexcept;
// The node fields the vocabulary admits, by name, for the schema export.
[[nodiscard]] GUI_FORMS_API std::span<const char* const> semantic_field_names() noexcept;

// Whether a host asks assistive technology to speak `current`'s name now, at
// polite priority. `current` is a
// node the host is publishing and `previous` the same node (same control,
// same virtual child) at the host's last publication, or null when the node
// is new. Due when `current` is a live region with a non-empty name and
// either `previous` had another name, or the node is new and announces on
// appearance. Every host decides through this one rule: UI Automation raises
// the live-region event, AppKit posts an announcement request, AT-SPI emits
// object:announcement; the text spoken is `current.name`.
[[nodiscard]] GUI_FORMS_API bool semantic_announcement_due(const SemanticNode* previous, const SemanticNode& current) noexcept;

// The runtime ID of a virtual semantic child (a tab, an item, a caption
// button: a SemanticNode with no control of its own), from its stable ID: a
// 64-bit FNV-1a-style hash of the ID's bytes with the top bit set, so it
// never meets a control's own runtime ID (those count up from 1). The same
// stable ID always gives the same runtime ID, on every host.
// A virtual child the control publishes with runtime ID zero is given this
// one when the window assembles its snapshot, so no node below the window
// has runtime ID zero.
[[nodiscard]] GUI_FORMS_API std::uint64_t virtual_semantic_runtime_id(std::string_view stable_id) noexcept;

// True for a runtime ID virtual_semantic_runtime_id gives (its top bit is
// set), false for a control's own runtime ID and for zero. A host uses it to
// tell a control's own node, which it names to
// Window::perform_semantic_action by that runtime ID, from a virtual child,
// which it names by the runtime ID of the nearest control's node above it
// and the child's stable ID.
[[nodiscard]] GUI_FORMS_API bool is_virtual_semantic_runtime_id(std::uint64_t runtime_id) noexcept;

} // namespace gui_forms
