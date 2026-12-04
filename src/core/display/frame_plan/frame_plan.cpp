#include "frame_plan.hpp"

#include "../paint_list/paint_list_writer.hpp"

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

// Overlap in whole device pixels: two boxes that share a pixel only in
// part (a fractional edge) still overlap, so that the items of one level
// never write one pixel (Generate draws a level's items concurrently).
[[nodiscard]] Rect outward(const Rect rect) noexcept {
    const double left = std::floor(rect.x);
    const double top = std::floor(rect.y);
    const Rect rounded{left, top, std::ceil(rect.right()) - left, std::ceil(rect.bottom()) - top};
    return rounded;
}

[[nodiscard]] bool pixels_overlap(const Rect first, const Rect second) noexcept {
    if (first.empty() || second.empty()) return false;
    return overlaps(outward(first), outward(second));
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
    if (!cover.has_covers() || cover.group != hidden.group) return false;
    if (plan_scope_begin(cover.kind) || plan_scope_end(cover.kind)) return false;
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
                                               reinterpret_cast<std::uintptr_t>(pixels.part_raster.get()))
                                         : pixels.image.value;
        low = source_key(source);
        break;
    }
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
    }
    if (picture.list == nullptr || (*picture.list).empty()) {
        // The whole picture: one legacy item over all its commands.
        PlanItem item{};
        item.entry = entry;
        item.plane = plane;
        item.kind = PaintItemKind::legacy;
        item.box = picture.box;
        std::uint8_t flags = static_cast<std::uint8_t>(PlanItemFlag::whole);
        const Rect covers = pixel_aligned_inside(Rect::intersection(picture.covers, picture.box));
        if (!covers.empty()) {
            item.covers = covers;
            flags = static_cast<std::uint8_t>(flags | static_cast<std::uint8_t>(PlanItemFlag::has_covers));
        }
        item.flags = flags;
        item.order = static_cast<std::uint32_t>(PaintItemKind::legacy) << 24U;
        into.push_back(item);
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
    if (picture.kind != PlanPictureKind::picture || picture.list == nullptr) return 0U;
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
    if (count == 0U) return true;
    if (first > entry_count() || count > entry_count() - first) return false;
    scratch_.clear();
    scratch_first_.clear();
    for (std::size_t offset = 0U; offset < count; ++offset) {
        scratch_first_.push_back(static_cast<std::uint32_t>(scratch_.size()));
        maximum_reach_ = std::max(maximum_reach_, pictures[offset].reach);
        place(pictures[offset], static_cast<std::uint32_t>(first + offset), plane, scratch_);
    }
    const std::size_t old_begin = entry_first_[first];
    const std::size_t old_end = entry_first_[first + count];
    const std::vector<PlanItem>::iterator begin = items_.begin() + static_cast<std::ptrdiff_t>(old_begin);
    const std::vector<PlanItem>::iterator end = items_.begin() + static_cast<std::ptrdiff_t>(old_end);
    const std::vector<PlanItem>::iterator after = items_.erase(begin, end);
    static_cast<void>(items_.insert(after, scratch_.begin(), scratch_.end()));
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
    if (settled_) return;
    link_groups();
    build_grid();
    compute_levels();
    compute_hidden();
    settled_ = true;
}

void FramePlanList::link_groups() {
    std::size_t depth = 0U;
    std::size_t overflow = 0U;
    window_groups_ = false;
    for (std::size_t index = 0U; index < items_.size(); ++index) {
        PlanItem& item = items_[index];
        item.partner = no_plan_index;
        item.group = depth > 0U ? open_[depth - 1U] : no_plan_index;
        if (item.window_group()) window_groups_ = true;
        if (plan_scope_begin(item.kind)) {
            if (depth < open_.size() && overflow == 0U) {
                open_[depth] = static_cast<std::uint32_t>(index);
                ++depth;
            } else {
                ++overflow;
            }
            continue;
        }
        if (!plan_scope_end(item.kind)) continue;
        if (overflow > 0U) {
            --overflow;
            continue;
        }
        if (depth == 0U) continue;
        --depth;
        const std::uint32_t begin = open_[depth];
        item.partner = begin;
        items_[begin].partner = static_cast<std::uint32_t>(index);
        // An end lies where its begin lies, over the begin's box.
        item.group = items_[begin].group;
        item.box = items_[begin].box;
    }
}

