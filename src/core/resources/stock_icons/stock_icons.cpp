#include "../../collections/array.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/resources/stock_icons/stock_icons.hpp"

#include "stock_icon_drawing.hpp"
#include "stock_icon_records.hpp"
#include "../vector_drawing/vector_drawing_state.hpp"

#include "stx_svg/pack.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <iterator>
#include <memory>
#include <string_view>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace gui_forms {
namespace {

namespace data = detail::stock_icon_data;

// A stock icon ImageId: the top bit set (registry ids never set it; see
// image_registry.cpp's maximum_generation), the size code in bits 24 to 31
// (0 for the nearest, else the grid), the style in bits 16 to 23 and the
// name's index in bits 0 to 15. Every other bit is clear.
constexpr std::uint64_t stock_icon_tag = 1ULL << 63U;
constexpr std::uint64_t stock_icon_payload_mask = 0xFFFF'FFFFULL;

constexpr stx::Array<StockIconSize, 3> authored_sizes{StockIconSize::grid_16, StockIconSize::grid_20,
                                                      StockIconSize::grid_24};

static_assert(static_cast<std::uint8_t>(StockIconStyle::outline) == 0U &&
                  static_cast<std::uint8_t>(StockIconStyle::solid) == 1U,
              "the generated variants table writes outline as 0 and solid as 1");

struct VariantBefore final {
    bool operator()(const data::VariantRecord& left, const data::VariantRecord& right) const noexcept {
        if (left.name != right.name) {
            return left.name < right.name;
        }
        if (left.style != right.style) {
            return left.style < right.style;
        }
        return left.grid < right.grid;
    }
};

// The loaded set (load_stock_icons): each variant's vectors, in the order
// of data::variants. Published once, whole, and never destroyed (rule 1:
// process termination releases none of our state).
struct LoadedSet final : gui_forms::LibraryAllocated {
    std::vector<std::shared_ptr<const StockIconVectors>> vectors{};
};

std::atomic<const LoadedSet*> loaded_set{nullptr};

// The index of `name` in the set's names, or none. The names are a
// generated constant table: no lookup allocates or builds anything.
std::optional<std::size_t> name_index(std::string_view name) noexcept {
    const std::span<const std::string_view> names(data::names);
    const std::span<const std::string_view>::iterator found = std::lower_bound(names.begin(), names.end(), name);
    if (found == names.end() || *found != name) {
        return std::nullopt;
    }
    const std::size_t index = static_cast<std::size_t>(found - names.begin());
    return index;
}

// The index of the variant for name index `name`, `style` and `size`, or
// none.
std::optional<std::size_t> variant_index(std::size_t name, StockIconStyle style, StockIconSize size) noexcept {
    const std::span<const data::VariantRecord> variants(data::variants);
    data::VariantRecord key{};
    key.name = static_cast<std::uint16_t>(name);
    key.style = static_cast<std::uint8_t>(style);
    key.grid = static_cast<std::uint8_t>(size);
    const std::span<const data::VariantRecord>::iterator found =
        std::lower_bound(variants.begin(), variants.end(), key, VariantBefore{});
    if (found == variants.end() || VariantBefore{}(key, *found)) {
        return std::nullopt;
    }
    const std::size_t index = static_cast<std::size_t>(found - variants.begin());
    return index;
}

std::optional<std::size_t> variant_index(const StockIcon& icon) noexcept {
    const std::optional<std::size_t> name = name_index(icon.name);
    if (!name) {
        return std::nullopt;
    }
    return variant_index(*name, icon.style, icon.size);
}

StockIconLoad load_refused(std::string_view refusal) noexcept {
    StockIconLoad load{};
    load.loaded = false;
    load.refusal = refusal;
    return load;
}

bool valid_layer_paint(StockIconPaint paint) noexcept {
    switch (paint) {
    case StockIconPaint::fill_nonzero:
    case StockIconPaint::fill_even_odd:
    case StockIconPaint::stroke:
        return true;
    default:
        return false;
    }
}

bool valid_cap(StrokeCap cap) noexcept {
    switch (cap) {
    case StrokeCap::butt:
    case StrokeCap::round:
    case StrokeCap::square:
        return true;
    default:
        return false;
    }
}

} // namespace

