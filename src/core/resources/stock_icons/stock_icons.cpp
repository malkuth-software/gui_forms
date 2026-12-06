#include "gui_forms/resources/stock_icons/stock_icons.hpp"

#include "stock_icon_records.hpp"
#include "../vector_drawing/vector_drawing_state.hpp"

#include "stx_svg/pack.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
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

constexpr std::array<StockIconSize, 3> authored_sizes{StockIconSize::grid_16, StockIconSize::grid_20,
                                                      StockIconSize::grid_24};

// One drawing of the pack: its name's index in BuiltInSet::names, its style
// and grid, and its index in the pack.
struct Variant final {
    std::uint32_t name{0U};
    std::uint32_t style{0U};
    std::uint32_t grid{0U};
    std::size_t entry{0U};
};

struct VariantBefore final {
    bool operator()(const Variant& left, const Variant& right) const noexcept {
        const std::array<std::uint32_t, 3> first{left.name, left.style, left.grid};
        const std::array<std::uint32_t, 3> second{right.name, right.style, right.grid};
        return first < second;
    }
};

// The built-in set: the pack, its icon names (sorted, viewing the pack's
// name storage, which is static), its variants sorted by name, style and
// grid, and each variant's vectors, read on first use of the set.
struct BuiltInSet final {
    stx_svg::Pack pack{};
    std::vector<std::string_view> names{};
    std::vector<Variant> variants{};
    std::vector<std::shared_ptr<const StockIconVectors>> vectors{};
};

// "<grid>/<style>/<name>" into its parts; false for any other name.
bool split_entry_name(const std::string_view full, std::uint32_t& grid, std::uint32_t& style,
                      std::string_view& name) noexcept {
    const std::size_t first = full.find('/');
    if (first == std::string_view::npos) return false;
    const std::size_t second = full.find('/', first + 1U);
    if (second == std::string_view::npos || second + 1U >= full.size()) return false;
    const std::string_view grid_text = full.substr(0U, first);
    const std::string_view style_text = full.substr(first + 1U, second - first - 1U);
    if (grid_text == "16") {
        grid = 16U;
    } else if (grid_text == "20") {
        grid = 20U;
    } else if (grid_text == "24") {
        grid = 24U;
    } else {
        return false;
    }
    if (style_text == "outline") {
        style = static_cast<std::uint32_t>(StockIconStyle::outline);
    } else if (style_text == "solid") {
        style = static_cast<std::uint32_t>(StockIconStyle::solid);
    } else {
        return false;
    }
    name = full.substr(second + 1U);
    return true;
}

// A pack drawing as stock icon vectors on a `grid`-unit square: each fill
// and stroke a layer, its path through its map and the drawing's frame.
// Layers whose path does not draw are left out; none at all gives null.
std::shared_ptr<const StockIconVectors> read_variant(const stx_svg::Drawing& drawing, const std::uint32_t grid) {
    const double side = static_cast<double>(grid);
    const detail::VectorMap frame = detail::vector_frame_map(drawing.frame(), Rect{0.0, 0.0, side, side});
    std::vector<PaintPathVerb> verbs;
    std::vector<Point> points;
    std::vector<StockIconLayer> layers;
    for (const stx_svg::Draw& draw : drawing.draws()) {
        const bool filled = draw.kind == stx_svg::DrawKind::fill;
        if (!filled && draw.kind != stx_svg::DrawKind::stroke) continue;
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
        }
        const bool width_fits = filled || (layer.stroke_width > 0.0 && layer.stroke_width <= side);
        if (!valid_paint_path(PaintPathView{layer_verbs, layer_points}) || !width_fits) {
            verbs.resize(verb_start);
            points.resize(point_start);
            continue;
        }
        layers.push_back(layer);
    }
    if (layers.empty()) return nullptr;
    std::shared_ptr<const StockIconVectors> vectors =
        StockIconVectors::create(side, std::move(verbs), std::move(points), std::move(layers));
    return vectors;
}

