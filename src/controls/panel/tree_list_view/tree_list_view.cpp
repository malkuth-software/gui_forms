#include "../../../core/collections/vector.hpp"
#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/controls/tree_list_view.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "../collection_control_utilities.hpp"
#include "../details_columns.hpp"
#include "../../collections/row_height_index.hpp"

#include "gui_forms/controls/h_scroll_bar.hpp"
#include "gui_forms/controls/v_scroll_bar.hpp"
#include "gui_forms/delegate.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "tree_list_view_ic_checks.hpp"
#include "../../../platform/optional_text_bridge.hpp"
#include "gui_forms/types/string/string.hpp"
#include "../../basic/basic_control_rendering.hpp"
#include "../../scrollable_control/row_scroll.hpp"
#include "../../scrollable_control/scroll_snap_property.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>

namespace gui_forms {

Size TreeListView::measure_intrinsic(const LayoutConstraint& constraint) {
    const Size natural = collection_view_natural_size(*this, text_font(font.read()));
    const Size measured = leaf_intrinsic_size(*this, constraint, natural, natural);
    return measured;
}

namespace ic = detail::ic::tree_list_view;
namespace {

// View geometry in logical units at text scale 1. The scroll bar extent is
// not scaled: it matches ScrollBar's own arrow extent.
constexpr double edge_inset = 2.0;
constexpr double cell_padding = 4.0;
constexpr double expander_gap = 2.0;
// The check box's side and the inset of its mark, as ListView's.
constexpr double check_size = 13.0;
constexpr double check_mark_inset = 3.0;
constexpr double minimum_row_height = 18.0;
// The row's own least height, in layout units the text scale does not
// scale; `min-height` on tree-list-view::part(row) replaces it.
constexpr double stock_row_height = 28.0;
constexpr double row_text_padding = 6.0;
constexpr double cell_text_padding = 6.0;
constexpr double default_icon = 16.0;
constexpr double divider_reach = 4.0;
constexpr double drag_threshold = 5.0;
constexpr double horizontal_key_step = 16.0;
constexpr double scroll_bar_extent = 17.0;
constexpr std::ptrdiff_t wheel_rows = 3;
constexpr std::size_t maximum_image_key_bytes = 256U;

// The "no node" and "no row" value of the structure arrays.
constexpr std::size_t no_index = std::numeric_limits<std::size_t>::max();

bool valid_check_state(CheckState state) noexcept {
    const bool valid = state == CheckState::unchecked || state == CheckState::checked ||
                       state == CheckState::indeterminate;
    return valid;
}

// Whole rows of `extent` that fit in `available`, at least one.
std::size_t fitting_rows(double available, double extent) noexcept {
    if (extent <= 0.0 || available <= 0.0) {
        return 1U;
    }
    const double rows = std::floor(available / extent);
    const std::size_t result = std::max<std::size_t>(1U, gui_forms::detail::saturating_cast<std::size_t>(rows));
    return result;
}

// Rows of `extent` at least partly visible in `available`.
std::size_t touched_rows(double available, double extent) noexcept {
    if (extent <= 0.0 || available <= 0.0) {
        return 0U;
    }
    const double rows = std::ceil(available / extent);
    const std::size_t result = gui_forms::detail::saturating_cast<std::size_t>(rows);
    return result;
}

PartTextAlignment text_alignment(TreeListAlignment alignment) noexcept {
    if (alignment == TreeListAlignment::center) {
        return PartTextAlignment::center;
    }
    if (alignment == TreeListAlignment::right) {
        return PartTextAlignment::end;
    }
    return PartTextAlignment::start;
}

bool valid_alignment(TreeListAlignment alignment) noexcept {
    const bool result = alignment == TreeListAlignment::left || alignment == TreeListAlignment::center ||
                        alignment == TreeListAlignment::right;
    return result;
}

bool valid_node_text(const TreeListNode& node) {
    if (!validate_utf8(node.text).valid() || !validate_utf8(node.image_key).valid()) {
        return false;
    }
    if (node.image_key.size() > maximum_image_key_bytes) {
        return false;
    }
    for (const std::string& cell : node.cells) {
        if (!validate_utf8(cell).valid()) {
            return false;
        }
    }
    return true;
}

// The text a node shows in one column: its text in the tree column, then
// its cells; empty past the last cell.
std::string_view column_text(const TreeListNode& node GUI_FORMS_LIFETIMEBOUND, std::size_t column) noexcept {
    if (column == 0U) {
        return node.text;
    }
    if (column - 1U < node.cells.size()) {
        return node.cells[column - 1U];
    }
    return {};
}

// The order of one node's children: by one column's text when sorted
// (ascending or descending), then by model index, so equal texts keep the
// order the nodes were given in and the result does not depend on the
// order before the sort.
struct SiblingOrder final {
    const std::vector<TreeListNode>* nodes{};
    stxlib::Optional<std::size_t> column{};
    bool descending{};

