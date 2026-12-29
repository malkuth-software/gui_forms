#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/binding/types/binding_contract_types.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/commands.hpp"
#include "gui_forms/components/context_menu/context_menu.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/control/content_region/content_region.hpp"
#include "gui_forms/controls/panel.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/controls/h_scroll_bar.hpp"
#include "gui_forms/controls/v_scroll_bar.hpp"
#include "gui_forms/controls/data_grid_view_cells.hpp"
#include "gui_forms/controls/column_strip.hpp"
#include "gui_forms/controls/data_grid_view_row_heights.hpp"
#include "gui_forms/controls/data_grid_view_row_order.hpp"
#include "gui_forms/controls/data_grid_view_rows.hpp"
#include "gui_forms/controls/data_grid_view_types.hpp"
#include "gui_forms/controls/sparkline.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/text/localizable/localizable_property.hpp"
#include "gui_forms/theme/owner_draw/owner_draw.hpp"
#include "gui_forms/controls/data_grid_view_capabilities.hpp"
#include "gui_forms/types/string/string.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <stxlib/optional.hpp>

namespace gui_forms {

struct FocusedControlChange;

class BindingSchema;
class BindingSource;
class SubSurfaceHost;

namespace detail {
class DataGridViewBoundIndex;
} // namespace detail

// One column. `name` is the column's identity: unique within the grid, not
// empty, and without '.', since a cell's stable ID is its row's ID, '.' and
// the column's name. `width` and `minimum_width` are logical units at text
// scale 1. `default_cell_style` is the column's cells' style (Windows Forms'
// DefaultCellStyle) and `header_cell_style` its header's (HeaderCell.Style).
//
// `value_kind` is the kind a committed text edit converts to (text by
// default; a number column takes signed_integer or number). `items` are a
// combo box column's choices and must be empty for other kinds.
// `button_text` is shown on a button cell whose value is empty. An image
// column's cells hold ImageId values, images of the grid's window, placed by
// `image_layout`; `image_description` is the text an image cell gives in
// place of its image (Windows Forms' Description), as its cell text and its
// semantic name.
// A link column's cells show their text as a link; `link_text` is shown on
// a link cell whose value is empty (Windows Forms' Text with
// UseColumnTextForLinkValue). With `track_visited_state` a link the user
// clicks becomes visited (Windows Forms' TrackVisitedState).
// `data_property_name` names the BindingSource field a bound column shows.
struct GUI_FORMS_API DataGridViewColumn final {
    std::string name{};
    GUI_FORMS_LOCALIZABLE(header) std::string header_text{};
    DataGridViewColumnKind kind{DataGridViewColumnKind::text};
    double width{100.0};
    double minimum_width{20.0};
    bool read_only{};
    DataGridViewCellStyle default_cell_style{};
    BindingValueKind value_kind{BindingValueKind::text};
    std::vector<std::string> items{};
    // A combo box column's look (DisplayStyle), and whether it applies to
    // the current cell only, the others drawn as text alone
    // (DisplayStyleForCurrentCellOnly).
    DataGridViewComboBoxDisplayStyle display_style{DataGridViewComboBoxDisplayStyle::combo_box};
    bool display_style_for_current_cell_only{};
    // A check box column with three states (ThreeState): an empty value is
    // indeterminate, and the user's toggle runs unchecked, checked,
    // indeterminate. Without it an empty value is unchecked.
    bool three_state{};
    std::string button_text{};
    DataGridViewImageLayout image_layout{DataGridViewImageLayout::normal};
    std::string image_description{};
    std::string link_text{};
    bool track_visited_state{true};
    std::string data_property_name{};
    DataGridViewSortDirection sort_glyph{DataGridViewSortDirection::none};
    DataGridViewCellStyle header_cell_style{};
    stxlib::Optional<DataGridViewColumnSortMode> sort_mode{};
    DataGridViewAutoSizeColumnMode auto_size_mode{DataGridViewAutoSizeColumnMode::not_set};
    // A fill column's share of the width the other columns leave, against
    // the other fill columns' weights; finite and positive.
    double fill_weight{100.0};
    // Whether the user may resize the column (Windows Forms' Resizable):
    // none inherits allow_user_to_resize_columns, a value overrides it. An
    // automatically sized column is never resized by the user.
    stxlib::Optional<bool> resizable{};
    // Whether the grid shows the column (Windows Forms' Visible). A hidden
    // column keeps its index, display index, width and values; layout,
    // painting, hit testing, keyboard movement, selection ranges and the
    // semantic tree pass over it.
    bool visible{true};
    // Whether the column's cells are owner drawn while the grid's draw_mode
    // is normal: each raises draw_item_content as every cell does under
    // owner_draw, and the other columns draw as usual (the ImGui-class
    // demonstrator's gap I4). Under owner_draw every column is raised
    // whatever this says. A grid with an owner-drawn column paints its cells
    // on the UI thread, as under owner_draw.
    bool owner_draw{};
    // Whether the column stays at the data area's reading start while the
    // other columns scroll (Windows Forms' Frozen). As there, a frozen
    // column freezes every column shown before it in display order.
    bool frozen{};
    // The column header's tooltip (Windows Forms' ToolTipText), published on
    // the header's semantic node while show_cell_tool_tips holds; valid
    // UTF-8, and empty for none.
    std::string tool_tip_text{};
};

// A column's place in the order the grid shows its columns (Windows Forms'
// DisplayIndex), apart from its index in columns(), which never changes
// with the order. 0 is the first column shown.
struct GUI_FORMS_API DataGridViewDisplayIndex final {
    std::size_t value{};

    friend bool operator==(const DataGridViewDisplayIndex& left, const DataGridViewDisplayIndex& right) noexcept {
        return left.value == right.value;
    }
};

// A cell by row position and column index, as the rows are presented now.
// Inserting, removing or sorting rows moves the row a position names.
struct GUI_FORMS_API DataGridViewCellAddress final {
    DataGridViewRowPosition row{};
    std::size_t column{};

    friend constexpr bool operator==(const DataGridViewCellAddress& left,
                                     const DataGridViewCellAddress& right) noexcept {
        return left.row == right.row && left.column == right.column;
    }
};

// The cell an event concerns: its row's identity, the row's position when
// the event is raised (the position it had, for a row just removed), and the
// column.
struct GUI_FORMS_API DataGridViewCellEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    std::size_t column{};
};

// Raised before an edit begins; setting `cancel` keeps the cell out of edit.
struct GUI_FORMS_API DataGridViewCellCancelEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    std::size_t column{};
    bool cancel{};
};

// Raised before an edited text cell commits, with the text as typed. Setting
// `cancel` refuses the text: the cell stays in edit and is marked invalid.
struct GUI_FORMS_API DataGridViewCellValidatingEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    std::size_t column{};
    std::string formatted_value{};
    bool cancel{};
};

// Raised when a value does not reach its cell (Windows Forms' DataError).
// `formatted_value` is the text the user gave (a typed text, a choice, or
// "true"/"false" for a check box). For a text edit, `cancel` true (the
// default, and the outcome when no handler is subscribed: owner decision
// B1-1) keeps the cell in edit, marked invalid, with its old value stored;
// false discards the edit, leaving the old value. A check box or choice has
// no edit to keep: its cell keeps its old value either way.
struct GUI_FORMS_API DataGridViewDataErrorEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    std::size_t column{};
    DataGridViewDataErrorContext context{DataGridViewDataErrorContext::parsing};
    std::string formatted_value{};
    bool cancel{true};
};

// Raised when the grid needs a cell's text (Windows Forms' CellFormatting):
// to paint and lay it out, for its semantic value, and as the text an edit
// begins with. `value` is the cell's value and `cell_style` its inherited
// style. A handler that sets `formatted_value` and `formatting_applied`
// gives the text; otherwise the grid formats `value`, which the handler may
// change, with `cell_style`'s format and null value. The style the handler
// leaves (font, alignment, padding) places and draws the content that
// time. Handlers must not change the grid; a paint stops at a change.
struct GUI_FORMS_API DataGridViewCellFormattingEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    std::size_t column{};
    BindingValue value{};
    DataGridViewCellStyle cell_style{};
    std::string formatted_value{};
    bool formatting_applied{};
};

// Raised when an edited text cell stores its text (Windows Forms'
// CellParsing), after cell_validating and before the text converts to the
// column's value kind. `formatted_value` is the typed text and `cell_style`
// the cell's inherited style. A handler that sets `value` and
// `parsing_applied` gives the value stored; otherwise text equal to the
// style's null value stores its data source null value, and other text
// converts as without the event.
struct GUI_FORMS_API DataGridViewCellParsingEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    std::size_t column{};
    std::string formatted_value{};
    DataGridViewCellStyle cell_style{};
    BindingValue value{};
    bool parsing_applied{};
};

// Raised for each comparison while sort(column, direction) orders unbound
// rows, when it has a handler (Windows Forms' SortCompare). `cell_value1`
// and `cell_value2` are the two rows' values in `column`, `row_id1` and
// `row_id2` their IDs and `row1` and `row2` their positions before the
// sort; all are borrowed for the call. A handler that sets `sort_result`
// (negative, zero or positive: the first row before, with or after the
// second, in ascending order) and `handled` decides; otherwise the grid's
// value order does. A descending sort reverses the result. Handlers may
// not change the grid's rows, columns or values (std::logic_error).
struct GUI_FORMS_API DataGridViewSortCompareEvent final {
    std::size_t column{};
    const BindingValue& cell_value1;
    const BindingValue& cell_value2;
    std::string_view row_id1{};
    std::string_view row_id2{};
    DataGridViewRowPosition row1{};
    DataGridViewRowPosition row2{};
    std::int32_t sort_result{};
    bool handled{};
};

// Orders unbound rows for DataGridView::sort(comparer) (Windows Forms'
// Sort(IComparer)). compare returns a negative number, zero or a positive
// number when `left` goes before, with or after `right`. It need not be a
// consistent order: the grid's merge sort stays within the rows whatever it
// returns. It may not change the grid (std::logic_error).
class GUI_FORMS_API DataGridViewRowComparer {
public:
    virtual ~DataGridViewRowComparer();
    [[nodiscard]] virtual std::int32_t compare(const DataGridViewRow& left, const DataGridViewRow& right) const = 0;
};

// A row an event concerns: its identity and its position when the event is
// raised (the position it had, for a row just removed).
struct GUI_FORMS_API DataGridViewRowEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
};

// Raised when the grid reads a cell's error text in virtual or bound rows
// (Windows Forms' CellErrorTextNeeded): `error_text` starts as the text the
// grid holds (set_cell_error_text, or the record's error) and a handler may
// replace it with valid UTF-8 (other text is ignored). Raised from const
// reads (layout, paint, semantics); handlers may not change the grid.
struct GUI_FORMS_API DataGridViewCellErrorTextNeededEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    std::size_t column{};
    std::string error_text{};
};

// Raised when the grid reads a cell's tooltip while show_cell_tool_tips
// holds (Windows Forms' CellToolTipTextNeeded), in every row source:
// `tool_tip_text` starts empty and a handler may set valid UTF-8 (other text
// is ignored). Raised from const reads (semantics); handlers may not change
// the grid.
struct GUI_FORMS_API DataGridViewCellToolTipTextNeededEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    std::size_t column{};
    std::string tool_tip_text{};
};

// Where a point falls on the grid (Windows Forms' DataGridViewHitTestType,
// with the dividers a resize grip takes apart).
enum class DataGridViewHitTestType : std::uint8_t {
    none,
    cell,
    column_header,
    column_divider,
    row_header,
    row_divider,
    top_left,
    // The column header band's bottom edge, while the user may resize it.
    column_headers_divider,
};

// What hit_test_at found (Windows Forms' HitTestInfo): the row for cells,
// row headers and row dividers, the column for cells, column headers and
// column dividers (and for the header band's edge, the header under it),
// and neither elsewhere.
struct GUI_FORMS_API DataGridViewHitTestInfo final {
    DataGridViewHitTestType type{DataGridViewHitTestType::none};
    stxlib::Optional<DataGridViewRowPosition> row{};
    stxlib::Optional<std::size_t> column{};
};

// Which parts of a row the grid paints (Windows Forms' DataGridViewPaintParts,
// as a row_pre_paint handler leaves them): the cells' backgrounds (their
// authored colors), their content (text, check boxes, buttons, images,
// links, drop-down buttons), the selection highlight, the current cell's
// focus cue, the error glyphs, and the row header.
struct GUI_FORMS_API DataGridViewRowPaintParts final {
    bool background{true};
    bool content{true};
    bool selection{true};
    bool focus{true};
    bool error_glyph{true};
    bool row_header{true};
};

// Raised once per shown row before a paint draws it (Windows Forms'
// RowPrePaint, as a part hook: the handler gets no painter). `bounds` is
// the row's header and cells in the grid's coordinates; `selected` and
// `current` say whether the row is selected or holds the current cell. A
// handler may turn parts off, give the row's cells an authored background,
// or set `handled` to have the grid paint none of the row (rules included).
// Raised from paint; handlers may not change the grid.
struct GUI_FORMS_API DataGridViewRowPrePaintEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    Rect bounds{};
    bool selected{};
    bool current{};
    DataGridViewRowPaintParts parts{};
    stxlib::Optional<Color> background{};
    bool handled{};
};

// Raised once per shown row after a paint drew the rows (Windows Forms'
// RowPostPaint, as a part hook): a handler appends parts for the grid to
// paint over the row's cells through the theme engine, cut to the data
// area. Raised from paint; handlers may not change the grid.
struct GUI_FORMS_API DataGridViewRowPostPaintEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    Rect bounds{};
    bool selected{};
    bool current{};
    std::vector<DataGridViewRowOverlayPart> overlays{};
};

// The control an edit shows: the hosted text editor (editing_control) or
// the combo box cell's choice list.
enum class DataGridViewEditingControlKind : std::uint8_t { text_box, choice_list };

// How the grid's scrolls were painted (the one data engine's scroll copies,
// as VirtualRowsView counts them): moved by a scroll copy of the scrolling
// pane, or repainted. Counted per scroll since the grid was made.
struct GUI_FORMS_API DataGridViewScrollStatistics final {
    std::uint64_t scroll_copies{};
    std::uint64_t scroll_repaints{};
};

// Rows added to or removed from the rows before the new row (Windows Forms'
// RowsAdded and RowsRemoved): the first position, in the rows as they stand
// after an addition and as they stood before a removal, and how many. The
// new row's appearing and going raise neither. A replacement of every row
// (clear_rows, a new data source, virtual rows or order, an assignment to
// `rows`, a bound reset) raises rows_removed for the former rows, then
// rows_added for the new ones. Sorting and moving rows raise neither.
struct GUI_FORMS_API DataGridViewRowsChangedEvent final {
    DataGridViewRowPosition position{};
    std::size_t count{};
};

// A column added or removed (Windows Forms' ColumnAdded and ColumnRemoved):
// its index, after the addition or before the removal, and its name.
// set_columns raises column_removed for each former column, last first,
// then column_added for each new one in order.
struct GUI_FORMS_API DataGridViewColumnChangedEvent final {
    std::size_t column{};
    std::string name{};
};

// Raised when an edit shows its control (Windows Forms'
// EditingControlShowing), after cell_begin_edit: for a text edit with the
// editor holding the cell's text and laid out over the cell, before it
// takes the focus, so a handler may set the editor's own properties through
// editing_control(); for a choice list before it opens. A handler that ends
// the edit or moves the current cell stops it.
struct GUI_FORMS_API DataGridViewEditingControlShowingEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    std::size_t column{};
    DataGridViewEditingControlKind kind{DataGridViewEditingControlKind::text_box};
};

// A pointer event over a cell or header (Windows Forms'
// DataGridViewCellMouseEventArgs): `area` is cell, column_header,
// row_header or top_left (a divider counts as its header); `row_id` and
// `row` name the row of a cell or row header (`row` empty for a row gone
// since), `column` the column of a cell or column header. `location` is the
// pointer relative to the cell's or header's top-left corner, in the grid's
// layout units; `click_count` counts a press's clicks (zero for moves).
struct GUI_FORMS_API DataGridViewCellMouseEvent final {
    DataGridViewHitTestType area{DataGridViewHitTestType::none};
    DataGridViewRowId row_id{};
    stxlib::Optional<DataGridViewRowPosition> row{};
    stxlib::Optional<std::size_t> column{};
    Point location{};
    PointerButton button{PointerButton::none};
    std::uint32_t click_count{};
    Modifier modifiers{Modifier::none};
};

