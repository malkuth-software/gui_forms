#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/diagnostics/hit_areas/hit_areas.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/image_list.hpp"
#include "gui_forms/controls/check_box_values.hpp"
#include "gui_forms/text/localizable/localizable_property.hpp"
#include "gui_forms/controls/tree_list_view_capabilities.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"
#include "gui_forms/types/string/string.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <stxlib/optional.hpp>

namespace gui_forms {

class HScrollBar;
struct PartPaint;
class VScrollBar;

// How a column's text sits in its cells. The tree column's text always
// starts after the indentation, the expander and the icon.
enum class TreeListAlignment : std::uint8_t { left, center, right };

// The order siblings are shown in, or none (the order of the nodes as
// given).
enum class TreeListSortOrder : std::uint8_t { none, ascending, descending };

// One column. `stable_id` is unique within the view and names the column in
// the published anatomy and semantics. `width` is in logical units at text
// scale 1. Column 0 is the tree column: it shows each node's `text` with the
// indentation and the expander, and it always stays first.
struct GUI_FORMS_API TreeListColumn final {
    std::string stable_id{};
    GUI_FORMS_LOCALIZABLE(header) std::string text{};
    double width{120.0};
    TreeListAlignment alignment{TreeListAlignment::left};
};

// One node of the tree. Nodes are given in preorder with their depth, as
// TreeView's items are: a node's children follow it directly, one level
// deeper. `text` is shown in the tree column and `cells[n]` in column n + 1;
// cells past the last column are kept but not shown. A node with children
// can always be expanded; `expandable` shows the expander on a node whose
// children are not loaded yet. `expanded` is ignored on a node that cannot
// be expanded. `image_key` names an image in the image list; an empty or
// unknown key shows none. `check_state` is the node's check box, shown when
// the view's check_boxes is on and kept either way.
struct GUI_FORMS_API TreeListNode final {
    std::string stable_id{};
    std::string text{};
    std::vector<std::string> cells{};
    std::size_t depth{};
    bool expandable{};
    bool expanded{};
    bool enabled{true};
    std::string image_key{};
    CheckState check_state{CheckState::unchecked};
};

// A change of the selected node, after it happened: each ID, or none. The
// IDs are the membrane's String, whose copy cannot throw, so the record
// copies as plain data.
struct GUI_FORMS_API TreeListSelectionChange final {
    stxlib::Optional<String> previous_id{};
    stxlib::Optional<String> current_id{};
};

// A node expanded or collapsed, by the user or the program.
struct GUI_FORMS_API TreeListExpansionChange final {
    std::string node_id{};
    bool expanded{};
};

// A node activated by a double click, Enter, or the semantic press action.
struct GUI_FORMS_API TreeListActivation final {
    std::string node_id{};
};

// A node's check state changed, by a click on its check box, Space, the
// semantic press, or set_check_state(). A cascading change raises one per
// node it changed (see TreeListView::set_check_state).
struct GUI_FORMS_API TreeListCheckChange final {
    std::string node_id{};
    CheckState check_state{CheckState::unchecked};
};

// The sibling order after a header click, the semantic press on a header,
// or set_sort().
struct GUI_FORMS_API TreeListSortChange final {
    stxlib::Optional<std::size_t> column{};
    TreeListSortOrder order{TreeListSortOrder::none};
};

// A column's new width in logical units, after a divider drag ends or
// set_column_width() changes it.
struct GUI_FORMS_API TreeListColumnWidthChange final {
    std::size_t column{};
    double width{};
};

// A column moved to a new display position, by a header drag or
// move_column(). Display position 0 always holds the tree column.
struct GUI_FORMS_API TreeListColumnMove final {
    std::size_t column{};
    std::size_t display_position{};
};

// A change of a virtual tree's rows (TreeListRowSource): the `removed` rows
// at `first` were replaced by `inserted` rows. Expanding row r with k shown
// descendants is {r + 1, 0, k}; collapsing it is {r + 1, k, 0}.
struct GUI_FORMS_API TreeListRowSplice final {
    std::size_t first{};
    std::size_t removed{};
    std::size_t inserted{};
};

// The application's rows for a virtual TreeListView (audit N94, owner ruling
// D10 b): the view keeps no nodes, only the row count and each row's height
// in a height-indexed tree, and asks the source for the rows it shows. Rows
// are the shown nodes in order (a collapsed node's descendants are not
// rows); each row's node carries its depth, expandable and expanded flags.
//
// The view calls the source on its own thread, during layout, paint, input
// and semantics. retrieve_row and row_height are called only for rows below
// row_count(); set_row_expanded only for an expandable row whose expanded
// flag differs, and it must return the splice it made, after which
// row_count() is the old count - removed + inserted (otherwise the view
// throws std::logic_error and keeps its old rows). The source outlives
// nothing: the view holds it by shared_ptr until set_row_source replaces it.
class GUI_FORMS_API TreeListRowSource {
public:
    virtual ~TreeListRowSource() {}
    [[nodiscard]] virtual std::size_t row_count() const = 0;
    // Fills `node` (which holds the previous row's values) with the row's
    // node. An invalid ID is shown as "#row"; invalid UTF-8 is shown empty.
    virtual void retrieve_row(std::size_t row, TreeListNode& node) const = 0;
    // Expands or collapses the row's node in the application's model and
    // returns the rows that change.
    [[nodiscard]] virtual TreeListRowSplice set_row_expanded(std::size_t row, bool expanded) = 0;
    // The row's height in logical units at text scale 1, asked once when the
    // row is first shown (the height is kept until splice_rows or
    // refresh_rows drops it). Until then the row counts as `estimated`, the
    // view's own row height; returning it (the default), zero or a value that
    // is not finite keeps that.
    [[nodiscard]] virtual double row_height(std::size_t row, double estimated) const {
        static_cast<void>(row);
        return estimated;
    }
    // The row showing a node, for lookups by ID outside the rows in view
    // (selected_id, ensure_visible, semantic actions); none by default.
    [[nodiscard]] virtual stxlib::Optional<std::size_t> find_row(std::string_view node_id) const {
        static_cast<void>(node_id);
        return stxlib::Optional<std::size_t>::none();
    }
    // Sets the row's node's check state in the application's model (with
    // whatever cascade the application keeps) and returns whether it
    // changed; the view then repaints, reading the rows again, and raises
    // check_state_changed once, for this row's node. The row is below
    // row_count() and its node enabled. Refused (false) by default: a
    // virtual view's check boxes only show the rows' states.
    [[nodiscard]] virtual bool set_row_check_state(std::size_t row, CheckState state) {
        static_cast<void>(row);
        static_cast<void>(state);
        return false;
    }
    // Type-ahead: the first enabled row at or after `start` (wrapping) whose
    // text starts with `folded_prefix` (ASCII case folded); none by default,
    // so a virtual view has no type-ahead unless the source provides it.
    [[nodiscard]] virtual stxlib::Optional<std::size_t> find_prefix(std::string_view folded_prefix,
                                                                 std::size_t start) const {
        static_cast<void>(folded_prefix);
        static_cast<void>(start);
        return stxlib::Optional<std::size_t>::none();
    }
};

class RowHeightIndex;

// A tree with tabular columns: TreeView's flat model of visible rows with
// the details columns of ListView and ObjectView. Nodes are records, not
// child controls, kept and found by stable ID; only the rows in view are
// laid out, painted and described, so a tree of a million nodes realizes a
// screenful. Every part is painted through the by-role paint path. Two child
// scroll bars scroll the view when its rows or columns do not fit.
//
// Selection (one node) and the keyboard's current node are kept by node,
// not by row: they stay on their node when rows move through expansion,
// collapse, sorting and edits, and set_nodes() carries them over by stable
// ID. A collapse that hides the selected or current node moves it to the
// collapsed node, as TreeView does. Sorting orders siblings by one column's
// text and keeps the tree structure. Columns are resized by dragging a
// header's divider and moved by dragging a header; the tree column stays
// first. With check_boxes on, each row shows its node's check box after the
// expander, as TreeView's CheckBoxes does; with cascading_checks a check
// applies to the node's subtree and its ancestors show checked, unchecked
// or indeterminate from their children. Multiple selection, label editing
// and owner drawing are not supported yet.
//
// Virtual mode (set_row_source): the rows come from a TreeListRowSource and
// their heights live in a height-indexed tree, so a jump anywhere, a
// re-measure and a bulk splice cost O(log n) and nothing measures every row.
// The selection and the current node are kept by row and follow splices; the
// node-model calls (set_nodes, nodes, index_of, set_cell_text) are refused or
// empty; sorting raises sort_changed and re-reads the rows (the source sorts
// in its handler); ensure_visible and selected_id find rows through
// find_row and do not expand ancestors.
// ic: gui_forms::TreeListView: generated from include/gui_forms/controls/tree_list_view.ic.toml by
// ic: tools/ic_declarations.py; edit the declaration, not these lines. Thread: ui, unless a call says otherwise.
class GUI_FORMS_API TreeListView final : public Control, public TreeListViewCapabilities<TreeListView> {
public:
    static constexpr bool initialize_tree_after_construction = true;
    // Development bounds, not measured capacity.
    static constexpr std::size_t maximum_nodes = 10'000'000U;
    static constexpr std::size_t maximum_columns = 64U;
    static constexpr double minimum_column_width = 20.0;
    static constexpr double maximum_column_width = 4096.0;
    static constexpr double minimum_indentation = 8.0;
    static constexpr double maximum_indentation = 96.0;