std::shared_ptr<const StockIconVectors> detail::stock_icon_vectors_from_drawing(const stx_svg::Drawing& drawing,
                                                                              const std::uint32_t grid) {
    const double side = static_cast<double>(grid);
    const detail::VectorMap frame = detail::vector_frame_map(drawing.frame(), Rect{0.0, 0.0, side, side});
    std::vector<PaintPathVerb> verbs;
    std::vector<Point> points;
    std::vector<StockIconLayer> layers;
    for (const stx_svg::Draw& draw : drawing.draws()) {
        const bool filled = draw.kind == stx_svg::DrawKind::fill;
        if (!filled && draw.kind != stx_svg::DrawKind::stroke) {
            continue;
        }
        const detail::VectorMap map = detail::vector_multiply(frame, detail::vector_map_of(drawing.maps()[draw.map]));
        const std::size_t verb_start = verbs.size();
        const std::size_t point_start = points.size();
        for (const stx_svg::Verb verb : drawing.path_verbs(draw.path)) {
            verbs.push_back(static_cast<PaintPathVerb>(static_cast<std::uint8_t>(verb)));
        }
        for (const stx_svg::Point& point : drawing.path_points(draw.path)) {
            points.push_back(detail::vector_apply(
                map, Point{static_cast<double>(point.x), static_cast<double>(point.y)}));
        }
        const std::span<const PaintPathVerb> layer_verbs(verbs.data() + verb_start, verbs.size() - verb_start);
        const std::span<const Point> layer_points(points.data() + point_start, points.size() - point_start);
        StockIconLayer layer{};
        layer.verb_end = verbs.size();
        layer.point_end = points.size();
        if (filled) {
            layer.paint = draw.rule == stx_svg::FillRule::even_odd ? StockIconPaint::fill_even_odd
                                                                   : StockIconPaint::fill_nonzero;
        } else {
            const stx_svg::Stroke& stroke = drawing.strokes()[draw.stroke];
            const double scale = stroke.non_scaling != 0U ? 1.0 : detail::vector_area_scale(map);
            layer.paint = StockIconPaint::stroke;
            layer.stroke_width = static_cast<double>(stroke.width) * scale;
            layer.cap = stroke.cap == stx_svg::LineCap::butt    ? StrokeCap::butt
                        : stroke.cap == stx_svg::LineCap::round ? StrokeCap::round
                                                                : StrokeCap::square;
            layer.join = stroke.join == stx_svg::LineJoin::miter   ? StrokeJoin::miter
                         : stroke.join == stx_svg::LineJoin::round ? StrokeJoin::round
                                                                   : StrokeJoin::bevel;
            layer.miter_limit = std::max(static_cast<double>(stroke.miter_limit), 1.0);
        }
        const bool width_fits = filled || (layer.stroke_width > 0.0 && layer.stroke_width <= side);
        if (!valid_paint_path(PaintPathView{layer_verbs, layer_points}) || !width_fits) {
            verbs.resize(verb_start);
            points.resize(point_start);
            continue;
        }
        layers.push_back(layer);
    }
    if (layers.empty()) {
        return nullptr;
    }
    std::shared_ptr<const StockIconVectors> vectors =
        StockIconVectors::create(side, std::move(verbs), std::move(points), std::move(layers));
    return vectors;
}

StockIconVectors::StockIconVectors(double grid, std::vector<PaintPathVerb> verbs, std::vector<Point> points,
                                   std::vector<StockIconLayer> layers)
    : grid_(grid), verbs_(std::move(verbs)), points_(std::move(points)), layers_(std::move(layers)) {}

