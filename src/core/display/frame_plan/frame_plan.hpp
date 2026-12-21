#pragma once

// The window's plan (drawing plan, sub-plans 2 and 5): every shown
// picture's list placed in drawing order, one list per plane of the root's
// tree, with window device boxes. Kept beside the kept draw order
// (detail::FrameState::draw_order) and brought up to date by the same triggers:
// a draw order built whole builds the plan whole; a subtree's range
// rewritten in place rewrites the same range of entries here; a picture
// recorded again rewrites its entry's items. The frame is Gather (select
// the plan's items under the painted rectangles, skipping hidden ones)
// then Generate (Painter::draw_frame on the frame batch Gather fills).
//
// One plan item per placed paint item; a picture whose list is empty
// places none, and a control holding no chunk one item that draws nothing
// (`hole`, so that the draw's hole check reaches it). A group of the draw order (a control's content
// effect) is a begin and an end item of its own (`window_group`). Per item,
// kept when anything changed (settle):
// - level: one more than the highest level among the earlier items whose
//   box it overlaps (0 for an item overlapping none);
// - hidden: its box lies wholly inside the covers of a later item of the
//   same innermost group (so outside any group that item is not in, and
//   with no group's composite between the two);
// - order: within a level, by kind, then by colour or source, so that
//   Generate runs alike items together.
// Overlap is found through grids of cells built at each settle: Gather and
// the hidden marks read one over the plan's boxes, the levels two of their
// own over the boxes' whole pixels (small_plan_cells); an item reaching
// more than wide_plan_cells cells of the first is kept in one list every
// query reads.
//
// Coordinates: window device pixels (window logical units times the
// window's scale). A picture's device space is its chunk's own coordinates
// times the device scale it is placed at; it is placed by its device
// origin (PlanPicture::origin).
//
// Owner: the surface root (detail::FrameState::frame_plan), on the root thread.
// The lists it borrows (PlanPicture::list) are read only during the call
// that places them: an item keeps its picture's index, never a pointer.

#include "../paint_list/paint_list.hpp"

#include "gui_forms/display/types/display_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <stxlib/inline_vector.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::detail {

inline constexpr std::uint32_t no_plan_index = 0xffffffffU;
// The grid's cell side in device pixels, and the most cells it holds (a
// larger plan takes larger cells).
inline constexpr double plan_cell_size = 64.0;
inline constexpr std::size_t maximum_plan_cells = 65536U;
// An item reaching more cells than this is kept in the wide list.
inline constexpr std::size_t wide_plan_cells = 256U;
// Settle's levels read two grids of their own over the items' whole-pixel
// boxes: small items (reaching at most small_plan_cells cells of the fine
// grid) in the fine grid, larger ones in a grid of the plan's cell side. A
// fine cell is a quarter of the plan's cell side wide and one device pixel
// high (higher, then wider, past maximum_fine_plan_cells cells), so that a
// crowd of small items (a polygon filled row by row) is read only by the
// items in the same pixel rows near it.
inline constexpr std::size_t small_plan_cells = 64U;
inline constexpr std::size_t maximum_fine_plan_cells = 262144U;
// The deepest groups the plan nests (window groups and pictures' groups and
// shaped clips together); a deeper begin is placed outside every group.
inline constexpr std::size_t maximum_plan_group_depth = 64U;

enum class PlanItemFlag : std::uint8_t {
    hidden = 1U << 0U,
    has_covers = 1U << 1U,
    // A control's entry that holds no chunk for its plane
    // (PlanPicture::missing): one item that draws nothing, so that Gather
    // reaches the control. Under published checking the draw's hole check
    // (SurfaceRoot::check_frame_hole) fails fast on it; in other builds the
    // item draws nothing (no repair).
    hole = 1U << 2U,
    // A begin or an end of the draw order's group (a control's content
    // effect), not of a picture's list.
    window_group = 1U << 3U,
};

struct PlanItem final {
    // What the item may draw, in window device pixels, after its clip; an
    // end takes its begin's box.
    Rect box{};
    // Where it replaces every pixel (has_covers), pixel aligned.
    Rect covers{};
    // The draw order entry it belongs to (its index in its plane's list).
    std::uint32_t entry{no_plan_index};
    // The item's index in its picture's list; no_paint_index for a hole
    // and a window group.
    std::uint32_t paint_index{no_paint_index};
    // A begin: its end; an end: its begin.
    std::uint32_t partner{no_plan_index};
    // The begin of the innermost group or shaped clip it lies in.
    std::uint32_t group{no_plan_index};
    std::uint32_t level{};
    // The key Generate orders a level's items by: kind in the top byte,
    // colour or source below.
    std::uint32_t order{};
    // A hole's is fill (it has no list item: nothing is drawn for it).
    PaintItemKind kind{PaintItemKind::fill};
    PaintPlane plane{PaintPlane::control};
    std::uint8_t flags{};

