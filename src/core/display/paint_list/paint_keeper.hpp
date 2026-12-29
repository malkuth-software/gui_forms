#pragma once

// The keeper (drawing plan, sub-plan 11): a window's kept products and the
// history the keep policy (paint_keep_policy.hpp) reads, consulted by the
// list writer when a picture is written (PaintListWriter::set_keeper).
//
// For each shape, gradient or shadow the writer is given, the keeper finds
// the entry for the same payload at the same device scale and subpixel
// phase (paint_list_compare.hpp's functions, after a hash), counts the
// write, and either answers the product it keeps (made at an earlier write)
// or asks the policy whether to make one now. A product is made by the
// renderer's product maker (PaintProductMaker, installed once by the
// renderer: install_paint_product_maker) into storage the keeper allocates
// for it, and is then shared read-only with every item that names it, so
// that evicting an entry never takes pixels from a list that still draws
// them.
//
// Products are in device pixels, placed on whole device pixels: the item
// that draws one carries an identity map, its box and covers in the
// picture's device space. A coverage product depends on neither colour nor
// translation by whole pixels: the colour is applied when it is blended.
//
// Budget: the bytes of the products held, at most the budget (a share of
// the window's part raster budget, kept_product_budget_for); past it the
// least recently written entries are evicted first, and an item whose
// product does not fit stays a drawing kind. Entries: at most
// maximum_keep_entries (products and the history of items not kept), the
// least recently written dropped first.
//
// Entries sit in slots that never move (a freed slot is reused), linked
// from least to most recently written and chained by hash into buckets,
// so a write finds its entry and an eviction takes the oldest in constant
// time, with no scan of the entries.
//
// Owner: the window (SurfaceRoot), one per window. Root thread only; the
// maker's own scratch is the keeper's. No product is made outside a write.

#include "paint_keep_policy.hpp"
#include "paint_list_writer.hpp"

#include "gui_forms/types/part_raster/part_raster.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace gui_forms::detail {

// Integer device pixels: [left, left + width) by [top, top + height).
struct PaintDeviceBox final {
    std::int64_t left{};
    std::int64_t top{};
    std::uint32_t width{};
    std::uint32_t height{};
};

// The maker's working storage, owned by the keeper and made by the maker
// (PaintProductMaker::make_scratch); what it holds is the maker's.
class PaintProductScratch {
public:
    PaintProductScratch() = default;
    PaintProductScratch(const PaintProductScratch&) = delete;
    PaintProductScratch& operator=(const PaintProductScratch&) = delete;
    PaintProductScratch(PaintProductScratch&&) = delete;
    PaintProductScratch& operator=(PaintProductScratch&&) = delete;
    virtual ~PaintProductScratch() = default;
};

// The renderer's generators, as the keeper calls them: each writes one
// product of the payload drawn under `map` (axis aligned) into storage the
// keeper allocated for `box` (its device pixels), and answers false, its
// storage then unspecified and discarded, when it cannot (the item then
// stays a drawing kind). The core knows no renderer, so the renderer that
// draws the window installs its maker (the Skia adapter's runs stx_skia's
// generators, paint_product_maker_skia.cpp); with none installed nothing is
// kept. A maker holds no state of its own: it may be shared by every
// window, and is called on one root thread at a time with that keeper's
// scratch.
class PaintProductMaker {
public:
    PaintProductMaker() = default;
    PaintProductMaker(const PaintProductMaker&) = delete;
    PaintProductMaker& operator=(const PaintProductMaker&) = delete;
    PaintProductMaker(PaintProductMaker&&) = delete;
    PaintProductMaker& operator=(PaintProductMaker&&) = delete;
    virtual ~PaintProductMaker() = default;

    [[nodiscard]] virtual std::unique_ptr<PaintProductScratch> make_scratch() const = 0;
    // A shape's coverage (its fill, or its stroke) into `mask`, sized for
    // `box` (one byte per device pixel, rows `mask.stride` apart).
    [[nodiscard]] virtual bool shape_coverage(const ShapePayload& shape, const PaintMap& map,
                                              const PaintDeviceBox& box, PaintProductScratch& scratch,
                                              CoverageMask& mask) const = 0;
    // A shadow's blurred coverage (outer, or inset cut by its outline).
    [[nodiscard]] virtual bool shadow_coverage(const ShadowPayload& shadow, const PaintMap& map,
                                               const PaintDeviceBox& box, PaintProductScratch& scratch,
                                               CoverageMask& mask) const = 0;
    // A gradient's premultiplied pixels within its outline's coverage, into
    // `raster` (box.width x box.height).
    [[nodiscard]] virtual bool gradient_pixels(const GradientPayload& gradient, const PaintMap& map,
                                               const PaintDeviceBox& box, PaintProductScratch& scratch,
                                               PartRaster& raster) const = 0;
};