std::shared_ptr<const StockIconVectors> StockIconVectors::create(double grid, std::vector<PaintPathVerb> verbs,
                                                                 std::vector<Point> points,
                                                                 std::vector<StockIconLayer> layers) {
    if (!std::isfinite(grid) || grid <= 0.0 || grid > 256.0) {
        throw std::invalid_argument("GUI.Forms stock icon grid must be finite and in (0, 256]");
    }
    if (layers.empty()) {
        throw std::invalid_argument("GUI.Forms stock icon needs at least one layer");
    }
    std::size_t verb_start = 0U;
    std::size_t point_start = 0U;
    for (const StockIconLayer& layer : layers) {
        if (layer.verb_end <= verb_start || layer.verb_end > verbs.size() || layer.point_end < point_start ||
            layer.point_end > points.size()) {
            throw std::invalid_argument("GUI.Forms stock icon layers must rise within the verbs and points");
        }
        const std::span<const PaintPathVerb> layer_verbs(verbs.data() + verb_start, layer.verb_end - verb_start);
        const std::span<const Point> layer_points(points.data() + point_start, layer.point_end - point_start);
        const PaintPathView path{layer_verbs, layer_points};
        if (!valid_paint_path(path) || !valid_layer_paint(layer.paint) || !valid_cap(layer.cap)) {
            throw std::invalid_argument("GUI.Forms stock icon layer has an invalid path or paint");
        }
        if (layer.paint == StockIconPaint::stroke &&
            (!std::isfinite(layer.stroke_width) || layer.stroke_width <= 0.0 || layer.stroke_width > grid)) {
            throw std::invalid_argument("GUI.Forms stock icon stroke width must be finite and in (0, grid]");
        }
        verb_start = layer.verb_end;
        point_start = layer.point_end;
    }
    if (verb_start != verbs.size() || point_start != points.size()) {
        throw std::invalid_argument("GUI.Forms stock icon layers must end at the verbs' and points' ends");
    }
    // Process scope, the arrays copied into it: the process's icon cache
    // holds the vectors it has drawn, by address, and a sub-surface's run
    // may have made these (docs/user/managed-threads.md, "Process scope").
    const detail::ProcessMemoryScope process;
    std::vector<PaintPathVerb> held_verbs(verbs.begin(), verbs.end());
    std::vector<Point> held_points(points.begin(), points.end());
    std::vector<StockIconLayer> held_layers(layers.begin(), layers.end());
    std::shared_ptr<const StockIconVectors> made(
        new StockIconVectors(grid, std::move(held_verbs), std::move(held_points), std::move(held_layers)));
    return made;
}

PaintPathView StockIconVectors::layer_path(std::size_t index) const& noexcept {
    const std::size_t verb_start = index == 0U ? 0U : layers_[index - 1U].verb_end;
    const std::size_t point_start = index == 0U ? 0U : layers_[index - 1U].point_end;
    const StockIconLayer& layer = layers_[index];
    const std::span<const PaintPathVerb> verbs(verbs_.data() + verb_start, layer.verb_end - verb_start);
    const std::span<const Point> points(points_.data() + point_start, layer.point_end - point_start);
    const PaintPathView path{verbs, points};
    return path;
}

std::span<const std::string_view> stock_icon_names() noexcept {
    const std::span<const std::string_view> names(data::names);
    return names;
}

StockIconLoad load_stock_icons() {
    if (loaded_set.load(std::memory_order_acquire) != nullptr) {
        return StockIconLoad{};
    }
    // The set is the process's: a sub-surface's run may be the first to
    // load it (docs/user/managed-threads.md, "Process scope").
    const detail::ProcessMemoryScope process_scope{};
    // The pack is unsigned char; its std::byte view is the standard's.
    const std::span<const std::byte> block = std::as_bytes(std::span<const unsigned char>(data::pack));
    stx_svg::OpenError error{};
    const stx_svg::Pack pack = stx_svg::Pack::open(block, error);
    if (!pack.valid()) {
        return load_refused("the embedded stock icon pack does not open");
    }
    std::unique_ptr<LoadedSet> made(new LoadedSet());
    (*made).vectors.reserve(std::size(data::variants));
    for (const data::VariantRecord& variant : data::variants) {
        if (variant.entry >= pack.count()) {
            return load_refused("a stock icon variant names no drawing of the pack");
        }
        std::shared_ptr<const StockIconVectors> vectors =
            detail::stock_icon_vectors_from_drawing(pack.drawing(variant.entry), variant.grid);
        if (!vectors) {
            return load_refused("a stock icon drawing gives no vectors");
        }
        (*made).vectors.push_back(std::move(vectors));
    }
    // Two threads loading at once: the first to publish stands, and the
    // other's set is dropped unseen.
    const LoadedSet* expected = nullptr;
    if (loaded_set.compare_exchange_strong(expected, made.get(), std::memory_order_acq_rel,
                                           std::memory_order_acquire)) {
        static_cast<void>(made.release());
    }
    return StockIconLoad{};
}

bool has_stock_icon(const StockIcon& icon) noexcept {
    return variant_index(icon).has_value();
}

