#include "../../collections/bounded.hpp"
#include "../../allocation/process_scope/process_lock.hpp"
#include "../../collections/array.hpp"
#include "stock_icon_cache.hpp"

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/engine/recording/recording_services.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/resources/stock_icons/stock_alert_icon.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/types/painter/painter.hpp"
#include "gui_forms/window/window.hpp"
#include "stxlib/rounding.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <stxlib/threads.hpp>
#include <stxlib/casts.hpp>
#include <stxlib/vector.hpp>
#include <stxlib/optional.hpp>
#include <utility>
#include <vector>

namespace gui_forms {
namespace {

// The most entries of each kind the cache keeps.
constexpr std::size_t maximum_cached_coverage = 512U;
constexpr std::size_t maximum_cached_rasters = 512U;

struct CoverageEntry final {
    // Held so that the address the entry is found by cannot be reused while
    // the entry lives.
    std::shared_ptr<const StockIconVectors> vectors;
    std::uint32_t side;
    std::vector<std::uint8_t> coverage;
};

struct RasterEntry final {
    std::shared_ptr<const StockIconVectors> vectors;
    std::uint32_t side;
    double scale;
    Color colour;
    std::shared_ptr<const PartRaster> raster;
};

// An entry retains its vectors, so their address is stable until eviction.
// Fold the pointer above its alignment bits and mix all four channels.
// Equality still uses the whole key, including the exact scale.
using IconBucket = stx::Index<512>;

IconBucket icon_bucket(const StockIconVectors* vectors, std::uint32_t side, Color colour = {}) noexcept {
    const std::uint64_t rgba = (static_cast<std::uint64_t>(colour.red) << 24U) |
        (static_cast<std::uint64_t>(colour.green) << 16U) |
        (static_cast<std::uint64_t>(colour.blue) << 8U) | colour.alpha;
    const std::uint64_t address = stxlib::address_value(vectors);
    const std::uint64_t key = (address >> 4U) ^ (address >> 19U) ^ rgba ^ (rgba >> 8U) ^
                              (rgba >> 16U) ^ (rgba >> 24U) ^ side;
    return IconBucket::wrapped(static_cast<std::size_t>(key));
}

// Fixed index, lazy payload storage. Links are slot + 1, zero terminates
// a chain. A hit never changes insertion order. At capacity only the
// oldest slot changes, without relocating the other shared owners.
template<class Entry, std::size_t Capacity>
class IconTable final {
public:
    [[nodiscard]] std::size_t size() const noexcept { return entries_.count(); }
    [[nodiscard]] std::uint16_t first(const IconBucket bucket) const noexcept { return heads_[bucket]; }
    [[nodiscard]] std::uint16_t next(std::uint16_t link) const noexcept { return links_[slot_of(link)]; }
    [[nodiscard]] const Entry& at(std::uint16_t link) const noexcept { return entries_[link - 1U]; }

    const Entry& insert(const IconBucket bucket, Entry entry) {
        Slot index = Slot::wrapped(entries_.count());
        if (entries_.count() < Capacity) {
            if (entries_.push(std::move(entry)).failed()) { throw std::bad_alloc(); }
        } else {
            index = oldest_;
            std::uint16_t* edge = &heads_[buckets_[index]];
            while (*edge != index.value() + 1U) {
                edge = &links_[slot_of(*edge)];
            }
            *edge = links_[index];
            entries_[index.value()] = std::move(entry);
            oldest_ = index.following();
        }
        buckets_[index] = bucket;
        links_[index] = heads_[bucket];
        heads_[bucket] = static_cast<std::uint16_t>(index.value() + 1U);
        return entries_[index.value()];
    }
private:
    static_assert(Capacity > 0 && Capacity <= UINT16_MAX);
    stxlib::Vector<Entry> entries_{};
    // A link is slot + 1 (zero ends a chain, and is never followed).
    using Slot = stx::Index<Capacity>;
    [[nodiscard]] static Slot slot_of(const std::uint16_t link) noexcept {
        return Slot::wrapped(static_cast<std::size_t>(link) - 1U);
    }
    stx::Array<std::uint16_t, 512> heads_{};
    stx::Array<std::uint16_t, Capacity> links_{};
    stx::Array<IconBucket, Capacity> buckets_{};
    Slot oldest_{};
};

class StockIconCache final {
public:
    std::shared_ptr<const PartRaster> raster(const std::shared_ptr<const StockIconVectors>& vectors,
                                             std::uint32_t side, DeviceScale scale, Color colour) {
        const gui_forms::detail::ProcessLock lock(mutex_);
        const IconBucket bucket = icon_bucket(vectors.get(), side, colour);
        for (std::uint16_t link = rasters_.first(bucket); link != 0U; link = rasters_.next(link)) {
            const RasterEntry& entry = rasters_.at(link);
            if (entry.vectors == vectors && entry.side == side && entry.scale == scale.value &&
                entry.colour == colour) {
                return entry.raster;
            }
        }
        const CoverageEntry* const coverage = coverage_locked(vectors, side);
        if (coverage == nullptr) {
            return nullptr;
        }
        std::shared_ptr<const PartRaster> made = detail::coloured_stock_icon((*coverage).coverage, side, scale, colour);
        if (!made) {
            return nullptr;
        }
        ++raster_bakes_;
        rasters_.insert(bucket, RasterEntry{vectors, side, scale.value, colour, made});
        return made;
    }

