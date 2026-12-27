#include "frame_plan.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"

#include "../paint_list/paint_list_writer.hpp"

#include <stxlib/casts.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

// The window's plan (frame_plan.hpp).

namespace gui_forms::detail {
namespace {

[[nodiscard]] Rect moved(const Rect rect, const Point origin) noexcept {
    const Rect placed{rect.x + origin.x, rect.y + origin.y, rect.width, rect.height};
    return placed;
}

[[nodiscard]] bool overlaps(const Rect first, const Rect second) noexcept {
    return !Rect::intersection(first, second).empty();
}

// A box's whole device pixels: two boxes that share a pixel only in part
// (a fractional edge) still overlap. kernel_reach grows these by the pixel
// a kernel can write beyond them.
[[nodiscard]] Rect outward(const Rect rect) noexcept {
    const double left = std::floor(rect.x);
    const double top = std::floor(rect.y);
    const Rect rounded{left, top, std::ceil(rect.right()) - left, std::ceil(rect.bottom()) - top};
    return rounded;
}

// The device pixels an item's kernel can write: its whole pixels grown by
// one on every side for antialiased edges, as frame_kernel_area reaches
// (frame_kernel.hpp). Levels compare these, not the boxes: two items whose
// boxes only touch, or lie one pixel apart, can both write the pixel
// between them, so they are never one level (Generate draws a level's
// items concurrently).
[[nodiscard]] Rect kernel_reach(const Rect rect) noexcept {
    const Rect pixels = outward(rect);
    const Rect grown{pixels.x - 1.0, pixels.y - 1.0, pixels.width + 2.0, pixels.height + 2.0};
    return grown;
}

[[nodiscard]] std::uint32_t colour_key(const Color color) noexcept {
    const std::uint32_t key = (static_cast<std::uint32_t>(color.red) << 16U) |
                              (static_cast<std::uint32_t>(color.green) << 8U) |
                              static_cast<std::uint32_t>(color.blue);
    return (key ^ (static_cast<std::uint32_t>(color.alpha) << 4U)) & 0xffffffU;
}

[[nodiscard]] std::uint32_t source_key(const std::uint64_t value) noexcept {
    const std::uint64_t folded = value ^ (value >> 24U) ^ (value >> 48U);
    return static_cast<std::uint32_t>(folded & 0xffffffU);
}

// The item hides `hidden`: its covers hold the hidden item's box, in the
// same innermost group.
[[nodiscard]] bool hides(const PlanItem& cover, const PlanItem& hidden) noexcept {
    if (!cover.has_covers() || cover.group != hidden.group) {
        return false;
    }
    if (plan_scope_begin(cover.kind) || plan_scope_end(cover.kind)) {
        return false;
    }
    return cover.covers.contains(hidden.box);
}

} // namespace

std::uint32_t plan_order_key(const PaintList& list, const PaintItem& item) noexcept {
    std::uint32_t low = 0U;
    switch (item.kind) {
    case PaintItemKind::fill:
        low = colour_key(list.fill(item).color);
        break;
    case PaintItemKind::coverage:
        low = colour_key(list.coverage(item).color);
        break;
    case PaintItemKind::glyphs:
        low = colour_key(list.glyphs(item).color);
        break;
    case PaintItemKind::shape: {
        const ShapePayload& shape = list.shape(item);
        low = colour_key(shape.stroked ? shape.stroke.color : shape.color);
        break;
    }
    case PaintItemKind::pixels: {
        const PixelsPayload& pixels = list.pixels(item);
        if (pixels.source == PixelSource::hatch) {
            // A hatch has no raster or image: its two colours name it.
            const std::uint64_t colours = (static_cast<std::uint64_t>(colour_key(pixels.hatch.fore)) << 24U) |
                                          static_cast<std::uint64_t>(colour_key(pixels.hatch.back));
            low = source_key(colours);
            break;
        }
        // A part raster by its storage, an image (placed or tiled) by its id.
        const std::uint64_t source = pixels.part_raster
                                         ? static_cast<std::uint64_t>(
                                               stxlib::address_value(pixels.part_raster.get()))
                                         : pixels.image.value;
        low = source_key(source);
        break;
    }
    // The other kinds (gradients, shadows, groups, clips, live items) order by their kind alone.
    default:
        break;
    }
    const std::uint32_t key = (static_cast<std::uint32_t>(item.kind) << 24U) | low;
    return key;
}

void FramePlanList::place(const PlanPicture& picture, const std::uint32_t entry, const PaintPlane plane,
                          std::vector<PlanItem>& into) const {
    switch (picture.kind) {
    case PlanPictureKind::none:
        return;
    case PlanPictureKind::group_begin:
    case PlanPictureKind::group_end: {
        PlanItem item{};
        item.entry = entry;
        item.plane = plane;
        item.kind = picture.kind == PlanPictureKind::group_begin ? PaintItemKind::begin_group : PaintItemKind::end_group;
        item.box = picture.kind == PlanPictureKind::group_begin ? picture.box : Rect{};
        item.flags = static_cast<std::uint8_t>(PlanItemFlag::window_group);
        item.order = static_cast<std::uint32_t>(item.kind) << 24U;
        into.push_back(item);
        return;
    }
    case PlanPictureKind::picture:
        break;
    default:
        // A kind outside the enumeration places nothing, as none.
        return;
    }
    if (picture.missing) {
        // A control with no chunk: one item that draws nothing and covers
        // nothing, which Gather reaches so that the draw's hole check runs.
        PlanItem item{};
        item.entry = entry;
        item.plane = plane;
        item.kind = PaintItemKind::fill;
        item.box = picture.box;
        item.flags = static_cast<std::uint8_t>(PlanItemFlag::hole);
        item.order = static_cast<std::uint32_t>(item.kind) << 24U;
        into.push_back(item);
        return;
    }
    // A picture draws its list's items and nothing else.
    if (picture.list == nullptr) {
        return;
    }
    const PaintList& list = *picture.list;
    for (std::size_t index = 0U; index < list.size(); ++index) {
        const PaintItem& paint = list.item(index);
        PlanItem item{};
        item.entry = entry;
        item.plane = plane;
        item.kind = paint.kind;
        item.paint_index = static_cast<std::uint32_t>(index);
        item.box = Rect::intersection(moved(paint.box, picture.origin), picture.clip);
        if (paint.has_covers()) {
            // Placed at a fractional origin a cover keeps only the pixels
            // it still holds whole.
            const Rect covers =
                pixel_aligned_inside(Rect::intersection(moved(paint.covers, picture.origin), picture.clip));
            if (!covers.empty()) {
                item.covers = covers;
                item.flags = static_cast<std::uint8_t>(PlanItemFlag::has_covers);
            }
        }
        item.order = plan_order_key(list, paint);
        into.push_back(item);
    }
}

namespace {

// The calls a picture's recorder left out (PaintList::dropped_calls); none
// for a picture with no list.
[[nodiscard]] std::uint64_t picture_dropped_calls(const PlanPicture& picture) noexcept {
    if (picture.kind != PlanPictureKind::picture || picture.list == nullptr) {
        return 0U;
    }
    const std::uint64_t dropped = (*picture.list).dropped_calls();
    return dropped;
}

} // namespace

void FramePlanList::rebuild(const std::span<const PlanPicture> pictures, const PaintPlane plane) {
    items_.clear();
    entry_first_.clear();
    entry_generation_.clear();
    entry_dropped_calls_.clear();
    dropped_calls_ = 0U;
    maximum_reach_ = 0.0;
    for (std::size_t entry = 0U; entry < pictures.size(); ++entry) {
        entry_first_.push_back(static_cast<std::uint32_t>(items_.size()));
        entry_generation_.push_back(pictures[entry].generation);
        const std::uint64_t dropped = picture_dropped_calls(pictures[entry]);
        entry_dropped_calls_.push_back(dropped);
        dropped_calls_ += dropped;
        maximum_reach_ = std::max(maximum_reach_, pictures[entry].reach);
        place(pictures[entry], static_cast<std::uint32_t>(entry), plane, items_);
    }
    entry_first_.push_back(static_cast<std::uint32_t>(items_.size()));
    placed_ += items_.size();
    settled_ = false;
}

bool FramePlanList::replace(const std::size_t first, const std::span<const PlanPicture> pictures,
                            const PaintPlane plane) {
    const std::size_t count = pictures.size();
    if (count == 0U) {
        return true;
    }
    if (first > entry_count() || count > entry_count() - first) {
        return false;
    }
    scratch_.clear();
    scratch_first_.clear();
    for (std::size_t offset = 0U; offset < count; ++offset) {
        scratch_first_.push_back(static_cast<std::uint32_t>(scratch_.size()));
        maximum_reach_ = std::max(maximum_reach_, pictures[offset].reach);
        place(pictures[offset], static_cast<std::uint32_t>(first + offset), plane, scratch_);
    }
    const std::size_t old_begin = entry_first_[first];
    const std::size_t old_end = entry_first_[first + count];
    // Each position is taken from items_ as it stands at that call, so none
    // outlives the change before it.
    const std::ptrdiff_t at = static_cast<std::ptrdiff_t>(old_begin);
    static_cast<void>(items_.erase(items_.begin() + at, items_.begin() + static_cast<std::ptrdiff_t>(old_end)));
    static_cast<void>(items_.insert(items_.begin() + at, scratch_.begin(), scratch_.end()));
    for (std::size_t offset = 0U; offset < count; ++offset) {
        entry_first_[first + offset] = static_cast<std::uint32_t>(old_begin + scratch_first_[offset]);
        entry_generation_[first + offset] = pictures[offset].generation;
        const std::uint64_t dropped = picture_dropped_calls(pictures[offset]);
        dropped_calls_ = dropped_calls_ - entry_dropped_calls_[first + offset] + dropped;
        entry_dropped_calls_[first + offset] = dropped;
    }
    // The entries after the range move by the change in its item count.
    const std::size_t new_end = old_begin + scratch_.size();
    for (std::size_t entry = first + count; entry < entry_first_.size(); ++entry) {
        const std::size_t shifted = static_cast<std::size_t>(entry_first_[entry]) - old_end + new_end;
        entry_first_[entry] = static_cast<std::uint32_t>(shifted);
    }
    placed_ += scratch_.size();
    settled_ = false;
    return true;
}

std::uint64_t FramePlanList::take_placed() noexcept {
    const std::uint64_t placed = placed_;
    placed_ = 0U;
    return placed;
}

void FramePlanList::settle() {
    if (settled_) {
        return;
    }
    link_groups();
    build_grid();
    compute_levels();
    compute_hidden();
    settled_ = true;
}

void FramePlanList::link_groups() {
    open_.clear();
    std::size_t overflow = 0U;
    window_groups_ = false;
    for (std::size_t index = 0U; index < items_.size(); ++index) {
        PlanItem& item = items_[index];
        item.partner = no_plan_index;
        item.group = open_.empty() ? no_plan_index : *open_.last();
        if (item.window_group()) {
            window_groups_ = true;
        }
        if (plan_scope_begin(item.kind)) {
            if (overflow != 0U || !open_.push(static_cast<std::uint32_t>(index))) {
                ++overflow;
            }
            continue;
        }
        if (!plan_scope_end(item.kind)) {
            continue;
        }
        if (overflow > 0U) {
            --overflow;
            continue;
        }
        if (open_.empty()) {
            continue;
        }
        const std::uint32_t begin = *open_.last();
        open_.remove_last();
        item.partner = begin;
        items_[begin].partner = static_cast<std::uint32_t>(index);
        // An end lies where its begin lies, over the begin's box.
        item.group = items_[begin].group;
        item.box = items_[begin].box;
    }
}

bool FramePlanList::cells_of(const Rect box, std::int64_t& left, std::int64_t& top, std::int64_t& right,
                             std::int64_t& bottom) const noexcept {
    if (box.empty() || columns_ <= 0 || rows_ <= 0 || !box.finite()) {
        return false;
    }
    const double first_column = std::floor((box.x - grid_left_) / cell_);
    const double last_column = std::ceil((box.right() - grid_left_) / cell_);
    const double first_row = std::floor((box.y - grid_top_) / cell_);
    const double last_row = std::ceil((box.bottom() - grid_top_) / cell_);
    const double columns = static_cast<double>(columns_);
    const double rows = static_cast<double>(rows_);
    left = gui_forms::detail::saturating_cast<std::int64_t>(std::clamp(first_column, 0.0, columns));
    right = gui_forms::detail::saturating_cast<std::int64_t>(std::clamp(last_column, 0.0, columns));
    top = gui_forms::detail::saturating_cast<std::int64_t>(std::clamp(first_row, 0.0, rows));
    bottom = gui_forms::detail::saturating_cast<std::int64_t>(std::clamp(last_row, 0.0, rows));
    return left < right && top < bottom;
}

void FramePlanList::build_grid() {
    columns_ = 0;
    rows_ = 0;
    cell_first_.clear();
    cell_items_.clear();
    wide_.clear();
    Rect bounds{};
    bool any = false;
    for (const PlanItem& item : items_) {
        if (item.box.empty() || !item.box.finite()) {
            continue;
        }
        bounds = any ? Rect::united(bounds, item.box) : item.box;
        any = true;
    }
    if (!any) {
        return;
    }
    cell_ = plan_cell_size;
    double columns = std::max(1.0, std::ceil(bounds.width / cell_));
    double rows = std::max(1.0, std::ceil(bounds.height / cell_));
    while (columns * rows > static_cast<double>(maximum_plan_cells)) {
        cell_ *= 2.0;
        columns = std::max(1.0, std::ceil(bounds.width / cell_));
        rows = std::max(1.0, std::ceil(bounds.height / cell_));
    }
    grid_left_ = bounds.x;
    grid_top_ = bounds.y;
    columns_ = gui_forms::detail::saturating_cast<std::int64_t>(columns);
    rows_ = gui_forms::detail::saturating_cast<std::int64_t>(rows);
    const std::size_t cells = static_cast<std::size_t>(columns_ * rows_);
    cell_first_.assign(cells + 1U, 0U);
    // Two passes: count each cell's items, then lay them out ascending.
    for (std::size_t pass = 0U; pass < 2U; ++pass) {
        if (pass == 1U) {
            for (std::size_t cell = 0U; cell < cells; ++cell) {
                cell_first_[cell + 1U] += cell_first_[cell];
            }
            cell_items_.assign(cell_first_[cells], 0U);
            cell_fill_.assign(cell_first_.begin(), cell_first_.end() - 1);
        }
        for (std::size_t index = 0U; index < items_.size(); ++index) {
            std::int64_t left = 0;
            std::int64_t top = 0;
            std::int64_t right = 0;
            std::int64_t bottom = 0;
            if (!cells_of(items_[index].box, left, top, right, bottom)) {
                continue;
            }
            const std::size_t reached = static_cast<std::size_t>((right - left) * (bottom - top));
            if (reached > wide_plan_cells) {
                if (pass == 0U) {
                    wide_.push_back(static_cast<std::uint32_t>(index));
                }
                continue;
            }
            for (std::int64_t row = top; row < bottom; ++row) {
                for (std::int64_t column = left; column < right; ++column) {
                    const std::size_t cell = static_cast<std::size_t>(row * columns_ + column);
                    if (pass == 0U) {
                        ++cell_first_[cell + 1U];
                    } else {
                        cell_items_[cell_fill_[cell]] = static_cast<std::uint32_t>(index);
                        ++cell_fill_[cell];
                    }
                }
            }
        }
    }
}

namespace {

// The level classes of settle's items (FramePlanList::level_class_).
constexpr std::uint8_t level_none = 0U;
constexpr std::uint8_t level_small = 1U;
constexpr std::uint8_t level_large = 2U;
constexpr std::uint8_t level_wide = 3U;

} // namespace

bool PlanLevelGrid::cells_of(const Rect box, std::int64_t& first_column, std::int64_t& first_row,
                             std::int64_t& end_column, std::int64_t& end_row) const noexcept {
    if (box.empty() || columns <= 0 || rows <= 0 || !box.finite()) {
        return false;
    }
    const double columns_held = static_cast<double>(columns);
    const double rows_held = static_cast<double>(rows);
    first_column = gui_forms::detail::saturating_cast<std::int64_t>(
        std::clamp(std::floor((box.x - left) / width), 0.0, columns_held));
    end_column = gui_forms::detail::saturating_cast<std::int64_t>(
        std::clamp(std::ceil((box.right() - left) / width), 0.0, columns_held));
    first_row = gui_forms::detail::saturating_cast<std::int64_t>(
        std::clamp(std::floor((box.y - top) / height), 0.0, rows_held));
    end_row = gui_forms::detail::saturating_cast<std::int64_t>(
        std::clamp(std::ceil((box.bottom() - top) / height), 0.0, rows_held));
    return first_column < end_column && first_row < end_row;
}

void PlanLevelGrid::cover(const Rect bounds, const double cell_width, const double cell_height,
                          const std::size_t most) noexcept {
    left = bounds.x;
    top = bounds.y;
    width = cell_width;
    height = cell_height;
    double across = std::max(1.0, std::ceil(bounds.width / width));
    double down = std::max(1.0, std::ceil(bounds.height / height));
    while (across * down > static_cast<double>(most)) {
        if (height < width) {
            height *= 2.0;
        } else {
            width *= 2.0;
        }
        across = std::max(1.0, std::ceil(bounds.width / width));
        down = std::max(1.0, std::ceil(bounds.height / height));
    }
    columns = gui_forms::detail::saturating_cast<std::int64_t>(across);
    rows = gui_forms::detail::saturating_cast<std::int64_t>(down);
}

std::uint32_t FramePlanList::level_in(const PlanLevelGrid& grid, const Rect outer, const Rect reach,
                                      std::uint32_t level) {
    std::int64_t left = 0;
    std::int64_t top = 0;
    std::int64_t right = 0;
    std::int64_t bottom = 0;
    if (!grid.cells_of(reach, left, top, right, bottom)) {
        return level;
    }
    for (std::int64_t row = top; row < bottom; ++row) {
        for (std::int64_t column = left; column < right; ++column) {
            const PlanLevelCell& cell = grid.cells[static_cast<std::size_t>(row * grid.columns + column)];
            if (level >= cell.above) {
                continue;
            }
            // Every item a cell notes reaches inside it: a box holding the
            // cell whole overlaps them all.
            if (outer.contains(grid.cell_rect(column, row))) {
                ++settle_checks_;
                level = cell.above;
                continue;
            }
            // Its earlier items, newest first, until the level is above
            // every level in the cell.
            std::uint32_t at = cell.newest;
            while (at != no_plan_index && level < cell.above) {
                const PlanLevelNode& node = grid.nodes[at];
                at = node.earlier;
                ++settle_checks_;
                if (items_[node.item].level + 1U > level && overlaps(outer_[node.item], outer)) {
                    level = items_[node.item].level + 1U;
                }
            }
        }
    }
    return level;
}

std::uint32_t FramePlanList::small_level_under(const Rect outer, std::uint32_t level) {
    std::int64_t left = 0;
    std::int64_t top = 0;
    std::int64_t right = 0;
    std::int64_t bottom = 0;
    if (!large_.cells_of(outer, left, top, right, bottom)) {
        return level;
    }
    for (std::int64_t row = top; row < bottom; ++row) {
        for (std::int64_t column = left; column < right; ++column) {
            const std::size_t cell = static_cast<std::size_t>(row * large_.columns + column);
            const std::uint32_t above = large_.small_above[cell];
            if (level >= above) {
                continue;
            }
            const Rect rect = large_.cell_rect(column, row);
            // A small item noted in a large cell reaches inside it: a box
            // holding the cell whole overlaps them all. Elsewhere only the
            // fine cells under the box's part of the cell are read.
            if (outer.contains(rect)) {
                ++settle_checks_;
                level = above;
                continue;
            }
            level = level_in(fine_, outer, Rect::intersection(outer, rect), level);
        }
    }
    return level;
}

void FramePlanList::note_level(PlanLevelGrid& grid, const std::uint32_t item, const Rect outer,
                               const std::uint32_t level) {
    std::int64_t left = 0;
    std::int64_t top = 0;
    std::int64_t right = 0;
    std::int64_t bottom = 0;
    if (!grid.cells_of(outer, left, top, right, bottom)) {
        return;
    }
    for (std::int64_t row = top; row < bottom; ++row) {
        for (std::int64_t column = left; column < right; ++column) {
            PlanLevelCell& cell = grid.cells[static_cast<std::size_t>(row * grid.columns + column)];
            cell.above = std::max(cell.above, level + 1U);
            const PlanLevelNode node{item, cell.newest};
            cell.newest = static_cast<std::uint32_t>(grid.nodes.size());
            grid.nodes.push_back(node);
        }
    }
}

void FramePlanList::note_small_level(PlanLevelGrid& grid, const Rect outer, const std::uint32_t level) {
    std::int64_t left = 0;
    std::int64_t top = 0;
    std::int64_t right = 0;
    std::int64_t bottom = 0;
    if (!grid.cells_of(outer, left, top, right, bottom)) {
        return;
    }
    for (std::int64_t row = top; row < bottom; ++row) {
        for (std::int64_t column = left; column < right; ++column) {
            std::uint32_t& above = grid.small_above[static_cast<std::size_t>(row * grid.columns + column)];
            above = std::max(above, level + 1U);
        }
    }
}

void FramePlanList::compute_levels() {
    levels_ = 0U;
    settle_checks_ = 0U;
    // Each item's kernel reach (two items overlap when these do) and
    // class: wide as build_grid keeps it, else small or large by the fine
    // cells it reaches.
    level_class_.assign(items_.size(), level_none);
    outer_.assign(items_.size(), Rect{});
    Rect bounds{};
    bool any = false;
    for (std::size_t index = 0U; index < items_.size(); ++index) {
        const Rect box = items_[index].box;
        if (box.empty() || !box.finite()) {
            continue;
        }
        outer_[index] = kernel_reach(box);
        bounds = any ? Rect::united(bounds, outer_[index]) : outer_[index];
        any = true;
    }
    if (!any) {
        return;
    }
    large_.cover(bounds, cell_, cell_, maximum_plan_cells);
    fine_.cover(bounds, cell_ * 0.25, 1.0, maximum_fine_plan_cells);
    // The grids' notes, counted as the items are classed, so that each
    // grid's cells and nodes are sized once.
    std::size_t fine_notes = 0U;
    std::size_t large_notes = 0U;
    for (std::size_t index = 0U; index < items_.size(); ++index) {
        std::int64_t left = 0;
        std::int64_t top = 0;
        std::int64_t right = 0;
        std::int64_t bottom = 0;
        if (!cells_of(items_[index].box, left, top, right, bottom)) {
            continue;
        }
        if (static_cast<std::size_t>((right - left) * (bottom - top)) > wide_plan_cells) {
            level_class_[index] = level_wide;
            continue;
        }
        if (!fine_.cells_of(outer_[index], left, top, right, bottom)) {
            continue;
        }
        const std::size_t reached = static_cast<std::size_t>((right - left) * (bottom - top));
        if (reached <= small_plan_cells) {
            level_class_[index] = level_small;
            fine_notes += reached;
            continue;
        }
        level_class_[index] = level_large;
        if (!large_.cells_of(outer_[index], left, top, right, bottom)) {
            continue;
        }
        large_notes += static_cast<std::size_t>((right - left) * (bottom - top));
    }
    fine_.cells.assign(static_cast<std::size_t>(fine_.columns * fine_.rows), PlanLevelCell{});
    fine_.nodes.clear();
    fine_.nodes.reserve(fine_notes);
    const std::size_t large_cells = static_cast<std::size_t>(large_.columns * large_.rows);
    large_.cells.assign(large_cells, PlanLevelCell{});
    large_.small_above.assign(large_cells, 0U);
    large_.nodes.clear();
    large_.nodes.reserve(large_notes);
    // One sweep in drawing order: each item's level from the earlier items
    // noted so far, then the item noted.
    for (std::size_t index = 0U; index < items_.size(); ++index) {
        const std::uint8_t kind = level_class_[index];
        std::uint32_t level = 0U;
        if (kind != level_none) {
            const Rect outer = outer_[index];
            level = kind == level_small ? level_in(fine_, outer, outer, level) : small_level_under(outer, level);
            level = level_in(large_, outer, outer, level);
            for (const std::uint32_t other : wide_) {
                if (other >= index) {
                    break;
                }
                ++settle_checks_;
                if (items_[other].level + 1U > level && overlaps(outer_[other], outer)) {
                    level = items_[other].level + 1U;
                }
            }
            const std::uint32_t item = static_cast<std::uint32_t>(index);
            if (kind == level_small) {
                note_level(fine_, item, outer, level);
                note_small_level(large_, outer, level);
            }
            if (kind == level_large) {
                note_level(large_, item, outer, level);
            }
        }
        items_[index].level = level;
        levels_ = std::max(levels_, level + 1U);
    }
}

void FramePlanList::compute_hidden() {
    hidden_ = 0U;
    // Only an item holding covers hides another: each cell's such items,
    // ascending, and the wide ones.
    const std::size_t cells = static_cast<std::size_t>(columns_ * rows_);
    cover_first_.assign(cells + 1U, 0U);
    cover_items_.clear();
    for (std::size_t cell = 0U; cell < cells; ++cell) {
        for (std::uint32_t at = cell_first_[cell]; at < cell_first_[cell + 1U]; ++at) {
            const PlanItem& other = items_[cell_items_[at]];
            if (other.has_covers()) {
                cover_items_.push_back(cell_items_[at]);
            }
        }
        cover_first_[cell + 1U] = static_cast<std::uint32_t>(cover_items_.size());
    }
    wide_covers_.clear();
    for (const std::uint32_t other : wide_) {
        if (items_[other].has_covers()) {
            wide_covers_.push_back(other);
        }
    }
    for (std::size_t index = 0U; index < items_.size(); ++index) {
        PlanItem& item = items_[index];
        item.flags = static_cast<std::uint8_t>(item.flags & ~static_cast<std::uint8_t>(PlanItemFlag::hidden));
        if (item.box.empty() || plan_scope_begin(item.kind) || plan_scope_end(item.kind)) {
            continue;
        }
        // A cover holding the box holds its top-left corner: only the cell
        // of that corner (and the wide items) can hold it. The later
        // covers, newest first, down to the item itself.
        std::int64_t left = 0;
        std::int64_t top = 0;
        std::int64_t right = 0;
        std::int64_t bottom = 0;
        const Rect corner{item.box.x, item.box.y, std::min(item.box.width, 1.0e-3),
                          std::min(item.box.height, 1.0e-3)};
        bool hidden = false;
        if (cells_of(corner, left, top, right, bottom)) {
            const std::size_t cell = static_cast<std::size_t>(top * columns_ + left);
            for (std::uint32_t at = cover_first_[cell + 1U]; at > cover_first_[cell] && !hidden;) {
                --at;
                const std::uint32_t other = cover_items_[at];
                if (other <= index) {
                    break;
                }
                ++settle_checks_;
                if (hides(items_[other], item)) {
                    hidden = true;
                }
            }
        }
        for (std::size_t at = wide_covers_.size(); at > 0U && !hidden;) {
            --at;
            const std::uint32_t other = wide_covers_[at];
            if (other <= index) {
                break;
            }
            ++settle_checks_;
            if (hides(items_[other], item)) {
                hidden = true;
            }
        }
        if (!hidden) {
            continue;
        }
        item.flags = static_cast<std::uint8_t>(item.flags | static_cast<std::uint8_t>(PlanItemFlag::hidden));
        ++hidden_;
    }
}

void FramePlanList::select(const std::uint32_t index, std::vector<std::uint32_t>& selected) {
    if (chosen_[index] == stamp_) {
        return;
    }
    chosen_[index] = stamp_;
    selected.push_back(index);
}

void FramePlanList::visit(const std::uint32_t index, const std::span<const Rect> rectangles,
                          std::vector<std::uint32_t>& selected, PlanGatherCounts& counts) {
    if (touched_[index] == stamp_) {
        return;
    }
    touched_[index] = stamp_;
    ++counts.touched;
    const PlanItem& item = items_[index];
    bool meets = false;
    for (const Rect& rectangle : rectangles) {
        if (overlaps(rectangle, item.box)) {
            meets = true;
            break;
        }
    }
    if (!meets) {
        return;
    }
    if (item.hidden()) {
        ++counts.hidden;
        counts.hidden_area += item.box.area();
        return;
    }
    select(index, selected);
}

void FramePlanList::gather(const std::span<const Rect> rectangles, std::vector<std::uint32_t>& selected,
                           PlanGatherCounts& counts) {
    selected.clear();
    if (items_.empty()) {
        return;
    }
    if (touched_.size() != items_.size()) {
        touched_.assign(items_.size(), 0U);
        chosen_.assign(items_.size(), 0U);
        stamp_ = 0U;
    }
    ++stamp_;
    if (stamp_ == 0U) {
        std::fill(touched_.begin(), touched_.end(), 0U);
        std::fill(chosen_.begin(), chosen_.end(), 0U);
        stamp_ = 1U;
    }
    for (const Rect& rectangle : rectangles) {
        std::int64_t left = 0;
        std::int64_t top = 0;
        std::int64_t right = 0;
        std::int64_t bottom = 0;
        if (!cells_of(rectangle, left, top, right, bottom)) {
            continue;
        }
        for (std::int64_t row = top; row < bottom; ++row) {
            for (std::int64_t column = left; column < right; ++column) {
                const std::size_t cell = static_cast<std::size_t>(row * columns_ + column);
                for (std::uint32_t at = cell_first_[cell]; at < cell_first_[cell + 1U]; ++at) {
                    visit(cell_items_[at], rectangles, selected, counts);
                }
            }
        }
    }
    for (const std::uint32_t index : wide_) {
        visit(index, rectangles, selected, counts);
    }
    // Every scope around a selected item, and every scope's other end.
    for (std::size_t at = 0U; at < selected.size(); ++at) {
        const PlanItem& item = items_[selected[at]];
        if (item.partner != no_plan_index) {
            select(item.partner, selected);
        }
        if (item.group != no_plan_index) {
            select(item.group, selected);
        }
    }
    std::sort(selected.begin(), selected.end());
}

} // namespace gui_forms::detail