// The maker the renderer installed, or null. Installed once per process,
// before the first window paints (SkiaRaster's constructor); a later
// install of another maker replaces it for keepers made afterwards.
void install_paint_product_maker(const PaintProductMaker* maker) noexcept;
[[nodiscard]] const PaintProductMaker* installed_paint_product_maker() noexcept;

// Tools only (the kernel lab's corpus capture: paint_profile_workload with
// GUI_FORMS_FRAME_CORPUS set); the library never sets it. While set, every
// keeper keeps and hands out nothing (counted as drawn), so shapes,
// gradients and shadows are written as their own kinds and reach the
// corpus as such rather than as coverage or pixels. Any thread; read at
// each write.
void set_paint_keeping_suspended(bool suspended) noexcept;
[[nodiscard]] bool paint_keeping_suspended() noexcept;

// The keeper's budget for a window of `client_size` logical units at
// `scale`: a quarter of its part raster budget (raster_cache_budget_for),
// at least minimum_kept_product_budget_bytes.
inline constexpr std::size_t minimum_kept_product_budget_bytes = 2U * 1024U * 1024U;
[[nodiscard]] std::size_t kept_product_budget_for(Size client_size, double scale) noexcept;

// What a write yields: a kept product, or none (the item stays a drawing
// kind).
struct KeptPaintProduct final {
    enum class Form : std::uint8_t { none, coverage, pixels };
    Form form{Form::none};
    // Its device pixels, in the picture's device space.
    Rect device_bounds{};
    std::shared_ptr<const CoverageMask> mask{};
    std::shared_ptr<const PartRaster> raster{};

    [[nodiscard]] bool kept() const noexcept { return form != Form::none; }
};

// The keeper's counts since it was made (drawing plan sub-plan 12 reads
// them beside the frame's).
struct PaintKeeperCounts final {
    // Products made, and writes answered by a product made earlier.
    std::uint64_t made{};
    std::uint64_t reused{};
    // Writes the policy left a drawing kind, writes refused for the budget
    // or a maker's failure, and entries evicted.
    std::uint64_t drawn{};
    std::uint64_t refused{};
    std::uint64_t evicted{};
};

class PaintKeeper final {
public:
    static constexpr std::size_t maximum_keep_entries = 512U;

    // A keeper with the maker installed now, holding at most `budget_bytes`.
    explicit PaintKeeper(std::size_t budget_bytes);
    // With `maker` (null keeps nothing), for tests and offscreen windows.
    PaintKeeper(std::size_t budget_bytes, const PaintProductMaker* maker);
    PaintKeeper(const PaintKeeper&) = delete;
    PaintKeeper& operator=(const PaintKeeper&) = delete;
    PaintKeeper(PaintKeeper&&) = delete;
    PaintKeeper& operator=(PaintKeeper&&) = delete;
    ~PaintKeeper();

    // A new budget (a resize or a scale change); evicts down to it.
    void set_budget(std::size_t budget_bytes) noexcept;
    [[nodiscard]] std::size_t budget() const noexcept { return budget_; }
    [[nodiscard]] std::size_t bytes() const noexcept { return bytes_; }
    [[nodiscard]] std::size_t entries() const noexcept { return live_; }
    [[nodiscard]] const PaintKeeperCounts& counts() const noexcept { return counts_; }

    // A write: what the item written under `placement` over `bounds` (the
    // writer's own arguments) is yielded as. Counts the write.
    [[nodiscard]] KeptPaintProduct keep_shape(const PaintPlacement& placement, Rect bounds, const ShapePayload& shape);
    [[nodiscard]] KeptPaintProduct keep_gradient(const PaintPlacement& placement, Rect bounds,
                                                 const GradientPayload& gradient);
    [[nodiscard]] KeptPaintProduct keep_shadow(const PaintPlacement& placement, Rect bounds,
                                               const ShadowPayload& shadow);
    // Whether a product is kept for this shadow already (the presenter
    // writes such a command's product directly): counts nothing.
    [[nodiscard]] bool holds_shadow(const PaintPlacement& placement, Rect bounds, const ShadowPayload& shadow) const;
    [[nodiscard]] bool holds_gradient(const PaintPlacement& placement, Rect bounds,
                                      const GradientPayload& gradient) const;
    [[nodiscard]] bool holds_shape(const PaintPlacement& placement, Rect bounds, const ShapePayload& shape) const;