    void prebake(double scale) {
        const gui_forms::detail::ProcessLock lock(mutex_);
        if (std::find(prebaked_scales_.begin(), prebaked_scales_.end(), scale) != prebaked_scales_.end()) {
            return;
        }
        prebaked_scales_.push_back(scale);
        static constexpr stx::Array<std::string_view, 5> status{stock_icon_information, stock_icon_warning,
                                                                stock_icon_error, stock_icon_question,
                                                                stock_icon_success};
        static constexpr stx::Array<StockIconSize, 3> sizes{StockIconSize::grid_16, StockIconSize::grid_20,
                                                            StockIconSize::grid_24};
        for (const std::string_view name : status.view()) {
            for (const StockIconSize size : sizes.view()) {
                const StockIcon icon{std::string(name), StockIconStyle::solid, size};
                const std::shared_ptr<const StockIconVectors> vectors = stock_icon_vectors(icon);
                if (!vectors) {
                    continue;
                }
                const double device = std::round(static_cast<double>(size) * scale);
                const std::uint32_t side = static_cast<std::uint32_t>(std::clamp(device, 1.0, 4096.0));
                static_cast<void>(coverage_locked(vectors, side));
            }
        }
    }

    StockIconBakeCounts counts() {
        const gui_forms::detail::ProcessLock lock(mutex_);
        StockIconBakeCounts result{};
        result.coverage_bakes = coverage_bakes_;
        result.raster_bakes = raster_bakes_;
        result.cached_coverage = coverage_.size();
        result.cached_rasters = rasters_.size();
        result.prebaked_scales = prebaked_scales_.size();
        return result;
    }

private:
    // The cached coverage of `vectors` at `side`, rasterized if absent;
    // null when it cannot be. Under mutex_. The pointer is valid until the
    // next change to coverage_.
    const CoverageEntry* coverage_locked(const std::shared_ptr<const StockIconVectors>& vectors, std::uint32_t side) {
        if (!vectors) {
            return nullptr;
        }
        const IconBucket bucket = icon_bucket(vectors.get(), side);
        for (std::uint16_t link = coverage_.first(bucket); link != 0U; link = coverage_.next(link)) {
            const CoverageEntry& entry = coverage_.at(link);
            if (entry.vectors == vectors && entry.side == side) {
                return &entry;
            }
        }
        std::vector<std::uint8_t> coverage(static_cast<std::size_t>(side) * side);
        if (!rasterize_stock_icon(*vectors, side, coverage)) {
            return nullptr;
        }
        ++coverage_bakes_;
        const CoverageEntry& held = coverage_.insert(bucket, CoverageEntry{vectors, side, std::move(coverage)});
        return &held;
    }

