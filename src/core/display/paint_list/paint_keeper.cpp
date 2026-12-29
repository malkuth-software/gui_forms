#include "paint_keeper.hpp"

#include "paint_list_compare.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/engine/part_table/engine_part_table.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <new>
#include <utility>

// The keeper (paint_keeper.hpp).

namespace gui_forms::detail {
namespace {

constexpr std::size_t no_entry = std::numeric_limits<std::size_t>::max();

// The installed maker: written once by the renderer, read by every window's
// keeper when it is made.
std::atomic<const PaintProductMaker*> installed_maker{nullptr};
std::atomic<bool> keeping_suspended{false};

// FNV-1a over 64-bit words.
class KeepHash final {
public:
    void add(const std::uint64_t word) noexcept {
        value_ = (value_ ^ word) * 1099511628211ULL;
    }
    void add(const double value) noexcept { add(std::bit_cast<std::uint64_t>(value)); }
    void add(const Point point) noexcept {
        add(point.x);
        add(point.y);
    }
    void add(const Rect rect) noexcept {
        add(rect.x);
        add(rect.y);
        add(rect.width);
        add(rect.height);
    }
    void add(const PaintCornerRadii radii) noexcept {
        add(radii.top_left);
        add(radii.top_right);
        add(radii.bottom_right);
        add(radii.bottom_left);
    }
    void add(const Color color) noexcept {
        const std::uint64_t word = (static_cast<std::uint64_t>(color.red) << 24U) |
                                   (static_cast<std::uint64_t>(color.green) << 16U) |
                                   (static_cast<std::uint64_t>(color.blue) << 8U) |
                                   static_cast<std::uint64_t>(color.alpha);
        add(word);
    }
    void add_geometry(const PaintGeometry& geometry) noexcept {
        add(static_cast<std::uint64_t>(geometry.outline));
        add(geometry.rect);
        add(geometry.radii);
        add(geometry.from);
        add(geometry.to);
        add(static_cast<std::uint64_t>(geometry.fill_rule));
        const PaintPathView path = geometry.path();
        add(static_cast<std::uint64_t>(path.verbs.size()));
        for (const PaintPathVerb verb : path.verbs) {
            add(static_cast<std::uint64_t>(verb));
        }
        for (const Point& point : path.points) {
            add(point);
        }
    }
    [[nodiscard]] std::uint64_t value() const noexcept { return value_; }

private:
    std::uint64_t value_{14695981039346656037ULL};
};

[[nodiscard]] std::size_t checked_area_bytes(const std::uint32_t width, const std::uint32_t height,
                                             const std::size_t bytes_per_pixel) noexcept {
    const std::size_t area = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (area != 0U && bytes_per_pixel > std::numeric_limits<std::size_t>::max() / area) {
        return std::numeric_limits<std::size_t>::max();
    }
    return area * bytes_per_pixel;
}

} // namespace

void install_paint_product_maker(const PaintProductMaker* const maker) noexcept {
    installed_maker.store(maker, std::memory_order_release);
}

const PaintProductMaker* installed_paint_product_maker() noexcept {
    const PaintProductMaker* const maker = installed_maker.load(std::memory_order_acquire);
    return maker;
}

void set_paint_keeping_suspended(const bool suspended) noexcept {
    keeping_suspended.store(suspended, std::memory_order_release);
}

bool paint_keeping_suspended() noexcept {
    return keeping_suspended.load(std::memory_order_acquire);
}

std::size_t kept_product_budget_for(const Size client_size, const double scale) noexcept {
    const std::size_t share = raster_cache_budget_for(client_size, scale) / 4U;
    const std::size_t budget = std::max(share, minimum_kept_product_budget_bytes);
    return budget;
}

std::uint64_t shape_coverage_hash(const ShapePayload& shape) noexcept {
    KeepHash hash;
    hash.add(static_cast<std::uint64_t>(PaintItemKind::shape));
    hash.add_geometry(shape.geometry);
    hash.add(static_cast<std::uint64_t>(shape.stroked ? 1U : 0U));
    if (shape.stroked) {
        const StrokeStyle& stroke = shape.stroke;
        hash.add(stroke.width);
        hash.add(static_cast<std::uint64_t>(stroke.join));
        hash.add(stroke.miter_limit);
        hash.add(static_cast<std::uint64_t>(stroke.cap));
        hash.add(static_cast<std::uint64_t>(stroke.dash_count));
        for (const double dash : stroke.dashes) {
            hash.add(dash);
        }
        hash.add(stroke.dash_phase);
        hash.add(stroke.trim.start);
        hash.add(stroke.trim.end);
        hash.add(stroke.trim.offset);
    }
    return hash.value();
}

std::uint64_t gradient_hash(const GradientPayload& gradient) noexcept {
    KeepHash hash;
    hash.add(static_cast<std::uint64_t>(PaintItemKind::gradient));
    hash.add_geometry(gradient.geometry);
    hash.add(static_cast<std::uint64_t>(gradient.gradient));
    hash.add(gradient.start);
    hash.add(gradient.end);
    hash.add(gradient.radius);
    hash.add(gradient.radii.width);
    hash.add(gradient.radii.height);
    hash.add(gradient.focal_radius);
    hash.add(static_cast<std::uint64_t>(gradient.spread));
    for (const GradientStop& stop : gradient.stops) {
        hash.add(stop.offset);
        hash.add(stop.color);
    }
    return hash.value();
}

std::uint64_t shadow_coverage_hash(const ShadowPayload& shadow) noexcept {
    KeepHash hash;
    hash.add(static_cast<std::uint64_t>(PaintItemKind::shadow));
    hash.add(shadow.rect);
    hash.add(shadow.radii);
    hash.add(shadow.offset);
    hash.add(shadow.blur);
    hash.add(shadow.spread);
    hash.add(static_cast<std::uint64_t>(shadow.inset ? 1U : 0U));
    return hash.value();
}

PaintKeeper::PaintKeeper(const std::size_t budget_bytes)
    : PaintKeeper(budget_bytes, installed_paint_product_maker()) {}

PaintKeeper::PaintKeeper(const std::size_t budget_bytes, const PaintProductMaker* const maker)
    : maker_(maker), budget_(budget_bytes) {
    buckets_.fill(no_slot);
}

PaintKeeper::~PaintKeeper() = default;

void PaintKeeper::set_budget(const std::size_t budget_bytes) noexcept {
    budget_ = budget_bytes;
    static_cast<void>(make_room(0U, no_entry, false));
}

void PaintKeeper::yield_to_pressure() noexcept {
    const std::size_t kept = budget_;
    budget_ = std::min(budget_, minimum_kept_product_budget_bytes);
    static_cast<void>(make_room(0U, no_entry, false));
    budget_ = kept;
}

void PaintKeeper::clear() noexcept {
    entries_.clear();
    buckets_.fill(no_slot);
    oldest_ = no_slot;
    newest_ = no_slot;
    free_ = no_slot;
    live_ = 0U;
    bytes_ = 0U;
}

PaintProductScratch* PaintKeeper::scratch() {
    if (!scratch_ && maker_ != nullptr) {
        scratch_ = (*maker_).make_scratch();
    }
    return scratch_.get();
}

PaintKeeper::Landing PaintKeeper::land(const PaintPlacement& placement, const Rect bounds) noexcept {
    Landing landing{};
    const PaintMap& map = placement.map;
    if (!map.finite() || !map.axis_aligned() || !valid_paint_rect(bounds) || bounds.empty()) {
        return landing;
    }
    const Rect mapped = map.bounds_of(bounds);
    const double left = std::floor(mapped.x);
    const double top = std::floor(mapped.y);
    const double right = std::ceil(mapped.right());
    const double bottom = std::ceil(mapped.bottom());
    const double most_side = 32768.0;
    if (!(right > left) || !(bottom > top) || right - left > most_side || bottom - top > most_side) {
        return landing;
    }
    landing.whole_x = gui_forms::detail::saturating_cast<std::int64_t>(std::floor(map.e));
    landing.whole_y = gui_forms::detail::saturating_cast<std::int64_t>(std::floor(map.f));
    landing.phase_x = map.e - std::floor(map.e);
    landing.phase_y = map.f - std::floor(map.f);
    landing.scale_x = map.a;
    landing.scale_y = map.d;
    landing.box.left = gui_forms::detail::saturating_cast<std::int64_t>(left) - landing.whole_x;
    landing.box.top = gui_forms::detail::saturating_cast<std::int64_t>(top) - landing.whole_y;
    landing.box.width = gui_forms::detail::saturating_cast<std::uint32_t>(right - left);
    landing.box.height = gui_forms::detail::saturating_cast<std::uint32_t>(bottom - top);
    landing.valid = true;
    return landing;
}

std::size_t PaintKeeper::find(const PaintItemKind kind, const std::uint64_t hash, const Landing& landing,
                              const ShapePayload* const shape, const GradientPayload* const gradient,
                              const ShadowPayload* const shadow) const noexcept {
    std::uint32_t slot = buckets_[static_cast<std::size_t>(hash) & (bucket_count - 1U)];
    while (slot != no_slot) {
        const Entry& entry = entries_[slot];
        const bool landed = entry.kind == kind && entry.hash == hash && entry.scale_x == landing.scale_x &&
                            entry.scale_y == landing.scale_y && entry.phase_x == landing.phase_x &&
                            entry.phase_y == landing.phase_y;
        if (landed) {
            bool same = false;
            if (shape != nullptr) {
                same = same_shape_coverage(entry.shape, *shape);
            }
            if (gradient != nullptr) {
                same = same_gradient_payload(entry.gradient, *gradient);
            }
            if (shadow != nullptr) {
                same = same_shadow_coverage(entry.shadow, *shadow);
            }
            if (same) {
                return slot;
            }
        }
        slot = entry.chain;
    }
    return no_entry;
}

void PaintKeeper::unlink_order(const std::uint32_t slot) noexcept {
    Entry& entry = entries_[slot];
    if (entry.older != no_slot) {
        entries_[entry.older].newer = entry.newer;
    } else {
        oldest_ = entry.newer;
    }
    if (entry.newer != no_slot) {
        entries_[entry.newer].older = entry.older;
    } else {
        newest_ = entry.older;
    }
    entry.older = no_slot;
    entry.newer = no_slot;
}

void PaintKeeper::link_newest(const std::uint32_t slot) noexcept {
    Entry& entry = entries_[slot];
    entry.older = newest_;
    entry.newer = no_slot;
    if (newest_ != no_slot) {
        entries_[newest_].newer = slot;
    } else {
        oldest_ = slot;
    }
    newest_ = slot;
}

void PaintKeeper::touch(const std::size_t index) noexcept {
    const std::uint32_t slot = static_cast<std::uint32_t>(index);
    entries_[index].last_written = ++serial_;
    if (newest_ == slot) {
        return;
    }
    unlink_order(slot);
    link_newest(slot);
}

// Frees the slot: its products and payloads released, the slot unlinked
// from the order and its bucket and put on the free chain.
void PaintKeeper::erase(const std::size_t index) noexcept {
    const std::uint32_t slot = static_cast<std::uint32_t>(index);
    bytes_ = bytes_ - entries_[index].bytes;
    unlink_order(slot);
    std::uint32_t* link = &buckets_[static_cast<std::size_t>(entries_[index].hash) & (bucket_count - 1U)];
    while (*link != slot) {
        link = &entries_[*link].chain;
    }
    *link = entries_[index].chain;
    entries_[index] = Entry{};
    entries_[index].chain = free_;
    free_ = slot;
    live_ = live_ - 1U;
    ++counts_.evicted;
}

// Evicts the least recently written entries, never `spared`, until `bytes`
// more fit the budget and, when `entry_needed`, one entry more fits the
// bound. Slots do not move: answers `spared` (no_entry when none was
// spared, or nothing could be evicted for it).
std::size_t PaintKeeper::make_room(const std::size_t bytes, const std::size_t spared,
                                   const bool entry_needed) noexcept {
    for (;;) {
        const bool fits = bytes <= budget_ && bytes_ <= budget_ - bytes;
        const bool counted = !entry_needed || live_ < maximum_keep_entries;
        if (fits && counted) {
            break;
        }
        std::uint32_t oldest = oldest_;
        if (oldest != no_slot && oldest == spared) {
            oldest = entries_[oldest].newer;
        }
        if (oldest == no_slot) {
            break;
        }
        erase(oldest);
    }
    return spared;
}

std::size_t PaintKeeper::claim(const PaintItemKind kind, const std::uint64_t hash, const Landing& landing) {
    if (live_ >= maximum_keep_entries) {
        static_cast<void>(make_room(0U, no_entry, true));
    }
    std::uint32_t slot = free_;
    if (slot != no_slot) {
        free_ = entries_[slot].chain;
    } else {
        entries_.emplace_back();
        slot = static_cast<std::uint32_t>(entries_.size() - 1U);
    }
    Entry& entry = entries_[slot];
    entry.kind = kind;
    entry.hash = hash;
    entry.scale_x = landing.scale_x;
    entry.scale_y = landing.scale_y;
    entry.phase_x = landing.phase_x;
    entry.phase_y = landing.phase_y;
    entry.box = landing.box;
    std::uint32_t& bucket = buckets_[static_cast<std::size_t>(hash) & (bucket_count - 1U)];
    entry.chain = bucket;
    bucket = slot;
    entry.last_written = ++serial_;
    link_newest(slot);
    live_ = live_ + 1U;
    return slot;
}

KeptPaintProduct PaintKeeper::answer(const Entry& entry, const Landing& landing) const noexcept {
    KeptPaintProduct product{};
    product.device_bounds = Rect{static_cast<double>(entry.box.left + landing.whole_x),
                                 static_cast<double>(entry.box.top + landing.whole_y),
                                 static_cast<double>(entry.box.width), static_cast<double>(entry.box.height)};
    if (entry.mask) {
        product.form = KeptPaintProduct::Form::coverage;
        product.mask = entry.mask;
    } else if (entry.raster) {
        product.form = KeptPaintProduct::Form::pixels;
        product.raster = entry.raster;
    }
    return product;
}

KeptPaintProduct PaintKeeper::decide_and_make(const std::size_t index, const Landing& landing,
                                              const std::uint64_t regeneration_units, const bool blurred,
                                              const PaintMap& map) {
    const KeptPaintProduct none{};
    Entry& candidate = entries_[index];
    const bool pixels = candidate.kind == PaintItemKind::gradient;
    const std::size_t product_bytes = checked_area_bytes(landing.box.width, landing.box.height, pixels ? 4U : 1U);
    PaintKeepInputs inputs{};
    inputs.kind = candidate.kind;
    // land() admits only maps that keep rectangles; simple shapes were
    // turned away before (keep_shape).
    inputs.simple_outline = false;
    inputs.axis_aligned = true;
    inputs.blurred = blurred;
    inputs.device_pixels = static_cast<std::uint64_t>(landing.box.width) * static_cast<std::uint64_t>(landing.box.height);
    inputs.regeneration_units = regeneration_units;
    inputs.times_written = candidate.times_written;
    inputs.product_bytes = product_bytes;
    // What the budget holds once older entries are evicted: all of it.
    inputs.budget_left = budget_;
    candidate.times_written = candidate.times_written + 1U;
    touch(index);
    if (decide_paint_keep(inputs) == PaintKeepDecision::draw) {
        ++counts_.drawn;
        return none;
    }
    PaintProductScratch* const work = scratch();
    if (maker_ == nullptr || work == nullptr) {
        ++counts_.refused;
        return none;
    }
    const std::size_t room = make_room(product_bytes, index, false);
    if (room == no_entry || bytes_ > budget_ || product_bytes > budget_ - bytes_) {
        ++counts_.refused;
        return none;
    }
    Entry& entry = entries_[room];
    // The product is made at whole translation 0: the map keeps only the
    // fraction of a pixel its translation leaves.
    PaintMap placed = map;
    placed.e = map.e - static_cast<double>(landing.whole_x);
    placed.f = map.f - static_cast<double>(landing.whole_y);
    bool made = false;
    try {
        if (pixels) {
            const DeviceExtent extent{landing.box.width, landing.box.height};
            std::shared_ptr<PartRaster> raster = PartRaster::create(extent, DeviceScale{landing.scale_x});
            if (raster) {
                made = (*maker_).gradient_pixels(entry.gradient, placed, landing.box, *work, *raster);
                if (made) {
                    (*raster).record_opacity();
                    entry.raster = std::move(raster);
                }
            }
        } else {
            CoverageMask mask{};
            mask.width = static_cast<std::int32_t>(landing.box.width);
            mask.height = static_cast<std::int32_t>(landing.box.height);
            mask.stride = static_cast<std::int32_t>(landing.box.width);
            mask.coverage.assign(product_bytes, 0U);
            if (entry.kind == PaintItemKind::shadow) {
                made = (*maker_).shadow_coverage(entry.shadow, placed, landing.box, *work, mask);
            } else {
                made = (*maker_).shape_coverage(entry.shape, placed, landing.box, *work, mask);
            }
            if (made) {
                entry.mask = gui_forms::detail::make_library_shared<const CoverageMask>(std::move(mask));
            }
        }
    } catch (const std::bad_alloc&) {
        // No product: the item stays a drawing kind, the entry its history.
        made = false;
    }
    if (!made) {
        ++counts_.refused;
        return none;
    }
    entry.bytes = product_bytes;
    bytes_ = bytes_ + product_bytes;
    ++counts_.made;
    const KeptPaintProduct product = answer(entry, landing);
    return product;
}

KeptPaintProduct PaintKeeper::keep_shape(const PaintPlacement& placement, const Rect bounds, const ShapePayload& shape) {
    const KeptPaintProduct none{};
    if (maker_ == nullptr) {
        return none;
    }
    if (paint_keeping_suspended()) {
        ++counts_.drawn;
        return none;
    }
    const Landing landing = land(placement, bounds);
    if (!landing.valid || simple_shape(shape)) {
        ++counts_.drawn;
        return none;
    }
    const std::uint64_t hash = shape_coverage_hash(shape);
    std::size_t index = find(PaintItemKind::shape, hash, landing, &shape, nullptr, nullptr);
    if (index != no_entry && entries_[index].mask) {
        touch(index);
        Entry& kept = entries_[index];
        kept.times_written = kept.times_written + 1U;
        ++counts_.reused;
        return answer(kept, landing);
    }
    if (index == no_entry) {
        index = claim(PaintItemKind::shape, hash, landing);
        entries_[index].shape = shape;
    }
    const std::uint64_t pixels = static_cast<std::uint64_t>(landing.box.width) * landing.box.height;
    const std::uint64_t units = shape_regeneration_units(shape, pixels, landing.box.height);
    const KeptPaintProduct product = decide_and_make(index, landing, units, false, placement.map);
    return product;
}

KeptPaintProduct PaintKeeper::keep_gradient(const PaintPlacement& placement, const Rect bounds,
                                            const GradientPayload& gradient) {
    const KeptPaintProduct none{};
    if (maker_ == nullptr) {
        return none;
    }
    if (paint_keeping_suspended()) {
        ++counts_.drawn;
        return none;
    }
    const Landing landing = land(placement, bounds);
    if (!landing.valid) {
        ++counts_.drawn;
        return none;
    }
    const std::uint64_t hash = gradient_hash(gradient);
    std::size_t index = find(PaintItemKind::gradient, hash, landing, nullptr, &gradient, nullptr);
    if (index != no_entry && entries_[index].raster) {
        touch(index);
        Entry& kept = entries_[index];
        kept.times_written = kept.times_written + 1U;
        ++counts_.reused;
        return answer(kept, landing);
    }
    if (index == no_entry) {
        index = claim(PaintItemKind::gradient, hash, landing);
        entries_[index].gradient = gradient;
    }
    const std::uint64_t pixels = static_cast<std::uint64_t>(landing.box.width) * landing.box.height;
    const std::uint64_t units = gradient_regeneration_units(gradient, pixels, landing.box.height);
    const KeptPaintProduct product = decide_and_make(index, landing, units, false, placement.map);
    return product;
}

KeptPaintProduct PaintKeeper::keep_shadow(const PaintPlacement& placement, const Rect bounds,
                                          const ShadowPayload& shadow) {
    const KeptPaintProduct none{};
    if (maker_ == nullptr) {
        return none;
    }
    if (paint_keeping_suspended()) {
        ++counts_.drawn;
        return none;
    }
    const Landing landing = land(placement, bounds);
    if (!landing.valid) {
        ++counts_.drawn;
        return none;
    }
    const std::uint64_t hash = shadow_coverage_hash(shadow);
    std::size_t index = find(PaintItemKind::shadow, hash, landing, nullptr, nullptr, &shadow);
    if (index != no_entry && entries_[index].mask) {
        touch(index);
        Entry& kept = entries_[index];
        kept.times_written = kept.times_written + 1U;
        ++counts_.reused;
        return answer(kept, landing);
    }
    if (index == no_entry) {
        index = claim(PaintItemKind::shadow, hash, landing);
        entries_[index].shadow = shadow;
    }
    const std::uint64_t pixels = static_cast<std::uint64_t>(landing.box.width) * landing.box.height;
    const std::uint64_t units = shadow_regeneration_units(shadow, pixels);
    const KeptPaintProduct product = decide_and_make(index, landing, units, shadow.blur > 0.0, placement.map);
    return product;
}

bool PaintKeeper::holds_shape(const PaintPlacement& placement, const Rect bounds, const ShapePayload& shape) const {
    const Landing landing = land(placement, bounds);
    if (!landing.valid || paint_keeping_suspended()) {
        return false;
    }
    const std::size_t index = find(PaintItemKind::shape, shape_coverage_hash(shape), landing, &shape, nullptr, nullptr);
    const bool held = index != no_entry && entries_[index].mask != nullptr;
    return held;
}

bool PaintKeeper::holds_gradient(const PaintPlacement& placement, const Rect bounds,
                                 const GradientPayload& gradient) const {
    const Landing landing = land(placement, bounds);
    if (!landing.valid || paint_keeping_suspended()) {
        return false;
    }
    const std::size_t index = find(PaintItemKind::gradient, gradient_hash(gradient), landing, nullptr, &gradient, nullptr);
    const bool held = index != no_entry && entries_[index].raster != nullptr;
    return held;
}

bool PaintKeeper::holds_shadow(const PaintPlacement& placement, const Rect bounds, const ShadowPayload& shadow) const {
    const Landing landing = land(placement, bounds);
    if (!landing.valid || paint_keeping_suspended()) {
        return false;
    }
    const std::size_t index = find(PaintItemKind::shadow, shadow_coverage_hash(shadow), landing, nullptr, nullptr, &shadow);
    const bool held = index != no_entry && entries_[index].mask != nullptr;
    return held;
}

} // namespace gui_forms::detail