// As DataGridViewCellErrorTextNeededEvent, for a row's own error text
// (Windows Forms' RowErrorTextNeeded).
struct GUI_FORMS_API DataGridViewRowErrorTextNeededEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    std::string error_text{};
};

// Raised before a row is left or deleted; setting `cancel` keeps it.
struct GUI_FORMS_API DataGridViewRowCancelEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    bool cancel{};
};

// Raised when the new row becomes current (Windows Forms'
// DefaultValuesNeeded): `values` holds one value per column, empty, for the
// handler to fill with the values the new row starts with.
struct GUI_FORMS_API DataGridViewRowValuesEvent final {
    DataGridViewRowId row_id{};
    DataGridViewRowPosition row{};
    std::vector<BindingValue> values{};
};

// The application side of virtual mode (Windows Forms' CellValueNeeded and
// CellValuePushed), on ObjectView's stable-ID model: the application owns the
// rows and their order and gives the order to the grid as row IDs (in full
// with set_virtual_rows and set_virtual_row_order, by change with
// insert_virtual_rows, remove_virtual_rows and move_virtual_row, or on demand
// through a DataGridViewRowWindowSource); the grid asks for values by ID.
// It asks for the cells it shows (except the text cells a cell region's
// DataGridViewCellsTextProvider fills on its own thread), the current cell,
// and cells semantics or the application read through the grid; it never
// asks for any other row. Calls
// arrive on the grid's UI thread, from paint, layout, input and the grid's own
// methods. The provider may not mutate the grid from inside a call.
class GUI_FORMS_API DataGridViewCellValueProvider {
public:
    virtual ~DataGridViewCellValueProvider();
    // The value of one cell; `row` is in the grid's current order.
    [[nodiscard]] virtual BindingValue cell_value(const DataGridViewRowId& row, std::size_t column) const = 0;
    // Stores a committed value. Returning false refuses it: the cell keeps its
    // old value and no cell_value_changed is raised.
    virtual bool push_cell_value(const DataGridViewRowId& row, std::size_t column, const BindingValue& value) = 0;
    // Whether the grid shows a new row for the user to add rows through
    // add_row (with allow_user_to_add_rows). The default is false.
    [[nodiscard]] virtual bool can_add_rows() const;
    // Adds the row the user entered in the new row (owner decision,
    // 2026-11-02), when its first value commits: `values` holds one value per
    // column, in column order, empty for cells the user left. Returns the new
    // row's ID (not empty, valid UTF-8, not a present row's), or none to
    // refuse, which leaves the new row as it was. The default refuses. In
    // edit mode the grid then inserts the ID after the last row; in window
    // mode the application reports the insertion (insert_virtual_rows) as
    // soon as add_row returns. The committed value then arrives through
    // push_cell_value. The provider may not change the grid from inside it.
    // The C# facade can raise Windows Forms' NewRowNeeded and
    // CellValuePushed on top of it, for compatibility.
    [[nodiscard]] virtual stxlib::Optional<DataGridViewRowId> add_row(std::span<const BindingValue> values);
};