bool FramePlanList::cells_of(const Rect box, std::int64_t& left, std::int64_t& top, std::int64_t& right,
                             std::int64_t& bottom) const noexcept {
    if (box.empty() || columns_ <= 0 || rows_ <= 0 || !box.finite()) return false;
    const double first_column = std::floor((box.x - grid_left_) / cell_);
    const double last_column = std::ceil((box.right() - grid_left_) / cell_);
    const double first_row = std::floor((box.y - grid_top_) / cell_);
    const double last_row = std::ceil((box.bottom() - grid_top_) / cell_);
    const double columns = static_cast<double>(columns_);
    const double rows = static_cast<double>(rows_);
    left = static_cast<std::int64_t>(std::clamp(first_column, 0.0, columns));
    right = static_cast<std::int64_t>(std::clamp(last_column, 0.0, columns));
    top = static_cast<std::int64_t>(std::clamp(first_row, 0.0, rows));
    bottom = static_cast<std::int64_t>(std::clamp(last_row, 0.0, rows));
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
        if (item.box.empty() || !item.box.finite()) continue;
        bounds = any ? Rect::united(bounds, item.box) : item.box;
        any = true;
    }
    if (!any) return;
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
    columns_ = static_cast<std::int64_t>(columns);
    rows_ = static_cast<std::int64_t>(rows);
    const std::size_t cells = static_cast<std::size_t>(columns_ * rows_);
    cell_first_.assign(cells + 1U, 0U);
    // Two passes: count each cell's items, then lay them out ascending.
    for (std::size_t pass = 0U; pass < 2U; ++pass) {
        if (pass == 1U) {
            for (std::size_t cell = 0U; cell < cells; ++cell) cell_first_[cell + 1U] += cell_first_[cell];
            cell_items_.assign(cell_first_[cells], 0U);
            cell_fill_.assign(cell_first_.begin(), cell_first_.end() - 1);
        }
        for (std::size_t index = 0U; index < items_.size(); ++index) {
            std::int64_t left = 0;
            std::int64_t top = 0;
            std::int64_t right = 0;
            std::int64_t bottom = 0;
            if (!cells_of(items_[index].box, left, top, right, bottom)) continue;
            const std::size_t reached = static_cast<std::size_t>((right - left) * (bottom - top));
            if (reached > wide_plan_cells) {
                if (pass == 0U) wide_.push_back(static_cast<std::uint32_t>(index));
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

void FramePlanList::compute_levels() {
    levels_ = 0U;
    for (std::size_t index = 0U; index < items_.size(); ++index) {
        const Rect box = items_[index].box;
        std::uint32_t level = 0U;
        std::int64_t left = 0;
        std::int64_t top = 0;
        std::int64_t right = 0;
        std::int64_t bottom = 0;
        if (cells_of(box, left, top, right, bottom)) {
            // The earlier items in the cells the box reaches; each cell's
            // list is ascending, so its scan stops at the item itself.
            for (std::int64_t row = top; row < bottom; ++row) {
                for (std::int64_t column = left; column < right; ++column) {
                    const std::size_t cell = static_cast<std::size_t>(row * columns_ + column);
                    for (std::uint32_t at = cell_first_[cell]; at < cell_first_[cell + 1U]; ++at) {
                        const std::uint32_t other = cell_items_[at];
                        if (other >= index) break;
                        if (items_[other].level + 1U > level && pixels_overlap(items_[other].box, box)) {
                            level = items_[other].level + 1U;
                        }
                    }
                }
            }
            for (const std::uint32_t other : wide_) {
                if (other >= index) break;
                if (items_[other].level + 1U > level && pixels_overlap(items_[other].box, box)) {
                    level = items_[other].level + 1U;
                }
            }
        }
        items_[index].level = level;
        levels_ = std::max(levels_, level + 1U);
    }
}

void FramePlanList::compute_hidden() {
    hidden_ = 0U;
    for (std::size_t index = 0U; index < items_.size(); ++index) {
        PlanItem& item = items_[index];
        item.flags = static_cast<std::uint8_t>(item.flags & ~static_cast<std::uint8_t>(PlanItemFlag::hidden));
        if (item.box.empty() || plan_scope_begin(item.kind) || plan_scope_end(item.kind)) continue;
        // A cover holding the box holds its top-left corner: only the cell
        // of that corner (and the wide items) can hold it.
        std::int64_t left = 0;
        std::int64_t top = 0;
        std::int64_t right = 0;
        std::int64_t bottom = 0;
        const Rect corner{item.box.x, item.box.y, std::min(item.box.width, 1.0e-3),
                          std::min(item.box.height, 1.0e-3)};
        bool hidden = false;
        if (cells_of(corner, left, top, right, bottom)) {
            const std::size_t cell = static_cast<std::size_t>(top * columns_ + left);
            for (std::uint32_t at = cell_first_[cell]; at < cell_first_[cell + 1U] && !hidden; ++at) {
                const std::uint32_t other = cell_items_[at];
                if (other > index && hides(items_[other], item)) hidden = true;
            }
        }
        for (std::size_t at = 0U; at < wide_.size() && !hidden; ++at) {
            const std::uint32_t other = wide_[at];
            if (other > index && hides(items_[other], item)) hidden = true;
        }
        if (!hidden) continue;
        item.flags = static_cast<std::uint8_t>(item.flags | static_cast<std::uint8_t>(PlanItemFlag::hidden));
        ++hidden_;
    }
}

void FramePlanList::select(const std::uint32_t index, std::vector<std::uint32_t>& selected) {
    if (chosen_[index] == stamp_) return;
    chosen_[index] = stamp_;
    selected.push_back(index);
}

void FramePlanList::visit(const std::uint32_t index, const std::span<const Rect> rectangles,
                          std::vector<std::uint32_t>& selected, PlanGatherCounts& counts) {
    if (touched_[index] == stamp_) return;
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
    if (!meets) return;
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
    if (items_.empty()) return;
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
        if (!cells_of(rectangle, left, top, right, bottom)) continue;
        for (std::int64_t row = top; row < bottom; ++row) {
            for (std::int64_t column = left; column < right; ++column) {
                const std::size_t cell = static_cast<std::size_t>(row * columns_ + column);
                for (std::uint32_t at = cell_first_[cell]; at < cell_first_[cell + 1U]; ++at) {
                    visit(cell_items_[at], rectangles, selected, counts);
                }
            }
        }
    }
    for (const std::uint32_t index : wide_) visit(index, rectangles, selected, counts);
    // Every scope around a selected item, and every scope's other end.
    for (std::size_t at = 0U; at < selected.size(); ++at) {
        const PlanItem& item = items_[selected[at]];
        if (item.partner != no_plan_index) select(item.partner, selected);
        if (item.group != no_plan_index) select(item.group, selected);
    }
    std::sort(selected.begin(), selected.end());
}

} // namespace gui_forms::detail