    // Drops every entry (a theme or scale change makes them unreachable).
    void clear() noexcept;
    // Memory was refused (SurfaceRoot's pressure hook): evicts, least
    // recently used first, down to minimum_kept_product_budget_bytes; the
    // budget is unchanged.
    void yield_to_pressure() noexcept;

private:
    // Where an item lands: its device box (rounded out to whole pixels) and
    // what its product depends on there: the map's scale and the fraction
    // of a pixel its translation leaves.
    struct Landing final {
        PaintDeviceBox box{};
        double scale_x{};
        double scale_y{};
        double phase_x{};
        double phase_y{};
        // Whole device pixels the map's translation moves the item.
        std::int64_t whole_x{};
        std::int64_t whole_y{};
        bool valid{};
    };
    static constexpr std::uint32_t no_slot = 0xFFFFFFFFU;
    // Buckets: a power of two, at least twice maximum_keep_entries.
    static constexpr std::size_t bucket_count = 1024U;
    struct Entry final {
        PaintItemKind kind{PaintItemKind::shape};
        std::uint64_t hash{};
        double scale_x{};
        double scale_y{};
        double phase_x{};
        double phase_y{};
        // The box at whole translation 0: a product found again under
        // another whole translation is moved, not made.
        PaintDeviceBox box{};
        ShapePayload shape{};
        GradientPayload gradient{};
        ShadowPayload shadow{};
        std::uint32_t times_written{};
        std::uint64_t last_written{};
        std::shared_ptr<const CoverageMask> mask{};
        std::shared_ptr<const PartRaster> raster{};
        std::size_t bytes{};
        // Links (slot numbers, no_slot at the ends): the next older and
        // newer live entries by last write, and the next slot in the same
        // bucket (in the free chain while the slot is free).
        std::uint32_t older{no_slot};
        std::uint32_t newer{no_slot};
        std::uint32_t chain{no_slot};
    };

    [[nodiscard]] static Landing land(const PaintPlacement& placement, Rect bounds) noexcept;
    [[nodiscard]] std::size_t find(PaintItemKind kind, std::uint64_t hash, const Landing& landing,
                                   const ShapePayload* shape, const GradientPayload* gradient,
                                   const ShadowPayload* shadow) const noexcept;
    [[nodiscard]] std::size_t claim(PaintItemKind kind, std::uint64_t hash, const Landing& landing);
    [[nodiscard]] KeptPaintProduct answer(const Entry& entry, const Landing& landing) const noexcept;
    [[nodiscard]] KeptPaintProduct decide_and_make(std::size_t index, const Landing& landing,
                                                   std::uint64_t regeneration_units, bool blurred,
                                                   const PaintMap& map);
    [[nodiscard]] std::size_t make_room(std::size_t bytes, std::size_t spared, bool entry_needed) noexcept;
    void erase(std::size_t index) noexcept;
    // Marks a write of the entry at `index`: newest in the order.
    void touch(std::size_t index) noexcept;
    void unlink_order(std::uint32_t slot) noexcept;
    void link_newest(std::uint32_t slot) noexcept;
    [[nodiscard]] PaintProductScratch* scratch();

    const PaintProductMaker* maker_{};
    std::unique_ptr<PaintProductScratch> scratch_;
    std::vector<Entry> entries_;
    std::size_t budget_{};
    std::size_t bytes_{};
    std::uint64_t serial_{};
    PaintKeeperCounts counts_{};
    std::array<std::uint32_t, bucket_count> buckets_{};
    std::uint32_t oldest_{no_slot};
    std::uint32_t newest_{no_slot};
    std::uint32_t free_{no_slot};
    std::size_t live_{};
};

// The hashes the keeper finds entries by (geometry, stops, blur; never a
// coverage product's colour).
[[nodiscard]] std::uint64_t shape_coverage_hash(const ShapePayload& shape) noexcept;
[[nodiscard]] std::uint64_t gradient_hash(const GradientPayload& gradient) noexcept;
[[nodiscard]] std::uint64_t shadow_coverage_hash(const ShadowPayload& shadow) noexcept;

} // namespace gui_forms::detail