    [[nodiscard]] constexpr bool hidden() const noexcept {
        return (flags & static_cast<std::uint8_t>(PlanItemFlag::hidden)) != 0U;
    }
    [[nodiscard]] constexpr bool has_covers() const noexcept {
        return (flags & static_cast<std::uint8_t>(PlanItemFlag::has_covers)) != 0U;
    }
    [[nodiscard]] constexpr bool hole() const noexcept {
        return (flags & static_cast<std::uint8_t>(PlanItemFlag::hole)) != 0U;
    }
    [[nodiscard]] constexpr bool window_group() const noexcept {
        return (flags & static_cast<std::uint8_t>(PlanItemFlag::window_group)) != 0U;
    }
};

// Whether `kind` opens or closes a scope (a group or a shaped clip).
[[nodiscard]] constexpr bool plan_scope_begin(const PaintItemKind kind) noexcept {
    return kind == PaintItemKind::begin_group || kind == PaintItemKind::begin_clip_shape;
}
[[nodiscard]] constexpr bool plan_scope_end(const PaintItemKind kind) noexcept {
    return kind == PaintItemKind::end_group || kind == PaintItemKind::end_clip_shape;
}

// What one draw order entry places (SurfaceRoot::plan_picture_of).
enum class PlanPictureKind : std::uint8_t {
    // Nothing: no item.
    none,
    // A control's picture: its list's items, or a hole item.
    picture,
    group_begin,
    group_end,
};

struct PlanPicture final {
    PlanPictureKind kind{PlanPictureKind::none};
    // A picture's list, borrowed for the call; null or empty places no
    // item (a picture draws only its list's items), unless `missing`.
    const PaintList* list{};
    // The entry's control holds no chunk for the entry's plane: one hole
    // item over `box` (PlanItemFlag::hole), and no list.
    bool missing{};
    // Device: a picture's box (what it may draw: its extent within its
    // clip), or a group begin's box (its owner's, grown by the reach).
    Rect box{};
    // Device: the picture's clip (its entry's clip within its visual
    // bounds); a list's items are cut to it.
    Rect clip{};
    // Device: where the picture's device origin lies in the window.
    Point origin{};
    // Device: a group begin's reach beyond its owner's box.
    double reach{};
    // The chunk's generation (DisplayChunk::generation), so that Gather can
    // tell a plan placed from another chunk.
    std::uint64_t generation{};
};

// What one Gather met (FrameDrawCounts): the items it read from the grid,
// the hidden ones among those under the region and their box area in
// device pixels.
struct PlanGatherCounts final {
    std::uint64_t touched{};
    std::uint64_t hidden{};
    double hidden_area{};
};

// A cell of one of settle's level grids while the levels are worked out:
// its newest noted item (a node of PlanLevelGrid::nodes; no_plan_index for
// none) and the highest level among its noted items, plus one (0 for none).
struct PlanLevelCell final {
    std::uint32_t newest{no_plan_index};
    std::uint32_t above{};
};

// An item noted in a level grid's cell, and the node of the item noted in
// that cell before it (no_plan_index for none).
struct PlanLevelNode final {
    std::uint32_t item{};
    std::uint32_t earlier{no_plan_index};
};

// One of settle's level grids: cells `width` by `height` device pixels
// from (left, top). Settle sweeps the items once in drawing order and
// notes each item of the grid's class in the cells its whole-pixel box
// reaches, after its level is known, so that a cell's nodes read newest
// first are its earlier items. The cells are sized once per settle from
// the plane's bounds and the nodes from its items' reach. The large grid
// also keeps, per cell, the highest level of the small items reaching it,
// plus one (small_above): a large box holding a large cell whole takes it
// without walking the fine cells inside.
struct PlanLevelGrid final {
    double left{};
    double top{};
    double width{plan_cell_size};
    double height{plan_cell_size};
    std::int64_t columns{};
    std::int64_t rows{};
    std::vector<PlanLevelCell> cells;
    std::vector<PlanLevelNode> nodes;
    std::vector<std::uint32_t> small_above;