// A grid of rows and typed columns (Windows Forms' DataGridView): text,
// check box, combo box, button, link and image columns over unbound rows the grid owns,
// virtual rows whose values an application provider supplies on demand, or a
// BindingSource's records. Every row has a stable ID (DataGridViewRowId), and
// the grid keeps its selection, current cell and edit by ID; row numbers in
// the API are presentation positions (DataGridViewRowPosition). The column
// header row and the row header column stay in place while the cells scroll
// beneath them. Cells are records, not controls: only the visible rows and
// columns are realized, as the "row", "cell" and "column" item systems, and
// every part is painted through the by-role paint path. A text cell edits in
// a hosted TextBox placed over it; a combo box cell chooses from a
// ContextMenu of its column's items.
class GUI_FORMS_API DataGridView final : public Control,
                           public DataGridViewCapabilities<DataGridView>,
                           public DataGridViewRowsCapability<DataGridView> {
public:
    static constexpr bool initialize_tree_after_construction = true;
    explicit DataGridView(StableId stable_id);
    ~DataGridView() override;
    // Creates the editor and the scroll bars. make_control calls it.
    void initialize_control_tree();

    // -- columns ---------------------------------------------------------
    [[nodiscard]] std::span<const DataGridViewColumn> columns() const& noexcept {
        return std::span<const DataGridViewColumn>(columns_.data(), columns_.size());
    }
    std::span<const DataGridViewColumn> columns() const&& = delete;
    // Replaces the columns. Unbound rows keep their values by position:
    // values past the new column count are dropped and new columns start
    // empty. Ends any edit and clears the selection and current cell. Throws
    // std::invalid_argument for an empty, duplicate or dotted name, invalid
    // UTF-8, a width that is not finite or below the minimum, items on a
    // column that is not a combo box, or an image layout outside the
    // enumeration.
    void set_columns(std::vector<DataGridViewColumn> columns);
    void add_column(DataGridViewColumn column);
    // Throws std::out_of_range for an index past the end. The column is
    // named before the row reset's events and found again by name after
    // them; a handler that removed it leaves nothing more to do.
    void remove_column_at(std::size_t column);
    // Inserts a column at an index, at most the column count (the count
    // appends, as add_column does). The columns from that index on move up
    // one index, unbound rows' values move with their columns and the new
    // column's cells start empty; in display order the new column takes
    // display index `column` (the last, past it) and the columns from there
    // move up one. As remove_column_at, it ends any edit and clears the
    // selection, the current cell and what the grid keeps by row ID and
    // column index (error text, styles, visited links, a sort). Throws as
    // add_column does, and std::out_of_range for an index past the count;
    // std::logic_error when a handler of the row reset (the events above)
    // changed the columns so that the insertion no longer fits, leaving the
    // row state reset and the columns as the handlers left them.
    void insert_column(std::size_t column, DataGridViewColumn inserted);
    // A column's header text (Windows Forms' HeaderText). Throws
    // std::out_of_range for an unknown column and std::invalid_argument for
    // invalid UTF-8.
    void set_column_header_text(std::size_t column, std::string text);
    [[nodiscard]] stxlib::Optional<std::size_t> column_index(std::string_view name) const noexcept;
    // Throws std::out_of_range for an unknown column and std::invalid_argument
    // for a width that is not finite or below the column's minimum. An
    // auto-sized column takes its automatic width again at the next layout.
    void set_column_width(std::size_t column, double width);

    // A column's mode, the grid's when its own is not_set (Windows Forms'
    // InheritedAutoSizeMode); never not_set.
    [[nodiscard]] DataGridViewAutoSizeColumnMode column_auto_size_mode(std::size_t column) const;
    void set_column_auto_size_mode(std::size_t column, DataGridViewAutoSizeColumnMode mode);
    // Throws std::invalid_argument for a weight that is not finite and
    // positive.
    void set_column_fill_weight(std::size_t column, double weight);
    // Sizes a column once, as `mode` would (a cell mode or column_header;
    // Windows Forms' AutoResizeColumn), raising column_width_changed when the
    // width changes. Throws std::invalid_argument for not_set, none or fill.
    void auto_resize_column(std::size_t column,
                            DataGridViewAutoSizeColumnMode mode = DataGridViewAutoSizeColumnMode::all_cells);
    // Sizes every column once (AutoResizeColumns). Throws
    // std::invalid_argument for none or fill.
    void auto_resize_columns(DataGridViewAutoSizeColumnsMode mode = DataGridViewAutoSizeColumnsMode::all_cells);
    // The width, in logical units at text scale 1, a cell or a column header
    // asks for: its content, its padding and its grid line (Windows Forms'
    // GetPreferredWidth).
    [[nodiscard]] double preferred_cell_width(DataGridViewRowPosition row, std::size_t column) const;
    [[nodiscard]] double preferred_column_header_width(std::size_t column) const;
    void set_column_sort_glyph(std::size_t column, DataGridViewSortDirection direction);
    void set_column_read_only(std::size_t column, bool column_read_only);
    // Shows or hides a column (DataGridViewColumn::visible). Hiding the
    // current cell's column cancels any edit in it and moves the current
    // cell to the next shown column of its row in display order (the
    // previous one past the last), or clears it when no column is shown; a
    // row validation handler that refuses the clear keeps the current cell
    // where it was. Throws std::out_of_range for an unknown column.
    void set_column_visible(std::size_t column, bool column_visible);
    // Freezes or unfreezes a column (DataGridViewColumn::frozen). Throws
    // std::out_of_range for an unknown column.
    void set_column_frozen(std::size_t column, bool column_frozen);

    // -- rows ------------------------------------------------------------
    [[nodiscard]] DataGridViewRowSource row_source() const noexcept { return row_source_; }
    // Every row shown, the new row included (Windows Forms' RowCount).
    [[nodiscard]] std::size_t row_count() const noexcept;
    // Unbound rows grow with generated rows or are cut from the end; cutting
    // the current row makes the new last row current. `count` is the number
    // of rows before the new row, which stays last. Throws
    // std::logic_error for virtual rows (counted by their order) and bound
    // rows (counted by their source).
    void set_row_count(std::size_t count);
    // The unbound rows are the `rows` cell (DataGridViewRowsCapability),
    // edited only while the grid shows unbound rows (std::logic_error
    // otherwise). An edit throws std::invalid_argument for a duplicate
    // stable ID, invalid UTF-8 or more values than columns, and
    // std::out_of_range for a position past the rows; a refused edit
    // changes nothing. An erasure of the row holding the current cell makes
    // the row that takes its position, or the new last row, current. The
    // edits repaint, at the next layout, only the rows shown that they
    // reach.
    // Removes every row of any source and returns to unbound rows.
    void clear_rows();
    // The ID of the row at a position. Throws std::out_of_range past the end.
    [[nodiscard]] DataGridViewRowId row_id(DataGridViewRowPosition position) const;
    // The row at a position as a value made on demand, for any row source
    // (Windows Forms' Rows.SharedRow): its ID and one value per column, read
    // as cell_value reads them (a virtual row asks its provider). The grid
    // keeps no row object for virtual or bound rows, so a million rows cost
    // no million rows; the copy is the caller's, and editing it changes
    // nothing (unbound rows are edited through `rows`, the others through
    // their source). Row-wide defaults, Windows Forms' RowTemplate, are the
    // grid's row_height, minimum_row_height and rows_default_cell_style.
    // Throws std::out_of_range past the end.
    [[nodiscard]] DataGridViewRow shared_row(DataGridViewRowPosition position) const;
    // The position of the row with an ID, or none.
    [[nodiscard]] stxlib::Optional<DataGridViewRowPosition> row_position(const DataGridViewRowId& row) const;
    // Throws std::out_of_range for a cell past the rows or columns.
    [[nodiscard]] BindingValue cell_value(DataGridViewRowPosition row, std::size_t column) const;
    // The text a cell shows (Windows Forms' FormattedValue): its value
    // formatted by cell_formatting or its inherited style's format and null
    // value, a button or link column's text for an empty button or link
    // cell, an image column's description. Raises cell_formatting.
    [[nodiscard]] std::string cell_text(DataGridViewRowPosition row, std::size_t column) const;
    // Whether a link cell's link is visited (Windows Forms'
    // DataGridViewLinkCell.LinkVisited). The visited state stays on its row
    // when rows move; it ends with its row, when the rows or columns are
    // replaced and when a column is removed. The setter repaints the cell. Both throw std::out_of_range for a cell past
    // the rows or columns and std::invalid_argument for a cell that is not
    // in a link column.
    [[nodiscard]] bool link_visited(DataGridViewRowPosition row, std::size_t column) const;
    void set_link_visited(DataGridViewRowPosition row, std::size_t column, bool visited);
    // Stores a value from the program (read-only does not apply) and raises
    // cell_value_changed when it differs. Returns false when a provider or
    // binding source refuses it.
    bool set_cell_value(DataGridViewRowPosition row, std::size_t column, BindingValue value);
    // Orders unbound rows stably by one column's values (empty values
    // first, then booleans, numbers and text, unless sort_compare decides)
    // and shows the sort glyph on that column alone; it becomes the sorted
    // column. The current cell and the selection stay on their rows. Raises
    // sorted. Returns false, changing nothing, for virtual or bound rows, no
    // direction, or when an edit in progress does not commit. Throws
    // std::out_of_range for an unknown column.
    bool sort(std::size_t column, DataGridViewSortDirection direction);
    // Orders unbound rows stably by `comparer` (borrowed for the call); no
    // column is then the sorted column and every sort glyph is cleared.
    // Raises sorted. Returns false as the other sort does.
    bool sort(const DataGridViewRowComparer& comparer);
    // The column the last sort ordered by, and its direction; none (and
    // DataGridViewSortDirection::none) when the rows are not sorted by a
    // column: before any sort, after sort(comparer), and once the rows or
    // columns are replaced or the sorted column removed.
    [[nodiscard]] stxlib::Optional<std::size_t> sorted_column() const noexcept { return sorted_column_; }
    [[nodiscard]] DataGridViewSortDirection sort_order() const noexcept { return sort_order_; }
    // A column's sort mode, its kind's default when its sort_mode is empty.
    // Throws std::out_of_range for an unknown column.
    [[nodiscard]] DataGridViewColumnSortMode column_sort_mode(std::size_t column) const;
    void set_column_sort_mode(std::size_t column, stxlib::Optional<DataGridViewColumnSortMode> mode);
    // A plain mode is refused: pass stxlib::Optional<DataGridViewColumnSortMode>::of(mode).
    void set_column_sort_mode(std::size_t column, DataGridViewColumnSortMode mode) = delete;

    // The selection as text (Windows Forms' GetClipboardContent, its text
    // format): one line per row with a selected cell, in order, ending
    // "\r\n"; one tab-separated field per column with a selected cell, the
    // cell's text (cell_text) where the cell is selected and empty
    // otherwise; the header texts the copy mode includes first. None when
    // copying is disabled or no cell is selected.
    [[nodiscard]] stxlib::Optional<gui_forms::String> clipboard_content() const;

    // Switches to virtual rows: `order` lists the rows' IDs in presentation
    // order, and their values are asked of `provider` by ID. Unbound rows are
    // discarded and any edit, the selection and the current cell end. Throws
    // std::invalid_argument, changing nothing, for a null provider or an
    // empty, repeated or invalid UTF-8 ID.
    void set_virtual_rows(std::shared_ptr<DataGridViewCellValueProvider> provider,
                          std::vector<DataGridViewRowId> order);
    // Replaces the virtual rows' order after the application inserted,
    // removed, filtered or sorted rows (ObjectView's complete replacement).
    // Selected rows and cells, the current cell, an edit in progress and the
    // first displayed row stay on their IDs. A selected row that is gone
    // leaves the selection; when the current row is gone, its edit is
    // discarded and the row now at its position, or the new last row, becomes
    // current. Throws std::logic_error unless the rows are virtual, and
    // std::invalid_argument, changing nothing, for an empty, repeated or
    // invalid UTF-8 ID.
    void set_virtual_row_order(std::vector<DataGridViewRowId> order);

    // The cell region's own text model (threaded sub-surfaces decision 3(a),
    // DataGridViewCellsTextProvider): owned by the grid until the region
    // exists, then moved with the region's content to its thread, which
    // alone calls it; a running region restarts with the new one. While the
    // rows are virtual and cells_on_sub_surface is on, the visible text
    // cells (text columns, not wrapped, not the new row) reach the region
    // without their values: the provider fills their text there. Null
    // removes it; the region then shows those cells resolved on the UI
    // thread again. The provider goes with the region: turning
    // cells_on_sub_surface off releases it (on the region's thread).
    void set_cells_text_provider(std::unique_ptr<DataGridViewCellsTextProvider> provider);
    // Whether a cells text provider is set (held or moved to the region).
    [[nodiscard]] bool cells_text_provided() const noexcept { return cells_text_provided_; }

    // -- the virtual row order ----------------------
    // Virtual rows whose order a window source keeps: the grid starts in the
    // mode the order policy gives (window, unless it is pinned to edit or the
    // automatic policy finds few rows) and asks the source for IDs. Throws
    // std::invalid_argument for a null provider or source.
    void set_virtual_rows(std::shared_ptr<DataGridViewCellValueProvider> provider,
                          std::shared_ptr<DataGridViewRowWindowSource> source);
    // Gives the virtual rows a window source, which window mode needs, or
    // takes it away (null): in window mode the grid first fetches every ID
    // from the old source and goes to edit mode. Throws std::logic_error
    // unless the rows are virtual.
    void set_virtual_row_window_source(std::shared_ptr<DataGridViewRowWindowSource> source);
    [[nodiscard]] std::shared_ptr<DataGridViewRowWindowSource> virtual_row_window_source() const noexcept {
        return window_source_;
    }
    // Reports changes the application made to its order, each costing in
    // proportion to the change (see DataGridViewRowOrder). The rows are
    // already in their new places: the inserted IDs stand at [position,
    // position + ids.size()), a moved row at `position`. Selected rows and
    // cells, the current cell, an edit and the first displayed row stay on
    // their IDs; a removed selected row leaves the selection, and when the
    // current row is removed its edit is discarded and the row now at its
    // position, or the new last row, becomes current. In edit mode an
    // invalid report (an empty, repeated or invalid UTF-8 ID, a removed or
    // moved row that is not there) throws std::invalid_argument and a position
    // past the end std::out_of_range, changing nothing; in window mode the
    // source is trusted. Throws std::logic_error unless the rows are virtual.
    void insert_virtual_rows(DataGridViewRowPosition position, std::vector<DataGridViewRowId> ids);
    void remove_virtual_rows(std::vector<DataGridViewRowId> ids);
    void move_virtual_row(const DataGridViewRowId& row, DataGridViewRowPosition position);
    // The order's mode, and who chooses it. The automatic policy switches by
    // the thresholds after each report, reset and policy or source change
    // (never during layout), raising row_order_mode_changed; pinning a mode
    // switches to it at once. Pinning window throws std::logic_error without
    // a window source.
    [[nodiscard]] DataGridViewRowOrderMode row_order_mode() const noexcept { return virtual_order_.mode(); }
    [[nodiscard]] const DataGridViewRowOrderStatistics& row_order_statistics() const noexcept {
        return virtual_order_.statistics();
    }
    // Repaints after the provider's values changed outside the grid.
    void refresh_rows();
    // data_source (a capability) shows a BindingSource's records as rows: a
    // column shows the field its data_property_name names. With
    // auto_generate_columns, binding first appends a column for each field
    // of the source's schema that no column names, in schema order: a check
    // box column for a boolean field, else a text column, named from the
    // field (lowercase letters, digits and '-', made unique), headed by the
    // field's name as its provider spells it (BindingSchema::spelling:
    // "City") and bound to it under that spelling. A column names a field
    // when its data_property_name folds to the field's canonical name
    // ("Name" names "name"). A later schema change adds none. The current row
    // follows the source's position and moves it; a committed edit moves the
    // position to its row and sets the field. A null source returns to
    // unbound rows.

    // -- adding and deleting rows ------------------
    // With allow_user_to_add_rows (a capability, on by default) unbound and
    // bound grids show a new row after the last row (Windows Forms' new
    // row); virtual grids do not. A bound grid shows it while its source
    // allows new records; a read-only grid or one without columns never does.
    // The new row has a generated ID and empty values; when it becomes
    // current, default_values_needed gives it its first values. The first
    // value the user commits to it (an edit, a toggle or a choice) makes it a
    // row of the grid's, or a record of the source's, with the same ID:
    // user_added_row is raised, and a new row appears after it. Until the
    // current cell leaves it, the added row can be discarded with
    // cancel_row_edit (Escape when no cell is in edit).
    // The new row's position, while it is shown.
    [[nodiscard]] stxlib::Optional<DataGridViewRowPosition> new_row_index() const noexcept;
    // Discards the row the user added, while it is the current row and the
    // current cell has not left it since; any edit is discarded first.
    // Raises row_edit_cancelled. Returns false when there is no such row.
    bool cancel_row_edit();

    // -- error text ------------------------------------------------------
    // A cell's or row's error text (Windows Forms' ErrorText), kept by row ID
    // for every row source; it ends with its row, when the rows or columns
    // are replaced and when a column is removed. A bound row with no text of
    // the grid's shows its record's error for the column's field, or for the
    // record as a whole. A cell with error text shows the error glyph at its
    // end (with show_cell_errors), a row with error text one in its header
    // (with show_row_errors); both publish it as their semantic description
    // and are invalid. The setters raise cell_error_text_changed and
    // row_error_text_changed. Throw std::out_of_range past the rows or
    // columns and std::invalid_argument for invalid UTF-8.
    [[nodiscard]] std::string cell_error_text(DataGridViewRowPosition row, std::size_t column) const;
    void set_cell_error_text(DataGridViewRowPosition row, std::size_t column, std::string text);
    [[nodiscard]] std::string row_error_text(DataGridViewRowPosition row) const;
    void set_row_error_text(DataGridViewRowPosition row, std::string text);

    // A column's cells' style and its header's style. Throw std::out_of_range
    // for an unknown column.
    void set_column_default_cell_style(std::size_t column, DataGridViewCellStyle style);
    void set_column_header_cell_style(std::size_t column, DataGridViewCellStyle style);
    // A row's and a cell's own styles (Windows Forms' Row.DefaultCellStyle
    // and Cell.Style), kept by row ID for every row source as error text is:
    // a style ends with its row, when the rows or columns are replaced and
    // when a column is removed. The getters and setters throw
    // std::out_of_range past the rows or columns; every style setter throws
    // std::invalid_argument for a padding that is negative or not finite, a
    // format that is not a standard numeric format, an alignment outside
    // the enumeration, or a text value that is not valid UTF-8.
    [[nodiscard]] DataGridViewCellStyle row_default_cell_style(DataGridViewRowPosition row) const;
    void set_row_default_cell_style(DataGridViewRowPosition row, DataGridViewCellStyle style);
    [[nodiscard]] DataGridViewCellStyle cell_style(DataGridViewRowPosition row, std::size_t column) const;
    void set_cell_style(DataGridViewRowPosition row, std::size_t column, DataGridViewCellStyle style);
    // The style a cell draws with (Windows Forms' InheritedStyle): each
    // property from the first style that sets it, in the order the cell's
    // style, its row's, the alternating rows' (on odd positions), the rows',
    // its column's, the grid's. Properties none sets stay empty: the
    // theme's. Throws std::out_of_range past the rows or columns.
    [[nodiscard]] DataGridViewCellStyle inherited_cell_style(DataGridViewRowPosition row, std::size_t column) const;
    // A column header's style: its own, the column headers', the grid's.
    // Throws std::out_of_range for an unknown column.
    [[nodiscard]] DataGridViewCellStyle inherited_column_header_style(std::size_t column) const;
    // A row header's style: the row headers', the grid's.
    [[nodiscard]] DataGridViewCellStyle inherited_row_header_style() const;

    [[nodiscard]] Event<ItemContentPaint&>& draw_item_content() noexcept { return draw_item_content_; }

    // A row's height (Windows Forms' DataGridViewRow.Height): its own, or
    // row_height(). Any row may have its own, of any source, virtual rows
    // included; it stays with the row's ID while the row moves and ends with
    // the row. Rows are found by offset through an index (see
    // DataGridViewRowHeights), so scrolling, hit testing and painting stay
    // logarithmic in the row count; a change to the rows rebuilds the index
    // in one pass over them while any row has its own height. The index
    // keeps heights in 1/64 logical unit (owner, 2026-11-12, as
    // VirtualRowsView does), so the getter returns the height set rounded
    // to the nearest 1/64 (DataGridViewRowHeights::stored_height): whole,
    // half and quarter units come back exactly. Both throw
    // std::out_of_range for a row past the end; the setter throws
    // std::out_of_range for a height outside [4, 4096] and raises
    // row_height_changed when the height changes.
    [[nodiscard]] double row_height_at(DataGridViewRowPosition row) const;
    void set_row_height_at(DataGridViewRowPosition row, double height);
    // Returns a row to row_height(), raising row_height_changed when that
    // changes its height. Throws std::out_of_range for a row past the end.
    void reset_row_height_at(DataGridViewRowPosition row);
    // Gives a row its preferred height once, as its own (Windows Forms'
    // AutoResizeRow), raising row_height_changed when it changes. Throws
    // std::out_of_range for a row past the end.
    void auto_resize_row(DataGridViewRowPosition row,
                         DataGridViewAutoSizeRowMode mode = DataGridViewAutoSizeRowMode::all_cells);
    // Sizes every row once, or the rows shown for a displayed mode
    // (AutoResizeRows). Throws std::invalid_argument for none.
    void auto_resize_rows(DataGridViewAutoSizeRowsMode mode = DataGridViewAutoSizeRowsMode::all_cells);
    // The height, in logical units at text scale 1, a cell or a row header
    // asks for: its content (a wrapped text cell's lines at its column's
    // width), its padding and its grid line (Windows Forms'
    // GetPreferredHeight), rounded to the row index's 1/64 unit as a row
    // height is stored (DataGridViewRowHeights::stored_height).
    [[nodiscard]] double preferred_cell_height(DataGridViewRowPosition row, std::size_t column) const;
    [[nodiscard]] double preferred_row_header_height(DataGridViewRowPosition row) const;
    // The height the shown column headers' text and padding want, in
    // logical units (Windows Forms' GetPreferredHeight for the header band);
    // column_headers_height when no column is shown.
    [[nodiscard]] double preferred_column_headers_height() const;
    // Sets column_headers_height to the preferred height, within 4 to 256
    // (AutoResizeColumnHeadersHeight).
    void auto_resize_column_headers_height();

    // -- column order ------------------------------------------------------
    // The grid shows its columns in display order: index order once the
    // columns are set; an added column goes last and a removed one leaves
    // no gap. Display order rules what the user sees and walks: the
    // columns' places, Left and Right, Tab, range selection, the semantic
    // column indices and the clipboard's fields. Column indices (cell
    // addresses, events) never change with it.
    [[nodiscard]] DataGridViewDisplayIndex column_display_index(std::size_t column) const;
    // Moves a column to a display index, the columns between shifting by one
    // (Windows Forms' DisplayIndex setter), and raises
    // column_display_index_changed for every column whose display index
    // changed, in their new order. Throws std::out_of_range for an unknown
    // column or an index past the last.
    void set_column_display_index(std::size_t column, DataGridViewDisplayIndex display_index);
    // The column shown at a display index. Throws std::out_of_range past the
    // last.
    [[nodiscard]] std::size_t column_at_display_index(DataGridViewDisplayIndex display_index) const;

    // -- scrolling -------------------------------------------------------
    // The position of the first scrolling row: the first row shown under
    // the column headers, or under the frozen rows (frozen_row_count) when
    // there are any; the layout keeps it at or past them.
    [[nodiscard]] DataGridViewRowPosition first_displayed_row() const noexcept {
        const DataGridViewRowPosition first{scroll_first_row()};
        return first;
    }
    void set_first_displayed_row(DataGridViewRowPosition row);
    // How far the cells are scrolled left, in logical units at text scale 1;
    // frozen columns do not scroll, and offset zero shows the first
    // scrolling column beside them.
    [[nodiscard]] double horizontal_scroll_offset() const noexcept { return horizontal_offset_; }
    void set_horizontal_scroll_offset(double offset);
    // The first scrolling column shown, wholly or in part, past the frozen
    // columns (Windows Forms' FirstDisplayedScrollingColumnIndex), or none;
    // and how much of it is scrolled out of view, in logical units at text
    // scale 1 (FirstDisplayedScrollingColumnHiddenWidth).
    [[nodiscard]] stxlib::Optional<std::size_t> first_displayed_scrolling_column() const;
    [[nodiscard]] double first_displayed_scrolling_column_hidden_width() const;
    // Scrolls so that a shown, unfrozen column starts beside the frozen
    // columns (the layout then keeps the offset within the scroll range).
    // Throws std::out_of_range for an unknown column and std::logic_error
    // for a hidden or frozen one.
    void set_first_displayed_scrolling_column(std::size_t column);
    // The rows a paint shows, partly visible ones included: positions
    // [first_displayed_row, displayed_row_end), after the frozen rows.
    [[nodiscard]] DataGridViewRowPosition displayed_row_end() const;
    [[nodiscard]] std::shared_ptr<VScrollBar> vertical_scroll_bar() const noexcept { return vertical_bar_; }
    [[nodiscard]] std::shared_ptr<HScrollBar> horizontal_scroll_bar() const noexcept { return horizontal_bar_; }

    // The current cell at its row's present position, or none. The grid keeps
    // it by row ID, so it stays on its row when rows move.
    [[nodiscard]] stxlib::Optional<DataGridViewCellAddress> current_cell() const;
    // The current cell's row ID, or none.
    [[nodiscard]] stxlib::Optional<DataGridViewRowId> current_row_id() const;
    // Moves the current cell, committing any edit first, and selects it alone.
    // Returns false, changing nothing, when the edit does not commit. Throws
    // std::out_of_range for a cell past the rows or columns and
    // std::logic_error for a cell in a hidden column.
    bool set_current_cell(stxlib::Optional<DataGridViewCellAddress> cell);
    // A plain address is refused: pass stxlib::Optional<DataGridViewCellAddress>::of(cell).
    bool set_current_cell(DataGridViewCellAddress cell) = delete;
    [[nodiscard]] bool is_cell_selected(DataGridViewRowPosition row, std::size_t column) const;
    [[nodiscard]] bool is_row_selected(DataGridViewRowPosition row) const;
    // In full-row mode a cell's selection is its row's, in full-column mode
    // its column's. Throws std::out_of_range for a cell past the rows or
    // columns.
    void set_cell_selected(DataGridViewRowPosition row, std::size_t column, bool selected);
    // Throws std::logic_error in full-column mode, where rows are not
    // selected (as Windows Forms refuses Row.Selected there).
    void set_row_selected(DataGridViewRowPosition row, bool selected);
    // Whether a whole column is selected (Windows Forms' Column.Selected):
    // in full-column mode, or by a header click under column_header_select.
    // Setting it throws std::logic_error in the other modes and
    // std::out_of_range for an unknown column.
    [[nodiscard]] bool is_column_selected(std::size_t column) const;
    void set_column_selected(std::size_t column, bool selected);
    // The selected columns' indices in order (Windows Forms' SelectedColumns).
    [[nodiscard]] std::vector<std::size_t> selected_columns() const;
    // The selected cells at their rows' present positions, by row then
    // column; in full-row mode every cell of every selected row, and every
    // cell of every selected column.
    [[nodiscard]] std::vector<DataGridViewCellAddress> selected_cells() const;
    // The selected rows' present positions in order: full-row selections, or
    // in the other modes the rows whose every cell is selected.
    [[nodiscard]] std::vector<DataGridViewRowPosition> selected_rows() const;
    void clear_selection();
    // Selects every cell (or row); allowed only with multi_select.
    void select_all();

    // -- editing ---------------------------------------------------------
    [[nodiscard]] bool is_current_cell_in_edit_mode() const noexcept { return editing_; }
    // Puts the current text cell in edit, or opens the current combo box
    // cell's choices. Returns false for no current cell, a read-only cell, a
    // check box or button cell, or a cancelled cell_begin_edit.
    bool begin_edit(bool select_all = true);
    // Commits the edit in progress: cell_validating, then conversion to the
    // column's value kind, then the value. Returns true when no edit is in
    // progress or it committed; false leaves the cell in edit, marked invalid.
    bool end_edit();
    // Discards the edit in progress.
    void cancel_edit();
    // Stores the text edit's value without leaving edit (Windows Forms'
    // CommitEdit): conversion, then the value; cell_validating is not
    // raised. Returns true when no text edit is in progress or it stored;
    // false (after data_error) when it did not.
    bool commit_edit();
    // Shows the cell's stored value in the editor again, discarding what was
    // typed (Windows Forms' RefreshEdit). False when no text edit is in
    // progress.
    bool refresh_edit();
    // Whether the edit in progress holds a value the cell does not: the user
    // changed the editor's text, or notify_current_cell_dirty said so.
    [[nodiscard]] bool is_current_cell_dirty() const noexcept { return cell_dirty_; }
    // Whether the current row holds changes the user made since it became
    // current: a dirty cell, a committed value, or a row the user added.
    [[nodiscard]] bool is_current_row_dirty() const noexcept;
    // Marks the edit in progress dirty or clean, raising
    // current_cell_dirty_state_changed when that changes; ignored when no
    // edit is in progress.
    void notify_current_cell_dirty(bool dirty);
    // The hosted editor. It is laid out over the current cell only while a
    // text cell is in edit.
    [[nodiscard]] std::shared_ptr<TextBox> editing_control() const noexcept { return editor_; }
    [[nodiscard]] bool drop_down_open() const noexcept;
    void close_drop_down() noexcept;

    // -- events ----------------------------------------------------------
    // Raised once after an operation changes which cells or rows are selected.
    [[nodiscard]] Event<>& selection_changed() noexcept { return selection_changed_; }
    // Raised after the current cell moves to another cell, with the new cell
    // or none; not when only its row's position changes.
    [[nodiscard]] Event<stxlib::Optional<DataGridViewCellAddress>>& current_cell_changed() noexcept {
        return current_cell_changed_;
    }
    [[nodiscard]] Event<DataGridViewCellCancelEvent&>& cell_begin_edit() noexcept { return cell_begin_edit_; }
    // Raised when an edit ends, committed or discarded.
    [[nodiscard]] Event<const DataGridViewCellEvent&>& cell_end_edit() noexcept { return cell_end_edit_; }
    [[nodiscard]] Event<DataGridViewCellValidatingEvent&>& cell_validating() noexcept {
        return cell_validating_;
    }
    // Raised after a cell's value changes: an edit, a toggle, a choice or
    // set_cell_value.
    [[nodiscard]] Event<const DataGridViewCellEvent&>& cell_value_changed() noexcept {
        return cell_value_changed_;
    }
    // Raised when a button cell, an image cell's image or a link cell's
    // link is clicked, or a check box cell toggled, by the user.
    [[nodiscard]] Event<const DataGridViewCellEvent&>& cell_content_click() noexcept {
        return cell_content_click_;
    }
    // Raised when the pointer is pressed and released over the same cell
    // after the press made it current (Windows Forms' CellClick), after any
    // cell_content_click; a release an editor takes raises none.
    [[nodiscard]] Event<const DataGridViewCellEvent&>& cell_click() noexcept { return cell_click_; }
    // Raised after cell_click when the press was a second or later click
    // (Windows Forms' CellDoubleClick).
    [[nodiscard]] Event<const DataGridViewCellEvent&>& cell_double_click() noexcept { return cell_double_click_; }
    // Raised after a pointer press on a row header, or its semantic press,
    // made the row current (Windows Forms' RowHeaderMouseClick).
    [[nodiscard]] Event<const DataGridViewRowEvent&>& row_header_click() noexcept { return row_header_click_; }
    // See DataGridViewRowPrePaintEvent and DataGridViewRowPostPaintEvent.
    [[nodiscard]] Event<DataGridViewRowPrePaintEvent&>& row_pre_paint() noexcept { return row_pre_paint_; }
    [[nodiscard]] Event<DataGridViewRowPostPaintEvent&>& row_post_paint() noexcept { return row_post_paint_; }
    // Repaint one row (its header and cells), one cell, or one column (its
    // header and cells) at the next paint (Windows Forms' InvalidateRow,
    // InvalidateCell, InvalidateColumn): for a program whose row paint
    // hooks or owner drawing change what they draw between frames. Only
    // the shown part is damaged, cut to its frozen or scrolling pane;
    // with the cell region the whole grid is redrawn. Each throws
    // std::out_of_range past the rows or columns.
    void invalidate_row(DataGridViewRowPosition row);
    void invalidate_cell(DataGridViewRowPosition row, std::size_t column);
    void invalidate_column(std::size_t column);
    // See DataGridViewScrollStatistics.
    [[nodiscard]] DataGridViewScrollStatistics scroll_statistics() const noexcept { return scroll_statistics_; }
    // See DataGridViewRowsChangedEvent and DataGridViewColumnChangedEvent.
    // Raised after the change, the grid laid out again at the next flush.
    [[nodiscard]] Event<const DataGridViewRowsChangedEvent&>& rows_added() noexcept { return rows_added_; }
    [[nodiscard]] Event<const DataGridViewRowsChangedEvent&>& rows_removed() noexcept { return rows_removed_; }
    [[nodiscard]] Event<const DataGridViewColumnChangedEvent&>& column_added() noexcept { return column_added_; }
    [[nodiscard]] Event<const DataGridViewColumnChangedEvent&>& column_removed() noexcept { return column_removed_; }
    // See DataGridViewEditingControlShowingEvent.
    [[nodiscard]] Event<const DataGridViewEditingControlShowingEvent&>& editing_control_showing() noexcept {
        return editing_control_showing_;
    }
    // The pointer over cells and headers (Windows Forms' CellMouseEnter,
    // CellMouseLeave, CellMouseMove, CellMouseDown, CellMouseUp,
    // CellMouseClick and CellMouseDoubleClick), for every button. Order: a
    // move onto another cell or header raises leave for the old one, then
    // enter for the new one, then move; a press raises down; a release
    // raises up, then click when it is over what was pressed, then
    // double_click when the press was a second or later click. Each is
    // raised before the grid acts on the pointer event (selection, editing,
    // resizing); a handler that disposes of the grid ends the event. Not
    // raised while a column or row is resized or a column is dragged.
    // (cell_enter and cell_leave are Windows Forms' CellEnter and
    // CellLeave: the current cell's moves.)
    [[nodiscard]] Event<const DataGridViewCellMouseEvent&>& cell_mouse_enter() noexcept { return cell_mouse_enter_; }
    [[nodiscard]] Event<const DataGridViewCellMouseEvent&>& cell_mouse_leave() noexcept { return cell_mouse_leave_; }
    [[nodiscard]] Event<const DataGridViewCellMouseEvent&>& cell_mouse_move() noexcept { return cell_mouse_move_; }
    [[nodiscard]] Event<const DataGridViewCellMouseEvent&>& cell_mouse_down() noexcept { return cell_mouse_down_; }
    [[nodiscard]] Event<const DataGridViewCellMouseEvent&>& cell_mouse_up() noexcept { return cell_mouse_up_; }
    [[nodiscard]] Event<const DataGridViewCellMouseEvent&>& cell_mouse_click() noexcept { return cell_mouse_click_; }
    [[nodiscard]] Event<const DataGridViewCellMouseEvent&>& cell_mouse_double_click() noexcept {
        return cell_mouse_double_click_;
    }
    // Raised for each cell tooltip the semantic tree reads; see
    // DataGridViewCellToolTipTextNeededEvent.
    [[nodiscard]] Event<DataGridViewCellToolTipTextNeededEvent&>& cell_tool_tip_text_needed() noexcept {
        return cell_tool_tip_text_needed_;
    }
    // Where a point in the grid's own coordinates falls (Windows Forms'
    // HitTest), against the layout the grid last arranged.
    [[nodiscard]] DataGridViewHitTestInfo hit_test_at(Point local) const;
    // Raised after the virtual row order switched mode, with the reason.
    [[nodiscard]] Event<const DataGridViewRowOrderModeChange&>& row_order_mode_changed() noexcept {
        return row_order_mode_changed_;
    }
    // Raised when a value does not reach its cell.
    [[nodiscard]] Event<DataGridViewDataErrorEvent&>& data_error() noexcept { return data_error_; }
    // Raised after an edit's value is validated and stored, before
    // cell_end_edit.
    [[nodiscard]] Event<const DataGridViewCellEvent&>& cell_validated() noexcept { return cell_validated_; }
    // Raised with the new state when is_current_cell_dirty changes.
    [[nodiscard]] Event<bool>& current_cell_dirty_state_changed() noexcept {
        return current_cell_dirty_state_changed_;
    }
    // Moving the current cell, by the user or the program, runs in this
    // order. The edit in progress commits (cell_validating, cell_validated,
    // cell_end_edit); a commit that fails stops the move. When the row
    // changes, row_validating may keep the current row. Then the current
    // cell moves and cell_leave, row_leave (when the row changes),
    // row_validated (when it was validated), row_enter, default_values_needed
    // (entering the new row), cell_enter and current_cell_changed are raised.
    // Handlers of these events may not call set_current_cell
    // (std::logic_error); a handler that moves rows or the current cell
    // otherwise ends the remaining enter events of the move. A move that
    // follows a binding source's position is not validated.
    [[nodiscard]] Event<DataGridViewRowCancelEvent&>& row_validating() noexcept { return row_validating_; }
    [[nodiscard]] Event<const DataGridViewRowEvent&>& row_validated() noexcept { return row_validated_; }
    [[nodiscard]] Event<const DataGridViewCellEvent&>& cell_enter() noexcept { return cell_enter_; }
    [[nodiscard]] Event<const DataGridViewCellEvent&>& cell_leave() noexcept { return cell_leave_; }
    [[nodiscard]] Event<const DataGridViewRowEvent&>& row_enter() noexcept { return row_enter_; }
    [[nodiscard]] Event<const DataGridViewRowEvent&>& row_leave() noexcept { return row_leave_; }
    [[nodiscard]] Event<DataGridViewRowValuesEvent&>& default_values_needed() noexcept {
        return default_values_needed_;
    }
    [[nodiscard]] Event<const DataGridViewRowEvent&>& user_added_row() noexcept { return user_added_row_; }
    [[nodiscard]] Event<DataGridViewRowCancelEvent&>& user_deleting_row() noexcept { return user_deleting_row_; }
    [[nodiscard]] Event<const DataGridViewRowEvent&>& user_deleted_row() noexcept { return user_deleted_row_; }
    // Raised after cancel_row_edit discarded the row the user added.
    [[nodiscard]] Event<const DataGridViewRowEvent&>& row_edit_cancelled() noexcept { return row_edit_cancelled_; }
    [[nodiscard]] Event<const DataGridViewCellEvent&>& cell_error_text_changed() noexcept {
        return cell_error_text_changed_;
    }
    [[nodiscard]] Event<const DataGridViewRowEvent&>& row_error_text_changed() noexcept {
        return row_error_text_changed_;
    }
    // Raised by cell_error_text and row_error_text for virtual and bound
    // rows, so that the application can give error text it keeps itself.
    [[nodiscard]] Event<DataGridViewCellErrorTextNeededEvent&>& cell_error_text_needed() noexcept {
        return cell_error_text_needed_;
    }
    [[nodiscard]] Event<DataGridViewRowErrorTextNeededEvent&>& row_error_text_needed() noexcept {
        return row_error_text_needed_;
    }
    // Raised when a column header is clicked, with the column's index.
    [[nodiscard]] Event<std::size_t>& column_header_click() noexcept { return column_header_click_; }
    [[nodiscard]] Event<DataGridViewSortCompareEvent&>& sort_compare() noexcept { return sort_compare_; }
    // Raised after a sort ordered the rows.
    [[nodiscard]] Event<>& sorted() noexcept { return sorted_; }
    // Raised after a column's width changes, with the column's index.
    [[nodiscard]] Event<std::size_t>& column_width_changed() noexcept { return column_width_changed_; }
    // Raised after a column's display index changes, with the column's index.
    [[nodiscard]] Event<std::size_t>& column_display_index_changed() noexcept {
        return column_display_index_changed_;
    }
    // Raised after a row's height changes (set_row_height_at,
    // reset_row_height_at), with the row.
    [[nodiscard]] Event<const DataGridViewRowEvent&>& row_height_changed() noexcept { return row_height_changed_; }
    [[nodiscard]] Event<DataGridViewCellFormattingEvent&>& cell_formatting() noexcept { return cell_formatting_; }
    [[nodiscard]] Event<DataGridViewCellParsingEvent&>& cell_parsing() noexcept { return cell_parsing_; }

    // -- Control ---------------------------------------------------------
    void arrange(Rect final_bounds) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    // The cell region: a value
    // stored into one cell damages that cell alone, at its geometry after
    // the next layout; a scroll redraws the whole grid and folds it.
    void gather_content_regions() override;
    [[nodiscard]] Dirty fold_content_regions() noexcept override;
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_wheel(MouseEventArgs& arguments) override;
    void on_mouse_leave() override;
    void on_key_preview(KeyEvent& event) override;
    void on_key_down(KeyEventArgs& arguments) override;
    void on_text_input(TextInputEvent& event) override;
    void on_focus_changed(bool focused) override;
    void on_attachment_committed() noexcept override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    // A finger pans the rows and the scrolling columns when they overflow
    // (TouchAction); its pan position is the horizontal offset and the
    // first displayed row in logical units plus the offset a
    // precise wheel left in the top row; its snap travel is the way to the
    // row boundary its scroll_snap rests on (scrollable_control/row_scroll.hpp).
    [[nodiscard]] TouchDeclaration touch_declaration(Point window_position) const override;
    [[nodiscard]] std::vector<SemanticNode> semantic_virtual_children() const override;
    // Its bars' axes (gui-study item 13); a scroll moves the bars as the
    // user's input would.
    [[nodiscard]] stxlib::Optional<SemanticScroll> semantic_scroll() const override;
    bool on_semantic_scroll(const SemanticScrollRequest& request) override;
    bool on_semantic_action(SemanticAction action, std::string_view value) override;
    bool on_semantic_child_action(std::string_view stable_id, SemanticAction action,
                                  std::string_view value) override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    [[nodiscard]] AnatomyStateSet anatomy_states() const override;
    [[nodiscard]] std::size_t realized_item_count() const override;
    [[nodiscard]] std::string realized_item_stable_id(std::size_t item) const override;
    [[nodiscard]] AnatomyStateSet realized_item_anatomy_states(std::size_t item) const override;

    // The parts it publishes, as dot members.
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry well;
        PartGeometry edge;
        PartGeometry column_header_band;
        PartGeometry row_header_band;
        PartGeometry top_left_header;
        PartGeometry horizontal_scroll_bar;
        PartGeometry vertical_scroll_bar;
        PartGeometry scroll_corner;
        PartGeometry editor;
        PartGeometry focus;
        // Where a dragged column header would go: a bar at that column
        // boundary, present only during the drag.
        PartGeometry column_drop_indicator;
    };
    // The states it publishes, as dot members (see Control::States).
    struct GUI_FORMS_API States final {
        bool normal{};
        bool enabled{};
        bool disabled{};
        bool focused{};
        bool focus_visible{};
        bool read_only{};
    };
    [[nodiscard]] Parts parts() const;
    [[nodiscard]] States states() const;

    // The "row" item system: one realized item per visible row.
    struct GUI_FORMS_API RowParts final {
        PartGeometry row_header;
        PartGeometry row_header_label;
        // The current row's arrow, the pencil while it is dirty, or the new
        // row's star.
        PartGeometry row_glyph;
        // The error glyph of a row with error text, at the header's end.
        PartGeometry row_error;
        PartGeometry row_rule;
        // The resize hit region on the header's bottom edge, while the user
        // may resize rows.
        PartGeometry row_grip;
    };
    // The states of one realized row, as dot members.
    struct GUI_FORMS_API RowStates final {
        bool selected{};
        bool current{};
        bool read_only{};
        // A row with error text.
        bool invalid{};
        // A row whose height the user is dragging.
        bool captured{};
    };
    // One realized row, a value record, not a control: its position, its
    // semantic node's stable ID, its parts and its states.
    struct GUI_FORMS_API Row final {
        DataGridViewRowPosition position{};
        std::string stable_id;
        RowParts parts;
        RowStates states;
    };
    [[nodiscard]] std::vector<Row> realized_rows() const;

    // The "cell" item system: one realized item per visible cell. A part a
    // cell's kind does not show is absent.
    struct GUI_FORMS_API CellParts final {
        PartGeometry cell;
        PartGeometry cell_selection;
        PartGeometry cell_content;
        PartGeometry cell_image;
        // A link cell's link: its text's extent, which a click must hit.
        PartGeometry cell_link;
        // The link's underline: a one-unit rule just below the baseline.
        PartGeometry cell_link_underline;
        PartGeometry cell_check_well;
        PartGeometry cell_check_indicator;
        PartGeometry cell_button_face;
        PartGeometry cell_button_label;
        PartGeometry cell_drop_down;
        PartGeometry cell_drop_down_glyph;
        PartGeometry cell_vertical_rule;
        PartGeometry cell_horizontal_rule;
        PartGeometry cell_focus;
        // The error glyph of a cell with error text, at the cell's end.
        PartGeometry cell_error;
    };
    // The states of one realized cell, as dot members.
    struct GUI_FORMS_API CellStates final {
        bool selected{};
        bool current{};
        bool read_only{};
        // A cell whose edit did not commit, or with error text.
        bool invalid{};
        bool checked{};
        // A three-state check box cell whose value is empty.
        bool indeterminate{};
        bool pressed{};
        bool open{};
        bool focus_visible{};
        // A link cell whose link is visited; a cell state of the grid's own
        // (as LinkLabel's).
        bool visited{};
    };
    // One realized cell, a value record, not a control: its cell address, its
    // semantic node's stable ID, its parts and its states.
    struct GUI_FORMS_API Cell final {
        DataGridViewCellAddress address{};
        std::string stable_id;
        CellParts parts;
        CellStates states;
    };
    [[nodiscard]] std::vector<Cell> realized_cells() const;

    // The "column" item system: one realized item per visible column header.
    struct GUI_FORMS_API ColumnParts final {
        PartGeometry column_header;
        PartGeometry column_label;
        PartGeometry sort_glyph;
        PartGeometry column_divider;
        PartGeometry column_grip;
    };
    // The states of one realized column, as dot members.
    struct GUI_FORMS_API ColumnStates final {
        bool hot{};
        bool pressed{};
        bool captured{};
        // Application-defined column states, as ObjectView's.
        bool sorted_ascending{};
        bool sorted_descending{};
    };
    // One realized column, a value record, not a control: its index, its
    // semantic node's stable ID, its parts and its states.
    struct GUI_FORMS_API Column final {
        std::size_t index{};
        std::string stable_id;
        ColumnParts parts;
        ColumnStates states;
    };
    [[nodiscard]] std::vector<Column> realized_columns() const;