    explicit TreeListView(StableId stable_id);
    ~TreeListView() override;
    void initialize_control_tree();

    // -- columns -------------------------------------------------------------
    [[nodiscard]] std::span<const TreeListColumn> columns() const& noexcept {
        return std::span<const TreeListColumn>(columns_.data(), columns_.size());
    }
    std::span<const TreeListColumn> columns() const&& = delete;
    // Replaces the columns and resets the display order. Throws
    // std::invalid_argument for an empty or duplicate ID, invalid UTF-8, a
    // width outside the column width bounds, or more than maximum_columns
    // columns. Clears the sort when its column is gone. The view shows no
    // rows without columns.
    void set_columns(std::vector<TreeListColumn> columns);
    // Throws std::out_of_range for a column past the end and
    // std::invalid_argument for a width outside the bounds.
    void set_column_width(std::size_t column, double width);
    // The columns in display order: column_order()[position] is the column
    // shown at that position.
    [[nodiscard]] std::span<const std::size_t> column_order() const& noexcept {
        return std::span<const std::size_t>(column_order_.data(), column_order_.size());
    }
    std::span<const std::size_t> column_order() const&& = delete;
    // Moves a column to a display position and raises column_moved. Throws
    // std::out_of_range for a column or position past the end and
    // std::invalid_argument for the tree column or position 0.
    void move_column(std::size_t column, std::size_t display_position);