    // The cells `box` reaches, as [left, right) x [top, bottom); false when
    // it reaches none.
    [[nodiscard]] bool cells_of(Rect box, std::int64_t& first_column, std::int64_t& first_row,
                                std::int64_t& end_column, std::int64_t& end_row) const noexcept;
    [[nodiscard]] Rect cell_rect(std::int64_t column, std::int64_t row) const noexcept {
        const Rect rect{left + static_cast<double>(column) * width, top + static_cast<double>(row) * height, width,
                        height};
        return rect;
    }
    // Covers `bounds` with cells `cell_width` by `cell_height`, doubling the
    // height, then the width, while there would be more than `most`.
    void cover(Rect bounds, double cell_width, double cell_height, std::size_t most) noexcept;
};

// One plane's placed items.
class FramePlanList final {
public:
    FramePlanList() = default;
    FramePlanList(const FramePlanList&) = delete;
    FramePlanList& operator=(const FramePlanList&) = delete;
    FramePlanList(FramePlanList&&) noexcept = default;
    FramePlanList& operator=(FramePlanList&&) noexcept = default;
    ~FramePlanList() = default;

    // Places every entry of the plane's list, one picture each, in order.
    void rebuild(std::span<const PlanPicture> pictures, PaintPlane plane);
    // Places entries [first, first + pictures.size()) again; false, changing
    // nothing, when they are not all entries of the plan (the caller builds
    // whole).
    [[nodiscard]] bool replace(std::size_t first, std::span<const PlanPicture> pictures, PaintPlane plane);
    // Brings groups, levels, hidden marks, order and the grid up to date
    // after a rebuild or a replace; nothing when nothing changed.
    void settle();
    [[nodiscard]] bool settled() const noexcept { return settled_; }

    // Gather: into `selected`, ascending, the items whose box meets one of
    // `rectangles` (device) and that are not hidden, with every group and
    // shaped clip around a selected item (begin and end). Counts what it
    // read. The list must be settled.
    void gather(std::span<const Rect> rectangles, std::vector<std::uint32_t>& selected, PlanGatherCounts& counts);

    [[nodiscard]] std::span<const PlanItem> items() const& noexcept {
        return std::span<const PlanItem>(items_.data(), items_.size());
    }
    std::span<const PlanItem> items() const&& = delete;
    [[nodiscard]] const PlanItem& item(std::size_t index) const noexcept { return items_[index]; }
    [[nodiscard]] std::size_t entry_count() const noexcept {
        return entry_first_.empty() ? 0U : entry_first_.size() - 1U;
    }
    // Entry `entry`'s items, [entry_first, entry_end).
    [[nodiscard]] std::uint32_t entry_first(std::size_t entry) const noexcept { return entry_first_[entry]; }
    [[nodiscard]] std::uint32_t entry_end(std::size_t entry) const noexcept { return entry_first_[entry + 1U]; }
    [[nodiscard]] std::uint64_t entry_generation(std::size_t entry) const noexcept {
        return entry_generation_[entry];
    }
    // Whether the list holds a window group (Gather then runs one
    // rectangle at a time, as the draw order's scan does), and the widest
    // group's reach beyond its owner's box (device), which every Gather
    // rectangle is grown by.
    [[nodiscard]] bool has_window_groups() const noexcept { return window_groups_; }
    [[nodiscard]] double maximum_reach() const noexcept { return maximum_reach_; }
    [[nodiscard]] std::size_t hidden_count() const noexcept { return hidden_; }
    // One more than the highest level.
    [[nodiscard]] std::uint32_t level_count() const noexcept { return levels_; }
    // The pairs of items the last settle compared for levels and hidden
    // marks (a cell an item's box holds whole is read as one): a few per
    // item and cell it reaches, however crowded the plan's cells are.
    [[nodiscard]] std::uint64_t settle_checks() const noexcept { return settle_checks_; }
    // The items placed again since the last call (rebuilds and replaces),
    // then zeroed.
    [[nodiscard]] std::uint64_t take_placed() noexcept;
    // The recorded calls the recorder left out of the placed pictures' lists
    // (PaintList::dropped_calls), summed over the entries as last placed.
    [[nodiscard]] std::uint64_t dropped_calls() const noexcept { return dropped_calls_; }

private:
    void place(const PlanPicture& picture, std::uint32_t entry, PaintPlane plane, std::vector<PlanItem>& into) const;
    void link_groups();
    void build_grid();
    void compute_levels();
    void compute_hidden();
    // Settle's levels: the highest level, plus one, among the earlier items
    // of `grid` whose box overlaps `outer` (an item's whole-pixel box), from
    // `level` up, read in the cells `reach` reaches; the same over the fine
    // grid for a large or wide box, through the large grid's small_above
    // where the box holds a large cell whole; and an item's level noted in
    // the cells it reaches (with its node), or a small item's in the large
    // grid's small_above.
    [[nodiscard]] std::uint32_t level_in(const PlanLevelGrid& grid, Rect outer, Rect reach, std::uint32_t level);
    [[nodiscard]] std::uint32_t small_level_under(Rect outer, std::uint32_t level);
    static void note_level(PlanLevelGrid& grid, std::uint32_t item, Rect outer, std::uint32_t level);
    static void note_small_level(PlanLevelGrid& grid, Rect outer, std::uint32_t level);
    // The grid cells `box` reaches, as [left, right) x [top, bottom); false
    // when it reaches none.
    [[nodiscard]] bool cells_of(Rect box, std::int64_t& left, std::int64_t& top, std::int64_t& right,
                                std::int64_t& bottom) const noexcept;
    void select(std::uint32_t index, std::vector<std::uint32_t>& selected);
    // Reads item `index` once per Gather: selects it when its box meets
    // one of `rectangles` and it is not hidden.
    void visit(std::uint32_t index, std::span<const Rect> rectangles, std::vector<std::uint32_t>& selected,
               PlanGatherCounts& counts);