    stxlib::Mutex mutex_;
    IconTable<CoverageEntry, maximum_cached_coverage> coverage_;
    IconTable<RasterEntry, maximum_cached_rasters> rasters_;
    std::vector<double> prebaked_scales_;
    std::uint64_t coverage_bakes_{};
    std::uint64_t raster_bakes_{};
};

StockIconCache& process_cache() {
    // A function-local static: made on first use, thread-safe.
    // Never destroyed (rule 1: process termination releases none of our state).
    static detail::ProcessStatic<StockIconCache> cache{};
    return cache.get();
}

// The square as wide as the shorter side of `destination`, centred in it.
Rect centred_square(Rect destination) noexcept {
    const double side = std::min(destination.width, destination.height);
    const Rect square{destination.x + (destination.width - side) * 0.5,
                      destination.y + (destination.height - side) * 0.5, side, side};
    return square;
}

// Draws `vectors` over `square` with the painter's own paths (a detached
// control, which has no window scale to bake for).
void paint_vectors(Painter& painter, const StockIconVectors& vectors, Rect square, Color colour, double opacity) {
    const double factor = square.width / vectors.grid();
    Color drawn = colour;
    drawn.alpha =
        static_cast<std::uint8_t>(stxlib::round_to_i64_saturated(static_cast<double>(colour.alpha) * opacity));
    struct Place final {
        Rect box;
        double scale;
        Point operator()(Point point) const noexcept {
            return Point{box.x + point.x * scale, box.y + point.y * scale};
        }
    };
    std::size_t largest = 0;
    for (std::size_t index = 0U; index < vectors.layer_count(); ++index) {
        largest = std::max(largest, vectors.layer_path(index).points.size());
    }
    stx::Bounded<Point> mapped(largest);
    for (std::size_t index = 0U; index < vectors.layer_count(); ++index) {
        const StockIconLayer& layer = vectors.layer(index);
        const PaintPathView path = vectors.layer_path(index);
        mapped.clear();
        if (!mapped.write(std::span<const Point>(path.points), Place{square, factor})) {
            throw std::length_error("stock icon layer exceeds measured extent");
        }
        const stx::Bounded<Point>::Read points = mapped.view();
        const PaintPathView placed{path.verbs, points.unchecked_span()};
        switch (layer.paint) {
        case StockIconPaint::fill_nonzero:
            painter.fill_path(placed, drawn, PolygonFillRule::nonzero);
            break;
        case StockIconPaint::fill_even_odd:
            painter.fill_path(placed, drawn, PolygonFillRule::even_odd);
            break;
        case StockIconPaint::stroke: {
            StrokeStyle stroke{};
            stroke.color = drawn;
            stroke.width = layer.stroke_width * factor;
            stroke.join = layer.join;
            stroke.miter_limit = layer.miter_limit;
            stroke.cap = layer.cap;
            painter.stroke_path(placed, stroke);
            break;
        }
        default:
            // Fallback: create() refuses an unknown paint; nothing drawn.
            break;
        }
    }
}

} // namespace

std::shared_ptr<const PartRaster> detail::cached_stock_icon(const std::shared_ptr<const StockIconVectors>& vectors,
                                                            std::uint32_t side, DeviceScale scale, Color colour) {
    if (!vectors) {
        return nullptr;
    }
    std::shared_ptr<const PartRaster> raster = process_cache().raster(vectors, side, scale, colour);
    return raster;
}

void detail::prebake_stock_icons(double scale) {
    if (!std::isfinite(scale) || scale < minimum_device_scale || scale > maximum_device_scale) {
        return;
    }
    process_cache().prebake(scale);
}

// Use all layers, including the reach of a stroked outline. The stock
// grid can have unequal side bearings. At 20 units, for example, the
// left and right chevrons each have almost a unit of directional bias.
void detail::paint_stock_glyph(Painter& painter, const Control& control, ImageId symbol, Rect slot, Color ink,
                               double opacity) {
    Rect square = centred_square(slot);
    if (!square.finite() || square.empty() || !(opacity > 0.0)) {
        return;
    }
    const stxlib::Optional<StockIcon> icon = stock_icon_for_image(symbol, square.width);
    if (icon.absent()) {
        return;
    }
    std::shared_ptr<const StockIconVectors> source = control.effective_theme().stock_icon_replacement(*icon.value());
    if (!source) {
        source = stock_icon_vectors(*icon.value());
    }
    if (!source) {
        return;
    }
    const StockIconVectors& vectors = *source;
    Rect bounds{};
    for (std::size_t index = 0U; index < vectors.layer_count(); ++index) {
        const StockIconLayer& layer = vectors.layer(index);
        const PaintPathView path = vectors.layer_path(index);
        const Rect outline = paint_path_bounds(path);
        const double stroke = layer.paint == StockIconPaint::stroke ? layer.stroke_width : 0.0;
        const Rect extent{outline.x - stroke * 0.5, outline.y - stroke * 0.5,
                          outline.width + stroke, outline.height + stroke};
        bounds = Rect::united(bounds, extent);
    }
    if (bounds.empty()) {
        return;
    }
    const double side = std::max({vectors.grid(), bounds.width, bounds.height});
    const double factor = square.width / side;
    const Point centre{slot.x + slot.width * 0.5, slot.y + slot.height * 0.5};
    square.x = centre.x - (bounds.x + bounds.width * 0.5) * factor;
    square.y = centre.y - (bounds.y + bounds.height * 0.5) * factor;
    square.width = vectors.grid() * factor;
    square.height = square.width;
    paint_vectors(painter, vectors, square, ink, std::min(opacity, 1.0));
}

void paint_stock_icon(Painter& painter, const Control& control, ImageId image, Rect destination, Color colour,
                      double opacity) {
    const Rect square = centred_square(destination);
    if (!std::isfinite(square.width) || square.width <= 0.0 || !std::isfinite(opacity) || opacity <= 0.0) {
        return;
    }
    const stxlib::Optional<StockIcon> icon = stock_icon_for_image(image, square.width);
    if (icon.absent()) {
        return;
    }
    std::shared_ptr<const StockIconVectors> vectors = control.effective_theme().stock_icon_replacement((*icon.value()));
    if (!vectors) {
        vectors = stock_icon_vectors((*icon.value()));
    }
    if (!vectors) {
        return;
    }
    const Window* const window = control.attached_window();
    if (window == nullptr) {
        paint_vectors(painter, *vectors, square, colour, std::min(opacity, 1.0));
        return;
    }
    // A photograph can be recorded at a different scale than the
    // attached window. Bake the glyph for the destination grid once.
    const detail::RecordingServices* const services = detail::recording_services_of(control);
    const double scale = services == nullptr ? (*window).scale() : (*services).recording_surface_scale();
    const double device = std::round(square.width * scale);
    const std::uint32_t side = static_cast<std::uint32_t>(std::clamp(device, 1.0, 4096.0));
    const std::shared_ptr<const PartRaster> raster = detail::cached_stock_icon(vectors, side, DeviceScale{scale}, colour);
    if (!raster) {
        return;
    }
    painter.draw_part_raster(raster, Point{square.x, square.y}, std::min(opacity, 1.0));
}

StockIconBakeCounts stock_icon_bake_counts() noexcept {
    try {
        return process_cache().counts();
    } catch (...) {
        // Fallback: a failed lock reports nothing counted.
        return StockIconBakeCounts{};
    }
}

} // namespace gui_forms