    // -- nodes ---------------------------------------------------------------
    // The nodes in the order given (model order), whatever the sort.
    [[nodiscard]] std::span<const TreeListNode> nodes() const& noexcept {
        return std::span<const TreeListNode>(nodes_.data(), nodes_.size());
    }
    std::span<const TreeListNode> nodes() const&& = delete;
    // Replaces the nodes. Throws std::invalid_argument for an empty or
    // duplicate ID, invalid UTF-8, a depth sequence that is not a preorder
    // (the first node at depth 0, each next node at most one level deeper)
    // or more than maximum_nodes nodes; the old nodes then stay. The
    // selection and the current node stay on their IDs when those survive.
    void set_nodes(std::vector<TreeListNode> nodes);
    // The model index of the node with this ID, or none.
    [[nodiscard]] stxlib::Optional<std::size_t> index_of(std::string_view node_id) const;
    // Edits one cell: column 0 is the node's text. Siblings are sorted again
    // when the view is sorted by that column. Throws std::out_of_range for an
    // unknown node or a column past the end and std::invalid_argument for
    // invalid UTF-8.
    void set_cell_text(std::string_view node_id, std::size_t column, std::string text);

    // -- expansion -------------------------------------------------------------
    // Throws std::out_of_range for an unknown node.
    [[nodiscard]] bool is_expanded(std::string_view node_id) const;
    // Expands or collapses one node and raises expansion_changed when it
    // changes. A node that cannot be expanded is left alone. Throws
    // std::out_of_range for an unknown node.
    void set_expanded(std::string_view node_id, bool expanded);
    // Expands the node and every expandable node under it (the asterisk
    // key), raising expansion_changed for each in preorder.
    void expand_subtree(std::string_view node_id);

    // -- check boxes -----------------------------------------------------------
    // The node's check state, shown or not. Throws std::out_of_range for an
    // unknown node.
    [[nodiscard]] CheckState check_state(std::string_view node_id) const;
    // Sets a node's check state and raises check_state_changed for each node
    // that changed, after every state is set: the node, then (cascading) its
    // descendants in model order, then its ancestors, nearest first. With
    // cascading_checks every descendant takes the state and each ancestor
    // becomes checked or unchecked when all its children are, otherwise
    // indeterminate; an indeterminate write is then refused, since it is
    // derived. Turning cascading_checks on does not recompute the states.
    // In virtual mode the source sets it (set_row_check_state) and keeps any
    // cascade. Throws std::out_of_range for an unknown node and
    // std::invalid_argument for a state outside CheckState or a cascading
    // indeterminate write.
    void set_check_state(std::string_view node_id, CheckState state);

    // -- virtual rows ------------------------------------------------------------
    // Shows the source's rows instead of nodes (a null source returns to an
    // empty node model). Drops the nodes, the selection (raising
    // selection_changed when there was one) and the scroll. Throws
    // std::invalid_argument when the source has more than maximum_nodes rows.
    void set_row_source(std::shared_ptr<TreeListRowSource> source);
    [[nodiscard]] bool virtual_mode() const noexcept { return row_source_ != nullptr; }
    // Tells the view the source replaced `removed` rows at `first` with
    // `inserted` rows (a bulk insertion or removal the application made).
    // Selection, current row and scroll follow their rows; those inside the
    // removed range are dropped. Throws std::logic_error outside virtual mode
    // or when the source's count does not match, std::out_of_range for a
    // range past the rows.
    void splice_rows(std::size_t first, std::size_t removed, std::size_t inserted);
    // Re-reads the row count and drops every kept height (the rows were
    // rebuilt). Selection and current row stay by row when below the count.
    // Throws std::logic_error outside virtual mode.
    void refresh_rows();