stxlib::Optional<StockIcon> nearest_stock_icon(std::string_view name, StockIconStyle style, double logical_side) {
    if (!std::isfinite(logical_side) || logical_side <= 0.0) {
        return stxlib::Optional<StockIcon>::none();
    }
    const std::optional<std::size_t> index = name_index(name);
    if (!index) {
        return stxlib::Optional<StockIcon>::none();
    }
    std::optional<StockIconSize> chosen;
    double chosen_distance = 0.0;
    for (const StockIconSize size : authored_sizes.view()) {
        if (!variant_index(*index, style, size)) {
            continue;
        }
        const double distance = std::abs(static_cast<double>(size) - logical_side);
        // Sizes rise, so an equal distance later is the larger size.
        if (!chosen || distance <= chosen_distance) {
            chosen = size;
            chosen_distance = distance;
        }
    }
    if (!chosen) {
        return stxlib::Optional<StockIcon>::none();
    }
    StockIcon icon{std::string(name), style, *chosen};
    return stxlib::Optional<StockIcon>::of(icon);
}

std::shared_ptr<const StockIconVectors> stock_icon_vectors(const StockIcon& icon) noexcept {
    const LoadedSet* const set = loaded_set.load(std::memory_order_acquire);
    if (set == nullptr) {
        return nullptr;
    }
    const std::optional<std::size_t> index = variant_index(icon);
    if (!index) {
        return nullptr;
    }
    std::shared_ptr<const StockIconVectors> vectors = (*set).vectors[*index];
    return vectors;
}

ImageId stock_icon_image(std::string_view name, StockIconStyle style) noexcept {
    const std::optional<std::size_t> index = name_index(name);
    if (!index) {
        return ImageId{};
    }
    bool drawn = false;
    for (const StockIconSize size : authored_sizes.view()) {
        if (variant_index(*index, style, size)) {
            drawn = true;
        }
    }
    if (!drawn) {
        return ImageId{};
    }
    const std::uint64_t value =
        stock_icon_tag | (static_cast<std::uint64_t>(style) << 16U) | static_cast<std::uint64_t>(*index);
    return ImageId{value};
}

ImageId stock_icon_image(const StockIcon& icon) noexcept {
    const std::optional<std::size_t> index = name_index(icon.name);
    if (!index || !variant_index(*index, icon.style, icon.size)) {
        return ImageId{};
    }
    const std::uint64_t value = stock_icon_tag | (static_cast<std::uint64_t>(icon.size) << 24U) |
                                (static_cast<std::uint64_t>(icon.style) << 16U) |
                                static_cast<std::uint64_t>(*index);
    return ImageId{value};
}

bool is_stock_icon_image(ImageId image) noexcept {
    return stock_icon_image_parts(image).present();
}

stxlib::Optional<StockIconImage> stock_icon_image_parts(ImageId image) noexcept {
    if ((image.value & stock_icon_tag) == 0U) {
        return stxlib::Optional<StockIconImage>::none();
    }
    if ((image.value & ~(stock_icon_tag | stock_icon_payload_mask)) != 0U) {
        return stxlib::Optional<StockIconImage>::none();
    }
    const std::size_t name = static_cast<std::size_t>(image.value & 0xFFFFU);
    const std::uint64_t style = (image.value >> 16U) & 0xFFU;
    const std::uint64_t size = (image.value >> 24U) & 0xFFU;
    const std::span<const std::string_view> names(data::names);
    if (name >= names.size() || style > static_cast<std::uint64_t>(StockIconStyle::solid)) {
        return stxlib::Optional<StockIconImage>::none();
    }
    StockIconImage parts{};
    parts.name = names[name];
    parts.style = static_cast<StockIconStyle>(style);
    if (size != 0U) {
        const bool authored = size == 16U || size == 20U || size == 24U;
        if (!authored) {
            return stxlib::Optional<StockIconImage>::none();
        }
        parts.size.set(static_cast<StockIconSize>(size));
    }
    return stxlib::Optional<StockIconImage>::of(parts);
}

stxlib::Optional<StockIcon> stock_icon_for_image(ImageId image, double logical_side) {
    const stxlib::Optional<StockIconImage> parts = stock_icon_image_parts(image);
    if (parts.absent()) {
        return stxlib::Optional<StockIcon>::none();
    }
    if (((*parts.value())).size.present()) {
        StockIcon fixed{std::string(((*parts.value())).name), ((*parts.value())).style, (*((*parts.value())).size.value())};
        if (!has_stock_icon(fixed)) {
            return stxlib::Optional<StockIcon>::none();
        }
        return stxlib::Optional<StockIcon>::of(fixed);
    }
    return nearest_stock_icon(((*parts.value())).name, ((*parts.value())).style, logical_side);
}

} // namespace gui_forms