BuiltInSet read_built_in_set() {
    BuiltInSet set;
    const std::span<const std::byte> block(reinterpret_cast<const std::byte*>(data::pack), data::pack_size);
    stx_svg::OpenError error{};
    set.pack = stx_svg::Pack::open(block, error);
    if (!set.pack.valid()) return set;
    struct Found final {
        std::string_view name;
        Variant variant;
    };
    std::vector<Found> found;
    found.reserve(set.pack.count());
    for (std::size_t entry = 0U; entry < set.pack.count(); ++entry) {
        Found item{};
        if (!split_entry_name(set.pack.name(entry), item.variant.grid, item.variant.style, item.name)) continue;
        item.variant.entry = entry;
        found.push_back(item);
        set.names.push_back(item.name);
    }
    std::sort(set.names.begin(), set.names.end());
    set.names.erase(std::unique(set.names.begin(), set.names.end()), set.names.end());
    for (Found& item : found) {
        const std::vector<std::string_view>::const_iterator at =
            std::lower_bound(set.names.cbegin(), set.names.cend(), item.name);
        item.variant.name = static_cast<std::uint32_t>(at - set.names.cbegin());
        set.variants.push_back(item.variant);
    }
    std::sort(set.variants.begin(), set.variants.end(), VariantBefore{});
    // A drawing that gives no vectors leaves its variant out: the set
    // answers only for what it can draw.
    std::vector<Variant> drawn;
    for (const Variant& variant : set.variants) {
        std::shared_ptr<const StockIconVectors> vectors = read_variant(set.pack.drawing(variant.entry), variant.grid);
        if (!vectors) continue;
        drawn.push_back(variant);
        set.vectors.push_back(std::move(vectors));
    }
    set.variants = std::move(drawn);
    return set;
}

const BuiltInSet& built_in_set() {
    // A function-local static: read once, thread-safe, kept until exit.
    // Never destroyed (rule 1: process termination releases none of our state).
    static const BuiltInSet* const set = new const BuiltInSet(read_built_in_set());
    return *set;
}

// The index of `name` in the set's names, or none.
std::optional<std::size_t> name_index(std::string_view name) noexcept {
    const std::vector<std::string_view>& names = built_in_set().names;
    const std::vector<std::string_view>::const_iterator found = std::lower_bound(names.cbegin(), names.cend(), name);
    if (found == names.cend() || *found != name) return std::nullopt;
    const std::size_t index = static_cast<std::size_t>(found - names.cbegin());
    return index;
}

// The index of the variant for name index `name`, `style` and `size`, or
// none.
std::optional<std::size_t> variant_index(std::size_t name, StockIconStyle style, StockIconSize size) noexcept {
    const std::vector<Variant>& variants = built_in_set().variants;
    Variant key{};
    key.name = static_cast<std::uint32_t>(name);
    key.style = static_cast<std::uint32_t>(style);
    key.grid = static_cast<std::uint32_t>(size);
    const std::vector<Variant>::const_iterator found =
        std::lower_bound(variants.cbegin(), variants.cend(), key, VariantBefore{});
    if (found == variants.cend() || VariantBefore{}(key, *found)) return std::nullopt;
    const std::size_t index = static_cast<std::size_t>(found - variants.cbegin());
    return index;
}