    // -- rows ------------------------------------------------------------------
    // The rows: the nodes not hidden under a collapsed node, in sorted order.
    [[nodiscard]] std::size_t row_count() const noexcept;
    // The row showing a node, or none when it is hidden.
    [[nodiscard]] stxlib::Optional<std::size_t> row_of(std::string_view node_id) const;
    // The ID of the node a row shows. Throws std::out_of_range for a row
    // past the end. The view is borrowed until its nodes change (in virtual
    // mode, until the next call of row_node_id).
    [[nodiscard]] std::string_view row_node_id(std::size_t row) const;
    // The first row in view.
    [[nodiscard]] std::size_t top_row() const;
    // Scrolls a row to the top, clamped so the last page stays full.
    void set_top_row(std::size_t row);
    // Expands the node's ancestors and scrolls it fully into view. Throws
    // std::out_of_range for an unknown node.
    void ensure_visible(std::string_view node_id);
    // The sideways scroll, in logical units.
    [[nodiscard]] double horizontal_offset() const noexcept { return horizontal_offset_; }
    void set_horizontal_offset(double offset);

    // The node with the keyboard's position and the focus cue, or none.
    [[nodiscard]] stxlib::Optional<std::string_view> current_id() const noexcept;

    // -- sorting -----------------------------------------------------------------
    [[nodiscard]] stxlib::Optional<std::size_t> sort_column() const noexcept { return sort_column_; }
    [[nodiscard]] TreeListSortOrder sort_order() const noexcept { return sort_order_; }
    // Orders every node's children (and the roots) by one column's text,
    // ASCII case folded, then byte order; equal texts keep the model order.
    // No column or TreeListSortOrder::none returns to the model order. The
    // header shows the order with a sort glyph. Raises sort_changed when the
    // sort changes. Throws std::out_of_range for a column past the end.
    void set_sort(stxlib::Optional<std::size_t> column, TreeListSortOrder order);
    // A plain value is refused: pass stxlib::Optional<std::size_t>::of(value).
    void set_sort(std::size_t column, TreeListSortOrder order) = delete;

    // The node under a point in window coordinates, if any.
    [[nodiscard]] stxlib::Optional<gui_forms::String> node_id_at(Point window_point) const;

    [[nodiscard]] Event<const TreeListSelectionChange&>& selection_changed() noexcept {
        return selection_changed_;
    }
    [[nodiscard]] Event<const TreeListExpansionChange&>& expansion_changed() noexcept {
        return expansion_changed_;
    }
    [[nodiscard]] Event<const TreeListActivation&>& item_activated() noexcept { return item_activated_; }
    [[nodiscard]] Event<const TreeListSortChange&>& sort_changed() noexcept { return sort_changed_; }
    [[nodiscard]] Event<const TreeListColumnWidthChange&>& column_width_changed() noexcept {
        return column_width_changed_;
    }
    [[nodiscard]] Event<const TreeListColumnMove&>& column_moved() noexcept { return column_moved_; }
    [[nodiscard]] Event<const TreeListCheckChange&>& check_state_changed() noexcept {
        return check_state_changed_;
    }

    void arrange(Rect final_bounds) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    void on_text_input(TextInputEvent& event) override;
    void on_focus_changed(bool focused) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    // Each shown column divider's hit area (collect_hit_areas): the drawn
    // divider and the band a press on it lands in (details_detail::
    // divider_hit_area, which the hit test reads).
    void append_hit_areas(std::vector<HitArea>& areas) const override;
    // A finger pans the rows when they overflow (TouchAction); its pan
    // position is the top row in logical units plus the offset a
    // precise wheel left in the top row; its snap travel is the way to the
    // row boundary its scroll_snap rests on (scrollable_control/row_scroll.hpp).
    [[nodiscard]] TouchDeclaration touch_declaration(Point window_position) const override;
    [[nodiscard]] std::vector<SemanticNode> semantic_virtual_children() const override;
    bool on_semantic_child_action(std::string_view stable_id, SemanticAction action,
                                  std::string_view value) override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    [[nodiscard]] std::size_t realized_item_count() const override;
    [[nodiscard]] std::string realized_item_stable_id(std::size_t item) const override;
    [[nodiscard]] AnatomyStateSet realized_item_anatomy_states(std::size_t item) const override;

    // The parts it publishes, as dot members; its states are Control's.
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry well;
        PartGeometry header;
        PartGeometry vertical_scroll_bar;
        PartGeometry horizontal_scroll_bar;
        PartGeometry scroll_corner;
        PartGeometry focus;
    };
    [[nodiscard]] Parts parts() const;