    bool operator()(std::size_t left, std::size_t right) const noexcept {
        if (column.present()) {
            const std::string_view a = column_text((*nodes)[left], *column.value());
            const std::string_view b = column_text((*nodes)[right], *column.value());
            const bool before = descending ? details_detail::folded_text_less(b, a)
                                           : details_detail::folded_text_less(a, b);
            if (before) {
                return true;
            }
            const bool after = descending ? details_detail::folded_text_less(a, b)
                                          : details_detail::folded_text_less(b, a);
            if (after) {
                return false;
            }
        }
        return left < right;
    }
};

ImageVisualState image_state(AnatomyStateSet states) noexcept {
    if (states.contains(AnatomyState::disabled)) {
        return ImageVisualState::disabled;
    }
    if (states.contains(AnatomyState::selected)) {
        return ImageVisualState::selected;
    }
    if (states.contains(AnatomyState::hot)) {
        return ImageVisualState::hot;
    }
    return ImageVisualState::normal;
}

std::string column_identity(std::string_view view_id, std::string_view column_id) {
    std::string identity(view_id);
    identity.append(".column.");
    identity.append(column_id);
    return identity;
}

std::string cell_identity(std::string_view node_id, std::string_view column_id) {
    std::string identity(node_id);
    identity.append(".cell.");
    identity.append(column_id);
    return identity;
}

// Where a splice moves a row: before `first` it stays, inside the removed
// rows it is gone, after them it shifts by inserted - removed.
stxlib::Optional<std::size_t> spliced_row(stxlib::Optional<std::size_t> row, const TreeListRowSplice& splice) noexcept {
    if (row.absent() || *row.value() < splice.first) {
        return row;
    }
    const std::size_t removed_end = splice.first + splice.removed;
    if (*row.value() < removed_end) {
        return stxlib::Optional<std::size_t>::none();
    }
    const std::size_t moved = *row.value() - splice.removed + splice.inserted;
    return stxlib::Optional<std::size_t>::of(moved);
}

} // namespace

TreeListView::TreeListView(StableId stable_id) : Control(std::move(stable_id)) {
    focusable = true;
    set_paint_plane(PaintPlane::control);
    paint_declared_parts(typeid(TreeListView));
    rebuild_structure();
}

TreeListView::~TreeListView() {}

// -- rows in both modes ----------------------------------------------------------

std::size_t TreeListView::row_count() const noexcept {
    return shown_count();
}

std::size_t TreeListView::shown_count() const noexcept {
    if (row_source_) {
        return (*row_heights_).count();
    }
    return visible_.size();
}

const TreeListNode& TreeListView::row_node(std::size_t row, TreeListNode& scratch) const {
    if (!row_source_) {
        return nodes_[visible_[row]];
    }
    (*row_source_).retrieve_row(row, scratch);
    if (!valid_stable_id(scratch.stable_id)) {
        scratch.stable_id = "#" + std::to_string(row);
    }
    if (!valid_node_text(scratch)) {
        scratch.text.clear();
        scratch.cells.clear();
        scratch.image_key.clear();
    }
    return scratch;
}

bool TreeListView::row_can_expand(std::size_t row, const TreeListNode& node) const noexcept {
    if (row_source_) {
        return node.expandable;
    }
    return can_expand(visible_[row]);
}

stxlib::Optional<std::size_t> TreeListView::selected_row() const noexcept {
    if (row_source_) {
        return selected_row_;
    }
    if (selected_node_.absent() || row_of_node_[*selected_node_.value()] == no_index) {
        return stxlib::Optional<std::size_t>::none();
    }
    return stxlib::Optional<std::size_t>::of(row_of_node_[*selected_node_.value()]);
}

stxlib::Optional<std::size_t> TreeListView::current_row() const noexcept {
    if (row_source_) {
        return current_row_;
    }
    if (current_node_.absent() || row_of_node_[*current_node_.value()] == no_index) {
        return stxlib::Optional<std::size_t>::none();
    }
    return stxlib::Optional<std::size_t>::of(row_of_node_[*current_node_.value()]);
}

// Moves the selection and the current position to a row.
void TreeListView::place_selection(std::size_t row) {
    place_current(row);
    if (row_source_) {
        selected_row_.set(row);
    } else {
        selected_node_.set(visible_[row]);
    }
}

void TreeListView::place_current(std::size_t row) {
    if (!row_source_) {
        current_node_.set(visible_[row]);
        return;
    }
    TreeListNode scratch;
    current_row_id_ = row_node(row, scratch).stable_id;
    current_row_.set(row);
}

void TreeListView::toggle_row(std::size_t row, bool expanded) {
    if (row_source_) {
        set_virtual_row_expanded(row, expanded);
        return;
    }
    set_expanded(nodes_[visible_[row]].stable_id, expanded);
}

// The row of a row's parent. In virtual mode the rows above are read until
// one is shallower: the distance to the parent, not the row count.
stxlib::Optional<std::size_t> TreeListView::parent_row(std::size_t row) const {
    if (!row_source_) {
        const std::size_t parent = parent_[visible_[row]];
        if (parent == no_index) {
            return stxlib::Optional<std::size_t>::none();
        }
        return stxlib::Optional<std::size_t>::of(row_of_node_[parent]);
    }
    TreeListNode scratch;
    const std::size_t depth = row_node(row, scratch).depth;
    if (depth == 0U) {
        return stxlib::Optional<std::size_t>::none();
    }
    for (std::size_t above = row; above > 0U; --above) {
        if (row_node(above - 1U, scratch).depth < depth) {
            return stxlib::Optional<std::size_t>::of(above - 1U);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

// -- virtual rows ------------------------------------------------------------------

void TreeListView::set_row_source(std::shared_ptr<TreeListRowSource> source) {
    require_mutable();
    std::size_t count = 0U;
    if (source) {
        count = (*source).row_count();
        if (count > maximum_nodes) {
            throw std::invalid_argument("TreeListView source has more rows than maximum_nodes");
        }
    }
    const stxlib::Optional<gui_forms::String> previous = selected_copy();
    // The layout gives the index its estimate; minimum_row_height stands in
    // until the first layout.
    std::unique_ptr<RowHeightIndex> heights{};
    if (source) {
        heights = std::make_unique<RowHeightIndex>(minimum_row_height);
        (*heights).assign(count, minimum_row_height);
    }
    row_source_.reset();
    row_heights_.reset();
    nodes_.clear();
    node_indices_.clear();
    selected_node_.reset();
    current_node_.reset();
    rebuild_structure();
    row_source_ = std::move(source);
    row_heights_ = std::move(heights);
    selected_row_.reset();
    current_row_.reset();
    current_row_id_.clear();
    top_row_ = 0U;
    hot_row_.reset();
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    if (previous.present()) {
        publish_selection(previous);
    }
}

void TreeListView::validate_splice(const TreeListRowSplice& splice) const {
    const std::size_t count = (*row_heights_).count();
    if (splice.first > count || splice.removed > count - splice.first) {
        throw std::out_of_range("TreeListView splice lies outside the rows");
    }
    const std::size_t next = count - splice.removed + splice.inserted;
    if (next > maximum_nodes) {
        throw std::invalid_argument("TreeListView source has more rows than maximum_nodes");
    }
    if ((*row_source_).row_count() != next) {
        throw std::logic_error("TreeListView source row count does not match the splice");
    }
}

// The rows change in the height index (O(log n) node visits per path); the
// selection, current row and top row follow their rows. `lift_to` receives a
// selection or current row the splice removed (a collapse moves them to the
// collapsed row, as TreeView does); without it they are dropped.
void TreeListView::apply_splice(const TreeListRowSplice& splice, stxlib::Optional<std::size_t> lift_to) {
    RowHeightIndex& heights = *row_heights_;
    heights.erase(splice.first, splice.removed);
    heights.insert(splice.first, splice.inserted);
    const stxlib::Optional<std::size_t> selected = spliced_row(selected_row_, splice);
    const stxlib::Optional<std::size_t> current = spliced_row(current_row_, splice);
    selected_row_ = selected_row_.present() && selected.absent() ? lift_to : selected;
    const bool current_lost = current_row_.present() && current.absent();
    current_row_ = current_lost ? lift_to : current;
    if (current_lost && current_row_.present()) {
        place_current(*current_row_.value());
    }
    if (current_row_.absent()) {
        current_row_id_.clear();
    }
    const std::size_t removed_end = splice.first + splice.removed;
    if (top_row_ >= removed_end) {
        top_row_ = top_row_ - splice.removed + splice.inserted;
    } else if (top_row_ > splice.first) {
        top_row_ = splice.first;
    }
    hot_row_.reset();
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

void TreeListView::splice_rows(std::size_t first, std::size_t removed, std::size_t inserted) {
    require_mutable();
    if (!row_source_) {
        throw std::logic_error("TreeListView is not in virtual mode");
    }
    const TreeListRowSplice splice{first, removed, inserted};
    validate_splice(splice);
    const stxlib::Optional<gui_forms::String> previous = selected_copy();
    apply_splice(splice, stxlib::Optional<std::size_t>::none());
    if (previous != selected_copy()) {
        publish_selection(previous);
    }
}

void TreeListView::refresh_rows() {
    require_mutable();
    if (!row_source_) {
        throw std::logic_error("TreeListView is not in virtual mode");
    }
    const std::size_t count = (*row_source_).row_count();
    if (count > maximum_nodes) {
        throw std::invalid_argument("TreeListView source has more rows than maximum_nodes");
    }
    const stxlib::Optional<gui_forms::String> previous = selected_copy();
    RowHeightIndex& heights = *row_heights_;
    heights.assign(count, heights.estimated_height());
    if (selected_row_.present() && *selected_row_.value() >= count) {
        selected_row_.reset();
    }
    if (current_row_.present() && *current_row_.value() >= count) {
        current_row_.reset();
    }
    current_row_id_.clear();
    if (current_row_.present()) {
        place_current(*current_row_.value());
    }
    top_row_ = count == 0U ? 0U : std::min(top_row_, count - 1U);
    hot_row_.reset();
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    if (previous != selected_copy()) {
        publish_selection(previous);
    }
}

// A user or program expansion in virtual mode: the source changes its model
// and reports the rows; nothing in the view changes when it throws or
// reports a splice that does not match.
void TreeListView::set_virtual_row_expanded(std::size_t row, bool expanded) {
    // The control as its handlers' caller (audit 2026-12-20 Q21-004):
    // a handler may drop the last reference to it, so survival is the
    // token's to say before is_alive() (disposed) is read.
    const detail::Survival<TreeListView> self = detail::survival_of(*this);
    TreeListNode scratch;
    const TreeListNode& node = row_node(row, scratch);
    if (!node.expandable || node.expanded == expanded) {
        return;
    }
    const std::string node_id = node.stable_id;
    const stxlib::Optional<gui_forms::String> previous = selected_copy();
    const TreeListRowSplice splice = (*row_source_).set_row_expanded(row, expanded);
    // The source is application code (audit 2026-12-20 Q33-002).
    if (!self.survived() || !is_alive()) {
        return;
    }
    validate_splice(splice);
    if (splice.first <= row && splice.removed + splice.inserted > 0U) {
        throw std::logic_error("TreeListView expansion splice must lie after the expanded row");
    }
    apply_splice(splice, expanded ? stxlib::Optional<std::size_t>::none() : stxlib::Optional<std::size_t>::of(row));
    const TreeListExpansionChange change{node_id, expanded};
    publish_change(expansion_changed_, change);
    if (self.survived() && is_alive() && previous != selected_copy()) {
        publish_selection(previous);
    }
}

double TreeListView::row_top(const Layout& placed, std::size_t row) const noexcept {
    if (row_source_) {
        return (*row_heights_).offset_of(row) * placed.scale;
    }
    return static_cast<double>(row) * placed.row_height;
}

double TreeListView::row_extent(const Layout& placed, std::size_t row) const noexcept {
    if (row_source_) {
        return (*row_heights_).height_of(row) * placed.scale;
    }
    return placed.row_height;
}

// Asks the source for the heights of the rows from `top` that fill the
// viewport and have not been measured (D10 b: estimated heights refined
// lazily, no measuring pass over every row).
void TreeListView::measure_rows(std::size_t top, double viewport_height, double scale, double estimate) const {
    RowHeightIndex& heights = *row_heights_;
    const std::size_t count = heights.count();
    const double needed = viewport_height / scale;
    double filled = 0.0;
    for (std::size_t row = top; row < count && filled < needed; ++row) {
        measure_row(row, estimate);
        filled += heights.height_of(row);
    }
}

// The same for the rows that end at `row` and fill the viewport upwards
// (scrolling a row into view at the bottom).
void TreeListView::measure_rows_above(std::size_t row, double viewport_height, double scale) const {
    RowHeightIndex& heights = *row_heights_;
    const double estimate = heights.estimated_height();
    const double needed = viewport_height / scale;
    double filled = 0.0;
    for (std::size_t next = row + 1U; next > 0U && filled < needed; --next) {
        measure_row(next - 1U, estimate);
        filled += heights.height_of(next - 1U);
    }
}

void TreeListView::measure_row(std::size_t row, double estimate) const {
    RowHeightIndex& heights = *row_heights_;
    if (heights.measured(row)) {
        return;
    }
    double height = (*row_source_).row_height(row, estimate);
    if (!std::isfinite(height) || height <= 0.0) {
        height = estimate;
    }
    static_cast<void>(heights.set_height(row, height));
}

// The first row whose top is at or past `offset` (logical units): the end of
// the rows that meet [.., offset).
std::size_t TreeListView::row_after_offset(double offset) const noexcept {
    const RowHeightIndex& heights = *row_heights_;
    const std::size_t count = heights.count();
    if (count == 0U) {
        return 0U;
    }
    std::size_t row = heights.row_at(offset);
    if (heights.offset_of(row) < offset) {
        ++row;
    }
    const std::size_t result = std::min(row, count);
    return result;
}

void TreeListView::initialize_control_tree() {
    const std::string prefix(stable_id().value());
    vertical_bar_ = make_control<VScrollBar>(StableId(prefix + ".vertical-scroll-bar"));
    horizontal_bar_ = make_control<HScrollBar>(StableId(prefix + ".horizontal-scroll-bar"));
    // Named as ScrollableControl names its own bars' nodes: a bar publishes
    // increment, decrement and set_value, and an action needs a name.
    (*vertical_bar_).accessible_name = "Vertical scroll bar";
    (*horizontal_bar_).accessible_name = "Horizontal scroll bar";
    // The bars scroll with the pointer; the keyboard scrolls the view itself.
    (*vertical_bar_).focusable = false;
    (*horizontal_bar_).focusable = false;
    add_child(vertical_bar_);
    add_child(horizontal_bar_);
    vertical_scrolled_ = (*vertical_bar_).value_changed().subscribe(
        *this, Delegate<double>::bind<TreeListView, &TreeListView::on_vertical_scroll>(*this));
    horizontal_scrolled_ = (*horizontal_bar_).value_changed().subscribe(
        *this, Delegate<double>::bind<TreeListView, &TreeListView::on_horizontal_scroll>(*this));
    set_child_layout_collapsed(vertical_bar_, true);
    set_child_layout_collapsed(horizontal_bar_, true);
}

// -- structure -----------------------------------------------------------------

// Parents and children from the preorder depths, in model order; then the
// shown order. The depth sequence was validated, so after popping, the open
// path `ancestors` is exactly as long as the node's depth.
void TreeListView::rebuild_structure() {
    const std::size_t count = nodes_.size();
    parent_.assign(count, no_index);
    child_begin_.assign(count + 2U, 0U);
    children_.assign(count, 0U);
    std::vector<std::size_t> ancestors;
    ancestors.reserve(64U);
    for (std::size_t index = 0; index < count; ++index) {
        const std::size_t depth = nodes_[index].depth;
        while (ancestors.size() > depth) {
            ancestors.pop_back();
        }
        if (!ancestors.empty()) {
            parent_[index] = ancestors.back();
        }
        ancestors.push_back(index);
        const std::size_t slot = parent_[index] == no_index ? 0U : parent_[index] + 1U;
        ++child_begin_[slot + 1U];
    }
    // Counts to starts: a slot's children begin where the earlier slots'
    // children end.
    for (std::size_t slot = 1; slot < child_begin_.size(); ++slot) {
        child_begin_[slot] += child_begin_[slot - 1U];
    }
    std::vector<std::size_t> cursor(child_begin_.begin(), child_begin_.end() - 1);
    for (std::size_t index = 0; index < count; ++index) {
        const std::size_t slot = parent_[index] == no_index ? 0U : parent_[index] + 1U;
        children_[cursor[slot]] = index;
        ++cursor[slot];
    }
    rebuild_order();
}

// Sorts every slot's children, records sibling positions, then lists the
// nodes in shown preorder with an explicit stack (children pushed last
// first, so the first child is visited first). Sorting siblings keeps each
// subtree contiguous after its node.
void TreeListView::rebuild_order() {
    const std::size_t count = nodes_.size();
    const bool sorted = sort_column_.present() && sort_order_ != TreeListSortOrder::none;
    const SiblingOrder by_order{&nodes_, sorted ? sort_column_ : stxlib::Optional<std::size_t>::none(),
                                sort_order_ == TreeListSortOrder::descending};
    sibling_position_.assign(count, 0U);
    for (std::size_t slot = 0; slot + 1U < child_begin_.size(); ++slot) {
        const std::size_t begin = child_begin_[slot];
        const std::size_t end = child_begin_[slot + 1U];
        std::sort(children_.begin() + static_cast<std::ptrdiff_t>(begin),
                  children_.begin() + static_cast<std::ptrdiff_t>(end), by_order);
        for (std::size_t position = begin; position < end; ++position) {
            sibling_position_[children_[position]] = position - begin;
        }
    }
    order_.clear();
    order_.reserve(count);
    stx::Vector<std::size_t> pending;
    pending.reserve_or_throw(count);
    for (std::size_t position = child_begin_[1]; position > child_begin_[0]; --position) {
        pending.append_or_throw(children_[position - 1U]);
    }
    while (!pending.empty()) {
        const std::size_t index = pending.take_last();
        order_.push_back(index);
        const std::size_t begin = child_begin_[index + 1U];
        for (std::size_t position = child_begin_[index + 2U]; position > begin; --position) {
            pending.append_or_throw(children_[position - 1U]);
        }
    }
    rebuild_rows();
}

// The rows: the shown preorder without the nodes under a collapsed node.
void TreeListView::rebuild_rows() {
    visible_.clear();
    advance_layout_revision();
    row_of_node_.assign(nodes_.size(), no_index);
    stxlib::Optional<std::size_t> hidden_below{};
    for (const std::size_t index : order_) {
        const std::size_t depth = nodes_[index].depth;
        if (hidden_below.present() && depth > *hidden_below.value()) {
            continue;
        }
        hidden_below.reset();
        row_of_node_[index] = visible_.size();
        visible_.push_back(index);
        if (has_children(index) && !nodes_[index].expanded) {
            hidden_below.set(depth);
        }
    }
    top_row_ = visible_.empty() ? 0U : std::min(top_row_, visible_.size() - 1U);
    advance_layout_revision();
    hot_row_.reset();
}

bool TreeListView::has_children(std::size_t index) const noexcept {
    const bool result = child_begin_[index + 2U] > child_begin_[index + 1U];
    return result;
}

bool TreeListView::can_expand(std::size_t index) const noexcept {
    const bool result = has_children(index) || nodes_[index].expandable;
    return result;
}

std::size_t TreeListView::require_index(std::string_view node_id, const char* message) const {
    const NodeIndices::const_iterator found = node_indices_.find(std::string(node_id));
    if (found == node_indices_.end()) {
        throw std::out_of_range(message);
    }
    return (*found).second;
}

std::size_t TreeListView::visible_ancestor(std::size_t index) const noexcept {
    std::size_t node = index;
    while (row_of_node_[node] == no_index && parent_[node] != no_index) {
        node = parent_[node];
    }
    return node;
}

bool TreeListView::lift_hidden_selection() {
    if (current_node_.present() && row_of_node_[*current_node_.value()] == no_index) {
        current_node_.set(visible_ancestor(*current_node_.value()));
    }
    if (selected_node_.absent() || row_of_node_[*selected_node_.value()] != no_index) {
        return false;
    }
    selected_node_.set(visible_ancestor(*selected_node_.value()));
    return true;
}

stxlib::Optional<gui_forms::String> TreeListView::selected_copy() const {
    if (row_source_) {
        if (selected_row_.absent()) {
            return stxlib::Optional<gui_forms::String>::none();
        }
        TreeListNode scratch;
        std::string identity = row_node(*selected_row_.value(), scratch).stable_id;
        return stxlib::Optional<gui_forms::String>::of(identity);
    }
    if (selected_node_.absent()) {
        return stxlib::Optional<gui_forms::String>::none();
    }
    return stxlib::Optional<gui_forms::String>::of(nodes_[*selected_node_.value()].stable_id);
}

// A selected ID as the change record holds it (the membrane's String).
// The ID was a node's stable ID, so it is well-formed UTF-8.
stxlib::Optional<String> TreeListView::record_id(const stxlib::Optional<gui_forms::String>& id) {
    stxlib::Optional<String> result{};
    if (id.present()) {
        result.set(String((*id.value())));
    }
    return result;
}

void TreeListView::publish_selection(stxlib::Optional<gui_forms::String> previous) {
    invalidate(Dirty::paint | Dirty::semantics);
    const TreeListSelectionChange change{record_id(previous), record_id(selected_copy())};
    publish_change(selection_changed_, change);
}

void TreeListView::expand_ancestors(std::size_t index, std::vector<TreeListExpansionChange>& changes) {
    const std::size_t first = changes.size();
    for (std::size_t node = parent_[index]; node != no_index; node = parent_[node]) {
        if (nodes_[node].expanded) {
            continue;
        }
        nodes_[node].expanded = true;
        changes.push_back({nodes_[node].stable_id, true});
    }
    if (changes.size() == first) {
        return;
    }
    std::reverse(changes.begin() + static_cast<std::ptrdiff_t>(first), changes.end());
    rebuild_rows();
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

// A handler may dispose the view or replace its nodes: the changes are
// owned copies, and the loop stops once the view is gone.
void TreeListView::publish_expansions(std::span<const TreeListExpansionChange> changes) {
    for (const TreeListExpansionChange& change : changes) {
        if (!is_alive()) {
            return;
        }
        publish_change(expansion_changed_, change);
    }
}

// -- columns -------------------------------------------------------------------

void TreeListView::set_columns(std::vector<TreeListColumn> columns) {
    require_mutable();
    if (columns.size() > maximum_columns) {
        throw std::invalid_argument("TreeListView has more columns than maximum_columns");
    }
    stx::Vector<std::string_view> identities;
    identities.reserve_or_throw(columns.size());
    for (const TreeListColumn& column : columns) {
        if (!valid_stable_id(column.stable_id) ||
            !validate_utf8(column.text).valid() ||
            identities.contains(column.stable_id)) {
            throw std::invalid_argument(
                "TreeListView columns require unique stable IDs following the StableId segment rule and valid UTF-8");
        }
        if (!std::isfinite(column.width) || column.width < minimum_column_width ||
            column.width > maximum_column_width || !valid_alignment(column.alignment)) {
            throw std::invalid_argument("TreeListView column width or alignment is invalid");
        }
        identities.append_or_throw(column.stable_id);
    }
    if ((resizing_column_.present() || pressed_column_.present()) && has_pointer_capture()) {
        set_pointer_capture(false);
    }
    resizing_column_.reset();
    pressed_column_.reset();
    dragging_column_ = false;
    hot_column_.reset();
    columns_ = std::move(columns);
    advance_layout_revision();
    column_order_.resize(columns_.size());
    std::iota(column_order_.begin(), column_order_.end(), std::size_t{0U});
    column_position_ = column_order_;
    const bool sort_lost = sort_column_.present() && *sort_column_.value() >= columns_.size();
    if (sort_lost) {
        sort_column_.reset();
        sort_order_ = TreeListSortOrder::none;
    }
    // A kept sort column may now name different text; a lost one returns
    // to the model order.
    if (!row_source_ && (sort_lost || sort_column_.present())) {
        rebuild_order();
    }
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

void TreeListView::set_column_width(std::size_t column, double width) {
    require_mutable();
    if (column >= columns_.size()) {
        throw std::out_of_range("TreeListView column index is past the end");
    }
    if (!std::isfinite(width) || width < minimum_column_width || width > maximum_column_width) {
        throw std::invalid_argument("TreeListView column width is outside the column width bounds");
    }
    if (columns_[column].width == width) {
        return;
    }
    columns_[column].width = width;
    advance_layout_revision();
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    const TreeListColumnWidthChange change{column, width};
    publish_change(column_width_changed_, change);
}

void TreeListView::move_column(std::size_t column, std::size_t display_position) {
    require_mutable();
    if (column >= columns_.size() || display_position >= columns_.size()) {
        throw std::out_of_range("TreeListView column or display position is past the end");
    }
    if (column == 0U || display_position == 0U) {
        throw std::invalid_argument("TreeListView's tree column stays at display position 0");
    }
    if (column_position_[column] == display_position) {
        return;
    }
    apply_column_move(column, display_position);
}

void TreeListView::apply_column_move(std::size_t column, std::size_t display_position) {
    const std::size_t from = column_position_[column];
    column_order_.erase(column_order_.begin() + static_cast<std::ptrdiff_t>(from));
    column_order_.insert(column_order_.begin() + static_cast<std::ptrdiff_t>(display_position), column);
    for (std::size_t position = 0; position < column_order_.size(); ++position) {
        column_position_[column_order_[position]] = position;
    }
    hot_column_.reset();
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    const TreeListColumnMove change{column, display_position};
    publish_change(column_moved_, change);
}

// -- nodes ---------------------------------------------------------------------

void TreeListView::set_nodes(std::vector<TreeListNode> nodes) {
    require_mutable();
    if (row_source_) {
        throw std::logic_error("TreeListView in virtual mode takes its rows from the source");
    }
    if (nodes.size() > maximum_nodes) {
        throw std::invalid_argument("TreeListView has more nodes than maximum_nodes");
    }
    NodeIndices next_indices{};
    next_indices.reserve(nodes.size());
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        const TreeListNode& node = nodes[index];
        if (!valid_stable_id(node.stable_id) || !valid_node_text(node)) {
            throw std::invalid_argument(
                "TreeListView nodes require stable IDs following the StableId segment rule, valid UTF-8 and bounded "
                "image keys");
        }
        if (!valid_check_state(node.check_state)) {
            throw std::invalid_argument("TreeListView node check state is outside CheckState");
        }
        const bool first_is_root = index != 0U || node.depth == 0U;
        const bool one_level_deeper = index == 0U || node.depth <= nodes[index - 1U].depth + 1U;
        if (!first_is_root || !one_level_deeper) {
            throw std::invalid_argument("TreeListView requires a valid preorder depth sequence");
        }
        const std::pair<NodeIndices::iterator, bool> inserted = next_indices.emplace(node.stable_id, index);
        if (!inserted.second) {
            throw std::invalid_argument("TreeListView node IDs must be unique");
        }
    }
    // Carry the selection and the current node over by stable ID.
    const stxlib::Optional<gui_forms::String> previous = selected_copy();
    stxlib::Optional<std::size_t> next_selected{};
    stxlib::Optional<std::size_t> next_current{};
    if (selected_node_.present()) {
        const NodeIndices::const_iterator found = next_indices.find(nodes_[*selected_node_.value()].stable_id);
        if (found != next_indices.end()) {
            next_selected.set((*found).second);
        }
    }
    if (current_node_.present()) {
        const NodeIndices::const_iterator found = next_indices.find(nodes_[*current_node_.value()].stable_id);
        if (found != next_indices.end()) {
            next_current.set((*found).second);
        }
    }
    nodes_.swap(nodes);
    node_indices_.swap(next_indices);
    selected_node_ = next_selected;
    current_node_ = next_current;
    rebuild_structure();
    static_cast<void>(lift_hidden_selection());
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    const stxlib::Optional<gui_forms::String> after = selected_copy();
    if (previous != after) {
        publish_selection(previous);
    }
}

stxlib::Optional<std::size_t> TreeListView::index_of(std::string_view node_id) const {
    const NodeIndices::const_iterator found = node_indices_.find(std::string(node_id));
    if (found == node_indices_.end()) {
        return stxlib::Optional<std::size_t>::none();
    }
    return stxlib::Optional<std::size_t>::of((*found).second);
}

void TreeListView::set_cell_text(std::string_view node_id, std::size_t column, std::string text) {
    require_mutable();
    if (row_source_) {
        throw std::logic_error("TreeListView in virtual mode takes its rows from the source");
    }
    const std::size_t index = require_index(node_id, "TreeListView cell edit names an unknown node");
    if (column >= columns_.size()) {
        throw std::out_of_range("TreeListView cell edit column is past the end");
    }
    if (!validate_utf8(text).valid()) {
        throw std::invalid_argument("TreeListView cell text must be valid UTF-8");
    }
    TreeListNode& node = nodes_[index];
    if (column == 0U) {
        node.text = std::move(text);
    } else {
        if (node.cells.size() < column) {
            node.cells.resize(column);
        }
        node.cells[column - 1U] = std::move(text);
    }
    const bool resort = sort_column_ == stxlib::Optional<std::size_t>::of(column) && sort_order_ != TreeListSortOrder::none;
    if (resort) {
        rebuild_order();
    }
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

// -- expansion -------------------------------------------------------------------

bool TreeListView::is_expanded(std::string_view node_id) const {
    if (row_source_) {
        const stxlib::Optional<std::size_t> row = row_of(node_id);
        if (row.absent()) {
            throw std::out_of_range("TreeListView expansion names an unknown node");
        }
        TreeListNode scratch;
        const TreeListNode& node = row_node(*row.value(), scratch);
        const bool shown_expanded = node.expandable && node.expanded;
        return shown_expanded;
    }
    const std::size_t index = require_index(node_id, "TreeListView expansion names an unknown node");
    const bool result = can_expand(index) && nodes_[index].expanded;
    return result;
}

void TreeListView::set_expanded(std::string_view node_id, bool expanded) {
    require_mutable();
    if (row_source_) {
        const stxlib::Optional<std::size_t> row = row_of(node_id);
        if (row.absent()) {
            throw std::out_of_range("TreeListView expansion names an unknown node");
        }
        set_virtual_row_expanded(*row.value(), expanded);
        return;
    }
    const std::size_t index = require_index(node_id, "TreeListView expansion names an unknown node");
    if (!can_expand(index) || nodes_[index].expanded == expanded) {
        return;
    }
    const stxlib::Optional<gui_forms::String> previous = selected_copy();
    nodes_[index].expanded = expanded;
    rebuild_rows();
    const bool moved = lift_hidden_selection();
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    const TreeListExpansionChange change{nodes_[index].stable_id, expanded};
    publish_change(expansion_changed_, change);
    if (moved && is_alive()) {
        publish_selection(previous);
    }
}

void TreeListView::expand_subtree(std::string_view node_id) {
    require_mutable();
    // A virtual view does not know the rows under a collapsed node: it
    // expands the node itself.
    if (row_source_) {
        set_expanded(node_id, true);
        return;
    }
    const std::size_t index = require_index(node_id, "TreeListView expansion names an unknown node");
    // In model order a node's subtree is the run of deeper nodes after it.
    const std::size_t depth = nodes_[index].depth;
    std::size_t end = index + 1U;
    while (end < nodes_.size() && nodes_[end].depth > depth) {
        ++end;
    }
    std::vector<TreeListExpansionChange> changes;
    for (std::size_t node = index; node < end; ++node) {
        if (!can_expand(node) || nodes_[node].expanded) {
            continue;
        }
        nodes_[node].expanded = true;
        changes.push_back({nodes_[node].stable_id, true});
    }
    if (changes.empty()) {
        return;
    }
    rebuild_rows();
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    publish_expansions(changes);
}

// -- check boxes -------------------------------------------------------------------

CheckState TreeListView::check_state(std::string_view node_id) const {
    if (row_source_) {
        const stxlib::Optional<std::size_t> row = row_of(node_id);
        if (row.absent()) {
            throw std::out_of_range("TreeListView check state names an unknown node");
        }
        TreeListNode scratch;
        const CheckState state = row_node(*row.value(), scratch).check_state;
        return state;
    }
    const std::size_t index = require_index(node_id, "TreeListView check state names an unknown node");
    return nodes_[index].check_state;
}

void TreeListView::set_check_state(std::string_view node_id, CheckState state) {
    require_mutable();
    if (!valid_check_state(state)) {
        throw std::invalid_argument("TreeListView check state is outside CheckState");
    }
    if (row_source_) {
        const stxlib::Optional<std::size_t> row = row_of(node_id);
        if (row.absent()) {
            throw std::out_of_range("TreeListView check state names an unknown node");
        }
        set_virtual_row_check_state(*row.value(), state);
        return;
    }
    const std::size_t index = require_index(node_id, "TreeListView check state names an unknown node");
    if (cascading_checks.read() && state == CheckState::indeterminate) {
        throw std::invalid_argument("TreeListView derives indeterminate from the children while cascading_checks");
    }
    std::vector<TreeListCheckChange> changes;
    apply_check_state(index, state, changes);
    if (changes.empty()) {
        return;
    }
    invalidate(Dirty::paint | Dirty::semantics);
    publish_checks(changes);
}

// The node first, then its subtree (in model order the run of deeper nodes
// after it), then its ancestors, each from its children as they now stand.
void TreeListView::apply_check_state(std::size_t index, CheckState state, std::vector<TreeListCheckChange>& changes) {
    if (nodes_[index].check_state != state) {
        nodes_[index].check_state = state;
        changes.push_back({nodes_[index].stable_id, state});
    }
    if (!cascading_checks.read()) {
        return;
    }
    const std::size_t depth = nodes_[index].depth;
    for (std::size_t node = index + 1U; node < nodes_.size() && nodes_[node].depth > depth; ++node) {
        if (nodes_[node].check_state == state) {
            continue;
        }
        nodes_[node].check_state = state;
        changes.push_back({nodes_[node].stable_id, state});
    }
    for (std::size_t ancestor = parent_[index]; ancestor != no_index; ancestor = parent_[ancestor]) {
        const CheckState derived = derived_check_state(ancestor);
        if (nodes_[ancestor].check_state == derived) {
            continue;
        }
        nodes_[ancestor].check_state = derived;
        changes.push_back({nodes_[ancestor].stable_id, derived});
    }
}

// Checked or unchecked when every child is, otherwise indeterminate; a node
// without children keeps its own state.
CheckState TreeListView::derived_check_state(std::size_t index) const noexcept {
    const std::size_t first = child_begin_[index + 1U];
    const std::size_t end = child_begin_[index + 2U];
    if (first == end) {
        return nodes_[index].check_state;
    }
    const CheckState leading = nodes_[children_[first]].check_state;
    std::size_t agreeing = 0U;
    for (std::size_t child = first; child < end; ++child) {
        if (nodes_[children_[child]].check_state == leading) {
            ++agreeing;
        }
    }
    const bool uniform = agreeing == end - first && leading != CheckState::indeterminate;
    return uniform ? leading : CheckState::indeterminate;
}

void TreeListView::publish_checks(std::span<const TreeListCheckChange> changes) {
    for (const TreeListCheckChange& change : changes) {
        if (!is_alive()) {
            return;
        }
        publish_change(check_state_changed_, change);
    }
}

// Virtual mode: the source sets the state; the view only repaints and
// reports the row's node.
void TreeListView::set_virtual_row_check_state(std::size_t row, CheckState state) {
    TreeListNode scratch;
    const TreeListNode& node = row_node(row, scratch);
    if (!node.enabled || node.check_state == state) {
        return;
    }
    const std::string node_id = node.stable_id;
    if (!(*row_source_).set_row_check_state(row, state)) {
        return;
    }
    invalidate(Dirty::paint | Dirty::semantics);
    const TreeListCheckChange change{node_id, state};
    publish_change(check_state_changed_, change);
}

void TreeListView::toggle_row_check(std::size_t row) {
    if (row >= shown_count()) {
        return;
    }
    TreeListNode scratch;
    const TreeListNode& node = row_node(row, scratch);
    if (!node.enabled) {
        return;
    }
    const CheckState next = node.check_state == CheckState::checked ? CheckState::unchecked : CheckState::checked;
    if (row_source_) {
        set_virtual_row_check_state(row, next);
        return;
    }
    std::vector<TreeListCheckChange> changes;
    apply_check_state(visible_[row], next, changes);
    if (changes.empty()) {
        return;
    }
    invalidate(Dirty::paint | Dirty::semantics);
    publish_checks(changes);
}

// -- rows, scrolling and selection ---------------------------------------------

stxlib::Optional<std::size_t> TreeListView::row_of(std::string_view node_id) const {
    if (row_source_) {
        // The rows in view first (no source lookup for what is shown), then
        // the source's own lookup.
        const Layout placed = layout();
        const std::size_t end = end_realized(placed);
        TreeListNode scratch;
        for (std::size_t row = placed.top_row; row < end; ++row) {
            if (row_node(row, scratch).stable_id == node_id) {
                return stxlib::Optional<std::size_t>::of(row);
            }
        }
        const stxlib::Optional<std::size_t> found = (*row_source_).find_row(node_id);
        if (found.absent() || *found.value() >= shown_count()) {
            return stxlib::Optional<std::size_t>::none();
        }
        if (row_node(*found.value(), scratch).stable_id != node_id) {
            return stxlib::Optional<std::size_t>::none();
        }
        return found;
    }
    const stxlib::Optional<std::size_t> index = index_of(node_id);
    if (index.absent() || row_of_node_[*index.value()] == no_index) {
        return stxlib::Optional<std::size_t>::none();
    }
    return stxlib::Optional<std::size_t>::of(row_of_node_[*index.value()]);
}

std::string_view TreeListView::row_node_id(std::size_t row) const {
    if (row >= shown_count()) {
        throw std::out_of_range("TreeListView row is past the end");
    }
    if (!row_source_) {
        return nodes_[visible_[row]].stable_id;
    }
    TreeListNode scratch;
    row_id_scratch_ = row_node(row, scratch).stable_id;
    return row_id_scratch_;
}

std::size_t TreeListView::top_row() const {
    const Layout placed = layout();
    return placed.top_row;
}

void TreeListView::set_top_row(std::size_t row) {
    const Layout placed = layout();
    const std::size_t clamped = std::min(row, maximum_top_row(placed));
    if (clamped == top_row_ && clamped == placed.top_row) {
        return;
    }
    top_row_ = clamped;
    // Any move of the top row lands on a row boundary; a precise wheel sets
    // its offset again after it (row_scroll.hpp).
    if (clamped != placed.top_row) {
        row_offset_ = 0.0;
    }
    advance_layout_revision();
    // With no hot row the scroll moves the rows and changes none: the rows
    // specified before may be kept at their new places.
    const bool hot_row = hot_row_.present();
    hot_row_.reset();
    if (hot_row) {
        invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
    } else {
        invalidate(Dirty::hit_test | Dirty::semantics);
        mark_items_moved();
    }
    sync_scroll_bars(layout());
}

TouchDeclaration TreeListView::touch_declaration(Point window_position) const {
    TouchDeclaration declaration = Control::touch_declaration(window_position);
    const Layout& placed = layout();
    TouchAction pans = TouchAction::automatic;
    if (!placed.horizontal_bar.empty()) {
        pans = pans | TouchAction::pan_x;
    }
    if (maximum_top_row(placed) > 0U) {
        pans = pans | TouchAction::pan_y;
    }
    declaration.pans = pans;
    declaration.pan_position =
        Point{placed.horizontal_offset, row_top(placed, placed.top_row) + placed.row_scroll};
    const double snap = gui_forms::detail::row_snap_travel(
        gui_forms::detail::RowScroll{placed.top_row, placed.row_scroll}, row_extent(placed, placed.top_row),
        maximum_top_row(placed), scroll_snap.read());
    declaration.snap_travel = Point{0.0, snap};
    return declaration;
}

double TreeListView::top_row_scroll(const Layout& placed) const noexcept {
    // The offset a precise wheel left holds while its row is the top one
    // and the view can still move on from it; anything else that moved the
    // top row leaves it on a boundary.
    if (row_offset_top_ != placed.top_row || placed.top_row >= maximum_top_row(placed)) {
        return 0.0;
    }
    const double extent = row_extent(placed, placed.top_row);
    const double offset = std::clamp(row_offset_, 0.0, std::max(0.0, extent));
    return offset;
}

double TreeListView::RowExtent::operator()(std::size_t row) const noexcept {
    const double extent = (*view).row_extent(*placed, row);
    return extent;
}

void TreeListView::scroll_rows(std::ptrdiff_t rows) {
    const Layout placed = layout();
    const std::ptrdiff_t current = static_cast<std::ptrdiff_t>(placed.top_row);
    const std::ptrdiff_t maximum = static_cast<std::ptrdiff_t>(maximum_top_row(placed));
    const std::ptrdiff_t next = std::clamp<std::ptrdiff_t>(current + rows, 0, maximum);
    set_top_row(static_cast<std::size_t>(next));
}

void TreeListView::ensure_row_visible(std::size_t row) {
    const Layout placed = layout();
    std::size_t top = placed.top_row;
    if (row_source_) {
        // Rows differ in height: the lowest top that shows the whole row.
        const RowHeightIndex& heights = *row_heights_;
        if (row < top || placed.viewport.height <= 0.0) {
            top = row;
        } else {
            // Measure the rows that would share the view first, so the
            // layout that follows keeps the row in view.
            measure_rows_above(row, placed.viewport.height, placed.scale);
            const double view = placed.viewport.height / placed.scale;
            const double bottom = heights.offset_of(row) + heights.height_of(row);
            if (bottom - heights.offset_of(top) > view) {
                top = std::min(row_after_offset(bottom - view), row);
            }
        }
        if (top != placed.top_row) {
            set_top_row(top);
        }
        return;
    }
    if (row < top) {
        top = row;
    } else if (row >= top + placed.page_rows) {
        top = row - placed.page_rows + 1U;
    }
    if (top != placed.top_row) {
        set_top_row(top);
    }
}

void TreeListView::ensure_visible(std::string_view node_id) {
    require_mutable();
    if (row_source_) {
        const stxlib::Optional<std::size_t> row = row_of(node_id);
        if (row.absent()) {
            throw std::out_of_range("TreeListView ensure_visible names an unknown node");
        }
        ensure_row_visible(*row.value());
        return;
    }
    const std::size_t index = require_index(node_id, "TreeListView ensure_visible names an unknown node");
    std::vector<TreeListExpansionChange> changes;
    expand_ancestors(index, changes);
    ensure_row_visible(row_of_node_[index]);
    publish_expansions(changes);
}

void TreeListView::set_horizontal_offset(double offset) {
    require_mutable();
    if (!std::isfinite(offset) || offset < 0.0) {
        throw std::invalid_argument("TreeListView horizontal offset is invalid");
    }
    horizontal_offset_ = offset;
    advance_layout_revision();
    const Layout placed = layout();
    horizontal_offset_ = placed.horizontal_offset;
    advance_layout_revision();
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
    sync_scroll_bars(placed);
}

stxlib::Optional<std::string_view> TreeListView::current_id() const noexcept {
    if (row_source_) {
        if (current_row_.absent()) {
            return stxlib::Optional<std::string_view>::none();
        }
        return stxlib::Optional<std::string_view>::of(std::string_view(current_row_id_));
    }
    if (current_node_.absent()) {
        return stxlib::Optional<std::string_view>::none();
    }
    return stxlib::Optional<std::string_view>::of(std::string_view(nodes_[*current_node_.value()].stable_id));
}

void TreeListView::choose_row(std::size_t row) {
    if (row >= shown_count()) {
        return;
    }
    TreeListNode scratch;
    if (!row_node(row, scratch).enabled) {
        return;
    }
    const stxlib::Optional<gui_forms::String> previous = selected_copy();
    const bool changed = selected_row() != stxlib::Optional<std::size_t>::of(row);
    place_selection(row);
    ensure_row_visible(row);
    invalidate(Dirty::paint | Dirty::semantics);
    if (changed) {
        publish_selection(previous);
    }
}

void TreeListView::activate_row(std::size_t row) {
    if (row >= shown_count()) {
        return;
    }
    TreeListNode scratch;
    const TreeListNode& node = row_node(row, scratch);
    if (!node.enabled) {
        return;
    }
    const TreeListActivation activation{node.stable_id};
    gui_forms::detail::call_out_last(item_activated_, activation);
}

// -- sorting -----------------------------------------------------------------------

void TreeListView::set_sort(stxlib::Optional<std::size_t> column, TreeListSortOrder order) {
    require_mutable();
    // The control as its handlers' caller (audit 2026-12-20 Q21-004):
    // a handler may drop the last reference to it, so survival is the
    // token's to say before is_alive() (disposed) is read.
    const detail::Survival<TreeListView> self = detail::survival_of(*this);
    if (column.present() && *column.value() >= columns_.size()) {
        throw std::out_of_range("TreeListView sort column is past the end");
    }
    if (order != TreeListSortOrder::none && order != TreeListSortOrder::ascending &&
        order != TreeListSortOrder::descending) {
        throw std::invalid_argument("TreeListView sort order is invalid");
    }
    if (column.absent() || order == TreeListSortOrder::none) {
        column.reset();
        order = TreeListSortOrder::none;
    }
    if (sort_column_ == column && sort_order_ == order) {
        return;
    }
    sort_column_ = column;
    sort_order_ = order;
    const TreeListSortChange change{column, order};
    if (row_source_) {
        // The source sorts in its sort_changed handler; the view then reads
        // the rows again.
        invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
        publish_change(sort_changed_, change);
        if (self.survived() && is_alive() && row_source_) {
            refresh_rows();
        }
        return;
    }
    rebuild_order();
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
    publish_change(sort_changed_, change);
}

// A header click: ascending first, then the other way on the same column.
void TreeListView::toggle_sort(std::size_t column) {
    const bool ascending = sort_column_ == stxlib::Optional<std::size_t>::of(column) && sort_order_ == TreeListSortOrder::ascending;
    set_sort(stxlib::Optional<std::size_t>::of(column), ascending ? TreeListSortOrder::descending : TreeListSortOrder::ascending);
}

// -- appearance --------------------------------------------------------------------

void TreeListView::image_list_changed(const ImageListChange&) {
    if (is_alive()) {
        invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test);
    }
}

void TreeListView::on_attached_to_window() {
    Control::on_attached_to_window();
    const std::shared_ptr<ImageList>& images = image_list.read();
    if (images && !(*images).belongs_to(*window())) {
        throw std::logic_error("TreeListView cannot attach to a Window other than its ImageList's");
    }
}

// -- layout --------------------------------------------------------------------------

double TreeListView::text_line_height() const {
    const ResolvedTextLayout metrics = resolve_text_layout_utf8("Mg", text_font(font.read()));
    return metrics.logical_size.height;
}

Size TreeListView::icon_size() const noexcept {
    const double scale = effective_text_scale();
    Size size{default_icon, default_icon};
    const std::shared_ptr<ImageList>& images = image_list.read();
    if (images) {
        size = (*images).image_size();
    }
    const Size result{size.width * scale, size.height * scale};
    return result;
}

const TreeListView::Layout& TreeListView::layout() const {
    const LayoutKey key = layout_key();
    // Virtual mode: the height index's revision stands for the row heights
    // the layout read. Measuring (here or in ensure_row_visible) writes the
    // index without moving the control's key, so the revision is part of
    // the model.
    const std::uint64_t model = row_source_ ? (*row_heights_).revision() : 0U;
    if (kept_layout_valid_ && kept_layout_key_ == key && kept_layout_model_ == model) {
        return kept_layout_;
    }
    // The control's key is taken before the layout is made: a layout that
    // writes what it reads is made again at the next call. The heights'
    // revision is read after it, because the pass measures the rows it
    // shows before placing them: a pass that measured new rows keeps a
    // layout made from those heights, and a pass that measured nothing
    // leaves the revision where the next call will find it.
    kept_layout_ = layout_for(key.client);
    kept_layout_key_ = key;
    kept_layout_model_ = row_source_ ? (*row_heights_).revision() : 0U;
    kept_layout_valid_ = true;
    return kept_layout_;
}

TreeListView::Layout TreeListView::layout_for(Rect client) const {
    Layout placed;
    const double scale = effective_text_scale();
    placed.scale = scale;
    placed.well = client;
    placed.mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    const double inset = edge_inset * scale;
    const Rect content{client.x + inset, client.y + inset, std::max(0.0, client.width - inset * 2.0),
                       std::max(0.0, client.height - inset * 2.0)};
    const double line = text_line_height();
    // One text line and its padding, or the row's least height (the
    // control's own or the theme's `min-height` on the row part, a floor in
    // layout units that the text scale does not scale) where taller.
    double row = std::max(minimum_row_height * scale, line + row_text_padding * scale);
    row = std::max(row, collection_detail::theme_row_minimum(*this, "row", stock_row_height));
    if (image_list.read()) {
        row = std::max(row, icon_size().height + cell_padding * scale);
    }
    placed.row_height = row;
    double columns_width = 0.0;
    for (const TreeListColumn& column : columns_) {
        columns_width += column.width * scale;
    }
    placed.columns_width = columns_width;
    // Without columns there is no tree column to show the nodes in.
    placed.shown_rows = columns_.empty() ? 0U : shown_count();
    // Virtual mode: the height index estimates unmeasured rows at this row
    // height; a new estimate (font, scale, images) drops the kept heights.
    // The index keeps the estimate in 1/64 units, so the comparison is
    // with the estimate as it would be stored.
    const double estimate = row / scale;
    if (row_source_ && (*row_heights_).estimated_height() != RowHeightIndex::stored_estimate(estimate)) {
        (*row_heights_).assign((*row_heights_).count(), estimate);
    }
    const double header_height = columns_.empty() ? 0.0 : row + 2.0 * scale;
    // Showing one bar can shrink the area enough to need the other. A bar
    // only shrinks the area, and a smaller area never needs fewer bars, so
    // each flag turns on at most once: two changes and a confirming pass
    // settle them, and the loop ends with `area` matching both flags.
    bool vertical = false;
    bool horizontal = false;
    Rect area{};
    for (std::int32_t pass = 0; pass < 3; ++pass) {
        const double bar_width = vertical ? scroll_bar_extent : 0.0;
        const double bar_height = horizontal ? scroll_bar_extent : 0.0;
        area = {content.x, content.y + header_height, std::max(0.0, content.width - bar_width),
                std::max(0.0, content.height - header_height - bar_height)};
        placed.page_rows = fitting_rows(area.height, row);
        bool next_vertical = placed.shown_rows > placed.page_rows;
        if (row_source_ && placed.shown_rows > 0U) {
            next_vertical = (*row_heights_).total_height() * scale > area.height + 0.5;
        }
        const bool next_horizontal = !columns_.empty() && columns_width > area.width + 0.5;
        if (next_vertical == vertical && next_horizontal == horizontal) {
            break;
        }
        vertical = next_vertical;
        horizontal = next_horizontal;
    }
    placed.viewport = area;
    if (header_height > 0.0) {
        placed.header = {content.x, content.y, area.width, header_height};
    }
    const double bar_bottom = horizontal ? scroll_bar_extent : 0.0;
    if (vertical) {
        placed.vertical_bar = {content.x + content.width - scroll_bar_extent, content.y, scroll_bar_extent,
                               std::max(0.0, content.height - bar_bottom)};
    }
    if (horizontal) {
        placed.horizontal_bar = {content.x, content.y + content.height - scroll_bar_extent,
                                 std::max(0.0, content.width - (vertical ? scroll_bar_extent : 0.0)),
                                 scroll_bar_extent};
    }
    if (vertical && horizontal) {
        placed.corner = {content.x + content.width - scroll_bar_extent,
                         content.y + content.height - scroll_bar_extent, scroll_bar_extent, scroll_bar_extent};
    }
    placed.top_row = std::min(top_row_, maximum_top_row(placed));
    placed.row_scroll = top_row_scroll(placed);
    // A top row partly scrolled away shows one more row's part below.
    placed.visible_rows = touched_rows(area.height + placed.row_scroll, row);
    if (row_source_ && placed.shown_rows > 0U) {
        // Measure what is shown, then clamp again with the heights found.
        // A clamp that moves the top shows rows the first pass did not
        // reach, so they are measured too; the pass then ends, so the kept
        // layout (keyed on the heights after this pass) shows measured rows.
        measure_rows(placed.top_row, area.height, scale, estimate);
        const std::size_t measured_top = placed.top_row;
        placed.top_row = std::min(top_row_, maximum_top_row(placed));
        if (placed.top_row != measured_top) {
            measure_rows(placed.top_row, area.height, scale, estimate);
        }
        placed.row_scroll = top_row_scroll(placed);
        placed.visible_rows = end_realized(placed) - placed.top_row;
    }
    const double maximum_offset = std::max(0.0, (columns_width - area.width) / scale);
    placed.horizontal_offset = std::clamp(horizontal_offset_, 0.0, maximum_offset);
    return placed;
}

std::size_t TreeListView::maximum_top_row(const Layout& placed) const noexcept {
    if (row_source_) {
        if (placed.shown_rows == 0U) {
            return 0U;
        }
        const double view = placed.viewport.height / placed.scale;
        const double total = (*row_heights_).total_height();
        if (total <= view) {
            return 0U;
        }
        const std::size_t lowest = std::min(row_after_offset(total - view), placed.shown_rows - 1U);
        return lowest;
    }
    if (placed.shown_rows <= placed.page_rows) {
        return 0U;
    }
    const std::size_t result = placed.shown_rows - placed.page_rows;
    return result;
}

// The realized rows are [placed.top_row, end_realized(placed)).
std::size_t TreeListView::end_realized(const Layout& placed) const noexcept {
    if (row_source_) {
        if (placed.shown_rows == 0U) {
            return 0U;
        }
        const double bottom = (*row_heights_).offset_of(placed.top_row) +
                              (placed.viewport.height + placed.row_scroll) / placed.scale;
        const std::size_t end = std::min(placed.shown_rows, row_after_offset(bottom));
        return end;
    }
    const std::size_t result = std::min(placed.shown_rows, placed.top_row + placed.visible_rows);
    return result;
}

Rect TreeListView::row_bounds(const Layout& placed, std::size_t row) const noexcept {
    // The rows stand row_scroll higher than a whole-row scroll.
    const double relative = row_top(placed, row) - row_top(placed, placed.top_row) - placed.row_scroll;
    const Rect bounds{placed.viewport.x - placed.horizontal_offset * placed.scale, placed.viewport.y + relative,
                      placed.columns_width, row_extent(placed, row)};
    return bounds;
}

// A column's header cell; its x extent is also the column's extent in every
// row. Columns are laid out in display order.
Rect TreeListView::column_cell(const Layout& placed, std::size_t column) const noexcept {
    double x = placed.viewport.x - placed.horizontal_offset * placed.scale;
    const std::size_t position = column_position_[column];
    for (std::size_t earlier = 0; earlier < position; ++earlier) {
        x += columns_[column_order_[earlier]].width * placed.scale;
    }
    const Rect cell{x, placed.header.y, columns_[column].width * placed.scale, placed.header.height};
    return cell;
}

bool TreeListView::column_visible(const Layout& placed, std::size_t column) const noexcept {
    if (placed.header.empty()) {
        return false;
    }
    const Rect cell = column_cell(placed, column);
    const bool result = cell.x < placed.viewport.x + placed.viewport.width && cell.x + cell.width > placed.viewport.x;
    return result;
}

std::size_t TreeListView::visible_column_count(const Layout& placed) const noexcept {
    std::size_t count = 0U;
    for (std::size_t column = 0; column < columns_.size(); ++column) {
        if (column_visible(placed, column)) {
            ++count;
        }
    }
    return count;
}

std::size_t TreeListView::visible_column(const Layout& placed, std::size_t position) const noexcept {
    std::size_t seen = 0U;
    for (std::size_t display = 0; display < column_order_.size(); ++display) {
        const std::size_t column = column_order_[display];
        if (!column_visible(placed, column)) {
            continue;
        }
        if (seen == position) {
            return column;
        }
        ++seen;
    }
    return columns_.size();
}

// One row's parts. `clip` bounds every part: the viewport when publishing,
// the row's own bounds when painting (the painter clips to the viewport), so
// text scrolled partly out of view keeps its place. The expander, icon and
// text also stay inside the tree column. The expander slot (one indentation
// step wide) is kept on every row, so leaves line up with their siblings'
// text.
TreeListView::RowParts TreeListView::row_parts(const Layout& placed, std::size_t row, Rect clip) const {
    const double scale = placed.scale;
    TreeListNode scratch;
    const TreeListNode& node = row_node(row, scratch);
    const Rect bounds = row_bounds(placed, row);
    const Rect tree_header = column_cell(placed, 0U);
    const Rect tree_cell{tree_header.x, bounds.y, tree_header.width, bounds.height};
    const Rect inner_clip = Rect::intersection(clip, tree_cell);
    const double middle = bounds.y + bounds.height * 0.5;
    const double step = indentation.read() * scale;
    double x = tree_cell.x + cell_padding * scale + static_cast<double>(node.depth) * step;
    const double side = std::min(step, bounds.height);
    Rect expander{};
    if (row_can_expand(row, node)) {
        expander = {x, std::floor(middle - side * 0.5), side, side};
    }
    x += side + expander_gap * scale;
    Rect check_well{};
    Rect check{};
    if (check_boxes.read()) {
        const double box = std::min(check_size * scale, bounds.height);
        const double inset = check_mark_inset * scale;
        check_well = {x, std::floor(middle - box * 0.5), box, box};
        check = {check_well.x + inset, check_well.y + inset, std::max(0.0, box - inset * 2.0),
                 std::max(0.0, box - inset * 2.0)};
        x += box + cell_padding * scale;
    }
    Rect icon{};
    if (image_list.read()) {
        const Size image = icon_size();
        icon = {x, std::floor(middle - image.height * 0.5), image.width, image.height};
        x += image.width + cell_padding * scale;
    }
    const double right = tree_cell.x + tree_cell.width - cell_padding * scale;
    const Rect text{x, bounds.y, std::max(0.0, right - x), bounds.height};
    RowParts parts;
    parts.row = PartGeometry::from_bounds(Rect::intersection(bounds, clip));
    parts.row_face = parts.row;
    parts.expander = PartGeometry::from_bounds(Rect::intersection(expander, inner_clip));
    parts.check_well = PartGeometry::from_bounds(Rect::intersection(check_well, inner_clip));
    parts.check = PartGeometry::from_bounds(Rect::intersection(check, inner_clip));
    parts.icon = PartGeometry::from_bounds(Rect::intersection(icon, inner_clip));
    parts.text = PartGeometry::from_bounds(Rect::intersection(text, inner_clip));
    parts.row_focus = parts.row_face;
    return parts;
}

// One cell past the tree column, clipped as row_parts is.
TreeListView::CellParts TreeListView::cell_parts(const Layout& placed, std::size_t row, std::size_t column,
                                                 Rect clip) const {
    const Rect bounds = row_bounds(placed, row);
    const Rect header = column_cell(placed, column);
    const Rect cell{header.x, bounds.y, header.width, bounds.height};
    const double padding = cell_text_padding * placed.scale;
    const Rect text{cell.x + padding, cell.y, std::max(0.0, cell.width - padding * 2.0), cell.height};
    const Rect visible = Rect::intersection(cell, clip);
    CellParts parts;
    parts.cell = PartGeometry::from_bounds(visible);
    parts.cell_text = PartGeometry::from_bounds(Rect::intersection(text, visible));
    return parts;
}

// One column header, from the layout ObjectView's and ListView's headers
// share. `clip` is the header band when publishing, the column's own cell
// when painting.
TreeListView::ColumnParts TreeListView::column_parts(const Layout& placed, std::size_t column, Rect clip) const {
    const bool sorted = sort_column_ == stxlib::Optional<std::size_t>::of(column) && sort_order_ != TreeListSortOrder::none;
    const details_detail::ColumnHeaderGeometry header =
        details_detail::column_header_geometry(column_cell(placed, column), clip, sorted, placed.scale);
    ColumnParts parts;
    parts.column_header = PartGeometry::from_bounds(header.header);
    parts.column_label = PartGeometry::from_bounds(header.label);
    parts.sort_glyph = PartGeometry::from_bounds(header.sort_glyph);
    parts.column_divider = PartGeometry::from_bounds(header.divider);
    parts.column_grip = PartGeometry::from_bounds(header.grip);
    return parts;
}

namespace {

// Application-defined column states, as ObjectView and ListView declare them.
constexpr CustomStateIndex sorted_ascending_state{0U};
constexpr CustomStateIndex sorted_descending_state{1U};

} // namespace

AnatomyStateSet TreeListView::row_states(std::size_t row) const {
    TreeListNode scratch;
    const TreeListNode& node = row_node(row, scratch);
    const bool current = current_row() == stxlib::Optional<std::size_t>::of(row);
    AnatomyStateSet states;
    if (selected_row() == stxlib::Optional<std::size_t>::of(row)) {
        states.insert(AnatomyState::selected);
    }
    if (hot_row_ == stxlib::Optional<std::size_t>::of(row)) {
        states.insert(AnatomyState::hot);
    }
    if (current) {
        states.insert(AnatomyState::current);
    }
    if (row_can_expand(row, node)) {
        states.insert(node.expanded ? AnatomyState::open : AnatomyState::closed);
    }
    if (!node.enabled || !effectively_enabled()) {
        states.insert(AnatomyState::disabled);
    }
    if (check_boxes.read() && node.check_state == CheckState::checked) {
        states.insert(AnatomyState::checked);
    }
    if (check_boxes.read() && node.check_state == CheckState::indeterminate) {
        states.insert(AnatomyState::indeterminate);
    }
    if (focused_ && current && surface_focus_cue_visible()) {
        states.insert(AnatomyState::focus_visible);
    }
    return states;
}

AnatomyStateSet TreeListView::cell_states(std::size_t row) const {
    TreeListNode scratch;
    const TreeListNode& node = row_node(row, scratch);
    AnatomyStateSet states;
    if (selected_row() == stxlib::Optional<std::size_t>::of(row)) {
        states.insert(AnatomyState::selected);
    }
    if (!node.enabled || !effectively_enabled()) {
        states.insert(AnatomyState::disabled);
    }
    return states;
}

AnatomyStateSet TreeListView::column_states(std::size_t column) const {
    AnatomyStateSet states;
    if (hot_column_ == stxlib::Optional<std::size_t>::of(column)) {
        states.insert(AnatomyState::hot);
    }
    if (pressed_column_ == stxlib::Optional<std::size_t>::of(column)) {
        states.insert(AnatomyState::pressed);
    }
    // A column being resized or dragged to a new position holds the pointer.
    if (resizing_column_ == stxlib::Optional<std::size_t>::of(column) || (dragging_column_ && pressed_column_ == stxlib::Optional<std::size_t>::of(column))) {
        states.insert(AnatomyState::captured);
    }
    if (sort_column_ == stxlib::Optional<std::size_t>::of(column) && sort_order_ == TreeListSortOrder::ascending) {
        states.insert(sorted_ascending_state);
    }
    if (sort_column_ == stxlib::Optional<std::size_t>::of(column) && sort_order_ == TreeListSortOrder::descending) {
        states.insert(sorted_descending_state);
    }
    return states;
}

void TreeListView::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    const Layout placed = layout_for({0.0, 0.0, final_bounds.width, final_bounds.height});
    if (vertical_bar_) {
        const bool shown = !placed.vertical_bar.empty();
        set_child_layout_collapsed(vertical_bar_, !shown);
        if (shown) {
            const Rect bar = details_detail::shown_rect(placed.vertical_bar, placed.well, placed.mirrored);
            set_child_layout(vertical_bar_, bar);
        }
    }
    if (horizontal_bar_) {
        const bool shown = !placed.horizontal_bar.empty();
        set_child_layout_collapsed(horizontal_bar_, !shown);
        if (shown) {
            const Rect bar = details_detail::shown_rect(placed.horizontal_bar, placed.well, placed.mirrored);
            set_child_layout(horizontal_bar_, bar);
        }
    }
    // Keep the stored scroll within the new bounds.
    top_row_ = placed.top_row;
    advance_layout_revision();
    horizontal_offset_ = placed.horizontal_offset;
    advance_layout_revision();
    sync_scroll_bars(placed);
}

void TreeListView::sync_scroll_bars(const Layout& placed) {
    if (!vertical_bar_ || !horizontal_bar_) {
        return;
    }
    synchronizing_scroll_ = true;
    const double maximum_row = static_cast<double>(maximum_top_row(placed));
    if (!placed.vertical_bar.empty() && maximum_row > 0.0) {
        VScrollBar& bar = *vertical_bar_;
        bar.set_range(0.0, maximum_row);
        bar.small_change = 1.0;
        bar.large_change = static_cast<double>(placed.page_rows);
        bar.value = std::clamp(static_cast<double>(placed.top_row), 0.0, maximum_row);
    }
    if (!placed.horizontal_bar.empty()) {
        const double visible = placed.viewport.width / placed.scale;
        const double maximum_offset = std::max(0.0, placed.columns_width / placed.scale - visible);
        if (maximum_offset > 0.0) {
            HScrollBar& bar = *horizontal_bar_;
            bar.set_range(0.0, maximum_offset);
            bar.small_change = horizontal_key_step;
            bar.large_change = std::max(1.0, visible);
            bar.value = std::clamp(placed.horizontal_offset, 0.0, maximum_offset);
        }
    }
    synchronizing_scroll_ = false;
}

void TreeListView::on_vertical_scroll(double value) {
    if (synchronizing_scroll_ || !is_alive()) {
        return;
    }
    const double row = std::max(0.0, std::round(value));
    set_top_row(gui_forms::detail::saturating_cast<std::size_t>(row));
}

void TreeListView::on_horizontal_scroll(double value) {
    if (synchronizing_scroll_ || !is_alive() || same_value(horizontal_offset_, value)) {
        return;
    }
    horizontal_offset_ = std::max(0.0, value);
    advance_layout_revision();
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

// -- paint ---------------------------------------------------------------------------

void TreeListView::paint_column(Painter& painter, const Layout& placed, std::size_t column) {
    const ColumnParts parts = declared_column_parts(placed, column);
    const std::string column_id = column_identity(stable_id().value(), columns_[column].stable_id);
    const stxlib::Optional<std::size_t> column_index = stxlib::Optional<std::size_t>::of(column);
    PartPaint part;
    part.font = text_font(font.read());
    // Header cells are flat at rest and show a plate when hot or pressed:
    // the menu_item family's look, as ListView's headers.
    part.family = ControlVisualRole::menu_item;
    part.role = PartRole::face;
    part.bounds = parts.column_header.drawn_bounds();
    part.states = parts.column_header.drawn_state_set();
    part.key.set(PartKey{"column_header", column_id, column_index});
    paint_shown(painter, placed, part);
    part.role = PartRole::label;
    part.bounds = parts.column_label.drawn_bounds();
    part.states = parts.column_label.drawn_state_set();
    part.key.set(PartKey{"column_label", column_id, column_index});
    part.alignment = text_alignment(columns_[column].alignment);
    details_detail::elide_to_width(painter, columns_[column].text, part.font, part.bounds.width, paint_text_);
    part.text = lend_paint_text(paint_text_);
    paint_shown(painter, placed, part);
    part.text = {};
    part.alignment = PartTextAlignment::start;
    if (!parts.sort_glyph.drawn_bounds().empty()) {
        part.role = PartRole::glyph;
        part.bounds = parts.sort_glyph.drawn_bounds();
        part.states = parts.sort_glyph.drawn_state_set();
        part.key.set(PartKey{"sort_glyph", column_id, column_index});
        part.mark = sort_order_ == TreeListSortOrder::ascending ? PartMark::arrow_up : PartMark::arrow_down;
        paint_shown(painter, placed, part);
        part.mark = PartMark::none;
    }
    part.family = ControlVisualRole::panel;
    part.role = PartRole::divider;
    part.bounds = parts.column_divider.drawn_bounds();
    part.states = parts.column_divider.drawn_state_set();
    part.key.set(PartKey{"column_divider", column_id, column_index});
    paint_shown(painter, placed, part);
    // column_grip is the divider's drag zone. The divider is its visible
    // sign; painting the grip role would draw grip dots at every divider.
}

// Paints `part`, laid out in reading order, where it shows: mirrored, with
// its text alignment exchanged, right to left.
void TreeListView::paint_shown(Painter& painter, const Layout& placed, PartPaint part) {
    part.bounds = details_detail::shown_rect(part.bounds, placed.well, placed.mirrored);
    part.alignment = details_detail::shown_alignment(part.alignment, placed.mirrored);
    paint_part(painter, *this, part);
}

void TreeListView::paint_row(Painter& painter, const Layout& placed, std::size_t row) {
    TreeListNode scratch;
    const TreeListNode& node = row_node(row, scratch);
    const RowParts parts = declared_row_parts(placed, row);
    // The row's states, for the check tests and the image state; the parts
    // read theirs from the declaration.
    const AnatomyStateSet states = row_states(row);
    // The node's identity, kept for the keys: the source's copy may not
    // outlive the next read.
    const std::string node_id = node.stable_id;
    const stxlib::Optional<std::size_t> row_index = stxlib::Optional<std::size_t>::of(row);
    PartPaint part;
    part.font = text_font(font.read());
    // The row is the selection family's part: transparent until hot or
    // selected, with the selection's text and glyph colours.
    part.family = ControlVisualRole::selection;
    part.role = PartRole::face;
    part.bounds = parts.row_face.drawn_bounds();
    part.states = parts.row_face.drawn_state_set();
    part.key.set(PartKey{"row_face", node_id, row_index});
    paint_shown(painter, placed, part);
    if (!parts.expander.drawn_bounds().empty()) {
        part.role = PartRole::disclosure;
        part.bounds = parts.expander.drawn_bounds();
        part.states = parts.expander.drawn_state_set();
        part.key.set(PartKey{"expander", node_id, row_index});
        const PartMark collapsed = placed.mirrored ? PartMark::chevron_left : PartMark::chevron_right;
        part.mark = node.expanded ? PartMark::chevron_down : collapsed;
        paint_shown(painter, placed, part);
        part.mark = PartMark::none;
    }
    if (!parts.check_well.drawn_bounds().empty()) {
        // The check box is the choice family's well and indicator, as
        // ListView's and CheckedListBox's; an unchecked box shows no mark.
        part.family = ControlVisualRole::choice;
        part.role = PartRole::well;
        part.bounds = parts.check_well.drawn_bounds();
        part.states = parts.check_well.drawn_state_set();
        part.key.set(PartKey{"check_well", node_id, row_index});
        paint_shown(painter, placed, part);
        const bool checked = states.contains(AnatomyState::checked);
        const bool indeterminate = states.contains(AnatomyState::indeterminate);
        if (checked || indeterminate) {
            part.role = PartRole::indicator;
            part.bounds = parts.check.drawn_bounds();
            part.states = parts.check.drawn_state_set();
            part.key.set(PartKey{"check", node_id, row_index});
            part.mark = checked ? PartMark::check : PartMark::indeterminate;
            paint_shown(painter, placed, part);
            part.mark = PartMark::none;
        }
        part.family = ControlVisualRole::selection;
    }
    if (!parts.icon.drawn_bounds().empty() && !node.image_key.empty()) {
        const double density = surface_scale();
        const ImageList& images = *image_list.read();
        const ImageListResolution resolved = images.resolve(node.image_key, image_state(states), density);
        if (resolved) {
            part.role = PartRole::icon;
            part.bounds = parts.icon.drawn_bounds();
            part.states = parts.icon.drawn_state_set();
            part.key.set(PartKey{"icon", node_id, row_index});
            part.image = resolved.image;
            paint_shown(painter, placed, part);
            part.image = {};
        }
    }
    part.role = PartRole::content;
    part.bounds = parts.text.drawn_bounds();
    part.states = parts.text.drawn_state_set();
    part.key.set(PartKey{"text", node_id, row_index});
    details_detail::elide_to_width(painter, node.text, part.font, part.bounds.width, paint_text_);
    part.text = lend_paint_text(paint_text_);
    paint_shown(painter, placed, part);
    part.text = {};
    for (std::size_t position = 1; position < column_order_.size(); ++position) {
        const std::size_t column = column_order_[position];
        if (!column_visible(placed, column)) {
            continue;
        }
        const CellParts cell = declared_cell_parts(placed, row, column);
        part.bounds = cell.cell_text.drawn_bounds();
        part.states = cell.cell_text.drawn_state_set();
        const std::string cell_id = cell_identity(node_id, columns_[column].stable_id);
        part.key.set(PartKey{"cell_text", cell_id, row_index});
        part.alignment = text_alignment(columns_[column].alignment);
        details_detail::elide_to_width(painter, column_text(node, column), part.font, part.bounds.width,
                                       paint_text_);
        part.text = lend_paint_text(paint_text_);
        paint_shown(painter, placed, part);
        part.text = {};
    }
    part.alignment = PartTextAlignment::start;
    part.role = PartRole::focus;
    part.bounds = parts.row_focus.drawn_bounds();
    part.states = parts.row_focus.drawn_state_set();
    part.key.set(PartKey{"row_focus", node_id, row_index});
    paint_shown(painter, placed, part);
}

TreeListView::RowParts TreeListView::declared_row_parts(const Layout& placed, std::size_t row) const {
    RowParts record = row_parts(placed, row, placed.viewport);
    // Drawn clipped to the row's own bounds, in the row's states.
    const RowParts drawn = row_parts(placed, row, row_bounds(placed, row));
    const AnatomyStateSet states = row_states(row);
    record.row.drawn.set(drawn.row.bounds);
    record.row_face.drawn.set(drawn.row_face.bounds);
    record.expander.drawn.set(drawn.expander.bounds);
    record.check_well.drawn.set(drawn.check_well.bounds);
    record.check.drawn.set(drawn.check.bounds);
    record.icon.drawn.set(drawn.icon.bounds);
    record.text.drawn.set(drawn.text.bounds);
    record.row_focus.drawn.set(drawn.row_focus.bounds);
    record.row.drawn_states.set(states);
    record.row_face.drawn_states.set(states);
    record.expander.drawn_states.set(states);
    record.check_well.drawn_states.set(states);
    record.check.drawn_states.set(states);
    record.icon.drawn_states.set(states);
    record.text.drawn_states.set(states);
    record.row_focus.drawn_states.set(states);
    return record;
}

TreeListView::CellParts TreeListView::declared_cell_parts(const Layout& placed, std::size_t row,
                                                          std::size_t column) const {
    CellParts record = cell_parts(placed, row, column, placed.viewport);
    // Drawn clipped to the row's own bounds, in the cell's states.
    const CellParts drawn = cell_parts(placed, row, column, row_bounds(placed, row));
    const AnatomyStateSet states = cell_states(row);
    record.cell.drawn.set(drawn.cell.bounds);
    record.cell_text.drawn.set(drawn.cell_text.bounds);
    record.cell.drawn_states.set(states);
    record.cell_text.drawn_states.set(states);
    return record;
}

TreeListView::ColumnParts TreeListView::declared_column_parts(const Layout& placed, std::size_t column) const {
    ColumnParts record = column_parts(placed, column, placed.header);
    // Drawn clipped to the column's own cell, in the column's states.
    const ColumnParts drawn = column_parts(placed, column, column_cell(placed, column));
    const AnatomyStateSet states = column_states(column);
    record.column_header.drawn.set(drawn.column_header.bounds);
    record.column_label.drawn.set(drawn.column_label.bounds);
    record.sort_glyph.drawn.set(drawn.sort_glyph.bounds);
    record.column_divider.drawn.set(drawn.column_divider.bounds);
    record.column_header.drawn_states.set(states);
    record.column_label.drawn_states.set(states);
    record.sort_glyph.drawn_states.set(states);
    record.column_divider.drawn_states.set(states);
    return record;
}

void TreeListView::on_paint(Painter& painter, Rect) {
    const Layout placed = layout();
    PartPaint well;
    well.family = ControlVisualRole::editor;
    well.role = PartRole::well;
    well.bounds = placed.well;
    well.key.set(PartKey{"well", {}, {}});
    paint_shown(painter, placed, well);
    if (!placed.header.empty()) {
        PartPaint header;
        header.family = ControlVisualRole::panel;
        header.role = PartRole::face;
        header.bounds = placed.header;
        header.key.set(PartKey{"header", {}, {}});
        paint_shown(painter, placed, header);
        painter.save();
        painter.clip_rect(details_detail::shown_rect(placed.header, placed.well, placed.mirrored));
        for (std::size_t column = 0; column < columns_.size(); ++column) {
            if (column_visible(placed, column)) {
                paint_column(painter, placed, column);
            }
        }
        painter.restore();
    }
    if (!placed.viewport.empty()) {
        painter.save();
        painter.clip_rect(details_detail::shown_rect(placed.viewport, placed.well, placed.mirrored));
        const std::size_t end = end_realized(placed);
        for (std::size_t row = placed.top_row; row < end; ++row) {
            // The row is its piece.
            const Rect shown_row = details_detail::shown_rect(row_bounds(placed, row), placed.well, placed.mirrored);
            PartItemScope scope(painter, *this, PartItemIdentity{row, 0U}, shown_row);
            if (scope.keep()) {
                continue;
            }
            paint_row(painter, placed, row);
        }
        painter.restore();
    }
    if (!placed.corner.empty()) {
        PartPaint corner;
        corner.family = ControlVisualRole::panel;
        corner.role = PartRole::face;
        corner.bounds = placed.corner;
        corner.key.set(PartKey{"scroll_corner", {}, {}});
        paint_shown(painter, placed, corner);
    }
    // With no row to carry the focus cue, the view itself shows it.
    if (placed.shown_rows == 0U) {
        PartPaint focus;
        focus.family = ControlVisualRole::editor;
        focus.role = PartRole::focus;
        focus.bounds = placed.well;
        focus.states = parts().focus.drawn_state_set();
        focus.key.set(PartKey{"focus", {}, {}});
        paint_shown(painter, placed, focus);
    }
}

void TreeListView::append_hit_areas(std::vector<HitArea>& areas) const {
    const Layout& placed = layout();
    if (placed.header.empty()) {
        return;
    }
    const double reach = divider_reach * placed.scale;
    const bool slop = surface_root() == nullptr || (*surface_root()).hit_slop();
    const ScaleFrame frame = committed_window_frame();
    for (std::size_t column = 0; column < columns_.size(); ++column) {
        if (!column_visible(placed, column)) {
            continue;
        }
        const Rect cell = column_cell(placed, column);
        const Rect drawn = details_detail::column_header_geometry(cell, placed.header, false, placed.scale).divider;
        const Rect hit = details_detail::divider_hit_area(cell, placed.header, placed.scale, reach, slop);
        HitArea area{};
        area.runtime_id = runtime_id().value;
        area.part = "column_divider";
        area.drawn = frame_to_outer(frame, details_detail::shown_rect(drawn, placed.well, placed.mirrored));
        area.hit = frame_to_outer(frame, details_detail::shown_rect(hit, placed.well, placed.mirrored));
        areas.push_back(area);
    }
}

// -- input ---------------------------------------------------------------------------

TreeListView::Hit TreeListView::hit_test(const Layout& placed, Point local) const {
    Hit hit;
    if (!placed.header.empty() && placed.header.contains(local)) {
        const double reach = divider_reach * placed.scale;
        const bool slop = surface_root() == nullptr || (*surface_root()).hit_slop();
        for (std::size_t column = 0; column < columns_.size(); ++column) {
            if (!column_visible(placed, column)) {
                continue;
            }
            const Rect cell = column_cell(placed, column);
            if (details_detail::divider_hit_area(cell, placed.header, placed.scale, reach, slop).contains(local)) {
                hit.zone = HitZone::divider;
                hit.index = column;
                return hit;
            }
        }
        for (std::size_t column = 0; column < columns_.size(); ++column) {
            if (column_cell(placed, column).contains(local)) {
                hit.zone = HitZone::header;
                hit.index = column;
                return hit;
            }
        }
        return hit;
    }
    if (placed.viewport.empty() || !placed.viewport.contains(local)) {
        return hit;
    }
    // Measured from the rows' own origin, row_scroll above the viewport.
    const double down = local.y - placed.viewport.y + placed.row_scroll;
    std::size_t row = placed.top_row + gui_forms::detail::saturating_cast<std::size_t>(down / placed.row_height);
    if (row_source_) {
        const RowHeightIndex& heights = *row_heights_;
        const double target = heights.offset_of(placed.top_row) + down / placed.scale;
        if (placed.shown_rows == 0U || target >= heights.total_height()) {
            return hit;
        }
        row = heights.row_at(target);
    }
    if (row >= placed.shown_rows) {
        return hit;
    }
    // The whole width of the viewport selects the row.
    hit.index = row;
    hit.zone = HitZone::row;
    const RowParts parts = row_parts(placed, row, placed.viewport);
    if (parts.expander.present && parts.expander.bounds.contains(local)) {
        hit.zone = HitZone::expander;
    }
    if (parts.check_well.present && parts.check_well.bounds.contains(local)) {
        hit.zone = HitZone::check_box;
    }
    return hit;
}

stxlib::Optional<gui_forms::String> TreeListView::node_id_at(Point window_point) const {
    const ScaleFrame local_frame = window_frame();
    const Layout placed = layout();
    const Point drawn = frame_to_inner(local_frame, window_point);
    const Point local = details_detail::reading_point(drawn, placed.well, placed.mirrored);
    const Hit hit = hit_test(placed, local);
    if (hit.zone != HitZone::row && hit.zone != HitZone::expander) {
        return stxlib::Optional<gui_forms::String>::none();
    }
    TreeListNode scratch;
    std::string identity = row_node(hit.index, scratch).stable_id;
    return stxlib::Optional<gui_forms::String>::of(identity);
}

void TreeListView::finish_column_resize() {
    if (resizing_column_.absent()) {
        return;
    }
    const std::size_t column = *resizing_column_.value();
    resizing_column_.reset();
    if (has_pointer_capture()) {
        set_pointer_capture(false);
    }
    invalidate(Dirty::paint | Dirty::semantics);
    if (column >= columns_.size() || columns_[column].width == resize_start_width_) {
        return;
    }
    const TreeListColumnWidthChange change{column, columns_[column].width};
    gui_forms::detail::call_out_last(column_width_changed_, change);
}

void TreeListView::end_header_press() {
    pressed_column_.reset();
    dragging_column_ = false;
    if (has_pointer_capture()) {
        set_pointer_capture(false);
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

std::size_t TreeListView::drop_position(const Layout& placed, std::size_t column, double local_x) const noexcept {
    std::size_t position = 0U;
    for (std::size_t other = 0; other < columns_.size(); ++other) {
        if (other == column) {
            continue;
        }
        const Rect cell = column_cell(placed, other);
        if (cell.x + cell.width * 0.5 < local_x) {
            ++position;
        }
    }
    const std::size_t result = std::max<std::size_t>(1U, position);
    return result;
}

void TreeListView::handle_pointer(PointerEvent& event) {
    if (!eligible_for_input()) {
        return;
    }
    const ScaleFrame local_frame = window_frame();
    const Point drawn = frame_to_inner(local_frame, event.position);
    // In reading order from here on (right to left, the drawn view mirrors);
    // the two values are copied, since the kept layout is remade later.
    const Rect frame = layout().well;
    const bool mirrored = layout().mirrored;
    const Point local = details_detail::reading_point(drawn, frame, mirrored);
    const Control::Ptr lifetime = shared_from_this();
    if (resizing_column_.present()) {
        // The window may end capture before it delivers the release, and a
        // host or another control may take it away: either ends the drag.
        if (event.action == PointerAction::up || !has_pointer_capture()) {
            finish_column_resize();
            event.handled = event.action == PointerAction::up;
            if (event.handled) {
                return;
            }
        } else {
            if (event.action == PointerAction::move && *resizing_column_.value() < columns_.size()) {
                const double delta = (local.x - resize_start_x_) / effective_text_scale();
                const double width =
                    std::clamp(resize_start_width_ + delta, minimum_column_width, maximum_column_width);
                if (columns_[*resizing_column_.value()].width != width) {
                    columns_[*resizing_column_.value()].width = width;
                    advance_layout_revision();
                    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
                }
            }
            event.handled = true;
            return;
        }
    }
    const Layout placed = layout();
    if (pressed_column_.present()) {
        if (!has_pointer_capture() && event.action != PointerAction::up) {
            end_header_press();
        } else if (event.action == PointerAction::move) {
            // A press on any header but the tree column's becomes a move
            // once the pointer travels the drag threshold.
            const bool movable = *pressed_column_.value() != 0U;
            const bool far = std::abs(local.x - press_x_) >= drag_threshold * placed.scale;
            if (movable && far && !dragging_column_) {
                dragging_column_ = true;
                invalidate(Dirty::paint | Dirty::semantics);
            }
            event.handled = true;
            return;
        } else if (event.action == PointerAction::up && event.button == PointerButton::primary) {
            const std::size_t column = *pressed_column_.value();
            const bool dragged = dragging_column_;
            end_header_press();
            event.handled = true;
            if (dragged) {
                const std::size_t position = drop_position(placed, column, local.x);
                if (column < columns_.size() && position != column_position_[column]) {
                    apply_column_move(column, position);
                }
                return;
            }
            // A click is a press and release on the same header.
            const Hit released = hit_test(placed, local);
            if (released.zone == HitZone::header && released.index == column) {
                toggle_sort(column);
            }
            return;
        }
    }
    if (event.action == PointerAction::leave) {
        if (hot_row_.present() || hot_column_.present()) {
            hot_row_.reset();
            hot_column_.reset();
            invalidate(Dirty::paint);
        }
        return;
    }
    const Hit hit = hit_test(placed, local);
    if (event.action == PointerAction::move || event.action == PointerAction::enter) {
        const bool on_row =
            hit.zone == HitZone::row || hit.zone == HitZone::expander || hit.zone == HitZone::check_box;
        const stxlib::Optional<std::size_t> next_row = on_row ? stxlib::Optional<std::size_t>::of(hit.index) : stxlib::Optional<std::size_t>::none();
        const stxlib::Optional<std::size_t> next_column =
            hit.zone == HitZone::header ? stxlib::Optional<std::size_t>::of(hit.index) : stxlib::Optional<std::size_t>::none();
        cursor = stxlib::Optional<CursorKind>::of(hit.zone == HitZone::divider ? CursorKind::resize_horizontal : CursorKind::arrow);
        if (next_row != hot_row_ || next_column != hot_column_) {
            hot_row_ = next_row;
            hot_column_ = next_column;
            invalidate(Dirty::paint);
        }
        return;
    }
    if (event.action == PointerAction::wheel) {
        if (event.wheel_delta.y == 0.0 && event.wheel_delta.x == 0.0) {
            return;
        }
        // A precise device's travel (a trackpad, a touch pan and its fling)
        // moves both axes at once by its pixels: the columns, and the rows
        // to a top row and an offset into it (row_scroll.hpp).
        const bool precise =
            event.wheel_unit == WheelDeltaUnit::pixels && !has_modifier(event.modifiers, Modifier::shift);
        if (precise) {
            if (event.wheel_delta.x != 0.0) {
                set_horizontal_offset(std::max(0.0, horizontal_offset_ - event.wheel_delta.x));
            }
            if (event.wheel_delta.y != 0.0 && is_alive()) {
                const Layout scrolled = layout();
                const gui_forms::detail::RowScroll from{scrolled.top_row, scrolled.row_scroll};
                const gui_forms::detail::RowScroll to = gui_forms::detail::precise_row_scroll(
                    from, event.wheel_delta.y, RowExtent{this, &scrolled}, 0U, maximum_top_row(scrolled));
                if (to.top != from.top || to.offset != from.offset) {
                    // The top row first (which leaves it on a boundary),
                    // then the offset into it.
                    set_top_row(to.top);
                    if (!is_alive()) {
                        return;
                    }
                    row_offset_ = to.offset;
                    row_offset_top_ = to.top;
                    advance_layout_revision();
                    // The rows moved by part of a row: every shown row moved.
                    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
                }
            }
            event.handled = true;
            return;
        }
        const bool sideways = event.wheel_delta.x != 0.0 || has_modifier(event.modifiers, Modifier::shift);
        if (sideways) {
            const double delta = event.wheel_delta.x != 0.0 ? event.wheel_delta.x : event.wheel_delta.y;
            set_horizontal_offset(std::max(0.0, horizontal_offset_ - delta * horizontal_key_step * 2.0));
        } else {
            // A notch lands on a row boundary, even where the rows end.
            if (row_offset_ != 0.0) {
                row_offset_ = 0.0;
                advance_layout_revision();
                invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
            }
            scroll_rows(event.wheel_delta.y > 0.0 ? -wheel_rows : wheel_rows);
        }
        event.handled = true;
        return;
    }
    if (event.action != PointerAction::down) {
        return;
    }
    if (event.button != PointerButton::primary && event.button != PointerButton::secondary) {
        return;
    }
    if (window() != nullptr) {
        static_cast<void>((*window()).request_focus(lifetime));
    }
    if (!is_alive()) {
        return;
    }
    event.handled = true;
    // The focus request runs handlers (validation, lost and got focus)
    // that may replace the nodes or columns or collapse rows: the press is
    // hit again against the view as they left it (A-gf-controls-10-F1).
    const Layout settled = layout();
    const Hit target = hit_test(settled, local);
    if (event.button == PointerButton::secondary) {
        // A secondary press selects the row under it (context menus are the
        // application's).
        const bool on_row =
            target.zone == HitZone::row || target.zone == HitZone::expander || target.zone == HitZone::check_box;
        if (on_row) {
            choose_row(target.index);
        }
        return;
    }
    // A press on no zone only takes focus.
    if (target.zone == HitZone::divider) {
        resizing_column_.set(target.index);
        resize_start_x_ = local.x;
        resize_start_width_ = columns_[target.index].width;
        if (window() != nullptr) {
            (*window()).capture_pointer(lifetime, event.pointer_id);
        }
        invalidate(Dirty::paint | Dirty::semantics);
    } else if (target.zone == HitZone::header) {
        pressed_column_.set(target.index);
        dragging_column_ = false;
        press_x_ = local.x;
        if (window() != nullptr) {
            (*window()).capture_pointer(lifetime, event.pointer_id);
        }
        invalidate(Dirty::paint | Dirty::semantics);
    } else if (target.zone == HitZone::expander) {
        // The expander toggles without selecting, as TreeView's does.
        TreeListNode scratch;
        const bool expanded = row_node(target.index, scratch).expanded;
        toggle_row(target.index, !expanded);
    } else if (target.zone == HitZone::check_box) {
        // The check box toggles without selecting, as TreeView's does.
        toggle_row_check(target.index);
    } else if (target.zone == HitZone::row) {
        if (event.click_count >= 2U) {
            choose_row(target.index);
            if (is_alive()) {
                activate_row(target.index);
            }
        } else {
            choose_row(target.index);
        }
    }
}

// The mouse raisers hand the target phase to handle_pointer, whose
// handling predates the raisers and reads the routed form.
void TreeListView::on_mouse_down(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_down(arguments);
}

void TreeListView::on_mouse_up(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_up(arguments);
}

void TreeListView::on_mouse_move(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_move(arguments);
}

void TreeListView::on_mouse_wheel(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_wheel(arguments);
}

void TreeListView::on_mouse_leave() {
    PointerEvent leave{};
    leave.action = PointerAction::leave;
    handle_pointer(leave);
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_leave();
}

stxlib::Optional<std::size_t> TreeListView::enabled_row_from(std::size_t row, std::ptrdiff_t step) const {
    std::ptrdiff_t position = static_cast<std::ptrdiff_t>(row);
    const std::ptrdiff_t count = static_cast<std::ptrdiff_t>(shown_count());
    TreeListNode scratch;
    while (position >= 0 && position < count) {
        if (row_node(static_cast<std::size_t>(position), scratch).enabled) {
            return stxlib::Optional<std::size_t>::of(static_cast<std::size_t>(position));
        }
        position += step;
    }
    return stxlib::Optional<std::size_t>::none();
}

stxlib::Optional<std::size_t> TreeListView::navigation_target(std::uint32_t key, std::size_t from,
                                                           const Layout& placed) const {
    const std::size_t last = placed.shown_rows - 1U;
    const std::size_t page = placed.page_rows;
    if (key == PhysicalKey::home) {
        return enabled_row_from(0U, 1);
    }
    if (key == PhysicalKey::end) {
        return enabled_row_from(last, -1);
    }
    if (key == PhysicalKey::up) {
        if (from == 0U) {
            return stxlib::Optional<std::size_t>::none();
        }
        return enabled_row_from(from - 1U, -1);
    }
    if (key == PhysicalKey::down) {
        if (from >= last) {
            return stxlib::Optional<std::size_t>::none();
        }
        return enabled_row_from(from + 1U, 1);
    }
    if (key == PhysicalKey::page_up) {
        const std::size_t target = from >= page ? from - page : 0U;
        const stxlib::Optional<std::size_t> found = enabled_row_from(target, -1);
        if (found.present()) {
            return found;
        }
        return enabled_row_from(target, 1);
    }
    if (key == PhysicalKey::page_down) {
        const std::size_t target = std::min(from + page, last);
        const stxlib::Optional<std::size_t> found = enabled_row_from(target, 1);
        if (found.present()) {
            return found;
        }
        return enabled_row_from(target, -1);
    }
    return stxlib::Optional<std::size_t>::none();
}

// Right: expand a collapsed node, or move to the first child of an
// expanded one.
void TreeListView::step_into(std::size_t row) {
    TreeListNode scratch;
    const TreeListNode& node = row_node(row, scratch);
    if (row_can_expand(row, node) && !node.expanded) {
        toggle_row(row, true);
        return;
    }
    const std::size_t depth = node.depth;
    TreeListNode next_scratch;
    const bool child_follows = row + 1U < shown_count() && row_node(row + 1U, next_scratch).depth == depth + 1U;
    if (child_follows) {
        choose_row(row + 1U);
    }
}

// Left: collapse an expanded node, or move to the parent.
void TreeListView::step_out(std::size_t row) {
    TreeListNode scratch;
    const TreeListNode& node = row_node(row, scratch);
    if (row_can_expand(row, node) && node.expanded) {
        toggle_row(row, false);
        return;
    }
    const stxlib::Optional<std::size_t> parent = parent_row(row);
    if (parent.present()) {
        choose_row(*parent.value());
    }
}

void TreeListView::handle_key(KeyEvent& event) {
    if (!focused_ || !effectively_enabled() || event.action != KeyAction::down) {
        return;
    }
    const Control::Ptr lifetime = shared_from_this();
    if (event.physical_key == PhysicalKey::escape && resizing_column_.present()) {
        columns_[*resizing_column_.value()].width = resize_start_width_;
        advance_layout_revision();
        finish_column_resize();
        invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
        event.handled = true;
        return;
    }
    if (event.physical_key == PhysicalKey::escape && pressed_column_.present()) {
        end_header_press();
        event.handled = true;
        return;
    }
    const Layout placed = layout();
    if (placed.shown_rows == 0U) {
        return;
    }
    const bool control = has_modifier(event.modifiers, Modifier::control) ||
                         has_modifier(event.modifiers, Modifier::meta);
    const stxlib::Optional<std::size_t> current = current_row();
    const bool has_current = current.present();
    const std::size_t from = has_current ? *current.value() : placed.top_row;
    // Right to left the view reads from the right: Left and Right exchange,
    // so Left steps into a node and Right out of it.
    std::uint32_t key = event.physical_key;
    if (placed.mirrored && key == PhysicalKey::left) {
        key = PhysicalKey::right;
    } else if (placed.mirrored && key == PhysicalKey::right) {
        key = PhysicalKey::left;
    }
    if (key == PhysicalKey::enter) {
        if (has_current) {
            activate_row(from);
        }
        event.handled = true;
        return;
    }
    if (key == PhysicalKey::space) {
        // Space toggles the current node's check box when the rows show
        // them, as ListView's does; otherwise it selects.
        if (check_boxes.read() && has_current) {
            toggle_row_check(from);
        } else {
            choose_row(from);
        }
        event.handled = true;
        return;
    }
    if (key == PhysicalKey::left || key == PhysicalKey::right) {
        if (control) {
            // Control with Left or Right scrolls the columns sideways.
            const double step = key == PhysicalKey::left ? -horizontal_key_step : horizontal_key_step;
            set_horizontal_offset(std::max(0.0, placed.horizontal_offset + step));
        } else if (!has_current) {
            choose_row(from);
        } else if (key == PhysicalKey::right) {
            step_into(from);
        } else {
            step_out(from);
        }
        event.handled = true;
        return;
    }
    if (key == PhysicalKey::keypad_plus || key == PhysicalKey::keypad_minus) {
        toggle_row(from, key == PhysicalKey::keypad_plus);
        event.handled = true;
        return;
    }
    const bool navigation = key == PhysicalKey::up || key == PhysicalKey::down || key == PhysicalKey::home ||
                            key == PhysicalKey::end || key == PhysicalKey::page_up ||
                            key == PhysicalKey::page_down;
    if (!navigation) {
        return;
    }
    const stxlib::Optional<std::size_t> target = navigation_target(key, from, placed);
    if (target.present()) {
        choose_row(*target.value());
    }
    event.handled = true;
}

// The key raisers raise the event first; an unhandled key reaches
// handle_key, whose handling predates the raisers and reads the routed
// form.
void TreeListView::on_key_down(KeyEventArgs& arguments) {
    Control::on_key_down(arguments);
    if (arguments.handled) {
        return;
    }
    KeyEvent event = key_event_of(arguments, KeyAction::down);
    handle_key(event);
    if (event.handled) {
        arguments.handled = true;
    }
}

// A repeated first letter steps to the next match; a longer prefix starts
// its search at the current row. Only rows (shown nodes) are searched.
void TreeListView::type_select(std::string_view text) {
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if (now - last_type_time_ > collection_detail::type_timeout) {
        type_prefix_.clear();
    }
    last_type_time_ = now;
    type_prefix_ += collection_detail::fold_ascii(text);
    const std::size_t count = shown_count();
    if (count == 0U || columns_.empty()) {
        return;
    }
    const bool single = type_prefix_.size() == 1U;
    const stxlib::Optional<std::size_t> current = current_row();
    const std::size_t focus = current.present() ? *current.value() : count - 1U;
    const std::size_t start = single ? (focus + 1U) % count : focus % count;
    if (row_source_) {
        // Reading every row to search would defeat the source; it searches.
        const stxlib::Optional<std::size_t> found = (*row_source_).find_prefix(type_prefix_, start);
        if (found.present() && *found.value() < count) {
            choose_row(*found.value());
        }
        return;
    }
    for (std::size_t offset = 0; offset < count; ++offset) {
        const std::size_t row = (start + offset) % count;
        const TreeListNode& node = nodes_[visible_[row]];
        if (node.enabled && collection_detail::starts_with_folded(node.text, type_prefix_)) {
            choose_row(row);
            return;
        }
    }
}

void TreeListView::on_text_input(TextInputEvent& event) {
    if (!focused_ || !effectively_enabled() || event.composing || event.text_utf8.empty() ||
        !validate_utf8(event.text_utf8).valid()) {
        return;
    }
    // Space belongs to handle_key; it never starts a search.
    if (event.text_utf8 == " " && type_prefix_.empty()) {
        return;
    }
    // The asterisk expands everything under the current node, as in Windows
    // Forms' TreeView (the platform reports it as text: there is no keypad
    // asterisk in PhysicalKey).
    if (event.text_utf8 == "*" && type_prefix_.empty()) {
        const stxlib::Optional<std::size_t> current = current_row();
        if (current.present() && row_source_) {
            toggle_row(*current.value(), true);
        } else if (current_node_.present()) {
            expand_subtree(nodes_[*current_node_.value()].stable_id);
        }
        event.handled = true;
        return;
    }
    type_select(event.text_utf8);
    event.handled = true;
}

void TreeListView::on_focus_changed(bool focused) {
    focused_ = focused;
    if (!focused) {
        if (resizing_column_.present()) {
            finish_column_resize();
        }
        if (pressed_column_.present()) {
            end_header_press();
        }
    }
    if (focused_ && current_row().absent() && shown_count() > 0U) {
        const stxlib::Optional<std::size_t> selected = selected_row();
        place_current(selected.present() ? *selected.value() : top_row());
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

// -- semantics -----------------------------------------------------------------------

SemanticDescriptor TreeListView::semantic_descriptor() const {
    SemanticDescriptor descriptor{};
    // A tree grid (12.13): its rows are tree items, each holding a cell per
    // column. The size counts every shown row and every column, realized or
    // not.
    const Layout placed = layout();
    descriptor.role = SemanticRole::tree_grid;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.row_count.set(placed.shown_rows);
    descriptor.column_count.set(column_order_.size());
    const stxlib::Optional<std::size_t> selected = selected_row();
    if (selected.present()) {
        TreeListNode scratch;
        descriptor.value = row_node(*selected.value(), scratch).text;
    }
    descriptor.actions = {SemanticAction::focus};
    descriptor.exposed = true;
    return descriptor;
}

std::vector<SemanticNode> TreeListView::semantic_virtual_children() const {
    std::vector<SemanticNode> children{};
    const Layout placed = layout();
    const ScaleFrame local_frame = window_frame();
    const std::string view_id(stable_id().value());
    const bool enabled = effectively_enabled();
    const SemanticState enabled_state = enabled ? SemanticState::enabled : SemanticState::none;
    // Column headers first, in display order; a header's press sorts.
    for (const std::size_t column : column_order_) {
        if (!column_visible(placed, column)) {
            continue;
        }
        const Rect bounds = details_detail::shown_rect(Rect::intersection(column_cell(placed, column), placed.header),
                                                       placed.well, placed.mirrored);
        SemanticNode node{};
        node.stable_id = column_identity(view_id, columns_[column].stable_id);
        node.runtime_id = virtual_semantic_runtime_id(node.stable_id);
        node.role = SemanticRole::column_header;
        node.column_index.set(column_position_[column] + 1U);
        node.name = columns_[column].text;
        if (sort_column_ == stxlib::Optional<std::size_t>::of(column) && sort_order_ == TreeListSortOrder::ascending) {
            node.value = "ascending";
        }
        if (sort_column_ == stxlib::Optional<std::size_t>::of(column) && sort_order_ == TreeListSortOrder::descending) {
            node.value = "descending";
        }
        node.bounds = frame_to_outer(local_frame, bounds);
        node.states = SemanticState::visible | enabled_state;
        node.actions = {SemanticAction::press};
        children.push_back(std::move(node));
    }
    const std::size_t end = end_realized(placed);
    const stxlib::Optional<std::size_t> selected = selected_row();
    const stxlib::Optional<std::size_t> current = current_row();
    TreeListNode scratch;
    for (std::size_t row = placed.top_row; row < end; ++row) {
        const TreeListNode& item = row_node(row, scratch);
        const bool expandable = row_can_expand(row, item);
        const Rect bounds = details_detail::shown_rect(Rect::intersection(row_bounds(placed, row), placed.viewport),
                                                       placed.well, placed.mirrored);
        SemanticNode node{};
        node.stable_id = item.stable_id;
        node.runtime_id = virtual_semantic_runtime_id(node.stable_id);
        node.role = SemanticRole::tree_item;
        node.name = item.text;
        node.level.set(item.depth + 1U);
        node.row_index.set(row + 1U);
        append_row_cells(placed, row, node);
        // A virtual view does not know a node's siblings: its position in
        // the set is left unknown (0).
        if (!row_source_) {
            const std::size_t index = visible_[row];
            const std::size_t slot = parent_[index] == no_index ? 0U : parent_[index] + 1U;
            node.position_in_set.set(sibling_position_[index] + 1U);
            node.set_size.set(child_begin_[slot + 1U] - child_begin_[slot]);
        }
        node.bounds = frame_to_outer(local_frame, bounds);
        node.states = SemanticState::visible | SemanticState::focusable;
        if (enabled && item.enabled) {
            node.states |= SemanticState::enabled;
        }
        if (selected == stxlib::Optional<std::size_t>::of(row)) {
            node.states |= SemanticState::selected;
        }
        if (focused_ && current == stxlib::Optional<std::size_t>::of(row)) {
            node.states |= SemanticState::focused;
        }
        if (expandable && item.expanded) {
            node.states |= SemanticState::expanded;
        }
        if (check_boxes.read()) {
            node.states |= SemanticState::checkable;
            if (item.check_state == CheckState::checked) {
                node.states |= SemanticState::checked;
            }
            if (item.check_state == CheckState::indeterminate) {
                node.states |= SemanticState::mixed;
            }
        }
        node.actions = {SemanticAction::focus, SemanticAction::select, SemanticAction::press};
        if (expandable) {
            node.actions.push_back(item.expanded ? SemanticAction::collapse : SemanticAction::expand);
        }
        children.push_back(std::move(node));
    }
    return children;
}

// A shown row's cells, one per column in display order, for the columns
// whose extent meets the viewport (the realized columns). A cell has no
// actions of its own; its row takes them.
void TreeListView::append_row_cells(const Layout& placed, std::size_t row, SemanticNode& row_semantics) const {
    TreeListNode scratch;
    const TreeListNode& item = row_node(row, scratch);
    const ScaleFrame local_frame = window_frame();
    const Rect line = row_bounds(placed, row);
    const bool enabled = effectively_enabled() && item.enabled;
    const SemanticState enabled_state = enabled ? SemanticState::enabled : SemanticState::none;
    for (const std::size_t column : column_order_) {
        const Rect extent = column_cell(placed, column);
        const Rect cell_rect{extent.x, line.y, extent.width, line.height};
        const Rect bounds = details_detail::shown_rect(Rect::intersection(cell_rect, placed.viewport), placed.well,
                                                       placed.mirrored);
        if (bounds.empty()) {
            continue;
        }
        SemanticNode cell{};
        cell.stable_id = item.stable_id + ".cell." + columns_[column].stable_id;
        cell.runtime_id = virtual_semantic_runtime_id(cell.stable_id);
        cell.role = SemanticRole::cell;
        cell.name = columns_[column].text;
        cell.value = std::string(column_text(item, column));
        cell.row_index.set(row + 1U);
        cell.column_index.set(column_position_[column] + 1U);
        cell.bounds = frame_to_outer(local_frame, bounds);
        cell.states = SemanticState::visible | enabled_state;
        row_semantics.children.push_back(std::move(cell));
    }
}

bool TreeListView::on_semantic_child_action(std::string_view id, SemanticAction action, std::string_view) {
    if (!effectively_enabled()) {
        return false;
    }
    const std::string view_id(stable_id().value());
    for (std::size_t column = 0; column < columns_.size(); ++column) {
        if (id != column_identity(view_id, columns_[column].stable_id)) {
            continue;
        }
        if (action != SemanticAction::press) {
            return false;
        }
        toggle_sort(column);
        return true;
    }
    const stxlib::Optional<std::size_t> row = row_of(id);
    if (row.absent()) {
        return false;
    }
    const Control::Ptr lifetime = shared_from_this();
    if (action == SemanticAction::expand || action == SemanticAction::collapse) {
        TreeListNode scratch;
        if (!row_can_expand(*row.value(), row_node(*row.value(), scratch))) {
            return false;
        }
        toggle_row(*row.value(), action == SemanticAction::expand);
        return true;
    }
    if (action != SemanticAction::focus && action != SemanticAction::select && action != SemanticAction::press) {
        return false;
    }
    if (window() != nullptr) {
        static_cast<void>((*window()).request_focus(lifetime));
    }
    if (!is_alive()) {
        return true;
    }
    // The focus handlers may have changed the rows: the row is looked up
    // again by its identity (A-gf-controls-10-F1).
    const stxlib::Optional<std::size_t> current = row_of(id);
    if (current.absent()) {
        return true;
    }
    if (action == SemanticAction::focus) {
        place_current(*current.value());
        ensure_row_visible(*current.value());
        invalidate(Dirty::paint | Dirty::semantics);
    } else if (action == SemanticAction::select) {
        choose_row(*current.value());
    } else if (check_boxes.read()) {
        // Press toggles a row's check box, as on ListView's check-list items.
        place_current(*current.value());
        toggle_row_check(*current.value());
    } else {
        activate_row(*current.value());
    }
    return true;
}

// -- anatomy -------------------------------------------------------------------------

namespace {

constexpr stx::Array<PartField<TreeListView::Parts>, 7> tree_list_view_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &TreeListView::Parts::region},
    {.declaration = {.name = "well", .role = PartRole::well, .composed_from = {}, .states = {}},
     .member = &TreeListView::Parts::well},
    {.declaration = {.name = "header", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &TreeListView::Parts::header},
    // The child scroll bars, each a whole scroll bar system. A ranged path
    // is the nearest role to a composed scroll bar.
    {.declaration = {.name = "vertical_scroll_bar", .role = PartRole::track, .composed_from = "v_scroll_bar", .states = {}},
     .member = &TreeListView::Parts::vertical_scroll_bar},
    {.declaration = {.name = "horizontal_scroll_bar", .role = PartRole::track,
                     .composed_from = "h_scroll_bar", .states = {}},
     .member = &TreeListView::Parts::horizontal_scroll_bar},
    {.declaration = {.name = "scroll_corner", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &TreeListView::Parts::scroll_corner},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &TreeListView::Parts::focus},
}};

constexpr stx::Array<PartField<TreeListView::RowParts>, 8> tree_list_view_row_part_fields{{
    {.declaration = {.name = "row", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &TreeListView::RowParts::row},
    {.declaration = {.name = "row_face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &TreeListView::RowParts::row_face},
    {.declaration = {.name = "expander", .role = PartRole::disclosure, .composed_from = {}, .states = {}},
     .member = &TreeListView::RowParts::expander},
    {.declaration = {.name = "check_well", .role = PartRole::well, .composed_from = {}, .states = {}},
     .member = &TreeListView::RowParts::check_well},
    {.declaration = {.name = "check", .role = PartRole::indicator, .composed_from = {}, .states = {}},
     .member = &TreeListView::RowParts::check},
    {.declaration = {.name = "icon", .role = PartRole::icon, .composed_from = {}, .states = {}},
     .member = &TreeListView::RowParts::icon},
    {.declaration = {.name = "text", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &TreeListView::RowParts::text},
    {.declaration = {.name = "row_focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &TreeListView::RowParts::row_focus},
}};

constexpr stx::Array<StateField<TreeListView::RowStates>, 9> tree_list_view_row_state_fields{{
    {.state = AnatomyState::selected, .member = &TreeListView::RowStates::selected},
    {.state = AnatomyState::hot, .member = &TreeListView::RowStates::hot},
    {.state = AnatomyState::current, .member = &TreeListView::RowStates::current},
    {.state = AnatomyState::open, .member = &TreeListView::RowStates::open},
    {.state = AnatomyState::closed, .member = &TreeListView::RowStates::closed},
    {.state = AnatomyState::disabled, .member = &TreeListView::RowStates::disabled},
    {.state = AnatomyState::focus_visible, .member = &TreeListView::RowStates::focus_visible},
    {.state = AnatomyState::checked, .member = &TreeListView::RowStates::checked},
    {.state = AnatomyState::indeterminate, .member = &TreeListView::RowStates::indeterminate},
}};

constexpr stx::Array<PartField<TreeListView::CellParts>, 2> tree_list_view_cell_part_fields{{
    {.declaration = {.name = "cell", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &TreeListView::CellParts::cell},
    {.declaration = {.name = "cell_text", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &TreeListView::CellParts::cell_text},
}};

constexpr stx::Array<StateField<TreeListView::CellStates>, 2> tree_list_view_cell_state_fields{{
    {.state = AnatomyState::selected, .member = &TreeListView::CellStates::selected},
    {.state = AnatomyState::disabled, .member = &TreeListView::CellStates::disabled},
}};

constexpr stx::Array<PartField<TreeListView::ColumnParts>, 5> tree_list_view_column_part_fields{{
    {.declaration = {.name = "column_header", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &TreeListView::ColumnParts::column_header},
    {.declaration = {.name = "column_label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &TreeListView::ColumnParts::column_label},
    {.declaration = {.name = "sort_glyph", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &TreeListView::ColumnParts::sort_glyph},
    {.declaration = {.name = "column_divider", .role = PartRole::divider, .composed_from = {}, .states = {}},
     .member = &TreeListView::ColumnParts::column_divider},
    {.declaration = {.name = "column_grip", .role = PartRole::grip, .composed_from = {}, .states = {}},
     .member = &TreeListView::ColumnParts::column_grip},
}};

constexpr stx::Array<StateField<TreeListView::ColumnStates>, 3> tree_list_view_column_state_fields{{
    {.state = AnatomyState::hot, .member = &TreeListView::ColumnStates::hot},
    {.state = AnatomyState::pressed, .member = &TreeListView::ColumnStates::pressed},
    {.state = AnatomyState::captured, .member = &TreeListView::ColumnStates::captured},
}};

constexpr stx::Array<CustomStateDeclaration, 2> tree_list_view_column_custom_states{{
    {.name = "sorted_ascending"},
    {.name = "sorted_descending"},
}};

constexpr stx::Array<PartDeclaration, 7> tree_list_view_parts = part_declarations(tree_list_view_part_fields);
constexpr stx::Array<PartDeclaration, 8> tree_list_view_row_parts =
    part_declarations(tree_list_view_row_part_fields);
constexpr stx::Array<AnatomyState, 9> tree_list_view_row_states =
    state_declarations(tree_list_view_row_state_fields);
constexpr stx::Array<PartDeclaration, 2> tree_list_view_cell_parts =
    part_declarations(tree_list_view_cell_part_fields);
constexpr stx::Array<AnatomyState, 2> tree_list_view_cell_states =
    state_declarations(tree_list_view_cell_state_fields);
constexpr stx::Array<PartDeclaration, 5> tree_list_view_column_parts =
    part_declarations(tree_list_view_column_part_fields);
constexpr stx::Array<AnatomyState, 3> tree_list_view_column_states =
    state_declarations(tree_list_view_column_state_fields);
constexpr stx::Array<AnatomyState, 5> tree_list_view_states{
    AnatomyState::normal, AnatomyState::enabled, AnatomyState::disabled,
    AnatomyState::focused, AnatomyState::focus_visible,
};

constexpr ItemSystemIndex row_system{0U};
constexpr ItemSystemIndex cell_system{1U};
constexpr ItemSystemIndex column_system{2U};

constexpr stx::Array<ItemSystemDeclaration, 3> tree_list_view_item_systems{{
    {.name = "row", .parts = tree_list_view_row_parts, .states = tree_list_view_row_states, .custom_states = {}},
    {.name = "cell", .parts = tree_list_view_cell_parts, .states = tree_list_view_cell_states,
     .custom_states = {}},
    {.name = "column", .parts = tree_list_view_column_parts, .states = tree_list_view_column_states,
     .custom_states = tree_list_view_column_custom_states},
}};

constexpr ControlAnatomy tree_list_view_anatomy{
    .control_id = "tree_list_view",
    .parts = tree_list_view_parts,
    .states = tree_list_view_states,
    .custom_states = {},
    .item_systems = tree_list_view_item_systems,
};

} // namespace

const ControlAnatomy& TreeListView::anatomy() const noexcept {
    return tree_list_view_anatomy;
}

void TreeListView::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Layout placed = layout();
    Parts record;
    record.region = PartGeometry::from_bounds(placed.well);
    record.well = PartGeometry::from_bounds(placed.well);
    record.header = PartGeometry::from_bounds(placed.header);
    record.vertical_scroll_bar = PartGeometry::from_bounds(placed.vertical_bar);
    record.horizontal_scroll_bar = PartGeometry::from_bounds(placed.horizontal_bar);
    record.scroll_corner = PartGeometry::from_bounds(placed.corner);
    record.focus = PartGeometry::from_bounds(placed.well);
    // The view's own focus cue (drawn while no row shows) is focus visible
    // while focused with the cue.
    AnatomyStateSet focus_states;
    if (focused_ && surface_focus_cue_visible()) {
        focus_states.insert(AnatomyState::focus_visible);
    }
    record.focus.drawn_states.set(focus_states);
    if (placed.mirrored) {
        details_detail::mirror_record(tree_list_view_part_fields, record, placed.well);
    }
    write_parts(anatomy(), tree_list_view_part_fields, record, geometry);
}

TreeListView::Parts TreeListView::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), tree_list_view_part_fields, published.parts(), record);
    return record;
}

std::size_t TreeListView::realized_row_count(const Layout& placed) const noexcept {
    const std::size_t result = end_realized(placed) - std::min(placed.top_row, end_realized(placed));
    return result;
}

// Cells are realized row by row, across the visible columns after the tree
// column (which is always first in display order).
std::size_t TreeListView::realized_cell_count(const Layout& placed) const noexcept {
    if (columns_.size() < 2U) {
        return 0U;
    }
    std::size_t columns = visible_column_count(placed);
    if (column_visible(placed, 0U)) {
        --columns;
    }
    const std::size_t result = realized_row_count(placed) * columns;
    return result;
}

std::size_t TreeListView::realized_cell_column(const Layout& placed, std::size_t position) const noexcept {
    const std::size_t skip = column_visible(placed, 0U) ? 1U : 0U;
    const std::size_t result = visible_column(placed, position + skip);
    return result;
}

std::size_t TreeListView::realized_item_count() const {
    const Layout placed = layout();
    const std::size_t result =
        realized_row_count(placed) + realized_cell_count(placed) + visible_column_count(placed);
    return result;
}

TreeListView::RealizedSlot TreeListView::realized_slot(const Layout& placed, std::size_t item) const {
    const std::size_t rows = realized_row_count(placed);
    const std::size_t cells = realized_cell_count(placed);
    RealizedSlot slot;
    if (item < rows) {
        slot.system = row_system;
        slot.row = placed.top_row + item;
        return slot;
    }
    // cells is rows times the visible columns after the tree column, so a
    // nonzero count has rows and a whole number of cells per row; per_row is
    // zero exactly when cells is, which the test below says outright (STXC
    // F6: the analyser cannot relate the two counts).
    const std::size_t per_row = rows == 0U ? 0U : cells / rows;
    if (per_row != 0U && item < rows + cells) {
        const std::size_t position = item - rows;
        slot.system = cell_system;
        slot.row = placed.top_row + position / per_row;
        slot.column = realized_cell_column(placed, position % per_row);
        return slot;
    }
    // visible_column answers columns_.size() for a position past the
    // visible columns; that item is refused before it indexes the columns
    // (A-gf-controls-10-F11).
    slot.system = column_system;
    slot.column = visible_column(placed, item - rows - cells);
    if (slot.column >= columns_.size()) {
        throw std::out_of_range("TreeListView realized item is past the realized items");
    }
    return slot;
}

std::string TreeListView::realized_item_stable_id(std::size_t item) const {
    const Layout placed = layout();
    const RealizedSlot slot = realized_slot(placed, item);
    if (slot.system == column_system) {
        std::string identity = column_identity(stable_id().value(), columns_[slot.column].stable_id);
        return identity;
    }
    TreeListNode scratch;
    const std::string& node_id = row_node(slot.row, scratch).stable_id;
    if (slot.system == row_system) {
        return node_id;
    }
    std::string identity = cell_identity(node_id, columns_[slot.column].stable_id);
    return identity;
}

ItemSystemIndex TreeListView::publish_realized_item_system(std::size_t item) const {
    const Layout placed = layout();
    const RealizedSlot slot = realized_slot(placed, item);
    return slot.system;
}

void TreeListView::publish_realized_item_geometry(std::size_t item, std::span<PartGeometry> geometry) const {
    const Layout placed = layout();
    const RealizedSlot slot = realized_slot(placed, item);
    const ItemSystemDeclaration& system = anatomy().item_systems[slot.system.value];
    if (slot.system == row_system) {
        RowParts record = declared_row_parts(placed, slot.row);
        if (placed.mirrored) {
            details_detail::mirror_record(tree_list_view_row_part_fields, record, placed.well);
        }
        write_item_parts(system, tree_list_view_row_part_fields, record, geometry);
    } else if (slot.system == cell_system) {
        CellParts record = declared_cell_parts(placed, slot.row, slot.column);
        if (placed.mirrored) {
            details_detail::mirror_record(tree_list_view_cell_part_fields, record, placed.well);
        }
        write_item_parts(system, tree_list_view_cell_part_fields, record, geometry);
    } else {
        ColumnParts record = declared_column_parts(placed, slot.column);
        if (placed.mirrored) {
            details_detail::mirror_record(tree_list_view_column_part_fields, record, placed.well);
        }
        write_item_parts(system, tree_list_view_column_part_fields, record, geometry);
    }
}

AnatomyStateSet TreeListView::realized_item_anatomy_states(std::size_t item) const {
    const Layout placed = layout();
    const RealizedSlot slot = realized_slot(placed, item);
    if (slot.system == row_system) {
        return row_states(slot.row);
    }
    if (slot.system == cell_system) {
        return cell_states(slot.row);
    }
    return column_states(slot.column);
}

std::vector<TreeListView::Row> TreeListView::realized_rows() const {
    const Layout placed = layout();
    const std::size_t count = realized_row_count(placed);
    std::vector<Row> records;
    records.reserve(count);
    for (std::size_t item = 0; item < count; ++item) {
        const PartGeometryBuffer published = published_realized_item_geometry(item);
        Row record;
        record.row = placed.top_row + item;
        // In virtual mode there is no model index: index is the row.
        record.index = row_source_ ? record.row : visible_[record.row];
        TreeListNode scratch;
        record.stable_id = row_node(record.row, scratch).stable_id;
        read_item_parts(anatomy().item_systems[row_system.value], tree_list_view_row_part_fields,
                        published.parts(), record.parts);
        read_states(tree_list_view_row_state_fields, row_states(record.row), record.states);
        records.push_back(record);
    }
    return records;
}

std::vector<TreeListView::Cell> TreeListView::realized_cells() const {
    const Layout placed = layout();
    const std::size_t rows = realized_row_count(placed);
    const std::size_t count = realized_cell_count(placed);
    std::vector<Cell> records;
    records.reserve(count);
    for (std::size_t position = 0; position < count; ++position) {
        const std::size_t item = rows + position;
        const PartGeometryBuffer published = published_realized_item_geometry(item);
        const RealizedSlot slot = realized_slot(placed, item);
        Cell record;
        record.row = slot.row;
        record.column = slot.column;
        record.stable_id = realized_item_stable_id(item);
        read_item_parts(anatomy().item_systems[cell_system.value], tree_list_view_cell_part_fields,
                        published.parts(), record.parts);
        read_states(tree_list_view_cell_state_fields, cell_states(record.row), record.states);
        records.push_back(record);
    }
    return records;
}

std::vector<TreeListView::Column> TreeListView::realized_columns() const {
    const Layout placed = layout();
    const std::size_t count = visible_column_count(placed);
    std::vector<Column> records;
    records.reserve(count);
    for (std::size_t position = 0; position < count; ++position) {
        const std::size_t column = visible_column(placed, position);
        Column record;
        record.index = column;
        record.display_position = column_position_[column];
        record.stable_id = column_identity(stable_id().value(), columns_[column].stable_id);
        record.parts = column_parts(placed, column, placed.header);
        const AnatomyStateSet states = column_states(column);
        read_states(tree_list_view_column_state_fields, states, record.states);
        record.states.sorted_ascending = states.contains(sorted_ascending_state);
        record.states.sorted_descending = states.contains(sorted_descending_state);
        records.push_back(record);
    }
    return records;
}

namespace {

// The events TreeListView adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 7> tree_list_view_interactions{{
    {.name = "selection_changed", .payload = "TreeListSelectionChange", .mutable_payload = false},
    {.name = "expansion_changed", .payload = "TreeListExpansionChange", .mutable_payload = false},
    {.name = "item_activated", .payload = "TreeListActivation", .mutable_payload = false},
    {.name = "sort_changed", .payload = "TreeListSortChange", .mutable_payload = false},
    {.name = "column_width_changed", .payload = "TreeListColumnWidthChange", .mutable_payload = false},
    {.name = "column_moved", .payload = "TreeListColumnMove", .mutable_payload = false},
    {.name = "check_state_changed", .payload = "TreeListCheckChange", .mutable_payload = false},
}};

} // namespace

void TreeListView::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), tree_list_view_interactions.begin(), tree_list_view_interactions.end());
}

// The image list's hooks: a list must be alive and, once this view is in a
// window, that window's; a new list is subscribed to for its changes.
void TreeListView::prepare_write(const decltype(image_list)&, std::shared_ptr<ImageList>& incoming) {
    require_mutable();
    const Window* const host = window();
    if (incoming && (!(*incoming).is_alive() || (host != nullptr && !(*incoming).belongs_to(*host)))) {
        throw std::invalid_argument("TreeListView requires a live ImageList of its own Window");
    }
}

void TreeListView::written(const decltype(image_list)&) {
    images_changed_.disconnect();
    const std::shared_ptr<ImageList>& images = image_list.read();
    if (images) {
        const Delegate<const ImageListChange&> changed =
            Delegate<const ImageListChange&>::bind<TreeListView, &TreeListView::image_list_changed>(*this);
        images_changed_ = (*images).changed().subscribe(*this, changed);
    }
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

// The selection's view: selects a node (expanding its ancestors and
// scrolling it into view) or nothing, moves the current node with it, and
// raises selection_changed. Throws std::out_of_range for an unknown node.
// The view keeps PropertyView's standard optional text; the control holds
// the membrane's.
void TreeListView::write_view(const decltype(selected_id)&, const std::optional<std::string> carried) {
    require_mutable();
    const stxlib::Optional<gui_forms::String> incoming = platform::membrane_optional_text(carried);
    const stxlib::Optional<gui_forms::String> previous = selected_copy();
    if (incoming.absent()) {
        if (selected_node_.absent() && selected_row_.absent()) {
            return;
        }
        selected_node_.reset();
        selected_row_.reset();
        publish_selection(previous);
        return;
    }
    if (row_source_) {
        const stxlib::Optional<std::size_t> row = row_of((*incoming.value()));
        if (row.absent()) {
            throw std::out_of_range("TreeListView selection names an unknown node");
        }
        const bool changed = selected_row_ != row;
        place_selection(*row.value());
        ensure_row_visible(*row.value());
        invalidate(Dirty::paint | Dirty::semantics);
        if (changed) {
            publish_selection(previous);
        }
        return;
    }
    const std::size_t index = require_index((*incoming.value()), "TreeListView selection names an unknown node");
    std::vector<TreeListExpansionChange> changes;
    expand_ancestors(index, changes);
    const bool changed = selected_node_ != stxlib::Optional<std::size_t>::of(index);
    selected_node_.set(index);
    current_node_.set(index);
    ensure_row_visible(row_of_node_[index]);
    invalidate(Dirty::paint | Dirty::semantics);
    publish_expansions(changes);
    if (changed && is_alive()) {
        publish_selection(previous);
    }
}

std::optional<std::string> TreeListView::read_view(const decltype(selected_id)&) const {
    std::optional<std::string> current = platform::standard_optional_text(selected_copy());
    return current;
}

// property_codemod begin TreeListView (tools/property_families/tree_list_view.json; generated, do not edit)

namespace {

constexpr PropertySpec tree_list_view_check_boxes_spec{
    .name = "check_boxes",
    .kind = BindingValueKind::boolean,
    .category = "Appearance",
    .description = "Whether each row shows its node's check box.",
    .default_value = PropertyDefault::boolean(false),
    .effects = Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec tree_list_view_cascading_checks_spec{
    .name = "cascading_checks",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether a check cascades to the node's subtree and ancestors.",
    .default_value = PropertyDefault::boolean(true),
    .effects = Dirty::none,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

namespace {

constexpr PropertySpec tree_list_view_scroll_snap_spec{
    .name = "scroll_snap",
    .kind = BindingValueKind::enumeration,
    .category = "Behavior",
    .description = "Where a precise scroll comes to rest: none, on a row boundary when close to one (proximity) or "
                   "always (mandatory), as CSS scroll-snap-type.",
    .default_value = PropertyDefault::enumerator("scroll_snap", "none", 0),
    .effects = Dirty::none,
    .enumeration = scroll_snap_detail::scroll_snap_enum,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, TreeListView::tree_list_view_property_count>& TreeListView::tree_list_view_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 3U> own{{
        {"check_boxes", &describe_property<tree_list_view_check_boxes_spec>,
         &read_cell_entry<TreeListView, decltype(&TreeListView::check_boxes), &TreeListView::check_boxes>,
         &write_cell_entry<TreeListView, decltype(&TreeListView::check_boxes), &TreeListView::check_boxes>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"cascading_checks", &describe_property<tree_list_view_cascading_checks_spec>,
         &read_cell_entry<TreeListView, decltype(&TreeListView::cascading_checks), &TreeListView::cascading_checks>,
         &write_cell_entry<TreeListView, decltype(&TreeListView::cascading_checks), &TreeListView::cascading_checks>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"scroll_snap", &describe_property<tree_list_view_scroll_snap_spec>,
         &read_cell_entry<TreeListView, decltype(&TreeListView::scroll_snap), &TreeListView::scroll_snap>,
         &write_cell_entry<TreeListView, decltype(&TreeListView::scroll_snap), &TreeListView::scroll_snap>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "TreeListView's property table names a property twice");
    static const std::array<PropertyEntry, tree_list_view_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> TreeListView::property_table() const noexcept {
    const std::array<PropertyEntry, tree_list_view_property_count>& entries = tree_list_view_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void TreeListView::prepare_write(const decltype(indentation)&, double& incoming) {
    require_mutable();
    if (!ic::admits_indentation(incoming)) {
        throw std::invalid_argument("TreeListView indentation is outside the indentation bounds");
    }
}

void TreeListView::written(const decltype(indentation)&) {
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

void TreeListView::prepare_write(const decltype(font)&, FontSpec& incoming) {
    require_mutable();
    if (!valid_font_spec(incoming)) {
        throw std::invalid_argument("TreeListView font specification is invalid");
    }
    set_font_from_code(true);
}

void TreeListView::written(const decltype(font)&) {
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    on_font_changed();
}

void TreeListView::on_font_changed() {}

void TreeListView::prepare_write(const decltype(check_boxes)&, bool&) {
    require_mutable();
}

void TreeListView::written(const decltype(check_boxes)&) {
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

void TreeListView::prepare_write(const decltype(cascading_checks)&, bool&) {
    require_mutable();
}

void TreeListView::written(const decltype(cascading_checks)&) {
    invalidate(Dirty::none);
}

// scroll_snap is read where a precise scroll comes to rest (the window's
// snap, through touch_declaration's snap_travel); a write has nothing to
// touch.
void TreeListView::prepare_write(const decltype(scroll_snap)&, ScrollSnap& incoming) {
    require_mutable();
    if (incoming != ScrollSnap::none && incoming != ScrollSnap::proximity && incoming != ScrollSnap::mandatory) {
        throw std::invalid_argument("TreeListView scroll snap is unknown");
    }
}

void TreeListView::written(const decltype(scroll_snap)&) {}

// property_codemod end TreeListView

} // namespace gui_forms