    std::vector<PlanItem> items_;
    // Per entry, its first item; one more than the entries, the last the
    // item count.
    std::vector<std::uint32_t> entry_first_;
    std::vector<std::uint64_t> entry_generation_;
    // Per entry, its picture's list's dropped calls when placed, and their
    // sum (dropped_calls).
    std::vector<std::uint64_t> entry_dropped_calls_;
    std::uint64_t dropped_calls_{};
    // A replace's new items and each new entry's first among them, reused.
    std::vector<PlanItem> scratch_;
    std::vector<std::uint32_t> scratch_first_;
    // The grid: its origin and cell side, its columns and rows, and each
    // cell's items ascending ([cell_first_[c], cell_first_[c + 1]) of
    // cell_items_), beside the wide items.
    double grid_left_{};
    double grid_top_{};
    double cell_{plan_cell_size};
    std::int64_t columns_{};
    std::int64_t rows_{};
    std::vector<std::uint32_t> cell_first_;
    std::vector<std::uint32_t> cell_items_;
    std::vector<std::uint32_t> cell_fill_;
    std::vector<std::uint32_t> wide_;
    // Settle's levels: per item its class (none, small, large or wide) and
    // whole-pixel box, the small items' fine grid and the large items'
    // grid. Its hidden marks: each cell's items holding covers, ascending,
    // and the wide ones.
    std::vector<std::uint8_t> level_class_;
    std::vector<Rect> outer_;
    PlanLevelGrid fine_;
    PlanLevelGrid large_;
    std::vector<std::uint32_t> cover_first_;
    std::vector<std::uint32_t> cover_items_;
    std::vector<std::uint32_t> wide_covers_;
    std::uint64_t settle_checks_{};
    // Gather's marks: an item read (touched_) and selected (chosen_) in the
    // Gather numbered stamp_.
    std::vector<std::uint32_t> touched_;
    std::vector<std::uint32_t> chosen_;
    std::uint32_t stamp_{};
    // link_groups's open groups, innermost last (a push past the depth refuses).
    stxlib::InlineVector<std::uint32_t, maximum_plan_group_depth> open_{};
    std::size_t hidden_{};
    std::uint32_t levels_{};
    std::uint64_t placed_{};
    double maximum_reach_{};
    bool window_groups_{};
    bool settled_{true};
};

// A range of one plane's entries to place again.
struct PlanRange final {
    std::uint8_t plane{};
    std::uint32_t begin{};
    std::uint32_t end{};
};

// The window's plan: a list per plane, the scale it was placed at and what
// is owed.
struct FramePlan final : public LibraryAllocated {
    std::array<FramePlanList, paint_plane_count> lists{};
    double scale{};
    // Owed: every list placed whole, or these ranges.
    bool whole{true};
    std::vector<PlanRange> ranges;
    // Scratch, reused: the entries described for placing, and Gather's
    // device rectangles and selection.
    std::vector<PlanPicture> pictures;
    std::vector<Rect> rectangles;
    std::vector<std::uint32_t> selected;
};

// The order key of `item` in `list` (PlanItem::order).
[[nodiscard]] std::uint32_t plan_order_key(const PaintList& list, const PaintItem& item) noexcept;

} // namespace gui_forms::detail