namespace gui_forms {

std::optional<HostImage> stock_alert_icon_image(const Window& window, HostMessageIcon icon) {
    std::string_view name;
    ControlSurfaceState surface = ControlSurfaceState::normal;
    switch (icon) {
    case HostMessageIcon::information:
        name = stock_icon_information;
        break;
    case HostMessageIcon::warning:
        name = stock_icon_warning;
        surface = ControlSurfaceState::pending;
        break;
    case HostMessageIcon::error:
        name = "x-circle";
        surface = ControlSurfaceState::invalid;
        break;
    case HostMessageIcon::question:
        name = stock_icon_question;
        surface = ControlSurfaceState::pending;
        break;
    case HostMessageIcon::none:
    default:
        // Fallback: no icon, and a value outside the enumeration shows none.
        return std::nullopt;
    }
    const Control::Ptr root = window.root();
    if (!root) {
        return std::nullopt;
    }
    constexpr double alert_icon_side = 32.0;
    const stxlib::Optional<StockIcon> chosen = nearest_stock_icon(name, StockIconStyle::solid, alert_icon_side);
    if (chosen.absent()) {
        return std::nullopt;
    }
    std::shared_ptr<const StockIconVectors> vectors = (*root).effective_theme().stock_icon_replacement((*chosen.value()));
    if (!vectors) {
        vectors = stock_icon_vectors((*chosen.value()));
    }
    ControlVisualContext context = (*root).visual_context();
    context.surface = surface;
    const Color colour = (*root).effective_theme().resolve(ControlVisualRole::panel, context).glyph;
    const double scale = window.scale();
    const std::uint32_t side = static_cast<std::uint32_t>(std::clamp(std::round(alert_icon_side * scale), 1.0, 4096.0));
    const std::shared_ptr<const PartRaster> raster = detail::cached_stock_icon(vectors, side, DeviceScale{scale}, colour);
    if (!raster) {
        return std::nullopt;
    }
    HostImage image;
    image.width = side;
    image.height = side;
    image.row_bytes = (*raster).row_bytes();
    const BorrowedSpan<std::uint8_t> pixels = (*raster).pixels();
    image.pixels.resize(pixels.size());
    for (std::size_t index = 0U; index < pixels.size(); ++index) {
        image.pixels[index] = static_cast<std::byte>(pixels[index]);
    }
    return image;
}

} // namespace gui_forms