    // The "row" item system: one realized row. Its identity is the node's.
    struct GUI_FORMS_API RowParts final {
        PartGeometry row;
        PartGeometry row_face;
        PartGeometry expander;
        PartGeometry check_well;
        PartGeometry check;
        PartGeometry icon;
        PartGeometry text;
        PartGeometry row_focus;
    };
    // The states of one realized row, as dot members.
    struct GUI_FORMS_API RowStates final {
        bool selected{};
        bool hot{};
        bool current{};
        bool open{};
        bool closed{};
        bool disabled{};
        bool focus_visible{};
        bool checked{};
        bool indeterminate{};
    };
    // One realized row, a value record, not a control: its row, its index, its
    // semantic node's stable ID, its parts and its states.
    struct GUI_FORMS_API Row final {
        // The row's position among the rows, and the node's model index.
        std::size_t row{};
        std::size_t index{};
        std::string stable_id;
        RowParts parts;
        RowStates states;
    };
    // The realized rows in paint order.
    [[nodiscard]] std::vector<Row> realized_rows() const;

    // The "cell" item system: one visible cell past the tree column. Its
    // identity is the node's ID, ".cell.", and the column's.
    struct GUI_FORMS_API CellParts final {
        PartGeometry cell;
        PartGeometry cell_text;
    };
    // The states of one realized cell, as dot members.
    struct GUI_FORMS_API CellStates final {
        bool selected{};
        bool disabled{};
    };
    // One realized cell, a value record, not a control: its row, its column,
    // its semantic node's stable ID, its parts and its states.
    struct GUI_FORMS_API Cell final {
        std::size_t row{};
        std::size_t column{};
        std::string stable_id;
        CellParts parts;
        CellStates states;
    };
    [[nodiscard]] std::vector<Cell> realized_cells() const;