protected:
    // Its natural size (collection_view_natural_size, layout study stage
    // A), where its container does not stretch it; min-content equals
    // max-content.
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void on_dispose() noexcept override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    [[nodiscard]] ItemSystemIndex publish_realized_item_system(std::size_t item) const override;
    void publish_realized_item_geometry(std::size_t item, std::span<PartGeometry> geometry) const override;

private:
    // Where the grid's bands, cells and bars sit, from one layout pass over
    // the client rectangle. Every rectangle is local; sizes are scaled.
    struct GridLayout final {
        Rect client{};
        Rect column_header_band{};
        Rect row_header_band{};
        Rect top_left{};
        // The cell viewport: below the column headers, right of the row
        // headers, and short of the scroll bars.
        Rect data{};
        Rect horizontal_bar{};
        Rect vertical_bar{};
        Rect scroll_corner{};
        double row_height{};
        double scale{1.0};
        // Right to left: the rectangles above are mirrored about `client`
        // and columns run from the data band's right edge.
        bool mirrored{};
    };
    // What a local point is over.
    enum class HitZone : std::uint8_t {
        none,
        cell,
        column_header,
        column_divider,
        row_header,
        row_divider,
        top_left,
        column_headers_divider,
    };
    struct HitResult final {
        HitZone zone{HitZone::none};
        DataGridViewRowPosition row{};
        std::size_t column{};
        // column_headers_divider: whether `column` names the header under
        // the strip.
        bool edge_column{};
    };
    // A press's row and column by identity (the row's ID, the column's
    // name), taken before the press runs the program's handlers, which may
    // remove or move rows and columns. `row` and
    // `column` say which the zone names.
    struct PressIdentity final {
        std::string row_id{};
        std::string column_name{};
        bool row{};
        bool column{};
    };
    [[nodiscard]] PressIdentity press_identity(const HitResult& hit) const;
    // The press at its row's and column's present positions, or none when
    // the handlers removed either.
    [[nodiscard]] stxlib::Optional<HitResult> resolve_press(const HitResult& hit, const PressIdentity& pressed) const;
    // How a key or click moves the current cell and the selection.
    enum class SelectionGesture : std::uint8_t { replace, extend, toggle };
    // The kind of edit in progress.
    enum class EditKind : std::uint8_t { none, text, choice };

    // Row identity, as ObjectView keeps it: lookups by ID text without
    // building a string.
    struct RowIdHash final {
        using is_transparent = void;
        [[nodiscard]] std::size_t operator()(std::string_view id) const noexcept {
            const std::size_t result = std::hash<std::string_view>{}(id);
            return result;
        }
    };
    // Row ID text to the row's position in presentation order.
    using RowPositions = std::unordered_map<std::string, std::size_t, RowIdHash, std::equal_to<>>;
    using RowIdSet = std::unordered_set<std::string, RowIdHash, std::equal_to<>>;
    // The column indices of one row's selected cells, sorted and unique.
    using SelectedColumns = std::vector<std::size_t>;
    using SelectedCells = std::unordered_map<std::string, SelectedColumns, RowIdHash, std::equal_to<>>;
    // A cell by its row's identity: the current cell, the selection anchor
    // and a pressed button or image cell, which stay on their row when rows
    // move.
    struct CellKey final {
        // The membrane's String, whose copy cannot throw, so a CellKey copies
        // as plain data and stxlib::Optional<CellKey> copies too.
        String row_id{};
        std::size_t column{};

        friend bool operator==(const CellKey& left, const CellKey& right) {
            const bool equal = left.row_id == right.row_id && left.column == right.column;
            return equal;
        }
    };

    // Model access over the three row sources, by present position. The ID
    // is a copy: a virtual order in window mode may replace its window
    // while the caller still uses it.
    [[nodiscard]] std::string row_id_text(DataGridViewRowPosition row) const;
    [[nodiscard]] bool row_read_only(DataGridViewRowPosition row) const;
    [[nodiscard]] bool cell_read_only(DataGridViewRowPosition row, std::size_t column) const;
    [[nodiscard]] BindingValue stored_value(DataGridViewRowPosition row, std::size_t column) const;
    bool store_value(DataGridViewRowPosition row, std::size_t column, const BindingValue& value);
    void validate_column(const DataGridViewColumn& column) const;
    // Throws std::invalid_argument for invalid UTF-8 or more values than
    // columns.
    void validate_row_text(const DataGridViewRow& row) const;
    // A fresh "row.N" ID no row and not the new row holds; the overload
    // checks against `used` (rows being assigned) instead of the index.
    [[nodiscard]] std::string generated_row_id();
    [[nodiscard]] std::string generated_row_id(const RowPositions& used);
    // Whether a data row holds id, by the index of whichever source holds
    // the rows (bound rows: bound_index_; unbound: row_positions_).
    [[nodiscard]] bool row_id_taken(std::string_view id) const;
    // Throws std::invalid_argument for an empty, repeated or invalid UTF-8
    // ID in a virtual order.
    static void validate_virtual_order(const std::vector<DataGridViewRowId>& order);
    void require_virtual_rows(const char* what) const;
    // Before a reported change: the first displayed row's ID, when held
    // without asking a source.
    [[nodiscard]] stxlib::Optional<gui_forms::String> held_top_row() const;
    // After a reported change: the first displayed row back on its ID, the
    // change counted, and the mode chosen again.
    void after_reported_change(const stxlib::Optional<gui_forms::String>& top, std::size_t changed);
    // Chooses the mode by the policy and the thresholds, switching and
    // raising row_order_mode_changed when it changes. `cause` is the reason
    // reported for a switch the policy or a source made.
    void update_row_order_mode(DataGridViewRowOrderSwitchReason cause);
    void switch_row_order(DataGridViewRowOrderMode mode, DataGridViewRowOrderSwitchReason reason);
    void require_cell(DataGridViewRowPosition row, std::size_t column) const;
    void structure_changed();
    void reset_row_state();
    // Automatic column sizing: the width `mode` gives a column (logical
    // units; none for none and fill), applied by arrange to every auto-sized
    // column, fill columns last. values_changed is the invalidation of a
    // value change, which lays the grid out again when a column sizes by
    // its cells.
    [[nodiscard]] stxlib::Optional<double> automatic_width(std::size_t column, DataGridViewAutoSizeColumnMode mode,
                                                        const GridLayout& layout) const;
    void apply_auto_sizes();
    void distribute_fill_width();
    // A row's preferred height under a mode, from 4 to 4096; none when a
    // formatting handler changed the grid while it was measured. Applied by
    // arrange after the columns' widths (apply_row_auto_sizes).
    [[nodiscard]] stxlib::Optional<double> automatic_height(std::size_t position, DataGridViewAutoSizeRowMode mode) const;
    void apply_row_auto_sizes();
    // column_headers_height_size_mode auto_size: the band takes the
    // preferred height at each layout, first in arrange (the height is one
    // text line, independent of the columns' widths), written without
    // structure_changed (header_auto_size_writing_).
    void apply_column_headers_auto_size();
    [[nodiscard]] bool column_resizable(std::size_t column) const;
    [[nodiscard]] bool row_resizable() const noexcept;
    void values_changed();
    // A value stored into the cell `key` names: the cell region notes it,
    // or values_changed when the cells size rows or columns or the cell is
    // no longer placed.
    void cell_changed(const CellKey& key);
    // Sorting: the comparison sort_compare's handlers decide (a functor
    // over row indices), the mutation refusal while comparisons run, the
    // reorder both sorts end with, and the automatic sort of a header click.
    struct SortCompareOrder;
    struct RowComparerOrder;
    // Asks `comparer` for the order of two rows; false when it destroyed the
    // grid, which is then not read again.
    bool compare_rows(const DataGridViewRowComparer& comparer, std::size_t left, std::size_t right,
                      std::int32_t& result) const;
    struct SortingScope;
    void require_not_sorting() const;
    void apply_row_order(const std::vector<std::size_t>& order);
    void sort_from_header(std::size_t column);
    bool copy_selection_to_clipboard();
    [[nodiscard]] std::string row_header_text(DataGridViewRowPosition row) const;
    void detach_data_source() noexcept;
    // auto_generate_columns: the columns a source's schema adds, and a
    // column name made from a field's.
    void generate_columns(const BindingSchema& schema);
    [[nodiscard]] std::string generated_column_name(std::string_view field) const;
    // A shown column's left edge in the scrolling columns' coordinates
    // (from the frozen columns' end), in logical units at text scale 1.
    [[nodiscard]] double scrolling_left(std::size_t display) const noexcept;
    void on_source_list_changed(const BindingListChange& change);
    void on_source_position_changed(std::ptrdiff_t position);

    // The identity index. Unbound rows: row_positions_ maps every row's ID
    // to its position and is rebuilt whenever rows are added, removed or
    // reordered. Bound rows: bound_index_ follows the source's list changes
    // one by one (O(log n) each) and is rebuilt on a reset. Either way a
    // lookup is checked against the row at the position it finds.
    void rebuild_row_index();
    // Writes the positions of the rows from `first` to the end (unbound).
    void index_rows_from(std::size_t first);
    [[nodiscard]] stxlib::Optional<std::size_t> find_row(std::string_view row_id) const;
    // The position an event reports for a row: its indexed position, which
    // for a row being removed is the position it had.
    [[nodiscard]] DataGridViewRowPosition event_position(std::string_view row_id) const;
    [[nodiscard]] DataGridViewCellEvent cell_event(const CellKey& cell) const;
    // The cell or header at a local point, and the cell_mouse_* payload for
    // one at the pointer event's point.
    // Where a pointer event lands (defined with the private records below).
    struct MouseTarget;
    [[nodiscard]] MouseTarget mouse_target_at(Point local) const;
    [[nodiscard]] DataGridViewCellMouseEvent cell_mouse_event(const MouseTarget& target, const PointerEvent& event,
                                                              Point local) const;
    // Raises the cell_mouse_* events for a pointer event before the grid
    // acts on it; false when a handler disposed of the grid.
    [[nodiscard]] bool raise_cell_mouse(const PointerEvent& event, Point local);
    // The row hooks of one paint: raises row_pre_paint for every shown row
    // (false when a handler changed the grid's structure or disposed of
    // it), finds a row's answer, applies it to a resolved cell, and raises
    // row_post_paint, gathering the overlays offset by `offset` into
    // row_overlays_ (false likewise).
    [[nodiscard]] bool prepare_row_paints(const GridLayout& layout);
    [[nodiscard]] const DataGridViewRowPrePaintEvent* row_paint_of(DataGridViewRowPosition row) const noexcept;
    void apply_row_paint(const DataGridViewRowPrePaintEvent& answer, DataGridViewCellsCell& cell) const;
    [[nodiscard]] bool gather_row_overlays(const GridLayout& layout, Point offset);
    [[nodiscard]] Rect row_paint_bounds(DataGridViewRowPosition row, const GridLayout& layout) const;
    // A check box cell's state: checked or not, or none (indeterminate) for
    // an empty value in a three-state column.
    [[nodiscard]] stxlib::Optional<bool> check_state(DataGridViewRowPosition row, std::size_t column) const;
    // Whether a combo box cell shows its drop-down button.
    [[nodiscard]] bool shows_drop_down(DataGridViewRowPosition row, std::size_t column) const;
    // The cell's tooltip: empty unless show_cell_tool_tips holds and a
    // cell_tool_tip_text_needed handler set valid UTF-8.
    [[nodiscard]] std::string cell_tool_tip_text(DataGridViewRowPosition row, std::size_t column) const;
    [[nodiscard]] CellKey key_of(DataGridViewCellAddress cell) const;
    [[nodiscard]] stxlib::Optional<DataGridViewCellAddress> address_of(const CellKey& cell) const;
    [[nodiscard]] stxlib::Optional<std::size_t> current_position() const;
    [[nodiscard]] bool is_current_row(DataGridViewRowPosition row) const;
    [[nodiscard]] bool is_current_cell(DataGridViewRowPosition row, std::size_t column) const;
    // After rows left the index: drops the selections, anchor and pressed
    // button of rows that are gone, and moves a current cell whose row is
    // gone to the row now at `former_current` (its row's old position), the
    // new last row, or none.
    void drop_missing_rows(stxlib::Optional<std::size_t> former_current);

    // Layout and geometry: one function per part, used by paint and by the
    // published anatomy.
    [[nodiscard]] GridLayout grid_layout() const;
    [[nodiscard]] double content_width() const noexcept;
    [[nodiscard]] double column_left(std::size_t column, const GridLayout& layout) const noexcept;
    [[nodiscard]] Rect column_header_bounds(std::size_t column, const GridLayout& layout) const noexcept;
    [[nodiscard]] Rect row_header_bounds(DataGridViewRowPosition row, const GridLayout& layout) const;
    [[nodiscard]] Rect cell_bounds(DataGridViewRowPosition row, std::size_t column,
                                   const GridLayout& layout) const;
    // The display indices of the first scrolling column shown (past the
    // frozen ones) and one past the last column shown.
    [[nodiscard]] std::size_t first_visible_display(const GridLayout& layout) const noexcept;
    [[nodiscard]] std::size_t visible_display_end(const GridLayout& layout) const noexcept;
    // A run of indices the grid shows: the frozen ones, [0, frozen_end),
    // then the scrolled ones, [first, end), with frozen_end <= first <= end.
    // Iterated as `for (i = span.start(); i < span.end; i = span.next(i))`;
    // `at` maps an item count from the run's start to its index.
    struct IndexSpan final {
        std::size_t frozen_end{};
        std::size_t first{};
        std::size_t end{};
        [[nodiscard]] std::size_t start() const noexcept { return frozen_end != 0U ? 0U : first; }
        [[nodiscard]] std::size_t next(std::size_t index) const noexcept {
            const std::size_t following = index + 1U;
            return following == frozen_end ? first : following;
        }
        [[nodiscard]] std::size_t count() const noexcept { return frozen_end + (end - first); }
        [[nodiscard]] std::size_t at(std::size_t item) const noexcept {
            return item < frozen_end ? item : first + (item - frozen_end);
        }
        [[nodiscard]] bool contains(std::size_t index) const noexcept {
            return index < frozen_end || (index >= first && index < end);
        }
        // The last index of the run; the run must not be empty.
        [[nodiscard]] std::size_t last() const noexcept { return end > first ? end - 1U : frozen_end - 1U; }
    };
    // One pane of the data area for painting: a row range, a display range,
    // and whether those rows and columns are the frozen ones.
    struct PaneRange final {
        std::size_t row_begin{};
        std::size_t row_end{};
        std::size_t display_begin{};
        std::size_t display_end{};
        bool rows_frozen{};
        bool columns_frozen{};
    };
    // The display positions and the rows a paint shows.
    [[nodiscard]] IndexSpan display_span(const GridLayout& layout) const noexcept;
    [[nodiscard]] IndexSpan row_span(const GridLayout& layout) const;
    // The shown columns through the last frozen one, as a count of display
    // positions, and their width in logical units at text scale 1.
    [[nodiscard]] std::size_t frozen_display_count() const noexcept;
    [[nodiscard]] double frozen_columns_width() const noexcept;
    // frozen_row_count cut to the rows there are, and the first scrolling
    // row: first_row_ kept at or past them and cut to the rows.
    [[nodiscard]] std::size_t frozen_rows() const noexcept;
    [[nodiscard]] std::size_t scroll_first_row() const noexcept;
    // The part of `band` the frozen or the scrolling columns show in (its
    // reading start, or the rest), and of `band` the frozen or scrolling
    // rows show in (its top, or the rest). A cell is cut to both.
    [[nodiscard]] Rect column_pane(bool frozen, Rect band, const GridLayout& layout) const noexcept;
    [[nodiscard]] Rect row_pane(bool frozen, Rect band, const GridLayout& layout) const;
    [[nodiscard]] Rect cell_pane(DataGridViewRowPosition row, std::size_t column, const GridLayout& layout) const;
    // The first row shown: the first frozen row, or the first scrolling row.
    [[nodiscard]] std::size_t first_shown_row() const noexcept;
    // Whether the grid has frozen columns or rows shown.
    [[nodiscard]] bool has_frozen_panes() const noexcept;
    // Display order upkeep: the order reset to index order, a column
    // appended or removed, and the display index a drag at `x` would give.
    void reset_display_order();
    void append_display_column();
    void remove_display_column(std::size_t column);
    void insert_display_column(std::size_t column);
    // Rebuilds shown_order_ and shown_indices_ from the display order and
    // the columns' visibility; every change to either calls it.
    void refresh_shown_order();
    // A column's width as laid out: its width when shown, zero when hidden.
    [[nodiscard]] double shown_width(std::size_t column) const noexcept;
    // The shown columns' placement (the column model shared with
    // VirtualRowsView): their widths in display order and the frozen run,
    // rebuilt by columns_placed_changed, which every change of the shown
    // order (after refresh_shown_order rebuilds it), a width or a column's
    // freezing calls (laid out on change, so a
    // read allocates nothing and stays noexcept; STXC A5). Starts, the frozen
    // width and the column at an offset cost O(1) or O(log columns).
    [[nodiscard]] const ColumnStrip& column_strip() const noexcept { return column_strip_; }
    void columns_placed_changed();
    [[nodiscard]] DataGridViewDisplayIndex order_target_at(double x, const GridLayout& layout) const;
    void end_column_order();
    // The row height index, rebuilt first when the rows changed since it
    // was built.
    [[nodiscard]] const DataGridViewRowHeights& row_heights() const;
    // row_heights' lazy step: the index built for `count` rows at
    // `default_height`, own heights raised to `minimum`.
    [[nodiscard]] const DataGridViewRowHeights& resolve_row_heights(std::size_t count, double minimum,
                                                                    double default_height) const;
    // A change to the rows: structure_changed, and the index rebuilt.
    void rows_changed();
    // A row's top relative to the data area's, in layout units: a frozen
    // row's from the first row's, a scrolling row's from the first
    // scrolling row's, below the frozen rows.
    [[nodiscard]] double row_offset(std::size_t position, const GridLayout& layout) const;
    // The part of the first scrolling row a precise wheel left scrolled
    // away, in logical units (row_scroll_).
    [[nodiscard]] double top_row_scroll(const GridLayout& layout) const;
    // The row extents row_scroll.hpp's precise_row_scroll walks.
    struct RowExtent final {
        const DataGridViewRowHeights* heights{};
        [[nodiscard]] double operator()(std::size_t row) const noexcept;
    };
    // The first row that would show `last` whole at the viewport's bottom
    // (`last` itself when it is taller than the viewport).
    [[nodiscard]] std::size_t first_row_ending_at(std::size_t last, const GridLayout& layout) const;
    [[nodiscard]] std::size_t visible_row_end(const GridLayout& layout) const;
    // The scrolling rows shown whole from the first displayed row down.
    [[nodiscard]] std::size_t fully_visible_rows(const GridLayout& layout) const;
    [[nodiscard]] std::size_t maximum_first_row(const GridLayout& layout) const;
    [[nodiscard]] double maximum_horizontal_offset(const GridLayout& layout) const noexcept;
    [[nodiscard]] Parts grid_parts(const GridLayout& layout) const;
    [[nodiscard]] RowParts row_parts(DataGridViewRowPosition row, const GridLayout& layout) const;
    // A cell's formatted content: the text it shows (cell_text) and the style
    // it draws with, as cell_formatting left them.
    struct FormattedCell final {
        std::string text{};
        DataGridViewCellStyle style{};
    };
    [[nodiscard]] FormattedCell formatted_cell(DataGridViewRowPosition row, std::size_t column) const;
    // The text a cell shows for its formatted text: a button or link
    // column's text when it is empty, an image column's description.
    [[nodiscard]] std::string shown_text(DataGridViewRowPosition row, std::size_t column, std::string formatted) const;
    // A sparkline cell's numbers into sparkline_values_ (non-numeric items
    // as NaN); empty for a value that is not a collection.
    void gather_sparkline_values(DataGridViewRowPosition row, std::size_t column);
    // Draws the sparkline cell's values in `content`.
    void paint_sparkline_cell(Painter& painter, DataGridViewRowPosition row, std::size_t column, Rect content,
                              const GridLayout& layout);
    // The height of one line of text in `font` (already effective), as the
    // content role sets it.
    [[nodiscard]] double text_line_height(FontSpec face) const;
    // A cell's parts, laid out for its formatted content, with that content
    // and the content box (the cell less its padding) owner drawing paints
    // in. cell_parts is its parts alone.
    // One wrapped line of a cell's text: a byte range of it (trailing
    // spaces and line end excluded) and its width.
    struct WrappedTextLine final {
        std::size_t begin_byte{};
        std::size_t end_byte{};
        double width{};
    };
    // A wrapped text cell also has its lines, the box they take (the
    // content part, before it is cut to the cell) and their line height;
    // `lines` is empty when the text is not wrapped.
    struct CellLayout final {
        CellParts parts{};
        // With text_provided, the style alone: the text is the region's
        // provider's, and no value was asked for or formatted.
        FormattedCell content{};
        bool text_provided{};
        Rect content_box{};
        std::vector<WrappedTextLine> lines{};
        Rect lines_box{};
        double line_height{};
    };
    // A style's colors for a part, selected or not; none where the theme's
    // stand.
    struct AuthoredColours final {
        stxlib::Optional<Color> background{};
        stxlib::Optional<Color> foreground{};
    };
    [[nodiscard]] static AuthoredColours authored_colours(const DataGridViewCellStyle& style, bool selected);
    [[nodiscard]] CellLayout cell_layout(DataGridViewRowPosition row, std::size_t column,
                                         const GridLayout& layout) const;
    // The same, leaving the text to the region's provider when `provide_text`
    // and the cell is one it fills (a text column, not wrapped):
    // CellLayout::text_provided says which it did.
    [[nodiscard]] CellLayout cell_layout(DataGridViewRowPosition row, std::size_t column, const GridLayout& layout,
                                         bool provide_text) const;
    [[nodiscard]] CellParts cell_parts(DataGridViewRowPosition row, std::size_t column,
                                       const GridLayout& layout) const;
    // A link cell's link within the cell's content area: its text's extent,
    // placed by the cell's alignment and cut at the content area's end, and
    // its underline, one unit high just below the text's baseline.
    struct CellLink final {
        Rect text{};
        Rect underline{};
    };
    // The face a cell with `style` draws its text in: the style's font, else
    // the grid's.
    [[nodiscard]] FontSpec cell_face(const DataGridViewCellStyle& style) const;
    // None for empty text or an empty content area.
    [[nodiscard]] stxlib::Optional<CellLink> cell_link(std::string_view text, PartTextAlignment alignment,
                                                       FontSpec face, Rect content) const;
    // Throws std::out_of_range for a cell past the rows or columns and
    // std::invalid_argument for one outside a link column.
    void require_link_cell(DataGridViewRowPosition row, std::size_t column) const;
    [[nodiscard]] bool is_link_visited(std::string_view row_id, std::size_t column) const;
    // Where an image cell draws its image, before the cut at the cell's
    // edges, and the image; none for another kind of cell, an empty value or
    // an image the window does not hold.
    struct CellImage final {
        ImageId image{};
        Rect bounds{};
    };
    [[nodiscard]] stxlib::Optional<CellImage> cell_image(DataGridViewRowPosition row, std::size_t column,
                                                         Rect inside) const;
    [[nodiscard]] ColumnParts column_parts(std::size_t column, const GridLayout& layout) const;
    [[nodiscard]] AnatomyStateSet row_states(DataGridViewRowPosition row) const;
    [[nodiscard]] AnatomyStateSet cell_states(DataGridViewRowPosition row, std::size_t column) const;
    [[nodiscard]] AnatomyStateSet column_states(std::size_t column) const;
    [[nodiscard]] HitResult hit_test(Point local) const;
    // Realized items in paint order: rows, then cells row by row, then
    // column headers. A slot names one: its item system, the row of a row or
    // cell, and the column of a cell or header.
    struct RealizedSlot final {
        ItemSystemIndex system{};
        DataGridViewRowPosition row{};
        std::size_t column{};
    };
    [[nodiscard]] RealizedSlot realized_slot(const GridLayout& layout, std::size_t item) const;
    // Allocates when the row height index is rebuilt (row_heights), so it
    // may throw (STXC A5, class (c)).
    [[nodiscard]] std::size_t realized_row_count(const GridLayout& layout) const;
    [[nodiscard]] std::size_t realized_column_count(const GridLayout& layout) const noexcept;
    void paint_row(Painter& painter, DataGridViewRowPosition row, const GridLayout& layout) const;
    // False when a cell_formatting or draw_item_content handler changed the
    // grid's structure: the paint then stops.
    [[nodiscard]] bool paint_cell(Painter& painter, DataGridViewRowPosition row, std::size_t column,
                                  const GridLayout& layout);
    // Where a resolved cell's text comes from: resolved here, or, when
    // `provided`, from the region's provider for the row at `row` of the
    // snapshot's provided_rows, if the cell is one it fills.
    struct CellTextSource final {
        bool provided{};
        std::size_t row{};
    };
    // Resolves one cell for the shared cell painter, its parts
    // moved by `offset`, appending its text and wrapped lines to `into`'s
    // buffers (none for a provided cell). False when a cell_formatting
    // handler changed the grid's structure (nothing is appended then).
    [[nodiscard]] bool resolve_cell(DataGridViewRowPosition row, std::size_t column, const GridLayout& layout,
                                    Point offset, CellTextSource source, DataGridViewCellsSnapshot& into,
                                    DataGridViewCellsCell& resolved);
    // The cell region (cells_on_sub_surface): resolves the visible cells
    // into a snapshot in the region's coordinates and sends it with a new
    // content epoch. False when a handler changed the grid's structure: the
    // paint then stops and the next one sends the cells.
    [[nodiscard]] bool send_cells_snapshot(const GridLayout& layout, const Parts& grid);
    // Whether this paint's cells go to the cell region.
    [[nodiscard]] bool cells_on_region() const noexcept;
    // Throws std::invalid_argument for a style the setters refuse.
    static void validate_cell_style(const DataGridViewCellStyle& style);
    void require_column(std::size_t column) const;
    void paint_column_header(Painter& painter, std::size_t column, const GridLayout& layout) const;
    void synchronize_scroll_bars(const GridLayout& layout);
    void on_vertical_scroll(double value);
    void on_horizontal_scroll(double value);
    // A scroll's paint. Called after first_row_ or horizontal_offset_
    // changed from `former_first` (the first scrolling row the last arrange
    // showed) and `former_offset`, with the layout from before: the
    // scrolling pane's painted pixels move by a scroll copy
    // (Control::scroll_content) when scroll_copy_allowed, and the grid is
    // marked for arrange, hit testing and semantics; otherwise the whole
    // grid is redrawn, folding the cell region.
    void scroll_moved(const GridLayout& layout, std::size_t former_first, double former_offset,
                      double former_row_scroll);
    // Whether a scroll leaves every painted pixel of the scrolling pane in
    // place relative to its rows and columns: no cell region (its pixels
    // are on another surface), no row auto sizing and no displayed-cells
    // column auto sizing (both re-measure what a scroll shows), and the row
    // heights current.
    [[nodiscard]] bool scroll_copy_allowed() const;
    // Whether program code draws part of the rows: a row_pre_paint or
    // row_post_paint subscriber, owner_draw, or an owner-drawn column. Such
    // a grid's scroll repaints the scrolling pane instead of copying it,
    // since the program may draw a row differently after the scroll.
    [[nodiscard]] bool rows_drawn_by_program() const;
    void scroll_into_view(DataGridViewCellAddress cell);

    // Selection, kept by row ID.
    [[nodiscard]] bool cell_in_selection(std::string_view row_id, std::size_t column) const;
    [[nodiscard]] bool row_in_selection(std::string_view row_id) const;
    [[nodiscard]] std::size_t selected_cell_count() const noexcept;
    void insert_selected_cell(const std::string& row_id, std::size_t column);
    void erase_selected_cell(std::string_view row_id, std::size_t column);
    void insert_selected_row(const std::string& row_id);
    void erase_selected_row(std::string_view row_id);
    [[nodiscard]] bool column_in_selection(std::size_t column) const;
    void insert_selected_column(std::size_t column);
    void erase_selected_column(std::size_t column);
    // Whether a column header click selects its column (full_column_select
    // and column_header_select) instead of sorting.
    [[nodiscard]] bool header_selects_column() const noexcept;
    // A column header's click under those modes: selects the column alone,
    // or toggles it with `toggle` under multi_select.
    void select_column_from_header(std::size_t column, bool toggle);
    void select_range(DataGridViewCellAddress from, DataGridViewCellAddress to);
    bool move_current(DataGridViewCellAddress target, SelectionGesture gesture);
    // A row header's click: makes `row` current in the current column and,
    // in cell mode with a plain click, selects the whole row. False when the
    // row could not become current.
    bool click_row_header(DataGridViewRowPosition row, SelectionGesture gesture);
    // Sets the current cell and raises the leave and enter events of the
    // move; `validated` says row_validating ran for a row change.
    void apply_current(stxlib::Optional<CellKey> cell, bool validated = false);
    // Before the current cell leaves its row for `target` (none: no cell):
    // row_validating. False when a handler kept the row.
    [[nodiscard]] bool validate_row_change(const stxlib::Optional<CellKey>& target);
    // Focus moved in the window: when it left the grid and its editor, the
    // edit ends and the current row is validated (Windows Forms' Leave).
    void on_window_focus_moved(const FocusedControlChange& change);
    // The error texts the grid holds, without raising the needed events.
    [[nodiscard]] std::string held_cell_error_text(DataGridViewRowPosition row, std::size_t column) const;
    [[nodiscard]] std::string held_row_error_text(DataGridViewRowPosition row) const;
    [[nodiscard]] DataGridViewRowEvent row_event(std::string_view row_id) const;
    void require_settled_current() const;
    void clear_selection_state() noexcept;
    void select_current_alone();
    // Raises selection_changed when the selection revision moved past `before`.
    void publish_selection(std::uint64_t before);

    // Editing and activation.
    enum class EditTrigger : std::uint8_t { keystroke, f2, entering, pointer };
    [[nodiscard]] bool edit_trigger_allowed(EditTrigger trigger) const noexcept;
    bool begin_text_edit(std::string initial_text, bool select_all);
    // Converts and stores a text edit's value, raising data_error when it does
    // not reach the cell: stored (a changed value), unchanged (the cell held
    // it already), kept_invalid (the edit stays, marked invalid) or discarded
    // (a data_error handler gave the edit up).
    enum class CommitOutcome : std::uint8_t { stored, unchanged, kept_invalid, discarded };
    [[nodiscard]] CommitOutcome commit_text(const CellKey& key, DataGridViewCellAddress at, const std::string& text);
    // Stores a value the user gave, the new row becoming a row first. When
    // the value does not reach the cell, data_error is raised (commit) and
    // `keep_edit` is its handler's cancel.
    struct UserStore final {
        bool stored{};
        bool keep_edit{};
    };
    [[nodiscard]] UserStore store_user_value(DataGridViewCellAddress cell, const BindingValue& value,
                                             const std::string& formatted);
    void set_cell_dirty(bool dirty);
    void on_editor_text_changed(const std::string& text);
    bool open_choices();
    void on_choice_invoked(const MenuItemInvocation& invocation);
    void on_choices_open_changed(bool open);
    void on_editor_focus(bool focused);
    void finish_edit();
    bool toggle_check(DataGridViewCellAddress cell);
    void click_content(DataGridViewCellAddress cell);
    bool activate_current();

    // The new row.
    [[nodiscard]] std::size_t data_row_count() const noexcept;
    [[nodiscard]] bool new_row_shown() const noexcept;
    [[nodiscard]] bool is_new_row(DataGridViewRowPosition row) const noexcept;
    // Gives the new row an ID when it has none, or when a row of the grid's
    // or a record took its ID (the current cell, anchor and selection follow).
    void renew_new_row_id(bool force);
    void rekey_row(const std::string& from, const std::string& to);
    // Makes the new row a row of the grid's or a record of the source's.
    bool add_new_row();
    void fill_default_values();
    bool delete_selected_rows();
    void remove_row_by_id(const std::string& row_id);

    // Navigation.
    [[nodiscard]] bool navigation_key(KeyEvent& event);
    // Whether Tab with these modifiers moves between cells (standard_tab
    // swaps Tab and Ctrl+Tab); otherwise the Tab is left to the window.
    [[nodiscard]] bool tabs_between_cells(Modifier modifiers) const;
    // Raise rows_added and rows_removed (none for a count of 0). The reset
    // raises rows_removed for `former` rows from 0, then rows_added for the
    // rows now there. Each returns false when a handler disposed the grid.
    [[nodiscard]] bool raise_rows_added(std::size_t position, std::size_t count);
    [[nodiscard]] bool raise_rows_removed(std::size_t position, std::size_t count);
    [[nodiscard]] bool raise_rows_reset(std::size_t former);
    [[nodiscard]] bool tab_key(bool backward);

    // Semantics.
    [[nodiscard]] std::string cell_stable_id(DataGridViewRowPosition row, std::size_t column) const;
    [[nodiscard]] std::string column_stable_id(std::size_t column) const;
    [[nodiscard]] std::string row_header_prefix() const;
    [[nodiscard]] std::string cell_error_prefix() const;
    [[nodiscard]] std::string row_error_prefix() const;
    [[nodiscard]] SemanticNode error_glyph_node(std::string stable_id, const std::string& text,
                                                const PartGeometry& glyph, const Rect& absolute) const;
    [[nodiscard]] stxlib::Optional<DataGridViewCellAddress> cell_from_stable_id(std::string_view id) const;

    std::vector<DataGridViewColumn> columns_{};
    DataGridViewRowSource row_source_{DataGridViewRowSource::unbound};
    // Unbound rows, in presentation order.
    // What prepare_edit readied for written: an assignment's identity
    // index, the current row's position before an erasure or replacement,
    // and whether an insertion took the new row's ID.
    RowPositions edit_index_{};
    stxlib::Optional<std::size_t> edit_former_current_{};
    bool edit_takes_new_row_id_{};
    // The unbound rows before the edit, for an assignment's rows_removed;
    // and set while the grid edits `rows` as part of a larger change that
    // raises its own rows_added and rows_removed.
    std::size_t edit_former_count_{};
    bool quiet_row_edits_{};
    // The replaced rows taken at a settle; reused across layouts.
    std::vector<std::uint32_t> settled_rows_{};
    // The cell viewport at the last arrange: a change repaints everything.
    Rect settled_data_{};
    // The cells changed since the last gather, as (row position, column
    // index); past cells_region_capacity changes the grid repaints whole.
    static constexpr std::size_t cells_region_capacity = 256U;
    ContentRegion cells_region_{*this, cells_region_capacity};
    std::uint64_t next_row_number_{1U};
    std::shared_ptr<DataGridViewCellValueProvider> provider_{};
    // Virtual rows: the application's order of row IDs,
    // the window source window mode asks, the policy and its thresholds, the
    // changes reported since the last layout pass and in the pass before,
    // and the reason the order last went to window mode.
    DataGridViewRowOrder virtual_order_{};
    std::shared_ptr<DataGridViewRowWindowSource> window_source_{};
    std::size_t changes_this_pass_{};
    std::size_t changes_last_pass_{};
    DataGridViewRowOrderSwitchReason window_reason_{DataGridViewRowOrderSwitchReason::row_count};
    std::shared_ptr<BindingSource> data_source_{};
    SubscriptionToken source_list_changed_{};
    SubscriptionToken source_position_changed_{};
    bool synchronizing_position_{};
    // The identity index of unbound rows.
    RowPositions row_positions_{};
    // The identity index of bound rows (null until a binding source is
    // set), and the current row's position when a list change removed it
    // part way through one notification's changes, for drop_missing_rows
    // once the index holds every row again.
    std::unique_ptr<detail::DataGridViewBoundIndex> bound_index_{};
    stxlib::Optional<std::size_t> bound_removed_current_{};

    std::shared_ptr<TextBox> editor_{};
    std::shared_ptr<VScrollBar> vertical_bar_{};
    std::shared_ptr<HScrollBar> horizontal_bar_{};
    // The cell region while cells_on_sub_surface: the first child, under the
    // editor and the bars, transparent to hit testing (the grid keeps its
    // input) and no tab stop.
    std::shared_ptr<SubSurfaceHost> cells_host_{};
    // set_cells_text_provider: the provider while no region holds it, and
    // whether one is set (here or in the region's content).
    std::unique_ptr<DataGridViewCellsTextProvider> cells_text_provider_{};
    bool cells_text_provided_{};
    // One resolved cell's text and lines while the grid paints its cells
    // itself, kept so that its buffers are reused from cell to cell.
    DataGridViewCellsSnapshot paint_scratch_{};
    // Sparkline cells: one workspace per column index (grown to the column
    // count when a sparkline cell is painted, reused across rows) and the
    // painted cell's values, reused from cell to cell.
    std::vector<SparklineWorkspace> sparkline_workspaces_{};
    std::vector<double> sparkline_values_{};
    SubscriptionToken editor_focus_{};
    // The window whose focus changes the grid follows, and the subscription.
    Window* followed_window_{};
    SubscriptionToken window_focus_{};
    SubscriptionToken vertical_scrolled_{};
    SubscriptionToken horizontal_scrolled_{};
    bool synchronizing_scroll_{};
    std::unique_ptr<ContextMenu> choices_{};
    // One command per combo box choice row, grown as columns need more and
    // reused across openings.
    std::vector<std::shared_ptr<Command>> choice_commands_{};
    SubscriptionToken choice_invoked_{};
    SubscriptionToken choices_changed_{};

    // The position of the first displayed row.
    std::size_t first_row_{};
    double horizontal_offset_{};
    // Where a precise wheel left the rows within the first scrolling row
    // (row_scroll.hpp), in logical units: they stand row_scroll_ higher
    // while the first row is row_scroll_top_ (top_row_scroll), else on a
    // boundary.
    double row_scroll_{};
    std::size_t row_scroll_top_{};

    // The current cell, the anchor of an extended selection and a button or
    // image cell held by the pointer, by row ID. Each names a row in the
    // index or is empty.
    stxlib::Optional<CellKey> current_{};
    stxlib::Optional<CellKey> anchor_{};
    stxlib::Optional<CellKey> pressed_content_{};
    // The cell a press made current, and whether that press was a second
    // or later click, until the release raises cell_click.
    // With the press: whether it was a double (or later) click, read only
    // with the cell it names (the sweep: no bool beside the optional).
    struct PressedCell final {
        CellKey key{};
        bool twice{};
    };
    stxlib::Optional<PressedCell> pressed_cell_{};
    // The cell or header under the pointer, and the one a press went down
    // on with its click count, for the cell_mouse_* events; rows by ID.
    struct MouseTarget final {
        DataGridViewHitTestType area{DataGridViewHitTestType::none};
        std::string row_id{};
        std::size_t column{};
        friend bool operator==(const MouseTarget& left, const MouseTarget& right) noexcept {
            const bool equal = left.area == right.area && left.row_id == right.row_id && left.column == right.column;
            return equal;
        }
    };
    MouseTarget hovered_target_{};
    MouseTarget pressed_target_{};
    std::uint32_t pressed_target_clicks_{};
    // Cell-mode selections by row ID; a row with no selected cell has no
    // entry.
    SelectedCells selected_cells_{};
    // Whole columns selected (full_column_select, or a header click under
    // column_header_select), by column index, sorted and unique; cleared
    // with the rest of the selection, so every column change clears it.
    SelectedColumns selected_columns_{};
    // Full-row selections by row ID.
    RowIdSet selected_rows_{};
    // Visited link cells by row ID, as selected_cells_ keeps cells: sorted
    // unique column indices, and no entry for a row with none.
    SelectedCells visited_links_{};
    // Error text by row ID: one row's cells' texts by column (no entry for a
    // cell without text), and rows' own texts.
    using CellErrors = std::unordered_map<std::size_t, std::string>;
    using CellErrorRows = std::unordered_map<std::string, CellErrors, RowIdHash, std::equal_to<>>;
    using RowErrors = std::unordered_map<std::string, std::string, RowIdHash, std::equal_to<>>;
    CellErrorRows cell_errors_{};
    RowErrors row_errors_{};
    // The new row: its ID (given at construction) and the values it
    // shows, one per column; a row the user added that the current cell has
    // not left yet; and whether add_new_row is adding a record.
    DataGridViewRow new_row_{};
    stxlib::Optional<gui_forms::String> added_row_{};
    bool adding_row_{};
    // Both on by default, as in Windows Forms.
    bool allow_add_rows_{true};
    // Rows' own heights by row ID, and the index of every row's height by
    // position built from them. The index is a cache: const queries rebuild
    // it (resolve_row_heights, the one lazy step a const query takes) when
    // row_index_validity_ is stale or when the row count or default height
    // no longer match it; set_row_height_at updates it in place. The
    // scratch list is reused by each rebuild. Single UI thread.
    using RowHeightsById = std::unordered_map<std::string, double, RowIdHash, std::equal_to<>>;
    RowHeightsById own_row_heights_{};
    mutable DataGridViewRowHeights row_heights_{};
    // Whether the row-height index is stale: invalidated by the row
    // changes (reset_row_state, rows_changed, a structural edit, the
    // minimum row height), resolved where the index is built again
    // (resolve_row_heights, apply_row_auto_sizes).
    class RowIndexValidity final {
    public:
        [[nodiscard]] bool stale() const noexcept { return stale_; }
        void invalidate() noexcept { stale_ = true; }
        void resolved() noexcept { stale_ = false; }

    private:
        bool stale_{true};
    };
    mutable RowIndexValidity row_index_validity_{};
    mutable std::vector<DataGridViewRowHeight> row_height_scratch_{};
    // The shown columns' placement, rebuilt by columns_placed_changed; the
    // widths are its reused scratch.
    ColumnStrip column_strip_{};
    std::vector<double> column_strip_widths_{};
    DataGridViewScrollStatistics scroll_statistics_{};
    // Counts selection changes, so an operation raises selection_changed once.
    std::uint64_t selection_revision_{};
    // Counts structure_changed calls, so a paint can tell that a handler it
    // raised changed the grid.
    std::uint64_t structure_revision_{};
    // Set while arrange writes column_headers_height for auto_size
    // (apply_column_headers_auto_size), and cleared by the write's
    // written(): the pass in progress places the band at the new height, so
    // the write repaints without restarting layout through
    // structure_changed, and one layout pass settles.
    bool header_auto_size_writing_{false};
    // The last sort by a column, if the rows are still in its order, and
    // whether sort_compare's handlers are deciding comparisons now.
    stxlib::Optional<std::size_t> sorted_column_{};
    DataGridViewSortDirection sort_order_{DataGridViewSortDirection::none};
    bool sorting_{};
    // What the automatic sizes owe (scattered reads, ordered writes):
    // whether the cell modes' widths and the all modes' row heights need
    // measuring again. Written only by the named invalidations and the
    // takes at apply (apply_auto_sizes, apply_row_auto_sizes).
    class SizeValidity final {
    public:
        [[nodiscard]] bool widths_stale() const noexcept { return widths_; }
        [[nodiscard]] bool row_sizes_stale() const noexcept { return row_sizes_; }
        // The values, rows, columns or styles changed: both measured again.
        void content_changed() noexcept {
            widths_ = true;
            row_sizes_ = true;
        }
        // A column header's text, or the text scale the widths were
        // measured at, changed: the widths.
        void widths_changed() noexcept { widths_ = true; }
        // The rows, the text scale or the column widths the heights were
        // measured at changed: the row heights.
        void row_sizes_changed() noexcept { row_sizes_ = true; }
        // The takes at apply.
        void widths_applied() noexcept { widths_ = false; }
        void row_sizes_applied() noexcept { row_sizes_ = false; }

    private:
        bool widths_{true};
        bool row_sizes_{true};
    };
    SizeValidity size_validity_{};
    // The text scale the cell modes' widths were measured at.
    double auto_size_scale_{};
    // The text scale and column widths the row heights were measured at.
    double row_auto_size_scale_{};
    std::vector<double> row_auto_size_widths_{};

    // Cell styles (T4 style mapping). Rows' and cells' own styles are kept
    // by row ID, as error text is: one row's cells' styles by column (no
    // entry for a cell without one), and rows' own styles.
    using CellStyles = std::unordered_map<std::size_t, DataGridViewCellStyle>;
    using CellStyleRows = std::unordered_map<std::string, CellStyles, RowIdHash, std::equal_to<>>;
    using RowStyles = std::unordered_map<std::string, DataGridViewCellStyle, RowIdHash, std::equal_to<>>;
    CellStyleRows cell_styles_{};
    RowStyles row_styles_{};
    // The painted cell's stable ID, which its parts' keys and
    // draw_item_content's handlers borrow, kept for the whole raise even
    // when a handler replaces the rows.
    std::string paint_stable_id_{};

    EditKind edit_kind_{EditKind::none};
    bool editing_{};
    bool cell_dirty_{};
    // A value the user committed to the current row since it became current.
    bool row_dirty_{};
    // The grid writes the editor's text; its text_changed is not the user's.
    bool writing_editor_{};
    // The leave and enter events of a move are being raised.
    bool changing_current_{};
    SubscriptionToken editor_text_changed_{};
    bool ending_edit_{};
    bool edit_invalid_{};
    bool focused_{};
    stxlib::Optional<std::size_t> hot_column_{};
    stxlib::Optional<std::size_t> pressed_column_{};
    stxlib::Optional<std::size_t> resizing_column_{};
    // Display order: display_order_[display index] is a column index and
    // display_indices_[column index] its display index; both have one entry
    // per column.
    std::vector<std::size_t> display_order_{};
    std::vector<std::size_t> display_indices_{};
    // The shown columns in display order: shown_order_[shown position] is a
    // column index, one entry per shown column, and shown_indices_[column
    // index] the number of shown columns before that column in display
    // order (its shown position when it is shown), one entry per column.
    // Layout, painting, hit testing, the realized items, keyboard movement
    // and the semantic tree count positions in this order.
    std::vector<std::size_t> shown_order_{};
    std::vector<std::size_t> shown_indices_{};
    // A header drag in progress: where the press was, whether it moved far
    // enough to be a drag, and the display index the column would take.
    double order_start_x_{};
    bool ordering_{};
    stxlib::Optional<DataGridViewDisplayIndex> order_target_{};
    double resize_start_x_{};
    double resize_start_width_{};
    // A row header edge drag: the row, by position (rows do not move while
    // the pointer is captured), where the press was and the height then.
    // The row a row-divider drag resizes, by ID: rows that change during the
    // drag do not hand it to another row (audit 2026-12-20 Q29-003); a row
    // gone ends it.
    stxlib::Optional<DataGridViewRowId> resizing_row_{};
    double resize_start_y_{};
    double resize_start_height_{};
    // A drag of the column header band's bottom edge; it shares the start
    // point and height above with the row drag (one drag at a time).
    bool resizing_headers_{};

    Event<> selection_changed_{};
    Event<stxlib::Optional<DataGridViewCellAddress>> current_cell_changed_{};
    Event<DataGridViewCellCancelEvent&> cell_begin_edit_{};
    Event<const DataGridViewCellEvent&> cell_end_edit_{};
    Event<DataGridViewCellValidatingEvent&> cell_validating_{};
    Event<const DataGridViewCellEvent&> cell_value_changed_{};
    Event<const DataGridViewCellEvent&> cell_content_click_{};
    Event<const DataGridViewCellEvent&> cell_click_{};
    Event<const DataGridViewCellEvent&> cell_double_click_{};
    Event<const DataGridViewRowEvent&> row_header_click_{};
    Event<const DataGridViewEditingControlShowingEvent&> editing_control_showing_{};
    Event<DataGridViewRowPrePaintEvent&> row_pre_paint_{};
    Event<DataGridViewRowPostPaintEvent&> row_post_paint_{};
    Event<const DataGridViewRowsChangedEvent&> rows_added_{};
    Event<const DataGridViewRowsChangedEvent&> rows_removed_{};
    Event<const DataGridViewColumnChangedEvent&> column_added_{};
    Event<const DataGridViewColumnChangedEvent&> column_removed_{};
    // The shown rows' row_pre_paint answers of the last paint, in row_span
    // order (reused; prepare_row_paints refills it and nothing else clears
    // it, so they stay until the next paint asks again: the cells' part
    // declaration, cell_layout, reads them for the drawn states), and the
    // rows' overlay parts (reused likewise).
    std::vector<DataGridViewRowPrePaintEvent> row_paints_{};
    // The structure_revision_ the answers were asked under.
    std::uint64_t row_paints_revision_{};
    std::vector<DataGridViewRowOverlayPart> row_overlays_{};
    Event<const DataGridViewCellMouseEvent&> cell_mouse_enter_{};
    Event<const DataGridViewCellMouseEvent&> cell_mouse_leave_{};
    Event<const DataGridViewCellMouseEvent&> cell_mouse_move_{};
    Event<const DataGridViewCellMouseEvent&> cell_mouse_down_{};
    Event<const DataGridViewCellMouseEvent&> cell_mouse_up_{};
    Event<const DataGridViewCellMouseEvent&> cell_mouse_click_{};
    Event<const DataGridViewCellMouseEvent&> cell_mouse_double_click_{};
    Event<const DataGridViewRowOrderModeChange&> row_order_mode_changed_{};
    Event<std::size_t> column_header_click_{};
    Event<std::size_t> column_width_changed_{};
    Event<std::size_t> column_display_index_changed_{};
    Event<const DataGridViewRowEvent&> row_height_changed_{};
    // Raised from const reads (cell_text, layout, semantics), as the
    // provider is asked from them; its handlers may not change the grid.
    mutable Event<DataGridViewCellFormattingEvent&> cell_formatting_{};
    Event<DataGridViewCellParsingEvent&> cell_parsing_{};
    Event<DataGridViewSortCompareEvent&> sort_compare_{};
    Event<> sorted_{};
    Event<ItemContentPaint&> draw_item_content_{};
    Event<DataGridViewDataErrorEvent&> data_error_{};
    Event<const DataGridViewCellEvent&> cell_validated_{};
    Event<bool> current_cell_dirty_state_changed_{};
    Event<DataGridViewRowCancelEvent&> row_validating_{};
    Event<const DataGridViewRowEvent&> row_validated_{};
    Event<const DataGridViewCellEvent&> cell_enter_{};
    Event<const DataGridViewCellEvent&> cell_leave_{};
    Event<const DataGridViewRowEvent&> row_enter_{};
    Event<const DataGridViewRowEvent&> row_leave_{};
    Event<DataGridViewRowValuesEvent&> default_values_needed_{};
    Event<const DataGridViewRowEvent&> user_added_row_{};
    Event<DataGridViewRowCancelEvent&> user_deleting_row_{};
    Event<const DataGridViewRowEvent&> user_deleted_row_{};
    Event<const DataGridViewRowEvent&> row_edit_cancelled_{};
    Event<const DataGridViewCellEvent&> cell_error_text_changed_{};
    Event<const DataGridViewRowEvent&> row_error_text_changed_{};
    // Raised from const reads, as cell_formatting_ is.
    mutable Event<DataGridViewCellErrorTextNeededEvent&> cell_error_text_needed_{};
    mutable Event<DataGridViewCellToolTipTextNeededEvent&> cell_tool_tip_text_needed_{};
    mutable Event<DataGridViewRowErrorTextNeededEvent&> row_error_text_needed_{};
    friend struct DataGridViewRowsCapability<DataGridView>;
    // The rows' hooks (data_grid_view_rows.cpp): require_mutable, not
    // sorting, unbound rows, the rows' checks and generated IDs, and the
    // identity index readied first; then the index, the row state and
    // the touch.
    void prepare_edit(const decltype(rows)& cell, const CollectionEdit& edit, std::span<DataGridViewRow> incoming);
    void written(const decltype(rows)& cell, const CollectionEdit& edit);
    // Takes the rows' pending damage (in arrange) and repaints the shown
    // rows it reaches; everything when `whole` (the window moved, the
    // bounds changed, or cells size rows or columns).
    void settle_rows_damage(bool whole, const GridLayout& layout);
    // Whether a column or the rows are sized by the cells' contents.
    [[nodiscard]] bool sized_by_cells() const;
    // prepare_edit's parts, by edit kind, and the cell edit a row edit
    // cancels first (std::logic_error when its handlers edited the rows).
    void prepare_rows_assignment(std::span<DataGridViewRow> incoming);
    void prepare_rows_insertion(const CollectionEdit& edit, std::span<DataGridViewRow> incoming);
    void prepare_rows_erasure(const CollectionEdit& edit);
    void prepare_rows_replacement(const CollectionEdit& edit, std::span<DataGridViewRow> incoming);
    void cancel_edit_before_row_edit();
    // The routed form of a key the raisers left unhandled.
    void handle_key(KeyEvent& event);
    // The target phase in the routed form, from the mouse raisers.
    void handle_pointer(PointerEvent& event);
    // property_codemod begin DataGridView (tools/property_families/data_grid_view.json; generated, do not edit)
