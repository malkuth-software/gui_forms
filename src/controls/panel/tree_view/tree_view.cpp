#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/tree_view.hpp"
#include "gui_forms/control/product/resolved_product.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "../collection_control_utilities.hpp"
#include "../cut_off_text/cut_off_text_reveal.hpp"
#include "gui_forms/window.hpp"
#include "../panel_anatomy.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "tree_view_ic_checks.hpp"
#include "../../basic/basic_control_rendering.hpp"
#include "../../scrollable_control/row_scroll.hpp"

#include <vector>
#include <string>
#include <array>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <unordered_set>

namespace gui_forms {

Size TreeView::measure_intrinsic(const LayoutConstraint& constraint) {
    const Size natural = collection_view_natural_size(*this, text_font(font.read()));
    const Size measured = leaf_intrinsic_size(*this, constraint, natural, natural);
    return measured;
}

namespace ic = detail::ic::tree_view;

namespace {

// Use the resolved face for the selected row's paint, visible extent
// and cut-off text reveal. Its plate may be on loan to another row.
FontSpec node_label_font(const TreeView& tree, AnatomyStateSet states) {
    const FontSpec own = tree.font.read();
    if (!states.contains(AnatomyState::selected)) {
        return tree.text_font(own);
    }
    const ResolvedFont chosen = product::part_font(tree, own, "label", states);
    const FontSpec font = tree.effective_font(chosen.font);
    return font;
}

// A row part laid out from the left at `laid`, on the side it shows in a
// view `width` wide: mirrored when the view resolves right to left, so the
// indentation, expander and image run from the right (WinForms' TreeView
// with RightToLeftLayout).
Rect tree_row_side(Rect laid, double width, bool mirror) noexcept {
    if (!mirror) {
        return laid;
    }
    const Rect side = horizontally_mirrored(laid, Rect{0.0, 0.0, width, laid.y + laid.height});
    return side;
}

} // namespace

using namespace collection_detail;
TreeView::TreeView(StableId stable_id)
    : Panel(std::move(stable_id)), reveal_(std::make_unique<detail::CutOffTextRevealer>()) {
    set_paint_plane(PaintPlane::control);
    // A field's ground: the theme's editor role, resolved per colour scheme
    // (no colour written here, which would fix the light paper in every
    // scheme).
    visual_role = ControlVisualRole::editor;
    paint_declared_parts(typeid(TreeView));
    border_style = BorderStyle::sunken;
    focusable = true;
}

TreeView::~TreeView() {}

void TreeView::set_items(std::vector<TreeViewItem> items) {
    require_mutable();
    std::unordered_set<std::string> identities;
    for (std::size_t index = 0; index < items.size(); ++index) {
        validate_identity_text(items[index].stable_id, items[index].text);
        if (items[index].image_key.size() > 256U ||
            (!items[index].image_key.empty() &&
             !validate_utf8(items[index].image_key).valid())) {
            throw std::invalid_argument("TreeView image keys must be bounded valid UTF-8");
        }
        if (!identities.insert(items[index].stable_id).second ||
            (index == 0U && items[index].depth != 0U) ||
            (index != 0U && items[index].depth > items[index - 1U].depth + 1U)) {
            throw std::invalid_argument("TreeView requires unique IDs and a valid preorder depth sequence");
        }
    }
    // Everything that can throw (the kept IDs, the visible rows' storage)
    // is made before the items are replaced: visible_ and the row indices
    // hold rows of items_, and a throw between the two would leave them
    // indexing the old items.
    std::string kept_selection = identities.contains(selected_id_) ? selected_id_ : std::string{};
    std::string kept_active = identities.contains(active_id_) ? active_id_ : std::string{};
    // A selection the new items drop is announced, as ObjectView and
    // TreeListView announce theirs: a program that mirrors the selection
    // then never holds an ID the tree no longer has.
    TreeSelectionChange dropped{selected_id_, kept_selection};
    visible_.reserve(items.size());
    items_ = std::move(items);
    selected_id_ = std::move(kept_selection);
    active_id_ = std::move(kept_active);
    rebuild_visible();
    invalidate(Dirty::measure | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    if (dropped.previous_id != dropped.current_id) {
        publish_change(selection_changed_, dropped);
    }
}

stxlib::Optional<std::size_t> TreeView::item_index(std::string_view id) const noexcept {
    std::vector<TreeViewItem>::const_iterator found = items_.begin();
    while (found != items_.end() && (*found).stable_id != id) {
        ++found;
    }
    if (found == items_.end()) {
        return stxlib::Optional<std::size_t>::none();
    }
    const stxlib::Optional<std::size_t> result = stxlib::Optional<std::size_t>::of(static_cast<std::size_t>(std::distance(items_.begin(), found)));
    return result;
}

std::string TreeView::read_view(const decltype(selected_id)&) const {
    return selected_id_;
}

void TreeView::write_view(const decltype(selected_id)&, std::string incoming) {
    require_mutable();
    if (!incoming.empty() && item_index(incoming).absent()) {
        throw std::out_of_range("TreeView selection ID is not in the model");
    }
    if (selected_id_ == incoming) {
        return;
    }
    TreeSelectionChange change{selected_id_, incoming};
    selected_id_ = std::move(incoming);
    if (!selected_id_.empty()) {
        active_id_ = selected_id_;
    }
    invalidate(Dirty::paint | Dirty::semantics);
    publish_change(selection_changed_, change);
}

bool TreeView::expanded(std::string_view id) const {
    const stxlib::Optional<std::size_t> index = item_index(id);
    if (index.absent()) {
        throw std::out_of_range("TreeView expansion ID is not in the model");
    }
    return items_[*index.value()].expanded;
}

void TreeView::set_expanded(std::string_view id, bool value) {
    require_mutable();
    const stxlib::Optional<std::size_t> index = item_index(id);
    if (index.absent()) {
        throw std::out_of_range("TreeView expansion ID is not in the model");
    }
    TreeViewItem& item = items_[*index.value()];
    if (!item.expandable || item.expanded == value) {
        return;
    }
    bool selected_descendant{};
    if (!value) {
        const stxlib::Optional<std::size_t> selected = item_index(selected_id_);
        if (selected.present() && *selected.value() > *index.value() &&
            items_[*selected.value()].depth > item.depth) {
            selected_descendant = true;
        }
    }
    item.expanded = value;
    // A copy: an expansion handler may replace the items, which ends
    // `item`'s lifetime and may remove the item itself.
    const std::string item_id = item.stable_id;
    rebuild_visible();
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
    publish_change(expansion_changed_,
                   TreeExpansionChange{item_id, value});
    if (selected_descendant && is_alive() && item_index(item_id).present()) {
        selected_id = item_id;
    }
}

void TreeView::expand_all() {
    require_mutable();
    std::vector<std::size_t> changed;
    for (std::size_t index = 0U; index < items_.size(); ++index) {
        const TreeViewItem& item = items_[index];
        if (item.expandable && !item.expanded) {
            changed.push_back(index);
        }
    }
    apply_expansion(changed, true);
}

void TreeView::collapse_all() {
    require_mutable();
    std::vector<std::size_t> changed;
    for (std::size_t index = 0U; index < items_.size(); ++index) {
        const TreeViewItem& item = items_[index];
        if (item.expandable && item.expanded) {
            changed.push_back(index);
        }
    }
    apply_expansion(changed, false);
}

void TreeView::expand_to(std::string_view id) {
    require_mutable();
    const stxlib::Optional<std::size_t> index = item_index(id);
    if (index.absent()) {
        throw std::out_of_range("TreeView expansion ID is not in the model");
    }
    // A copy: `id` may view an item's ID, which an expansion handler can end.
    const std::string target(id);
    // The ancestors are the nearest earlier items of each smaller depth,
    // found walking back; they are collected nearest first.
    std::vector<std::size_t> changed;
    std::size_t depth = items_[*index.value()].depth;
    for (std::size_t after = *index.value(); after > 0U && depth > 0U; --after) {
        const TreeViewItem& candidate = items_[after - 1U];
        if (candidate.depth >= depth) {
            continue;
        }
        depth = candidate.depth;
        if (candidate.expandable && !candidate.expanded) {
            changed.push_back(after - 1U);
        }
    }
    std::reverse(changed.begin(), changed.end());
    apply_expansion(changed, true);
    if (!is_alive()) {
        return;
    }
    const stxlib::Optional<std::size_t> revealed = item_index(target);
    if (revealed.absent()) {
        return;
    }
    const std::size_t revealed_index = *revealed.value();
    const std::vector<std::size_t>::const_iterator row =
        std::lower_bound(visible_.cbegin(), visible_.cend(), revealed_index);
    if (row == visible_.cend() || *row != revealed_index) {
        return;
    }
    const std::size_t previous_top = top_row_;
    ensure_visible(static_cast<std::size_t>(row - visible_.cbegin()));
    if (top_row_ == previous_top) {
        return;
    }
    conceal_cut_off_text();
    invalidate(Dirty::paint | Dirty::semantics);
}

void TreeView::apply_expansion(std::span<const std::size_t> indices, bool value) {
    if (indices.empty()) {
        return;
    }
    // Copies: a handler may replace the items.
    std::vector<std::string> changed_ids;
    changed_ids.reserve(indices.size());
    for (std::size_t position = 0U; position < indices.size(); ++position) {
        TreeViewItem& item = items_[indices[position]];
        item.expanded = value;
        changed_ids.push_back(item.stable_id);
    }
    rebuild_visible();
    // A selection the collapse hid moves to its nearest visible ancestor.
    std::string reselect;
    const stxlib::Optional<std::size_t> selected = item_index(selected_id_);
    if (!value && selected.present() && !std::binary_search(visible_.cbegin(), visible_.cend(), *selected.value())) {
        std::size_t depth = items_[*selected.value()].depth;
        for (std::size_t after = *selected.value(); after > 0U && depth > 0U; --after) {
            const TreeViewItem& candidate = items_[after - 1U];
            if (candidate.depth >= depth) {
                continue;
            }
            depth = candidate.depth;
            if (std::binary_search(visible_.cbegin(), visible_.cend(), after - 1U)) {
                reselect = candidate.stable_id;
                break;
            }
        }
    }
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
    for (std::size_t position = 0U; position < changed_ids.size(); ++position) {
        publish_change(expansion_changed_, TreeExpansionChange{changed_ids[position], value});
        if (!is_alive()) {
            return;
        }
    }
    if (!reselect.empty() && item_index(reselect).present()) {
        selected_id = reselect;
    }
}

void TreeView::set_top_row(std::size_t row) {
    require_mutable();
    if (visible_.empty()) {
        if (row != 0U) {
            throw std::out_of_range("empty TreeView top row must be zero");
        }
    } else if (row >= visible_.size()) {
        throw std::out_of_range("TreeView top row is outside the visible model");
    }
    if (top_row_ == row) {
        return;
    }
    const bool hot_row = hovered_row_.present();
    top_row_ = row;
    // Any move of the top row lands on a row boundary; a precise wheel sets
    // its offset again after it (row_scroll.hpp).
    row_offset_ = 0.0;
    // The hot row is the row under the pointer, which the scroll moved
    // away: it is found again at the next pointer move.
    hovered_row_.reset();
    conceal_cut_off_text();
    // With no hot row the scroll moves the rows and changes none: the rows
    // specified before may be kept at their new places.
    if (hot_row) {
        invalidate(Dirty::paint | Dirty::semantics);
    } else {
        invalidate(Dirty::semantics);
        mark_items_moved();
    }
}

void TreeView::invalidate_row(std::size_t row) {
    if (row < top_row_ || row >= shown_row_end()) {
        return;
    }
    const Rect bounds = local_bounds();
    if (bounds.empty()) {
        return;
    }
    const double row_height = item_height.read() * effective_text_scale();
    const double y = 2.0 + static_cast<double>(row - top_row_) * row_height - top_row_offset();
    invalidate(Rect{2.0, y, std::max(0.0, bounds.width - 4.0), row_height});
}

void TreeView::prepare_write(const decltype(image_list)&, std::shared_ptr<ImageList>& incoming) {
    require_mutable();
    if (incoming && !(*incoming).is_alive()) {
        throw std::invalid_argument("TreeView requires a live ImageList");
    }
    if (incoming && (window() != nullptr) && !(*incoming).belongs_to(*window())) {
        throw std::invalid_argument("TreeView and ImageList must belong to one Window");
    }
}

// A new list replaces the subscription to the old one's changes.
void TreeView::written(const decltype(image_list)&) {
    image_list_changed_.disconnect();
    const std::shared_ptr<ImageList>& images = image_list.read();
    if (images) {
        image_list_changed_ = (*images).changed().subscribe(
            *this, Delegate<const ImageListChange&>::bind<
                TreeView, &TreeView::on_image_list_changed>(*this));
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

void TreeView::on_image_list_changed(const ImageListChange&) {
    if (is_alive()) {
        invalidate(Dirty::paint | Dirty::semantics);
    }
}

void TreeView::on_attached_to_window() {
    Panel::on_attached_to_window();
    if (image_list.read() && !(*image_list.read()).belongs_to(*window())) {
        throw std::logic_error("TreeView cannot attach to a different ImageList Window");
    }
}

void TreeView::rebuild_visible() {
    visible_.clear();
    stxlib::Optional<std::size_t> collapsed_depth{};
    for (std::size_t index = 0; index < items_.size(); ++index) {
        const TreeViewItem& item = items_[index];
        if (collapsed_depth.present() && item.depth > *collapsed_depth.value()) {
            continue;
        }
        collapsed_depth.reset();
        visible_.push_back(index);
        if (item.expandable && !item.expanded) {
            collapsed_depth.set(item.depth);
        }
    }
    top_row_ = visible_.empty() ? 0U : std::min(top_row_, visible_.size() - 1U);
    hovered_row_.reset();
    conceal_cut_off_text();
    pressed_row_.reset();
    pressed_expander_ = false;
}

TouchDeclaration TreeView::touch_declaration(Point window_position) const {
    TouchDeclaration declaration = Panel::touch_declaration(window_position);
    const double row_extent = item_height.read() * effective_text_scale();
    const double offset = top_row_offset();
    if (visible_.size() > visible_row_count()) {
        declaration.pans = declaration.pans | TouchAction::pan_y;
    }
    declaration.pan_position = Point{declaration.pan_position.x, static_cast<double>(top_row_) * row_extent + offset};
    // The wheel lets the last row reach the top.
    const std::size_t last_top = visible_.empty() ? 0U : visible_.size() - 1U;
    const double snap = gui_forms::detail::row_snap_travel(gui_forms::detail::RowScroll{top_row_, offset}, row_extent,
                                                           last_top, scroll_snap.read());
    declaration.snap_travel = Point{0.0, snap};
    return declaration;
}

double TreeView::text_left(const TreeViewItem& item, double row_height) const {
    const double indent = 7.0 + static_cast<double>(item.depth) * indentation.read() * effective_text_scale();
    double left = indent + 14.0;
    if (image_list.read() && (*image_list.read()).is_alive() && !item.image_key.empty()) {
        const Size logical = (*image_list.read()).image_size();
        const double slot_height = std::min(logical.height, std::max(0.0, row_height - 4.0));
        const double slot_width = logical.height > 0.0 ? logical.width * slot_height / logical.height : 0.0;
        left += slot_width + 5.0;
    }
    return left;
}

// The hovered node's text, revealed in place when the view's right edge
// (its paint clip) cuts it off (owner decision, 2026-10-28), painted as the
// row paints: the selection fill, else the hover fill.
void TreeView::reveal_cut_off_text(std::size_t visible_row) {
    if (visible_row >= visible_.size() || visible_row < top_row_) {
        conceal_cut_off_text();
        return;
    }
    const TreeViewItem& item = items_[visible_[visible_row]];
    const ScaleFrame bounds_frame = window_frame();
    const Rect bounds = frame_to_outer(bounds_frame, client_rectangle());
    const double row_height = item_height.read() * effective_text_scale();
    const double y = 2.0 + static_cast<double>(visible_row - top_row_) * row_height - top_row_offset();
    const double left = text_left(item, row_height);
    const double clip_right = std::max(0.0, bounds.width - 2.0);
    // A right-to-left row is cut off at the view's left edge, which the
    // reveal does not cover yet: it stays concealed.
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    if (mirrored || item.text.empty() || left >= clip_right) {
        conceal_cut_off_text();
        return;
    }
    const bool selected = item.stable_id == selected_id_;
    // The reveal shows under the pointer, so its row is hot, as the row's
    // own plate is.
    detail::RevealPaint paint{};
    paint.family = ControlVisualRole::selection;
    paint.states.insert(AnatomyState::hot);
    if (selected) {
        paint.states.insert(AnatomyState::selected);
    }
    if (!item.enabled) {
        paint.states.insert(AnatomyState::disabled);
    }
    detail::CutOffText revealed{};
    revealed.key = item.stable_id;
    revealed.row = frame_to_outer(bounds_frame, Rect{left - 2.0, y, clip_right - left + 2.0, row_height});
    revealed.cell = frame_to_outer(bounds_frame, Rect{left, y, clip_right - left, row_height});
    revealed.text = item.text;
    revealed.font = node_label_font(*this, paint.states);
    revealed.paint = paint;
    static_cast<void>((*reveal_).reveal(shared_from_this(), std::move(revealed)));
}

void TreeView::conceal_cut_off_text() noexcept {
    if (reveal_) {
        (*reveal_).conceal();
    }
}

std::size_t TreeView::shown_row_end() const noexcept {
    // One row past the fully visible ones, and one more while a precise
    // scroll leaves the top row partly shown.
    const std::size_t partly = top_row_offset() > 0.0 ? 2U : 1U;
    const std::size_t end = std::min(visible_.size(), top_row_ + visible_row_count() + partly);
    return end;
}

double TreeView::top_row_offset() const noexcept {
    const double offset = row_offset_top_ == top_row_ ? row_offset_ : 0.0;
    return offset;
}

stxlib::Optional<std::size_t> TreeView::visible_row_of(std::string_view id) const {
    const stxlib::Optional<std::size_t> index = item_index(id);
    if (index.absent()) {
        return stxlib::Optional<std::size_t>{};
    }
    const std::vector<std::size_t>::const_iterator found = std::find(visible_.begin(), visible_.end(), *index.value());
    if (found == visible_.end()) {
        return stxlib::Optional<std::size_t>{};
    }
    return stxlib::Optional<std::size_t>::of(static_cast<std::size_t>(std::distance(visible_.begin(), found)));
}

std::size_t TreeView::visible_row_count() const noexcept {
    double height = local_bounds().height;
    if (height <= 4.0) {
        height = requested_bounds().height;
    }
    const double row_height = item_height.read() * effective_text_scale();
    return std::max<std::size_t>(1U, gui_forms::detail::saturating_cast<std::size_t>(
        std::floor(std::max(0.0, height - 4.0) / row_height)));
}

stxlib::Optional<std::size_t> TreeView::visible_row_at(Point absolute) const noexcept {
    const stxlib::Optional<Rect> bounds = hit_absolute_bounds();
    const stxlib::Optional<Point> local = hit_point_from_window(absolute);
    if (bounds.absent() || local.absent()) {
        return stxlib::Optional<std::size_t>::none();
    }
    const double local_y = (*local.value()).y;
    if (!(*bounds.value()).contains(absolute) || local_y < 2.0) {
        return stxlib::Optional<std::size_t>::none();
    }
    const double row_height = item_height.read() * effective_text_scale();
    // The rows stand top_row_offset() higher than a whole-row scroll.
    const std::size_t row = top_row_ + gui_forms::detail::saturating_cast<std::size_t>(
        std::floor((local_y - 2.0 + top_row_offset()) / row_height));
    if (row >= visible_.size()) {
        return stxlib::Optional<std::size_t>::none();
    }
    const stxlib::Optional<std::size_t> result = stxlib::Optional<std::size_t>::of(row);
    return result;
}

void TreeView::ensure_visible(std::size_t row) {
    const std::size_t count = visible_row_count();
    const std::size_t previous_top = top_row_;
    if (row < top_row_) {
        top_row_ = row;
    } else if (row >= top_row_ + count) {
        top_row_ = row - count + 1U;
    }
    // A scroll moves the rows under the pointer (set_top_row's rule), and
    // lands on a row boundary.
    if (top_row_ != previous_top) {
        hovered_row_.reset();
        row_offset_ = 0.0;
    }
}

void TreeView::select_visible_row(std::size_t row, bool activate) {
    if (row >= visible_.size()) {
        return;
    }
    if (!items_[visible_[row]].enabled) {
        return;
    }
    // A reveal shows the row as it was; the next pointer move reveals the
    // row as it is.
    conceal_cut_off_text();
    // A copy: a selection handler may replace the items, which ends the
    // item's lifetime, so nothing here reads the item after it runs.
    const std::string item_id = items_[visible_[row]].stable_id;
    active_id_ = item_id;
    selected_id = item_id;
    if (row < visible_.size()) {
        ensure_visible(row);
    }
    if (activate && is_alive()) {
        gui_forms::detail::call_out_last(item_activated_, item_id);
    }
}

void TreeView::arrange(Rect final_bounds) {
    Panel::arrange(final_bounds);
    const stxlib::Optional<std::size_t> active = item_index(active_id_);
    if (active.present()) {
        const std::vector<std::size_t>::iterator row =
            std::find(visible_.begin(), visible_.end(), *active.value());
        if (row != visible_.end()) {
            ensure_visible(static_cast<std::size_t>(
            std::distance(visible_.begin(), row)));
        }
    }
}

void TreeView::on_paint(Painter& painter, Rect damage) {
    Panel::on_paint(painter, damage);
    const Rect bounds = local_bounds();
    painter.save();
    painter.clip_rect({2.0, 2.0, std::max(0.0, bounds.width - 4.0),
                       std::max(0.0, bounds.height - 4.0)});
    const std::size_t end = shown_row_end();
    // Each row's selection plate, expander, image, text and the active row's
    // focus ring are parts the theme's engine draws; a row is hot under the
    // pointer, selected when selected and disabled with its item, at the
    // rectangles and in the states its item declaration gives them
    // (item_parts). A style override supplies the plates' grounds and the
    // text (T4-1).
    const bool overridden = has_style_override();
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    const PartMark collapsed_mark = mirrored ? PartMark::chevron_left : PartMark::chevron_right;
    for (std::size_t row = top_row_; row < end; ++row) {
        const TreeViewItem& item = items_[visible_[row]];
        const ItemParts declared_row = item_parts(row - top_row_);
        // The row is its piece.
        PartItemScope scope(painter, *this, PartItemIdentity{row, 0U}, declared_row.row.drawn_bounds());
        if (scope.keep()) {
            continue;
        }
        const bool selected = item.stable_id == selected_id_;
        const bool active = focused_ && item.stable_id == active_id_;
        const bool hovered = hovered_row_ == stxlib::Optional<std::size_t>::of(row);
        const stxlib::Optional<std::size_t> row_index = stxlib::Optional<std::size_t>::of(row);
        if (selected || hovered) {
            PartPaint plate;
            plate.family = ControlVisualRole::selection;
            plate.role = PartRole::selection;
            plate.bounds = declared_row.row.drawn_bounds();
            plate.states = declared_row.row.drawn_state_set();
            if (overridden) {
                const Color selected_fill = focused_ ? style().accent : style().accent_light;
                plate.authored_background.set(selected ? selected_fill : style().face_light);
            }
            plate.key.set(PartKey{"row", item.stable_id, row_index});
            paint_part(painter, *this, plate);
        }
        if (show_expanders.read() && item.expandable) {
            // A 12-unit square centred where the 8 x 4 chevron sat.
            PartPaint expander;
            expander.family = ControlVisualRole::editor;
            expander.role = PartRole::disclosure;
            expander.mark = item.expanded ? PartMark::chevron_down : collapsed_mark;
            expander.bounds = declared_row.expander.drawn_bounds();
            expander.states = declared_row.expander.drawn_state_set();
            expander.key.set(PartKey{"expander", item.stable_id, row_index});
            paint_part(painter, *this, expander);
        }
        if (image_list.read() && (*image_list.read()).is_alive() && !item.image_key.empty()) {
            const ImageVisualState state = !item.enabled
                ? ImageVisualState::disabled
                : selected ? ImageVisualState::selected
                : hovered_row_ == stxlib::Optional<std::size_t>::of(row) ? ImageVisualState::hot
                                      : ImageVisualState::normal;
            const double scale = surface_scale();
            const ImageListResolution resolved =
                (*image_list.read()).resolve(item.image_key, state, scale);
            // The declaration fits the image in its slot (and declares no
            // icon when the slot or the image is missing).
            if (resolved && declared_row.icon.drawn.present()) {
                // The icon role dims a disabled item's image; an image
                // list's own disabled image is drawn as given.
                PartPaint icon;
                icon.family = ControlVisualRole::editor;
                icon.role = resolved.resolved_state == ImageVisualState::disabled ? PartRole::image
                                                                                   : PartRole::icon;
                icon.image = resolved.image;
                icon.bounds = declared_row.icon.drawn_bounds();
                icon.states = declared_row.icon.drawn_state_set();
                icon.key.set(PartKey{"icon", item.stable_id, row_index});
                paint_part(painter, *this, icon);
            }
        }
        PartPaint label;
        label.family = selected || hovered ? ControlVisualRole::selection : ControlVisualRole::editor;
        label.role = PartRole::content;
        label.states = declared_row.label.drawn_state_set();
        label.text = lend_paint_text(item.text);
        label.font = node_label_font(*this, label.states);
        if (overridden) {
            label.authored_foreground.set(selected && focused_ ? style().highlight : style().text);
        }
        if (!label.text.empty()) {
            // The label's line box on the row's baseline; right to left it
            // ends where a left-to-right label starts, mirrored.
            label.bounds = declared_row.label.drawn_bounds();
            label.alignment = PartTextAlignment::start;
            label.orientation = TextOrientation::horizontal;
            label.key.set(PartKey{"label", item.stable_id, row_index});
            paint_part(painter, *this, label);
        }
        if (active) {
            PartPaint ring;
            ring.family = ControlVisualRole::selection;
            ring.role = PartRole::focus;
            ring.bounds = declared_row.row_focus.drawn_bounds();
            ring.states = declared_row.row_focus.drawn_state_set();
            ring.key.set(PartKey{"row_focus", item.stable_id, row_index});
            paint_part(painter, *this, ring);
        }
    }
    painter.restore();
}

void TreeView::handle_pointer(PointerEvent& event) {
    if (!eligible_for_input()) {
        return;
    }
    if (event.action == PointerAction::move) {
        const stxlib::Optional<std::size_t> row = visible_row_at(event.position);
        if (row != hovered_row_) { hovered_row_ = row; invalidate(Dirty::paint); }
        if (row.present()) {
            reveal_cut_off_text(*row.value());
        } else {
            conceal_cut_off_text();
        }
        return;
    }
    if (event.action == PointerAction::leave) {
        hovered_row_.reset();
        conceal_cut_off_text();
        invalidate(Dirty::paint);
        return;
    }
    // A press goes to the row under the reveal, which then shows the row as
    // the press leaves it.
    if (event.action == PointerAction::down) {
        conceal_cut_off_text();
    }
    if (event.action == PointerAction::wheel && !visible_.empty() &&
        event.wheel_delta.y != 0.0) {
        const std::size_t last_top = visible_.size() - 1U;
        const stxlib::Optional<std::size_t> previous_hot = hovered_row_;
        if (gui_forms::detail::precise_wheel(event.wheel_unit)) {
            // A precise device's pixels move the rows that far
            // (row_scroll.hpp): the top row and the offset into it.
            const double row_extent = item_height.read() * effective_text_scale();
            const gui_forms::detail::RowScroll from{top_row_, top_row_offset()};
            const gui_forms::detail::RowScroll to = gui_forms::detail::precise_row_scroll(
                from, event.wheel_delta.y, gui_forms::detail::UniformRowExtent{row_extent}, 0U, last_top);
            const bool moved = to.top != from.top || to.offset != from.offset;
            set_top_row(to.top);
            if (!is_alive()) {
                return;
            }
            row_offset_ = to.offset;
            row_offset_top_ = to.top;
            // The rows moved by part of a row: every shown row moved.
            if (moved) {
                conceal_cut_off_text();
                invalidate(Dirty::paint | Dirty::semantics);
            }
        } else {
            // A notch is three rows, and lands on a row boundary.
            const std::ptrdiff_t rows = gui_forms::detail::wheel_notch_rows(event.wheel_delta.y, 3);
            const std::ptrdiff_t next = std::clamp<std::ptrdiff_t>(
                static_cast<std::ptrdiff_t>(top_row_) + rows,
                0, static_cast<std::ptrdiff_t>(last_top));
            const bool offset = top_row_offset() > 0.0;
            row_offset_ = 0.0;
            set_top_row(static_cast<std::size_t>(next));
            if (!is_alive()) {
                return;
            }
            if (offset) {
                invalidate(Dirty::paint | Dirty::semantics);
            }
        }
        // The pointer is where the wheel turned: the row now under it is
        // hot. Entering or leaving the rows can also change which one
        // owns the single selection ground.
        if (is_alive()) {
            hovered_row_ = visible_row_at(event.position);
            if (hovered_row_ != previous_hot) {
                if (previous_hot.present() != hovered_row_.present() && !selected_id_.empty() &&
                    product::structure(*this).geometry.selection_follows_pointer) {
                    invalidate(Dirty::paint);
                }
                if (previous_hot.present()) {
                    invalidate_row(*previous_hot.value());
                }
                if (hovered_row_.present()) {
                    invalidate_row(*hovered_row_.value());
                }
            }
        }
        event.handled = true;
        return;
    }
    if (event.action == PointerAction::down && event.button == PointerButton::primary) {
        // The focus, expansion and selection handlers may drop the tree:
        // `lifetime` keeps it alive through the press, and the row is hit
        // after the focus handlers ran.
        const Control::Ptr lifetime = shared_from_this();
        if (window() != nullptr) {
            static_cast<void>((*window()).request_focus(lifetime));
        }
        if (!is_alive()) {
            return;
        }
        pressed_row_ = visible_row_at(event.position);
        pressed_click_count_ = event.click_count;
        pressed_expander_ = false;
        if (pressed_row_.absent()) {
            return;
        }
        const std::size_t pressed = *pressed_row_.value();
        const TreeViewItem& item = items_[visible_[pressed]];
        // The expander's hit band, or with the window's hit slop off
        // (SurfaceRoot::set_hit_slop) the square it draws (expander_area).
        const bool slop = surface_root() == nullptr || (*surface_root()).hit_slop();
        const bool on_expander = show_expanders.read() && item.expandable && pressed >= top_row_ &&
            expander_area(pressed - top_row_, slop, false).contains(point_from_window(event.position));
        if (on_expander) {
            pressed_expander_ = true;
            set_expanded(item.stable_id, !item.expanded);
        } else {
            select_visible_row(pressed, false);
        }
        event.handled = true;
    } else if (event.action == PointerAction::up &&
               event.button == PointerButton::primary) {
        const stxlib::Optional<std::size_t> row = visible_row_at(event.position);
        if (row.present() && pressed_row_ == row && !pressed_expander_) {
            select_visible_row(*row.value(), pressed_click_count_ >= 2U);
        }
        pressed_row_.reset();
        pressed_expander_ = false;
        event.handled = row.present();
    }
}

// The mouse raisers hand the target phase to handle_pointer, whose
// handling predates the raisers and reads the routed form.
void TreeView::on_mouse_down(MouseEventArgs& arguments) {
    // handle_pointer's handlers may drop the tree; is_alive() below reads it.
    const Control::Ptr lifetime = shared_from_this();
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_down(arguments);
}

void TreeView::on_mouse_up(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_up(arguments);
}

void TreeView::on_mouse_move(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_move(arguments);
}

void TreeView::on_mouse_wheel(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_wheel(arguments);
}

void TreeView::on_mouse_leave() {
    PointerEvent leave{};
    leave.action = PointerAction::leave;
    handle_pointer(leave);
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_leave();
}

void TreeView::handle_key(KeyEvent& event) {
    if (!focused_ || !enabled.read() || event.action != KeyAction::down || visible_.empty()) {
        return;
    }
    const stxlib::Optional<std::size_t> active_index_value = item_index(active_id_);
    std::vector<std::size_t>::iterator active_row_iterator = active_index_value.present()
        ? std::find(visible_.begin(), visible_.end(), *active_index_value.value())
        : visible_.end();
    std::size_t row = active_row_iterator == visible_.end() ? 0U
        : static_cast<std::size_t>(std::distance(visible_.begin(), active_row_iterator));
    if (event.physical_key == PhysicalKey::enter) {
        select_visible_row(row, true); event.handled = true; return;
    }
    // Right to left, Left opens a node and moves in; Right closes it.
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    const std::uint32_t inward = mirrored ? PhysicalKey::left : PhysicalKey::right;
    const std::uint32_t outward = mirrored ? PhysicalKey::right : PhysicalKey::left;
    if (event.physical_key == PhysicalKey::up && row > 0U) {
        --row;
    } else if (event.physical_key == PhysicalKey::down && row + 1U < visible_.size()) {
        ++row;
    } else if (event.physical_key == PhysicalKey::home) {
        row = 0U;
    } else if (event.physical_key == PhysicalKey::end) {
        row = visible_.size() - 1U;
    } else if (event.physical_key == PhysicalKey::page_up) {
        row = row > visible_row_count() ? row - visible_row_count() : 0U;
    } else if (event.physical_key == PhysicalKey::page_down) {
        row = std::min(row + visible_row_count(), visible_.size() - 1U);
    } else if (event.physical_key == inward) {
        TreeViewItem& item = items_[visible_[row]];
        if (item.expandable && !item.expanded) {
            // The expansion's handlers may change the rows or drop the
            // view (audit 2026-12-20 Q33-002): the node is an identity,
            // whose row is found again through the token.
            const std::string node_id = item.stable_id;
            const detail::Survival<TreeView> self = detail::survival_of(*this);
            set_expanded(node_id, true);
            TreeView* const reached = self.reach();
            if (reached == nullptr || !(*reached).is_alive()) {
                return;
            }
            const stxlib::Optional<std::size_t> node_row = (*reached).visible_row_of(node_id);
            if (node_row.absent()) {
                event.handled = true;
                return;
            }
            row = *node_row.value();
        } else if (row + 1U < visible_.size() &&
                 items_[visible_[row + 1U]].depth > item.depth) {
            ++row;
        }
    } else if (event.physical_key == outward) {
        TreeViewItem& item = items_[visible_[row]];
        if (item.expandable && item.expanded) {
            // The expansion's handlers may change the rows or drop the
            // view (audit 2026-12-20 Q33-002): the node is an identity,
            // whose row is found again through the token.
            const std::string node_id = item.stable_id;
            const detail::Survival<TreeView> self = detail::survival_of(*this);
            set_expanded(node_id, false);
            TreeView* const reached = self.reach();
            if (reached == nullptr || !(*reached).is_alive()) {
                return;
            }
            const stxlib::Optional<std::size_t> node_row = (*reached).visible_row_of(node_id);
            if (node_row.absent()) {
                event.handled = true;
                return;
            }
            row = *node_row.value();
        } else if (item.depth > 0U) {
            while (row > 0U && items_[visible_[row]].depth >= item.depth) {
                --row;
            }
        }
    } else {
        return;
    }
    select_visible_row(row, false);
    event.handled = true;
}

// The key raisers raise the event first; an unhandled key reaches
// handle_key, whose handling predates the raisers and reads the routed
// form.
void TreeView::on_key_down(KeyEventArgs& arguments) {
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

void TreeView::type_select(std::string_view text) {
    const std::chrono::steady_clock::time_point now =
        std::chrono::steady_clock::now();
    if (now - last_type_time_ > type_timeout) {
        type_prefix_.clear();
    }
    last_type_time_ = now;
    type_prefix_ += fold_ascii(text);
    if (visible_.empty()) {
        return;
    }
    std::size_t start{};
    const stxlib::Optional<std::size_t> active = item_index(active_id_);
    if (active.present()) {
        const std::vector<std::size_t>::iterator found =
            std::find(visible_.begin(), visible_.end(), *active.value());
        if (found != visible_.end()) {
            start = (static_cast<std::size_t>(
            std::distance(visible_.begin(), found)) + 1U) % visible_.size();
        }
    }
    for (std::size_t offset = 0; offset < visible_.size(); ++offset) {
        const std::size_t row = (start + offset) % visible_.size();
        if (fold_ascii(items_[visible_[row]].text).starts_with(type_prefix_)) {
            select_visible_row(row, false);
            return;
        }
    }
}

void TreeView::on_text_input(TextInputEvent& event) {
    if (!focused_ || !enabled.read() || event.composing || event.text_utf8.empty() ||
        !validate_utf8(event.text_utf8).valid()) {
        return;
    }
    type_select(event.text_utf8);
    event.handled = true;
}

void TreeView::on_focus_changed(bool focused) {
    focused_ = focused;
    if (focused_ && active_id_.empty() && !visible_.empty()) {
        active_id_ = selected_id_.empty() ? items_[visible_.front()].stable_id : selected_id_;
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

SemanticDescriptor TreeView::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::tree;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.value = selected_id_;
    descriptor.actions = {SemanticAction::focus};
    descriptor.exposed = true;
    return descriptor;
}

std::vector<SemanticNode> TreeView::semantic_virtual_children() const {
    std::vector<SemanticNode> nodes;
    // The fully visible rows only: accessibility is clipped to them, while
    // painting and the realized items take the one cut off below too
    // (shown_row_end).
    const std::size_t end = std::min(visible_.size(), top_row_ + visible_row_count());
    nodes.reserve(end - std::min(top_row_, end));
    const ScaleFrame tree_bounds_frame = window_frame();
    const Rect tree_bounds = frame_to_outer(tree_bounds_frame, client_rectangle());
    const double row_height = item_height.read() * effective_text_scale();
    for (std::size_t row = top_row_; row < end; ++row) {
        const TreeViewItem& item = items_[visible_[row]];
        SemanticNode node;
        node.stable_id = item.stable_id;
        node.runtime_id = virtual_semantic_runtime_id(node.stable_id);
        node.role = SemanticRole::tree_item;
        node.name = item.text;
        // The items are published flat, in display order; the level says
        // how deep each one is (counting from one at the top level).
        node.level.set(item.depth + 1U);
        const double row_top = 2.0 + static_cast<double>(row - top_row_) * row_height - top_row_offset();
        node.bounds =
            frame_to_outer(tree_bounds_frame, Rect{2.0, row_top, std::max(0.0, tree_bounds.width - 4.0), row_height});
        node.states = SemanticState::visible | SemanticState::focusable;
        if (effectively_enabled() && item.enabled) {
            node.states |= SemanticState::enabled;
        }
        if (item.stable_id == selected_id_) {
            node.states |= SemanticState::selected;
        }
        if (focused_ && item.stable_id == active_id_) {
            node.states |= SemanticState::focused;
        }
        if (item.expandable && item.expanded) {
            node.states |= SemanticState::expanded;
        }
        node.actions = {SemanticAction::focus, SemanticAction::select, SemanticAction::press};
        if (item.expandable) {
            node.actions.push_back(item.expanded
            ? SemanticAction::collapse : SemanticAction::expand);
        }
        nodes.push_back(std::move(node));
    }
    return nodes;
}

bool TreeView::on_semantic_child_action(std::string_view id,
                                        SemanticAction action,
                                        std::string_view) {
    const stxlib::Optional<std::size_t> index = item_index(id);
    if (index.absent()) {
        return false;
    }
    const std::vector<std::size_t>::iterator row =
        std::find(visible_.begin(), visible_.end(), *index.value());
    if (row == visible_.end()) {
        return false;
    }
    if (action == SemanticAction::expand || action == SemanticAction::collapse) {
        set_expanded(id, action == SemanticAction::expand);
        return true;
    }
    if (action != SemanticAction::focus && action != SemanticAction::select &&
        action != SemanticAction::press) {
        return false;
    }
    // The focus moves first: the losing control's focus handlers run inside
    // request_focus and may replace the items or collapse rows, so the tree
    // is held, the identity is copied (id may view storage those handlers
    // release) and its visible row is found again afterwards
    // (A-gf-controls-10-F6).
    const std::string identity(id);
    const Control::Ptr retained = shared_from_this();
    if (window() != nullptr) {
        static_cast<void>((*window()).request_focus(retained));
    }
    if (!is_alive()) {
        return false;
    }
    const stxlib::Optional<std::size_t> current = item_index(identity);
    if (current.absent()) {
        return false;
    }
    const std::vector<std::size_t>::iterator current_row =
        std::find(visible_.begin(), visible_.end(), *current.value());
    if (current_row == visible_.end()) {
        return false;
    }
    select_visible_row(static_cast<std::size_t>(std::distance(visible_.begin(), current_row)),
                       action == SemanticAction::press);
    return true;
}

namespace {

constexpr stx::Array<PartField<TreeView::Parts>, 3> tree_view_extra_part_fields{{
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &TreeView::Parts::face},
    {.declaration = {.name = "edge", .role = PartRole::edge, .composed_from = {}, .states = {}},
     .member = &TreeView::Parts::edge},
    {.declaration = {.name = "content", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &TreeView::Parts::content},
}};

constexpr stx::Array<PartField<TreeView::ItemParts>, 5> tree_view_item_part_fields{{
    {.declaration = {.name = "row", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &TreeView::ItemParts::row},
    {.declaration = {.name = "expander", .role = PartRole::disclosure, .composed_from = {}, .states = {}},
     .member = &TreeView::ItemParts::expander},
    {.declaration = {.name = "icon", .role = PartRole::icon, .composed_from = {}, .states = {}},
     .member = &TreeView::ItemParts::icon},
    {.declaration = {.name = "label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &TreeView::ItemParts::label},
    {.declaration = {.name = "row_focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &TreeView::ItemParts::row_focus},
}};

constexpr stx::Array<StateField<TreeView::ItemStates>, 6> tree_view_item_state_fields{{
    {.state = AnatomyState::selected, .member = &TreeView::ItemStates::selected},
    {.state = AnatomyState::hot, .member = &TreeView::ItemStates::hot},
    {.state = AnatomyState::current, .member = &TreeView::ItemStates::current},
    {.state = AnatomyState::open, .member = &TreeView::ItemStates::open},
    {.state = AnatomyState::closed, .member = &TreeView::ItemStates::closed},
    {.state = AnatomyState::disabled, .member = &TreeView::ItemStates::disabled},
}};

constexpr stx::Array<PartDeclaration, 5> tree_view_item_parts =
    part_declarations(tree_view_item_part_fields);
constexpr stx::Array<AnatomyState, 6> tree_view_item_states =
    state_declarations(tree_view_item_state_fields);

constexpr stx::Array<PartDeclaration, scrollable_detail::part_count + 3>
    tree_view_parts = joined_declarations(scrollable_detail::parts,
                                         part_declarations(tree_view_extra_part_fields));

constexpr stx::Array<ItemSystemDeclaration, 1> tree_view_item_systems{{
    {.name = "item", .parts = tree_view_item_parts, .states = tree_view_item_states,
     .custom_states = {}},
}};

constexpr ControlAnatomy tree_view_anatomy{
    .control_id = "tree_view",
    .parts = tree_view_parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = tree_view_item_systems,
};

} // namespace

const ControlAnatomy& TreeView::anatomy() const noexcept {
    return tree_view_anatomy;
}

void TreeView::publish_part_geometry(std::span<PartGeometry> geometry) const {
    Parts record;
    record.scrollable = scrollable_parts();

    const Panel::Parts panel = panel_parts();
    record.face = panel.face;
    record.edge = panel.edge;
    const Rect bounds = local_bounds();
    record.content = PartGeometry::from_bounds(
        {2.0, 2.0, std::max(0.0, bounds.width - 4.0), std::max(0.0, bounds.height - 4.0)});
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), tree_view_extra_part_fields, record, geometry);
}

TreeView::Parts TreeView::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(),
               record.scrollable);
    read_parts(anatomy(), tree_view_extra_part_fields, published.parts(), record);
    return record;
}

std::size_t TreeView::realized_item_count() const {
    if (top_row_ >= visible_.size()) {
        return 0U;
    }
    // Paint realizes one row past the fully visible ones.
    const std::size_t end = shown_row_end();
    return end - top_row_;
}

// The realized-item accessors refuse an item past the realized rows before
// it indexes the visible list (A-gf-controls-10-F11).
void TreeView::require_realized_item(std::size_t item) const {
    if (item >= realized_item_count()) {
        throw std::out_of_range("TreeView realized item is past the realized rows");
    }
}

std::string TreeView::realized_item_stable_id(std::size_t item) const {
    require_realized_item(item);
    return items_[visible_[top_row_ + item]].stable_id;
}

void TreeView::publish_realized_item_geometry(std::size_t item,
                                          std::span<PartGeometry> geometry) const {
    require_realized_item(item);
    const ItemParts record = item_parts(item);
    write_item_parts(anatomy().item_systems.front(), tree_view_item_part_fields, record, geometry);
}

Rect TreeView::expander_area(std::size_t item, bool slop, bool drawn) const {
    const Rect bounds = local_bounds();
    // index: every caller passes a realized row (below realized_item_count()), so top_row_ + item is in visible_.
    const TreeViewItem& node = items_[visible_[top_row_ + item]];
    const double text_scale = effective_text_scale();
    const double row_height = item_height.read() * text_scale;
    const double y = 2.0 + static_cast<double>(item) * row_height - top_row_offset();
    const double indent = 7.0 + static_cast<double>(node.depth) * indentation.read() * text_scale;
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    const Rect square{indent - 2.0, y + 5.0, 12.0, 12.0};
    const Rect band{indent - 3.0, y, 15.0, row_height};
    const Rect laid = drawn || !slop ? square : band;
    const Rect shown = tree_row_side(laid, bounds.width, mirrored);
    return shown;
}

void TreeView::append_hit_areas(std::vector<HitArea>& areas) const {
    if (!show_expanders.read()) {
        return;
    }
    const bool slop = surface_root() == nullptr || (*surface_root()).hit_slop();
    const ScaleFrame frame = committed_window_frame();
    const std::size_t count = realized_item_count();
    for (std::size_t item = 0; item < count; ++item) {
        // index: item is below realized_item_count(), so top_row_ + item is in visible_.
        if (!items_[visible_[top_row_ + item]].expandable) {
            continue;
        }
        HitArea area{};
        area.runtime_id = runtime_id().value;
        area.part = "expander";
        area.drawn = frame_to_outer(frame, expander_area(item, slop, true));
        area.hit = frame_to_outer(frame, expander_area(item, slop, false));
        areas.push_back(area);
    }
}

TreeView::ItemParts TreeView::item_parts(std::size_t item) const {
    ItemParts record;

    const Rect bounds = local_bounds();
    const Rect content{2.0, 2.0, std::max(0.0, bounds.width - 4.0),
                       std::max(0.0, bounds.height - 4.0)};
    const TreeViewItem& node = items_[visible_[top_row_ + item]];
    const double text_scale = effective_text_scale();
    const double row_height = item_height.read() * text_scale;
    const double y = 2.0 + static_cast<double>(item) * row_height - top_row_offset();
    const Rect row{2.0, y, std::max(0.0, bounds.width - 4.0), row_height};
    const double indent = 7.0 + static_cast<double>(node.depth) * indentation.read() * text_scale;
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    if (show_expanders.read() && node.expandable) {
        // The extent of the two 1.4-unit strokes on_paint draws.
        const Rect expander = node.expanded
            ? Rect{indent - 0.7, y + 8.3, 9.4, 5.4}
            : Rect{indent + 1.3, y + 6.3, 5.4, 9.4};
        record.expander = PartGeometry::from_bounds(
            Rect::intersection(tree_row_side(expander, bounds.width, mirrored), content));
    }
    double content_x = indent + 14.0;
    if (image_list.read() && (*image_list.read()).is_alive() && !node.image_key.empty()) {
        // The image slot; on_paint fits the image inside it.
        const Size logical = (*image_list.read()).image_size();
        const double slot_height = std::min(logical.height, std::max(0.0, row_height - 4.0));
        const double slot_width = logical.height > 0.0
            ? logical.width * slot_height / logical.height : 0.0;
        if (slot_width > 0.0 && slot_height > 0.0) {
            const Rect slot{content_x, y + (row_height - slot_height) * 0.5,
                            slot_width, slot_height};
            record.icon = PartGeometry::from_bounds(
                Rect::intersection(tree_row_side(slot, bounds.width, mirrored), content));
            content_x += slot_width + 5.0;
        }
    }
    // Where and in which states on_paint draws them: hot under the pointer,
    // selected and disabled as the row is; the plate on the uncut row (the
    // content's clip cuts it); the expander's 12-unit square, open when
    // expanded; the image fitted in its slot; the label's line box on the
    // row's baseline (right to left ending where a left-to-right label
    // starts, mirrored); the focus ring inset in the row.
    AnatomyStateSet row_states = anatomy_states();
    row_states.erase(AnatomyState::hot);
    const std::size_t row_index = top_row_ + item;
    const bool selected = node.stable_id == selected_id_;
    const bool hovered = hovered_row_ == stxlib::Optional<std::size_t>::of(row_index);
    if (hovered) {
        row_states.insert(AnatomyState::hot);
    }
    if (selected) {
        row_states.insert(AnatomyState::selected);
    }
    if (!node.enabled) {
        row_states.insert(AnatomyState::disabled);
    }
    const FontSpec label_font = node_label_font(*this, row_states);
    const double text_width = measure_text_extent_utf8(node.text, label_font).logical_size.width;
    const Rect label = tree_row_side({content_x, y, text_width, row_height}, bounds.width, mirrored);
    record.row = PartGeometry::from_bounds(Rect::intersection(row, content));
    record.label = PartGeometry::from_bounds(Rect::intersection(Rect::intersection(label, row), content));
    record.row_focus = record.row;

    // Help contents and the other single-choice trees lend only their
    // selection ground to the pointed row. Text and semantics stay put.
    AnatomyStateSet face_states = row_states;
    if (selected && !hovered && hovered_row_.present() && !has_style_override() &&
        !visual_context().high_contrast && product::structure(*this).geometry.selection_follows_pointer) {
        face_states.erase(AnatomyState::selected);
    }
    record.row.drawn.set(row);
    record.row.drawn_states.set(face_states);
    if (show_expanders.read() && node.expandable) {
        record.expander.drawn.set(expander_area(item, true, true));
        AnatomyStateSet expander_states = row_states;
        if (node.expanded) {
            expander_states.insert(AnatomyState::open);
        }
        record.expander.drawn_states.set(expander_states);
    }
    if (image_list.read() && (*image_list.read()).is_alive() && !node.image_key.empty()) {
        const ImageVisualState state = !node.enabled ? ImageVisualState::disabled
            : selected                              ? ImageVisualState::selected
            : hovered                               ? ImageVisualState::hot
                                                    : ImageVisualState::normal;
        const ImageListResolution resolved = (*image_list.read()).resolve(node.image_key, state, surface_scale());
        const Size logical = (*image_list.read()).image_size();
        const double slot_height = std::min(logical.height, std::max(0.0, row_height - 4.0));
        const double slot_width = logical.height > 0.0 ? logical.width * slot_height / logical.height : 0.0;
        if (resolved && slot_width > 0.0 && slot_height > 0.0) {
            const Rect slot{indent + 14.0, y + (row_height - slot_height) * 0.5, slot_width, slot_height};
            record.icon.drawn.set(tree_row_side(fit_image_rect(slot, resolved.source_size), bounds.width, mirrored));
            record.icon.drawn_states.set(row_states);
        }
    }
    const double label_left = text_left(node, row_height);
    const double label_baseline = y + std::max(label_font.size, row_height * 0.5 + 4.0);
    const double label_room = std::max(0.0, row.x + row.width - label_left);
    const double shown = mirrored ? std::min(text_width, label_room) : label_room;
    const double origin_x = mirrored ? bounds.width - label_left - shown : label_left;
    const Size measured = resolve_text_layout_utf8(node.text, label_font).logical_size;
    const double line_height = std::max(measured.height, label_font.size * 1.2);
    const double ascent = std::max(label_font.size, line_height * 0.82);
    record.label.drawn.set(Rect{origin_x, label_baseline - ascent, std::max(shown, measured.width), line_height});
    record.label.drawn_states.set(row_states);
    record.row_focus.drawn.set(Rect{3.0, y + 1.0, std::max(0.0, bounds.width - 6.0), std::max(0.0, row_height - 2.0)});
    AnatomyStateSet ring_states = row_states;
    ring_states.insert(AnatomyState::focus_visible);
    record.row_focus.drawn_states.set(ring_states);
    return record;
}

AnatomyStateSet TreeView::realized_item_anatomy_states(std::size_t item) const {
    require_realized_item(item);
    AnatomyStateSet states;
    const std::size_t row = top_row_ + item;
    const TreeViewItem& node = items_[visible_[row]];
    if (node.stable_id == selected_id_) {
        states.insert(AnatomyState::selected);
    }
    if (hovered_row_ == stxlib::Optional<std::size_t>::of(row)) {
        states.insert(AnatomyState::hot);
    }
    if (node.stable_id == active_id_) {
        states.insert(AnatomyState::current);
    }
    if (node.expandable) {
        states.insert(node.expanded ? AnatomyState::open : AnatomyState::closed);
    }
    if (!node.enabled) {
        states.insert(AnatomyState::disabled);
    }
    return states;
}

std::vector<TreeView::Item> TreeView::realized_items() const {
    const std::size_t count = realized_item_count();
    std::vector<Item> records;
    records.reserve(count);
    for (std::size_t item = 0; item < count; ++item) {
        const PartGeometryBuffer published = published_realized_item_geometry(item);
        Item record;
        record.index = visible_[top_row_ + item];
        record.stable_id = realized_item_stable_id(item);
        read_item_parts(anatomy().item_systems.front(), tree_view_item_part_fields, published.parts(), record.parts);
        const AnatomyStateSet item_states = realized_item_anatomy_states(item);
        read_states(tree_view_item_state_fields, item_states, record.states);
        records.push_back(record);
    }
    return records;
}

namespace {

// The events TreeView adds to those of Panel, in declaration order.
constexpr stx::Array<InteractionDeclaration, 3> tree_view_interactions{{
    {.name = "selection_changed", .payload = "TreeSelectionChange", .mutable_payload = false},
    {.name = "expansion_changed", .payload = "TreeExpansionChange", .mutable_payload = false},
    {.name = "item_activated", .payload = "std::string", .mutable_payload = false},
}};

} // namespace

void TreeView::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), tree_view_interactions.begin(), tree_view_interactions.end());
}

// property_codemod begin TreeView (tools/property_families/tree_view.json; generated, do not edit)

void TreeView::prepare_write(const decltype(item_height)&, double& incoming) {
    require_mutable();
    if (!ic::admits_item_height(incoming)) {
        throw std::invalid_argument("TreeView item height must be finite and between 14 and 256");
    }
}

void TreeView::written(const decltype(item_height)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

void TreeView::prepare_write(const decltype(indentation)&, double& incoming) {
    require_mutable();
    if (!ic::admits_indentation(incoming)) {
        throw std::invalid_argument("TreeView indentation must be finite and between 8 and 96");
    }
}

void TreeView::written(const decltype(indentation)&) {
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

void TreeView::prepare_write(const decltype(show_expanders)&, bool&) {
    require_mutable();
}

void TreeView::written(const decltype(show_expanders)&) {
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

void TreeView::prepare_write(const decltype(font)&, FontSpec& incoming) {
    require_mutable();
    if (!valid_font_spec(incoming)) {
        throw std::invalid_argument("TreeView font is invalid");
    }
    set_font_from_code(true);
}

void TreeView::written(const decltype(font)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_font_changed();
}

void TreeView::on_font_changed() {}

// property_codemod end TreeView

} // namespace gui_forms