    // The "column" item system, named as ObjectView's and ListView's: one
    // visible column header. Its identity is the view's stable ID,
    // ".column.", and the column's ID.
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
        // Application-defined column states.
        bool sorted_ascending{};
        bool sorted_descending{};
    };
    // One realized column, a value record, not a control: its index, its
    // display position, its semantic node's stable ID, its parts and its
    // states.
    struct GUI_FORMS_API Column final {
        std::size_t index{};
        std::size_t display_position{};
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
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_wheel(MouseEventArgs& arguments) override;
    void on_mouse_leave() override;
    void on_key_down(KeyEventArgs& arguments) override;

    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void on_attached_to_window() override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    [[nodiscard]] ItemSystemIndex publish_realized_item_system(std::size_t item) const override;
    void publish_realized_item_geometry(std::size_t item, std::span<PartGeometry> geometry) const override;

private:
    // Where everything sits for the current bounds and model, from one pass
    // (see layout_for()).
    struct Layout final {
        Rect well{};
        Rect header{};          // the header band; empty without columns
        Rect viewport{};        // where rows are shown
        Rect vertical_bar{};    // empty when not shown
        Rect horizontal_bar{};
        Rect corner{};          // between two shown bars
        // Right to left: every rectangle here is in reading order and is
        // mirrored about `well` where it is drawn, published or placed.
        bool mirrored{};
        double scale{1.0};
        double row_height{};
        double columns_width{};     // the columns' total scaled width
        double horizontal_offset{}; // clamped, logical units
        std::size_t shown_rows{};   // rows shown: none without columns
        std::size_t page_rows{1U};  // fully visible rows
        std::size_t visible_rows{}; // rows at least partly visible
        std::size_t top_row{};      // clamped
        // How far the top row stands scrolled up, in the viewport's units,
        // where a precise wheel left it (top_row_scroll); zero on a row
        // boundary.
        double row_scroll{};
    };
    // Which part of the view a point is on.
    enum class HitZone : std::uint8_t { none, row, expander, check_box, header, divider };
    struct Hit final {
        HitZone zone{HitZone::none};
        // A row, or a column for the header and divider zones.
        std::size_t index{};
    };
    using NodeIndices = std::unordered_map<std::string, std::size_t>;

    // Model structure, rebuilt when the nodes, the sort or the expansion
    // change. See rebuild_structure(), rebuild_order() and rebuild_rows().
    // Rows in both modes: a row's node is nodes_[visible_[row]], or the
    // source's row read into `scratch` (returned) in virtual mode.
    [[nodiscard]] std::size_t shown_count() const noexcept;
    [[nodiscard]] const TreeListNode& row_node(std::size_t row, TreeListNode& scratch) const;
    [[nodiscard]] bool row_can_expand(std::size_t row, const TreeListNode& node) const noexcept;
    [[nodiscard]] stxlib::Optional<std::size_t> selected_row() const noexcept;
    [[nodiscard]] stxlib::Optional<std::size_t> current_row() const noexcept;
    void place_selection(std::size_t row);
    void place_current(std::size_t row);
    void toggle_row(std::size_t row, bool expanded);
    [[nodiscard]] stxlib::Optional<std::size_t> parent_row(std::size_t row) const;
    // Virtual mode: the row geometry from the height index (logical units
    // there, scaled here), lazy measuring, and splices.
    [[nodiscard]] double row_top(const Layout& placed, std::size_t row) const noexcept;
    [[nodiscard]] double row_extent(const Layout& placed, std::size_t row) const noexcept;
    // The part of the top row a precise wheel left scrolled away for
    // `placed` (Layout::row_scroll).
    [[nodiscard]] double top_row_scroll(const Layout& placed) const noexcept;
    // The row extents row_scroll.hpp's precise_row_scroll walks.
    struct RowExtent final {
        const TreeListView* view{};
        const Layout* placed{};
        [[nodiscard]] double operator()(std::size_t row) const noexcept;
    };
    void measure_rows(std::size_t top, double viewport_height, double scale, double estimate) const;
    void measure_rows_above(std::size_t row, double viewport_height, double scale) const;
    void measure_row(std::size_t row, double estimate) const;
    [[nodiscard]] std::size_t row_after_offset(double offset) const noexcept;
    void set_virtual_row_expanded(std::size_t row, bool expanded);
    void validate_splice(const TreeListRowSplice& splice) const;
    void apply_splice(const TreeListRowSplice& splice, stxlib::Optional<std::size_t> lift_to);

    void rebuild_structure();
    void rebuild_order();
    void rebuild_rows();
    [[nodiscard]] bool has_children(std::size_t index) const noexcept;
    [[nodiscard]] bool can_expand(std::size_t index) const noexcept;
    [[nodiscard]] std::size_t require_index(std::string_view node_id, const char* message) const;
    // Expands the collapsed ancestors of a node and appends one change per
    // ancestor to `changes`, outermost first. Rebuilds the rows when any
    // changed. The changes are published afterwards (publish_expansions), so
    // a handler sees the finished state.
    void expand_ancestors(std::size_t index, std::vector<TreeListExpansionChange>& changes);
    void publish_expansions(std::span<const TreeListExpansionChange> changes);
    // Sets a node's check state and, cascading, its subtree's and its
    // ancestors', appending one change per node that changed in the order
    // set_check_state() raises them. Nothing is published here.
    void apply_check_state(std::size_t index, CheckState state, std::vector<TreeListCheckChange>& changes);
    [[nodiscard]] CheckState derived_check_state(std::size_t index) const noexcept;
    void publish_checks(std::span<const TreeListCheckChange> changes);
    // A user's toggle of a row's check box: checked becomes unchecked,
    // anything else checked. A disabled node is left alone.
    void toggle_row_check(std::size_t row);
    void set_virtual_row_check_state(std::size_t row, CheckState state);
    // The node itself when it has a row, otherwise its nearest ancestor
    // with one (a root always has a row).
    [[nodiscard]] std::size_t visible_ancestor(std::size_t index) const noexcept;
    // Moves the selection and the current node off rows a collapse hid,
    // onto their nearest visible ancestor. Returns whether the selection
    // moved.
    [[nodiscard]] bool lift_hidden_selection();
    // The selected node's ID as an owned string, or none.
    [[nodiscard]] stxlib::Optional<gui_forms::String> selected_copy() const;
    void publish_selection(stxlib::Optional<gui_forms::String> previous);
    [[nodiscard]] static stxlib::Optional<String> record_id(const stxlib::Optional<gui_forms::String>& id);

    // The layout at the current key, kept (S5): made again only when the
    // key (Control::LayoutKey, and the model revision where one is read)
    // has moved. The reference is valid until the next layout().
    [[nodiscard]] const Layout& layout() const;
    [[nodiscard]] Layout layout_for(Rect client) const;
    mutable Layout kept_layout_{};
    mutable LayoutKey kept_layout_key_{};
    mutable std::uint64_t kept_layout_model_{};
    mutable bool kept_layout_valid_{};
    [[nodiscard]] double text_line_height() const;
    [[nodiscard]] Size icon_size() const noexcept;
    [[nodiscard]] std::size_t maximum_top_row(const Layout& placed) const noexcept;
    [[nodiscard]] std::size_t end_realized(const Layout& placed) const noexcept;
    [[nodiscard]] Rect row_bounds(const Layout& placed, std::size_t row) const noexcept;
    [[nodiscard]] Rect column_cell(const Layout& placed, std::size_t column) const noexcept;
    void append_row_cells(const Layout& placed, std::size_t row, SemanticNode& row_node) const;
    [[nodiscard]] bool column_visible(const Layout& placed, std::size_t column) const noexcept;
    [[nodiscard]] std::size_t visible_column_count(const Layout& placed) const noexcept;
    // The `position`th visible column, counted in display order.
    [[nodiscard]] std::size_t visible_column(const Layout& placed, std::size_t position) const noexcept;
    // The one geometry function of each item system's parts.
    [[nodiscard]] RowParts row_parts(const Layout& placed, std::size_t row, Rect clip) const;
    [[nodiscard]] CellParts cell_parts(const Layout& placed, std::size_t row, std::size_t column,
                                       Rect clip) const;
    [[nodiscard]] ColumnParts column_parts(const Layout& placed, std::size_t column, Rect clip) const;
    // The item declarations of a row, a cell and a column header, laid out
    // in reading order before they are mirrored for publishing: what each
    // publishes (clipped to the viewport or the header band), with where and
    // in which states the paint draws each part (clipped to the row or the
    // column's own cell; the drawn rectangles stay in reading order,
    // mirrored where they are drawn, by paint_shown).
    [[nodiscard]] RowParts declared_row_parts(const Layout& placed, std::size_t row) const;
    [[nodiscard]] CellParts declared_cell_parts(const Layout& placed, std::size_t row, std::size_t column) const;
    [[nodiscard]] ColumnParts declared_column_parts(const Layout& placed, std::size_t column) const;
    [[nodiscard]] AnatomyStateSet row_states(std::size_t row) const;
    [[nodiscard]] AnatomyStateSet cell_states(std::size_t row) const;
    [[nodiscard]] AnatomyStateSet column_states(std::size_t column) const;
    [[nodiscard]] Hit hit_test(const Layout& placed, Point local) const;
    // What one realized-item position names. The realized items are the
    // rows in view (item system "row"), then each row's visible cells past
    // the tree column, row by row (item system "cell"), then the visible
    // column headers (item system "column"). `row` is the row of a row or
    // cell; `column` the column of a cell or header.
    struct RealizedSlot final {
        ItemSystemIndex system{};
        std::size_t row{};
        std::size_t column{};
    };
    [[nodiscard]] RealizedSlot realized_slot(const Layout& placed, std::size_t item) const;
    [[nodiscard]] std::size_t realized_row_count(const Layout& placed) const noexcept;
    [[nodiscard]] std::size_t realized_cell_count(const Layout& placed) const noexcept;
    [[nodiscard]] std::size_t realized_cell_column(const Layout& placed, std::size_t position) const noexcept;

    void paint_row(Painter& painter, const Layout& placed, std::size_t row);
    void paint_shown(Painter& painter, const Layout& placed, PartPaint part);
    void paint_column(Painter& painter, const Layout& placed, std::size_t column);

    void scroll_rows(std::ptrdiff_t rows);
    void ensure_row_visible(std::size_t row);
    void sync_scroll_bars(const Layout& placed);
    void on_vertical_scroll(double value);
    void on_horizontal_scroll(double value);
    void image_list_changed(const ImageListChange& change);

    // A user's choice of a row: selects its node when enabled, moves the
    // current node, scrolls it into view.
    void choose_row(std::size_t row);
    void activate_row(std::size_t row);
    void toggle_sort(std::size_t column);
    void apply_column_move(std::size_t column, std::size_t display_position);
    // The display position a dragged column lands at for a release at
    // `local_x`: the number of other columns whose middle lies left of it,
    // at least 1.
    [[nodiscard]] std::size_t drop_position(const Layout& placed, std::size_t column,
                                            double local_x) const noexcept;
    void finish_column_resize();
    void end_header_press();
    // The enabled row nearest `row` going in `step` (+1 or -1), `row` itself
    // when enabled; none when there is no enabled row that way.
    [[nodiscard]] stxlib::Optional<std::size_t> enabled_row_from(std::size_t row, std::ptrdiff_t step) const;
    // The row Up, Down, Home, End, Page Up or Page Down moves to from
    // `from`, skipping disabled rows; none for other keys or no move.
    [[nodiscard]] stxlib::Optional<std::size_t> navigation_target(std::uint32_t key, std::size_t from,
                                                               const Layout& placed) const;
    // Right and Left: expand or enter, collapse or go to the parent.
    void step_into(std::size_t row);
    void step_out(std::size_t row);
    void type_select(std::string_view text);

    std::vector<TreeListColumn> columns_{};
    // column_order_[display position] = column; column_position_[column] =
    // display position. Both are permutations of the columns.
    std::vector<std::size_t> column_order_{};
    std::vector<std::size_t> column_position_{};
    std::vector<TreeListNode> nodes_{};
    NodeIndices node_indices_{};
    // Structure, indexed by model index. parent_ is npos for a root.
    // children_ lists every node's children in shown order:
    // children_[child_begin_[slot] .. child_begin_[slot + 1]) where slot 0
    // holds the roots and slot index + 1 a node's children.
    // sibling_position_ is a node's position among its shown siblings.
    std::vector<std::size_t> parent_{};
    std::vector<std::size_t> child_begin_{};
    std::vector<std::size_t> children_{};
    std::vector<std::size_t> sibling_position_{};
    // Every node in shown preorder (siblings sorted); then the rows, the
    // nodes not under a collapsed node; row_of_node_[index] is a node's row
    // or npos when hidden.
    std::vector<std::size_t> order_{};
    std::vector<std::size_t> visible_{};
    std::vector<std::size_t> row_of_node_{};
    // Model indices.
    stxlib::Optional<std::size_t> selected_node_{};
    stxlib::Optional<std::size_t> current_node_{};
    // Virtual mode (set_row_source). The source is shared with the
    // application. The height index is owned here; layout, a const query,
    // writes into it (lazy measuring and a new estimate are caches of the
    // source's answers, not state a caller sees change). Selection and the
    // current position are rows; the current row's ID is kept so current_id
    // can lend it.
    std::shared_ptr<TreeListRowSource> row_source_{};
    std::unique_ptr<RowHeightIndex> row_heights_{};
    stxlib::Optional<std::size_t> selected_row_{};
    stxlib::Optional<std::size_t> current_row_{};
    std::string current_row_id_{};
    mutable std::string row_id_scratch_{};
    // Rows and columns.
    stxlib::Optional<std::size_t> hot_row_{};
    stxlib::Optional<std::size_t> hot_column_{};
    stxlib::Optional<std::size_t> pressed_column_{};
    stxlib::Optional<std::size_t> resizing_column_{};
    bool dragging_column_{};
    double press_x_{};
    double resize_start_x_{};
    double resize_start_width_{};
    std::size_t top_row_{};
    double horizontal_offset_{};
    // Where a precise wheel left the rows within the top row
    // (row_scroll.hpp): Layout::row_scroll while the top row is
    // row_offset_top_ (top_row_scroll), else on a boundary.
    double row_offset_{};
    std::size_t row_offset_top_{};
    stxlib::Optional<std::size_t> sort_column_{};
    TreeListSortOrder sort_order_{TreeListSortOrder::none};
    bool focused_{};
    bool synchronizing_scroll_{};
    SubscriptionToken images_changed_{};
    std::shared_ptr<VScrollBar> vertical_bar_{};
    std::shared_ptr<HScrollBar> horizontal_bar_{};
    SubscriptionToken vertical_scrolled_{};
    SubscriptionToken horizontal_scrolled_{};
    // Paint scratch, reused for every cell of a paint pass.
    std::string paint_text_{};
    // Type-ahead.
    std::string type_prefix_{};
    IntervalPoint last_type_time_{};
    Event<const TreeListSelectionChange&> selection_changed_{};
    Event<const TreeListExpansionChange&> expansion_changed_{};
    Event<const TreeListActivation&> item_activated_{};
    Event<const TreeListSortChange&> sort_changed_{};
    Event<const TreeListColumnWidthChange&> column_width_changed_{};
    Event<const TreeListColumnMove&> column_moved_{};
    Event<const TreeListCheckChange&> check_state_changed_{};
    // The routed form of a key the raisers left unhandled.
    void handle_key(KeyEvent& event);
    // The target phase in the routed form, from the mouse raisers.
    void handle_pointer(PointerEvent& event);
    // property_codemod begin TreeListView (tools/property_families/tree_list_view.json; generated, do not edit)
public:
    // TreeListView's property table: Control's entries, then its own.
    static constexpr std::size_t tree_list_view_property_count = Control::control_property_count + 3U;
    [[nodiscard]] static const std::array<PropertyEntry, tree_list_view_property_count>& tree_list_view_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

protected:
    // on_<property>_changed runs after a changed write's store and touch and
    // raises the property's change event, if it has one; otherwise it does
    // nothing (the class is final: nothing overrides it in C++). Only the
    // properties with a Windows Forms On<Property>Changed have one.
    void on_font_changed();

private:
    friend struct TreeListViewIndentationCapability<TreeListView>;
    friend struct TreeListViewImageListCapability<TreeListView>;
    friend struct FontCapability<TreeListView>;
    friend struct TreeListViewSelectedIdCapability<TreeListView>;
    friend struct TreeListViewCheckBoxesCapability<TreeListView>;
    friend struct TreeListViewCascadingChecksCapability<TreeListView>;
    friend struct ScrollSnapCapability<TreeListView>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    // ic: Requires finite(incoming) and incoming >= indentation_least and incoming <= indentation_most, else failure
    // ic: invalid_argument, unchanged.
    void prepare_write(const decltype(indentation)& cell, double& incoming);
    void written(const decltype(indentation)& cell);
    void prepare_write(const decltype(image_list)& cell, std::shared_ptr<ImageList>& incoming);
    void written(const decltype(image_list)& cell);
    void prepare_write(const decltype(font)& cell, FontSpec& incoming);
    void written(const decltype(font)& cell);
    void write_view(const decltype(selected_id)& cell, std::optional<std::string> incoming);
    [[nodiscard]] std::optional<std::string> read_view(const decltype(selected_id)& cell) const;
    void prepare_write(const decltype(check_boxes)& cell, bool& incoming);
    void written(const decltype(check_boxes)& cell);
    void prepare_write(const decltype(cascading_checks)& cell, bool& incoming);
    void written(const decltype(cascading_checks)& cell);
    void prepare_write(const decltype(scroll_snap)& cell, ScrollSnap& incoming);
    void written(const decltype(scroll_snap)& cell);
    // property_codemod end TreeListView
};

} // namespace gui_forms