public:
    // DataGridView's property table: Control's entries, then its own.
    static constexpr std::size_t data_grid_view_property_count = Control::control_property_count + 5U;
    [[nodiscard]] static const std::array<PropertyEntry, data_grid_view_property_count>& data_grid_view_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

protected:
    // on_<property>_changed runs after a changed write's store and touch and
    // raises the property's change event, if it has one; otherwise it does
    // nothing (the class is final: nothing overrides it in C++). Only the
    // properties with a Windows Forms On<Property>Changed have one.
    void on_auto_size_columns_mode_changed();
    void on_auto_size_rows_mode_changed();
    void on_allow_user_to_delete_rows_changed();
    void on_default_cell_style_changed();
    void on_rows_default_cell_style_changed();
    void on_alternating_rows_default_cell_style_changed();
    void on_column_headers_default_cell_style_changed();
    void on_row_headers_default_cell_style_changed();
    void on_grid_color_changed();
    void on_background_color_changed();
    void on_border_style_changed();
    void on_cell_border_style_changed();
    void on_column_headers_border_style_changed();
    void on_row_headers_border_style_changed();
    void on_column_headers_height_changed();
    void on_row_headers_width_changed();
    void on_font_changed();
    void on_read_only_changed();
    void on_allow_user_to_resize_columns_changed();
    void on_allow_user_to_resize_rows_changed();
    void on_allow_user_to_order_columns_changed();
    void on_multi_select_changed();
    void on_edit_mode_changed();