std::optional<std::size_t> variant_index(const StockIcon& icon) noexcept {
    const std::optional<std::size_t> name = name_index(icon.name);
    if (!name) return std::nullopt;
    return variant_index(*name, icon.style, icon.size);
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

StockIconVectors::StockIconVectors(double grid, std::vector<PaintPathVerb> verbs, std::vector<Point> points,
                                   std::vector<StockIconLayer> layers)
    : grid_(grid), verbs_(std::move(verbs)), points_(std::move(points)), layers_(std::move(layers)) {}

std::shared_ptr<const StockIconVectors> StockIconVectors::create(double grid, std::vector<PaintPathVerb> verbs,
                                                                 std::vector<Point> points,
                                                                 std::vector<StockIconLayer> layers) {
    if (!std::isfinite(grid) || grid <= 0.0 || grid > 256.0) {
        throw std::invalid_argument("GUI.Forms stock icon grid must be finite and in (0, 256]");
    }
    if (layers.empty()) throw std::invalid_argument("GUI.Forms stock icon needs at least one layer");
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
    std::shared_ptr<const StockIconVectors> made(
        new StockIconVectors(grid, std::move(verbs), std::move(points), std::move(layers)));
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
    const std::vector<std::string_view>& names = built_in_set().names;
    const std::span<const std::string_view> view(names.data(), names.size());
    return view;
}

bool has_stock_icon(const StockIcon& icon) noexcept {
    return variant_index(icon).has_value();
}

stxlib::Optional<StockIcon> nearest_stock_icon(std::string_view name, StockIconStyle style, double logical_side) {
    if (!std::isfinite(logical_side) || logical_side <= 0.0) return stxlib::Optional<StockIcon>::none();
    const std::optional<std::size_t> index = name_index(name);
    if (!index) return stxlib::Optional<StockIcon>::none();
    std::optional<StockIconSize> chosen;
    double chosen_distance = 0.0;
    for (const StockIconSize size : authored_sizes) {
        if (!variant_index(*index, style, size)) continue;
        const double distance = std::abs(static_cast<double>(size) - logical_side);
        // Sizes rise, so an equal distance later is the larger size.
        if (!chosen || distance <= chosen_distance) {
            chosen = size;
            chosen_distance = distance;
        }
    }
    if (!chosen) return stxlib::Optional<StockIcon>::none();
    StockIcon icon{std::string(name), style, *chosen};
    return stxlib::Optional<StockIcon>::of(icon);
}

std::shared_ptr<const StockIconVectors> stock_icon_vectors(const StockIcon& icon) {
    const std::optional<std::size_t> index = variant_index(icon);
    if (!index) return nullptr;
    const std::shared_ptr<const StockIconVectors> vectors = built_in_set().vectors[*index];
    return vectors;
}

ImageId stock_icon_image(std::string_view name, StockIconStyle style) noexcept {
    const std::optional<std::size_t> index = name_index(name);
    if (!index) return ImageId{};
    bool drawn = false;
    for (const StockIconSize size : authored_sizes) {
        if (variant_index(*index, style, size)) drawn = true;
    }
    if (!drawn) return ImageId{};
    const std::uint64_t value =
        stock_icon_tag | (static_cast<std::uint64_t>(style) << 16U) | static_cast<std::uint64_t>(*index);
    return ImageId{value};
}

ImageId stock_icon_image(const StockIcon& icon) noexcept {
    const std::optional<std::size_t> index = name_index(icon.name);
    if (!index || !variant_index(*index, icon.style, icon.size)) return ImageId{};
    const std::uint64_t value = stock_icon_tag | (static_cast<std::uint64_t>(icon.size) << 24U) |
                                (static_cast<std::uint64_t>(icon.style) << 16U) |
                                static_cast<std::uint64_t>(*index);
    return ImageId{value};
}

bool is_stock_icon_image(ImageId image) noexcept {
    return stock_icon_image_parts(image).present();
}

stxlib::Optional<StockIconImage> stock_icon_image_parts(ImageId image) noexcept {
    if ((image.value & stock_icon_tag) == 0U) return stxlib::Optional<StockIconImage>::none();
    if ((image.value & ~(stock_icon_tag | stock_icon_payload_mask)) != 0U) return stxlib::Optional<StockIconImage>::none();
    const std::size_t name = static_cast<std::size_t>(image.value & 0xFFFFU);
    const std::uint64_t style = (image.value >> 16U) & 0xFFU;
    const std::uint64_t size = (image.value >> 24U) & 0xFFU;
    const std::vector<std::string_view>& names = built_in_set().names;
    if (name >= names.size() || style > static_cast<std::uint64_t>(StockIconStyle::solid)) return stxlib::Optional<StockIconImage>::none();
    StockIconImage parts{};
    parts.name = names[name];
    parts.style = static_cast<StockIconStyle>(style);
    if (size != 0U) {
        const bool authored = size == 16U || size == 20U || size == 24U;
        if (!authored) return stxlib::Optional<StockIconImage>::none();
        parts.size.set(static_cast<StockIconSize>(size));
    }
    return stxlib::Optional<StockIconImage>::of(parts);
}

stxlib::Optional<StockIcon> stock_icon_for_image(ImageId image, double logical_side) {
    const stxlib::Optional<StockIconImage> parts = stock_icon_image_parts(image);
    if (parts.absent()) return stxlib::Optional<StockIcon>::none();
    if (((*parts.value())).size.present()) {
        StockIcon fixed{std::string(((*parts.value())).name), ((*parts.value())).style, (*((*parts.value())).size.value())};
        if (!has_stock_icon(fixed)) return stxlib::Optional<StockIcon>::none();
        return stxlib::Optional<StockIcon>::of(fixed);
    }
    return nearest_stock_icon(((*parts.value())).name, ((*parts.value())).style, logical_side);
}

} // namespace gui_forms