private:
    friend struct DataGridViewAutoSizeColumnsModeCapability<DataGridView>;
    friend struct DataGridViewAutoSizeRowsModeCapability<DataGridView>;
    friend struct DataGridViewClipboardCopyModeCapability<DataGridView>;
    friend struct DataGridViewRowOrderPolicyCapability<DataGridView>;
    friend struct DataGridViewRowOrderThresholdsCapability<DataGridView>;
    friend struct DataGridViewAllowUserToDeleteRowsCapability<DataGridView>;
    friend struct DataGridViewShowCellToolTipsCapability<DataGridView>;
    friend struct DataGridViewShowCellErrorsCapability<DataGridView>;
    friend struct DataGridViewShowRowErrorsCapability<DataGridView>;
    friend struct DataGridViewShowEditingIconCapability<DataGridView>;
    friend struct DataGridViewDefaultCellStyleCapability<DataGridView>;
    friend struct DataGridViewRowsDefaultCellStyleCapability<DataGridView>;
    friend struct DataGridViewAlternatingRowsDefaultCellStyleCapability<DataGridView>;
    friend struct DataGridViewColumnHeadersDefaultCellStyleCapability<DataGridView>;
    friend struct DataGridViewRowHeadersDefaultCellStyleCapability<DataGridView>;
    friend struct DataGridViewEnableHeadersVisualStylesCapability<DataGridView>;
    friend struct DataGridViewGridColorCapability<DataGridView>;
    friend struct DataGridViewBackgroundColorCapability<DataGridView>;
    friend struct DataGridViewBorderStyleCapability<DataGridView>;
    friend struct DataGridViewCellBorderStyleCapability<DataGridView>;
    friend struct DataGridViewColumnHeadersBorderStyleCapability<DataGridView>;
    friend struct DataGridViewRowHeadersBorderStyleCapability<DataGridView>;
    friend struct DataGridViewDrawModeCapability<DataGridView>;
    friend struct DataGridViewColumnHeadersVisibleCapability<DataGridView>;
    friend struct DataGridViewRowHeadersVisibleCapability<DataGridView>;
    friend struct DataGridViewColumnHeadersHeightCapability<DataGridView>;
    friend struct DataGridViewColumnHeadersHeightSizeModeCapability<DataGridView>;
    friend struct DataGridViewRowHeadersWidthCapability<DataGridView>;
    friend struct DataGridViewRowHeightCapability<DataGridView>;
    friend struct DataGridViewMinimumRowHeightCapability<DataGridView>;
    friend struct DataGridViewFrozenRowCountCapability<DataGridView>;
    friend struct FontCapability<DataGridView>;
    friend struct DataGridViewReadOnlyCapability<DataGridView>;
    friend struct DataGridViewAllowUserToResizeColumnsCapability<DataGridView>;
    friend struct DataGridViewAllowUserToResizeRowsCapability<DataGridView>;
    friend struct DataGridViewAllowUserToOrderColumnsCapability<DataGridView>;
    friend struct DataGridViewSelectionModeCapability<DataGridView>;
    friend struct DataGridViewMultiSelectCapability<DataGridView>;
    friend struct DataGridViewEditModeCapability<DataGridView>;
    friend struct DataGridViewCellsOnSubSurfaceCapability<DataGridView>;
    friend struct DataGridViewAllowUserToAddRowsCapability<DataGridView>;
    friend struct DataGridViewAutoGenerateColumnsCapability<DataGridView>;
    friend struct DataGridViewStandardTabCapability<DataGridView>;
    friend struct DataGridViewDataSourceCapability<DataGridView>;
    friend struct ScrollSnapCapability<DataGridView>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(auto_size_columns_mode)& cell, DataGridViewAutoSizeColumnsMode& incoming);
    void written(const decltype(auto_size_columns_mode)& cell);
    void prepare_write(const decltype(auto_size_rows_mode)& cell, DataGridViewAutoSizeRowsMode& incoming);
    void written(const decltype(auto_size_rows_mode)& cell);
    void prepare_write(const decltype(clipboard_copy_mode)& cell, DataGridViewClipboardCopyMode& incoming);
    void written(const decltype(clipboard_copy_mode)& cell);
    void prepare_write(const decltype(row_order_policy)& cell, DataGridViewRowOrderPolicy& incoming);
    void written(const decltype(row_order_policy)& cell);
    void prepare_write(const decltype(row_order_thresholds)& cell, DataGridViewRowOrderThresholds& incoming);
    void written(const decltype(row_order_thresholds)& cell);
    void prepare_write(const decltype(allow_user_to_delete_rows)& cell, bool& incoming);
    void written(const decltype(allow_user_to_delete_rows)& cell);
    void prepare_write(const decltype(show_cell_tool_tips)& cell, bool& incoming);
    void written(const decltype(show_cell_tool_tips)& cell);
    void prepare_write(const decltype(show_cell_errors)& cell, bool& incoming);
    void written(const decltype(show_cell_errors)& cell);
    void prepare_write(const decltype(show_row_errors)& cell, bool& incoming);
    void written(const decltype(show_row_errors)& cell);
    void prepare_write(const decltype(show_editing_icon)& cell, bool& incoming);
    void written(const decltype(show_editing_icon)& cell);
    void prepare_write(const decltype(default_cell_style)& cell, DataGridViewCellStyle& incoming);
    void written(const decltype(default_cell_style)& cell);
    void prepare_write(const decltype(rows_default_cell_style)& cell, DataGridViewCellStyle& incoming);
    void written(const decltype(rows_default_cell_style)& cell);
    void prepare_write(const decltype(alternating_rows_default_cell_style)& cell, DataGridViewCellStyle& incoming);
    void written(const decltype(alternating_rows_default_cell_style)& cell);
    void prepare_write(const decltype(column_headers_default_cell_style)& cell, DataGridViewCellStyle& incoming);
    void written(const decltype(column_headers_default_cell_style)& cell);
    void prepare_write(const decltype(row_headers_default_cell_style)& cell, DataGridViewCellStyle& incoming);
    void written(const decltype(row_headers_default_cell_style)& cell);
    void prepare_write(const decltype(enable_headers_visual_styles)& cell, bool& incoming);
    void written(const decltype(enable_headers_visual_styles)& cell);
    void prepare_write(const decltype(grid_color)& cell, stxlib::Optional<Color>& incoming);
    void written(const decltype(grid_color)& cell);
    void prepare_write(const decltype(background_color)& cell, stxlib::Optional<Color>& incoming);
    void written(const decltype(background_color)& cell);
    void prepare_write(const decltype(border_style)& cell, BorderStyle& incoming);
    void written(const decltype(border_style)& cell);
    void prepare_write(const decltype(cell_border_style)& cell, DataGridViewCellBorderStyle& incoming);
    void written(const decltype(cell_border_style)& cell);
    void prepare_write(const decltype(column_headers_border_style)& cell, DataGridViewHeaderBorderStyle& incoming);
    void written(const decltype(column_headers_border_style)& cell);
    void prepare_write(const decltype(row_headers_border_style)& cell, DataGridViewHeaderBorderStyle& incoming);
    void written(const decltype(row_headers_border_style)& cell);
    void prepare_write(const decltype(draw_mode)& cell, ItemDrawMode& incoming);
    void written(const decltype(draw_mode)& cell);
    void prepare_write(const decltype(column_headers_visible)& cell, bool& incoming);
    void written(const decltype(column_headers_visible)& cell);
    void prepare_write(const decltype(row_headers_visible)& cell, bool& incoming);
    void written(const decltype(row_headers_visible)& cell);
    void prepare_write(const decltype(column_headers_height)& cell, double& incoming);
    void written(const decltype(column_headers_height)& cell);
    void prepare_write(const decltype(column_headers_height_size_mode)& cell, DataGridViewColumnHeadersHeightSizeMode& incoming);
    void written(const decltype(column_headers_height_size_mode)& cell);
    void prepare_write(const decltype(row_headers_width)& cell, double& incoming);
    void written(const decltype(row_headers_width)& cell);
    void prepare_write(const decltype(row_height)& cell, double& incoming);
    void written(const decltype(row_height)& cell);
    void prepare_write(const decltype(minimum_row_height)& cell, double& incoming);
    void written(const decltype(minimum_row_height)& cell);
    void prepare_write(const decltype(frozen_row_count)& cell, std::size_t& incoming);
    void written(const decltype(frozen_row_count)& cell);
    void prepare_write(const decltype(font)& cell, FontSpec& incoming);
    void written(const decltype(font)& cell);
    void prepare_write(const decltype(read_only)& cell, bool& incoming);
    void written(const decltype(read_only)& cell);
    void prepare_write(const decltype(allow_user_to_resize_columns)& cell, bool& incoming);
    void written(const decltype(allow_user_to_resize_columns)& cell);
    void prepare_write(const decltype(allow_user_to_resize_rows)& cell, bool& incoming);
    void written(const decltype(allow_user_to_resize_rows)& cell);
    void prepare_write(const decltype(allow_user_to_order_columns)& cell, bool& incoming);
    void written(const decltype(allow_user_to_order_columns)& cell);
    void prepare_write(const decltype(selection_mode)& cell, DataGridViewSelectionMode& incoming);
    void written(const decltype(selection_mode)& cell);
    void prepare_write(const decltype(multi_select)& cell, bool& incoming);
    void written(const decltype(multi_select)& cell);
    void prepare_write(const decltype(edit_mode)& cell, DataGridViewEditMode& incoming);
    void written(const decltype(edit_mode)& cell);
    void prepare_write(const decltype(cells_on_sub_surface)& cell, bool& incoming);
    void written(const decltype(cells_on_sub_surface)& cell);
    void write_view(const decltype(allow_user_to_add_rows)& cell, bool incoming);
    [[nodiscard]] bool read_view(const decltype(allow_user_to_add_rows)& cell) const;
    void prepare_write(const decltype(auto_generate_columns)& cell, bool& incoming);
    void written(const decltype(auto_generate_columns)& cell);
    void prepare_write(const decltype(standard_tab)& cell, bool& incoming);
    void written(const decltype(standard_tab)& cell);
    void write_view(const decltype(data_source)& cell, std::shared_ptr<BindingSource> incoming);
    [[nodiscard]] std::shared_ptr<BindingSource> read_view(const decltype(data_source)& cell) const;
    void prepare_write(const decltype(scroll_snap)& cell, ScrollSnap& incoming);
    void written(const decltype(scroll_snap)& cell);
    // property_codemod end DataGridView
};

} // namespace gui_forms
