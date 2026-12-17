// The retained 2D scene (graphics_scene.hpp).
//
// Writes mark a node dirty and say what went stale: its shape (path or
// stroke), its pose (transform or view), its paint. settle() visits the
// dirty nodes only: a stale shape flattens the path in local space at the
// tolerance its current scale needs (and outlines a stroke there), a stale
// pose maps the kept local outline to device points and bounds, a stale
// paint rebuilds the gradient table. The damage is the union of each
// visited node's old and new device bounds. render() draws a region from the
// settled nodes: no flattening, no table building, no allocation past the
// first frames.

#include "gui_forms/graphics/graphics_scene/graphics_scene.hpp"

#include "../../core/raster/shaded_triangles/shaded_triangles.hpp"
#include "../coverage/coverage_raster.hpp"
#include "../paint/paint_kernels.hpp"
#include "../stroke/stroke_outline.hpp"

#include <stxlib/vector.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace gui_forms::graphics {
namespace detail {

enum class NodeKind : std::uint8_t { fill, stroke, mesh };

// A rebuild of the local outline happens when the scale moves this far from
// the scale it was flattened for (either way).
constexpr double rescale_ratio = 1.5;

struct Node final {
    bool present{};
    // Taken from the free list by the add in progress.
    bool reused{};
    bool visible{true};
    bool dirty{};
    bool shape_stale{true};
    bool pose_stale{true};
    bool paint_stale{true};
    std::uint32_t generation{};
    std::uint64_t sequence{};
    NodeKind kind{NodeKind::fill};
    PolygonFillRule rule{PolygonFillRule::nonzero};
    GraphicsStroke stroke{};
    GraphicsPaint paint{};
    GraphicsTransform transform{};
    stxlib::Vector<PaintPathVerb> verbs{};
    stxlib::Vector<Point> path_points{};
    stxlib::Vector<GraphicsMeshVertex> mesh_vertices{};
    stxlib::Vector<std::uint32_t> mesh_indices{};
    // Derived.
    Polygons local{};
    double local_scale{};
    stxlib::Vector<Point> device_points{};
    stxlib::Vector<raster::ShadedTriangle> triangles{};
    stxlib::Vector<std::uint32_t> order{};
    DevicePaint device_paint{};
    bool paint_mappable{};
    PixelBox box{};
    // The bounds the presented frames hold for this node (damage on change).
    PixelBox drawn_box{};
    bool drawn{};
};

struct GraphicsSceneState final {
    stxlib::Vector<Node> nodes{};
    stxlib::Vector<std::uint32_t> free_slots{};
    stxlib::Vector<std::uint32_t> draw_order{};
    bool order_stale{};
    std::uint64_t next_sequence{1U};
    std::size_t live{};
    Color background{255U, 255U, 255U, 255U};
    GraphicsTransform view{};
    std::uint32_t width{};
    std::uint32_t height{};
    bool all_damaged{true};
    stxlib::Vector<Rect> damage{};
    // The whole extent, which damage() answers while all_damaged.
    Rect whole{};
    // Scratch, kept between settles and renders.
    stxlib::Vector<Point> flat_points{};
    stxlib::Vector<FlattenedContour> flat_contours{};
    CoverageRaster raster{};
    raster::ShadedBandScratch band{};
    // Settle statistics, reported by the next render.
    std::uint64_t rebuilt{};
    std::uint64_t moved{};
};

namespace {

[[nodiscard]] PixelBox extent_box(const GraphicsSceneState& state) noexcept {
    const PixelBox box{0, 0, static_cast<std::int32_t>(state.width), static_cast<std::int32_t>(state.height)};
    return box;
}

[[nodiscard]] PixelBox united_boxes(PixelBox first, PixelBox second) noexcept {
    if (first.empty()) {
        return second;
    }
    if (second.empty()) {
        return first;
    }
    const PixelBox both{std::min(first.left, second.left), std::min(first.top, second.top),
                        std::max(first.right, second.right), std::max(first.bottom, second.bottom)};
    return both;
}

[[nodiscard]] std::int64_t box_area(PixelBox box) noexcept {
    if (box.empty()) {
        return 0;
    }
    return static_cast<std::int64_t>(box.right - box.left) * static_cast<std::int64_t>(box.bottom - box.top);
}

// Adds `box` (clipped to the extent) to the pending damage, merging into the
// rectangle it grows least once the list is full.
void add_damage(GraphicsSceneState& state, PixelBox box) noexcept {
    const PixelBox clipped = intersect_boxes(box, extent_box(state));
    if (clipped.empty() || state.all_damaged) {
        return;
    }
    for (Rect& existing : state.damage) {
        const PixelBox held = box_around(existing);
        if (intersect_boxes(held, clipped).empty()) {
            continue;
        }
        const PixelBox merged = united_boxes(held, clipped);
        // Overlapping boxes merge when that costs less than a quarter extra.
        if (box_area(merged) * 4 <= (box_area(held) + box_area(clipped)) * 5) {
            existing = rect_of(merged);
            return;
        }
    }
    if (state.damage.count() < GraphicsScene::maximum_damage_rectangles) {
        if (state.damage.push_copy(rect_of(clipped)).succeeded()) {
            return;
        }
        state.all_damaged = true;
        return;
    }
    std::size_t best = 0U;
    std::int64_t best_growth = -1;
    for (std::size_t index = 0U; index < state.damage.count(); ++index) {
        const PixelBox held = box_around(state.damage[index]);
        const std::int64_t growth = box_area(united_boxes(held, clipped)) - box_area(held);
        if (best_growth < 0 || growth < best_growth) {
            best = index;
            best_growth = growth;
        }
    }
    state.damage[best] = rect_of(united_boxes(box_around(state.damage[best]), clipped));
}

[[nodiscard]] bool finite_point(Point point) noexcept { return std::isfinite(point.x) && std::isfinite(point.y); }

[[nodiscard]] Node* node_at(GraphicsSceneState& state, GraphicsNodeId id) noexcept {
    if (id.slot >= state.nodes.count()) {
        return nullptr;
    }
    Node& node = state.nodes[id.slot];
    if (!node.present || node.generation != id.generation) {
        return nullptr;
    }
    return &node;
}

[[nodiscard]] bool copy_path(PaintPathView path, Node& node) noexcept {
    node.verbs.clear();
    node.path_points.clear();
    const stxlib::View<PaintPathVerb> verbs(path.verbs.data(), path.verbs.size());
    const stxlib::View<Point> points(path.points.data(), path.points.size());
    if (node.verbs.append_copies(verbs).failed() || node.path_points.append_copies(points).failed()) {
        return false;
    }
    return true;
}

[[nodiscard]] GraphicsCheck check_stroke(const GraphicsStroke& stroke) noexcept {
    const bool valid = std::isfinite(stroke.width) && stroke.width >= 0.0 && std::isfinite(stroke.miter_limit) &&
                       stroke.miter_limit >= 1.0;
    return valid ? GraphicsCheck::ok : GraphicsCheck::invalid_argument;
}

[[nodiscard]] GraphicsCheck check_mesh(std::span<const GraphicsMeshVertex> vertices,
                                       std::span<const std::uint32_t> indices) noexcept {
    if (indices.size() % 3U != 0U) {
        return GraphicsCheck::invalid_argument;
    }
    for (const GraphicsMeshVertex& vertex : vertices) {
        if (!finite_point(vertex.position)) {
            return GraphicsCheck::invalid_argument;
        }
    }
    for (const std::uint32_t index : indices) {
        if (index >= vertices.size()) {
            return GraphicsCheck::invalid_argument;
        }
    }
    return GraphicsCheck::ok;
}

// A slot for a new node, reusing a removed one.
[[nodiscard]] Node* new_node(GraphicsSceneState& state, GraphicsNodeId& id) noexcept {
    if (!state.free_slots.empty()) {
        const std::uint32_t slot = state.free_slots.take_last();
        Node& node = state.nodes[slot];
        id = GraphicsNodeId{slot, node.generation};
        node.reused = true;
        return &node;
    }
    if (state.nodes.count() >= 0xffffffffU || state.nodes.emplace().failed()) {
        return nullptr;
    }
    const std::uint32_t slot = static_cast<std::uint32_t>(state.nodes.count() - 1U);
    id = GraphicsNodeId{slot, 0U};
    state.nodes[slot].reused = false;
    return &state.nodes[slot];
}

// Makes `node` (just filled) live, or gives its slot back.
[[nodiscard]] GraphicsAdded publish_node(GraphicsSceneState& state, Node& node, GraphicsNodeId id,
                                         bool filled) noexcept {
    if (!filled || state.free_slots.reserve(state.nodes.count()).failed() ||
        state.draw_order.reserve(state.live + 1U).failed()) {
        node.verbs.clear();
        node.path_points.clear();
        node.mesh_vertices.clear();
        node.mesh_indices.clear();
        if (node.reused) {
            // Taken from the free list, whose storage still has its place.
            static_cast<void>(state.free_slots.push_copy(id.slot));
        } else {
            state.nodes.remove_last();
        }
        return GraphicsAdded{GraphicsCheck::out_of_memory, GraphicsNodeId{}};
    }
    node.present = true;
    node.visible = true;
    node.dirty = true;
    node.shape_stale = true;
    node.pose_stale = true;
    node.paint_stale = true;
    node.drawn = false;
    node.transform = GraphicsTransform{};
    node.sequence = state.next_sequence;
    state.next_sequence = state.next_sequence + 1U;
    state.live = state.live + 1U;
    state.order_stale = true;
    return GraphicsAdded{GraphicsCheck::ok, id};
}

// Flattens the node's path at its current scale into the scene's scratch;
// false when the scratch cannot grow.
[[nodiscard]] bool flatten_node(GraphicsSceneState& state, const Node& node, double tolerance,
                                FlattenedPath& flattened) noexcept {
    const PaintPathView path{std::span<const PaintPathVerb>(node.verbs.begin(), node.verbs.count()),
                             std::span<const Point>(node.path_points.begin(), node.path_points.count())};
    std::size_t point_room = std::max<std::size_t>(64U, node.path_points.count() * 8U);
    for (std::size_t attempt = 0U; attempt < 12U; ++attempt) {
        if (state.flat_points.count() < point_room && state.flat_points.resize(point_room).failed()) {
            return false;
        }
        const std::size_t contour_room = node.verbs.count() + 1U;
        if (state.flat_contours.count() < contour_room && state.flat_contours.resize(contour_room).failed()) {
            return false;
        }
        flattened = flatten_paint_path(path, tolerance,
                                       std::span<Point>(state.flat_points.begin(), state.flat_points.count()),
                                       std::span<FlattenedContour>(state.flat_contours.begin(), state.flat_contours.count()));
        if (!flattened.truncated) {
            return true;
        }
        point_room = point_room * 2U;
    }
    return true;
}

[[nodiscard]] bool rebuild_shape(GraphicsSceneState& state, Node& node, double scale) noexcept {
    node.local.clear();
    node.local_scale = scale;
    const double tolerance = GraphicsScene::flattening_tolerance / std::max(scale, 1e-9);
    FlattenedPath flattened{};
    if (!flatten_node(state, node, tolerance, flattened)) {
        return false;
    }
    const std::span<const Point> points(state.flat_points.begin(), flattened.point_count);
    const std::span<const FlattenedContour> contours(state.flat_contours.begin(), flattened.contour_count);
    if (node.kind == NodeKind::stroke) {
        return append_stroke_outline(points, contours, node.stroke, tolerance, node.local);
    }
    return append_fill_outline(points, contours, node.local);
}

[[nodiscard]] PixelBox bounds_of(std::span<const Point> points) noexcept {
    if (points.empty()) {
        return PixelBox{};
    }
    double left = points[0].x;
    double right = points[0].x;
    double top = points[0].y;
    double bottom = points[0].y;
    for (const Point point : points) {
        left = std::min(left, point.x);
        right = std::max(right, point.x);
        top = std::min(top, point.y);
        bottom = std::max(bottom, point.y);
    }
    // A pixel's margin: coverage reaches the pixel an edge touches.
    const Rect rect{left - 1.0, top - 1.0, right - left + 2.0, bottom - top + 2.0};
    return box_around(rect);
}

[[nodiscard]] bool pose_path(Node& node, const GraphicsTransform& to_device) noexcept {
    const std::size_t count = node.local.points.count();
    if (node.device_points.count() < count && node.device_points.resize(count).failed()) {
        return false;
    }
    for (std::size_t index = 0U; index < count; ++index) {
        node.device_points[index] = to_device.apply(node.local.points[index]);
    }
    node.box = bounds_of(std::span<const Point>(node.device_points.begin(), count));
    return true;
}

[[nodiscard]] bool pose_mesh(Node& node, const GraphicsTransform& to_device) noexcept {
    const std::size_t triangle_count = node.mesh_indices.count() / 3U;
    node.triangles.clear();
    if (node.triangles.reserve(triangle_count).failed()) {
        return false;
    }
    double left = 0.0;
    double right = 0.0;
    double top = 0.0;
    double bottom = 0.0;
    bool any = false;
    for (std::size_t triangle = 0U; triangle < triangle_count; ++triangle) {
        std::array<raster::ShadedCorner, 3> corners{};
        for (std::size_t corner = 0U; corner < 3U; ++corner) {
            // index: triangle < mesh_indices.count() / 3 and corner < 3.
            const GraphicsMeshVertex& vertex = node.mesh_vertices[node.mesh_indices[triangle * 3U + corner]];
            const Point device = to_device.apply(vertex.position);
            corners[corner] = raster::ShadedCorner{device.x, device.y, vertex.color};
        }
        raster::ShadedTriangle made{};
        if (raster::make_shaded_triangle(corners, made) != raster::ShadedTriangleMade::made) {
            continue;
        }
        static_cast<void>(node.triangles.push_copy(made));
        for (const raster::ShadedCorner& corner : corners) {
            left = any ? std::min(left, corner.x) : corner.x;
            right = any ? std::max(right, corner.x) : corner.x;
            top = any ? std::min(top, corner.y) : corner.y;
            bottom = any ? std::max(bottom, corner.y) : corner.y;
            any = true;
        }
    }
    if (node.order.resize(node.triangles.count()).failed()) {
        return false;
    }
    raster::order_shaded_triangles(std::span<const raster::ShadedTriangle>(node.triangles.begin(), node.triangles.count()),
                                   std::span<std::uint32_t>(node.order.begin(), node.order.count()));
    node.box = any ? box_around(Rect{left - 1.0, top - 1.0, right - left + 2.0, bottom - top + 2.0}) : PixelBox{};
    return true;
}

// Brings one dirty node up to date; false when storage ran out (the node
// then draws nothing until a later settle succeeds).
[[nodiscard]] bool settle_node(GraphicsSceneState& state, Node& node) noexcept {
    const GraphicsTransform to_device = node.transform.then(state.view);
    if (node.kind != NodeKind::mesh) {
        const double scale = to_device.linear_scale();
        const bool rescaled = node.local_scale > 0.0 &&
                              (scale > node.local_scale * rescale_ratio || scale * rescale_ratio < node.local_scale);
        if (node.shape_stale || rescaled || node.local_scale == 0.0) {
            if (!rebuild_shape(state, node, scale)) {
                return false;
            }
            state.rebuilt = state.rebuilt + 1U;
            node.pose_stale = true;
            node.shape_stale = false;
        }
        if (node.pose_stale) {
            if (!pose_path(node, to_device)) {
                return false;
            }
            state.moved = state.moved + 1U;
        }
    } else if (node.pose_stale || node.shape_stale) {
        if (!pose_mesh(node, to_device)) {
            return false;
        }
        node.shape_stale = false;
        state.moved = state.moved + 1U;
    }
    if (node.paint_stale) {
        build_paint_table(node.paint, node.device_paint);
        node.paint_stale = false;
        node.pose_stale = true;
    }
    if (node.pose_stale) {
        node.paint_mappable = build_paint_map(node.paint, to_device, node.device_paint);
        node.pose_stale = false;
    }
    return true;
}

void order_nodes(GraphicsSceneState& state) noexcept {
    state.draw_order.clear();
    for (std::size_t slot = 0U; slot < state.nodes.count(); ++slot) {
        if (state.nodes[slot].present) {
            static_cast<void>(state.draw_order.push_copy(static_cast<std::uint32_t>(slot)));
        }
    }
    const stxlib::Vector<Node>& nodes = state.nodes;
    std::span<std::uint32_t> order(state.draw_order.begin(), state.draw_order.count());
    // Insertion sort by sequence: adds append in order, so the list is
    // almost sorted (only reused slots are out of place).
    for (std::size_t index = 1U; index < order.size(); ++index) {
        const std::uint32_t slot = order[index];
        const std::uint64_t key = nodes[slot].sequence;
        std::size_t at = index;
        // index: 0 < at <= index < order.size(), the insertion sort's walk.
        while (at > 0U && nodes[order[at - 1U]].sequence > key) {
            // index: as the line above.
            order[at] = order[at - 1U];
            --at;
        }
        order[at] = slot;
    }
    state.order_stale = false;
}

void mark(Node& node) noexcept { node.dirty = true; }

void draw_path_node(GraphicsSceneState& state, const Node& node, PixelBox clip, const GraphicsTarget& target) noexcept {
    if (node.paint.kind != GraphicsPaintKind::solid && !node.paint_mappable) {
        return;
    }
    PaintSink sink(node.device_paint, target);
    const PolygonFillRule rule = node.kind == NodeKind::stroke ? PolygonFillRule::nonzero : node.rule;
    const std::span<const Point> points(node.device_points.begin(), node.local.points.count());
    for (std::int32_t band_top = clip.top; band_top < clip.bottom; band_top += CoverageRaster::band_rows) {
        const PixelBox band{clip.left, band_top, clip.right, std::min(clip.bottom, band_top + CoverageRaster::band_rows)};
        if (!state.raster.begin(band)) {
            return;
        }
        std::size_t start = 0U;
        for (const std::uint32_t end : node.local.ends) {
            state.raster.add_polygon(points.subspan(start, end - start));
            start = end;
        }
        state.raster.resolve(rule, sink);
    }
}

[[nodiscard]] bool draw_mesh_node(GraphicsSceneState& state, const Node& node, PixelBox clip,
                                  const GraphicsTarget& target) noexcept {
    const raster::ShadedTriangleTarget shaded{target.pixels.data(), target.row_bytes, target.width, target.height};
    const raster::ShadedPixelBox box{clip.left, clip.top, clip.right, clip.bottom};
    const bool drawn = raster::draw_shaded_triangles(
        std::span<const raster::ShadedTriangle>(node.triangles.begin(), node.triangles.count()),
        std::span<const std::uint32_t>(node.order.begin(), node.order.count()), box,
        raster::ShadedSampling::four_by_four, raster::ShadedCompositing::source_over, shaded, state.band);
    return drawn;
}

} // namespace
} // namespace detail

using detail::GraphicsSceneState;
using detail::Node;
using detail::NodeKind;

GraphicsScene::GraphicsScene() : state_(std::make_unique<GraphicsSceneState>()) {}
GraphicsScene::~GraphicsScene() = default;
GraphicsScene::GraphicsScene(GraphicsScene&& other) noexcept = default;
GraphicsScene& GraphicsScene::operator=(GraphicsScene&& other) noexcept = default;

GraphicsAdded GraphicsScene::add_fill(PaintPathView path, PolygonFillRule rule, const GraphicsPaint& paint) {
    GraphicsSceneState& state = *state_;
    if (!valid_paint_path(path) || !detail::paint_drawable(paint)) {
        return GraphicsAdded{GraphicsCheck::invalid_argument, GraphicsNodeId{}};
    }
    GraphicsNodeId id{};
    Node* const node = detail::new_node(state, id);
    if (node == nullptr) {
        return GraphicsAdded{GraphicsCheck::out_of_memory, GraphicsNodeId{}};
    }
    (*node).kind = NodeKind::fill;
    (*node).rule = rule;
    (*node).paint = paint;
    const bool filled = detail::copy_path(path, *node);
    return detail::publish_node(state, *node, id, filled);
}

GraphicsAdded GraphicsScene::add_stroke(PaintPathView path, const GraphicsStroke& stroke, const GraphicsPaint& paint) {
    GraphicsSceneState& state = *state_;
    if (!valid_paint_path(path) || !detail::paint_drawable(paint) ||
        detail::check_stroke(stroke) != GraphicsCheck::ok) {
        return GraphicsAdded{GraphicsCheck::invalid_argument, GraphicsNodeId{}};
    }
    GraphicsNodeId id{};
    Node* const node = detail::new_node(state, id);
    if (node == nullptr) {
        return GraphicsAdded{GraphicsCheck::out_of_memory, GraphicsNodeId{}};
    }
    (*node).kind = NodeKind::stroke;
    (*node).stroke = stroke;
    (*node).paint = paint;
    const bool filled = detail::copy_path(path, *node);
    return detail::publish_node(state, *node, id, filled);
}

GraphicsAdded GraphicsScene::add_mesh(std::span<const GraphicsMeshVertex> vertices,
                                      std::span<const std::uint32_t> indices) {
    GraphicsSceneState& state = *state_;
    if (detail::check_mesh(vertices, indices) != GraphicsCheck::ok) {
        return GraphicsAdded{GraphicsCheck::invalid_argument, GraphicsNodeId{}};
    }
    GraphicsNodeId id{};
    Node* const node = detail::new_node(state, id);
    if (node == nullptr) {
        return GraphicsAdded{GraphicsCheck::out_of_memory, GraphicsNodeId{}};
    }
    (*node).kind = NodeKind::mesh;
    (*node).paint = GraphicsPaint{};
    (*node).mesh_vertices.clear();
    (*node).mesh_indices.clear();
    const bool filled =
        (*node).mesh_vertices.append_copies(stxlib::View<GraphicsMeshVertex>(vertices.data(), vertices.size())).succeeded() &&
        (*node).mesh_indices.append_copies(stxlib::View<std::uint32_t>(indices.data(), indices.size())).succeeded();
    return detail::publish_node(state, *node, id, filled);
}

GraphicsCheck GraphicsScene::remove(GraphicsNodeId id) {
    GraphicsSceneState& state = *state_;
    Node* const node = detail::node_at(state, id);
    if (node == nullptr) {
        return GraphicsCheck::invalid_argument;
    }
    if ((*node).drawn) {
        detail::add_damage(state, (*node).drawn_box);
    }
    (*node).present = false;
    (*node).drawn = false;
    (*node).dirty = false;
    (*node).generation = (*node).generation + 1U;
    // Room was reserved for every slot when the node was added.
    static_cast<void>(state.free_slots.push_copy(id.slot));
    state.live = state.live - 1U;
    state.order_stale = true;
    return GraphicsCheck::ok;
}

void GraphicsScene::clear() noexcept {
    GraphicsSceneState& state = *state_;
    for (std::size_t slot = 0U; slot < state.nodes.count(); ++slot) {
        Node& node = state.nodes[slot];
        if (!node.present) {
            continue;
        }
        if (node.drawn) {
            detail::add_damage(state, node.drawn_box);
        }
        node.present = false;
        node.drawn = false;
        node.generation = node.generation + 1U;
        static_cast<void>(state.free_slots.push_copy(static_cast<std::uint32_t>(slot)));
    }
    state.live = 0U;
    state.order_stale = true;
}

GraphicsCheck GraphicsScene::set_transform(GraphicsNodeId id, const GraphicsTransform& transform) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr || !transform.finite()) {
        return GraphicsCheck::invalid_argument;
    }
    if (!((*node).transform == transform)) {
        (*node).transform = transform;
        (*node).pose_stale = true;
        detail::mark(*node);
    }
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::set_paint(GraphicsNodeId id, const GraphicsPaint& paint) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr || (*node).kind == NodeKind::mesh || !detail::paint_drawable(paint)) {
        return GraphicsCheck::invalid_argument;
    }
    (*node).paint = paint;
    (*node).paint_stale = true;
    detail::mark(*node);
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::set_path(GraphicsNodeId id, PaintPathView path) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr || (*node).kind == NodeKind::mesh || !valid_paint_path(path)) {
        return GraphicsCheck::invalid_argument;
    }
    // Room first, so a refusal keeps the old path.
    if ((*node).verbs.reserve(path.verbs.size()).failed() || (*node).path_points.reserve(path.points.size()).failed()) {
        return GraphicsCheck::out_of_memory;
    }
    static_cast<void>(detail::copy_path(path, *node));
    (*node).shape_stale = true;
    detail::mark(*node);
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::set_stroke(GraphicsNodeId id, const GraphicsStroke& stroke) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr || (*node).kind != NodeKind::stroke || detail::check_stroke(stroke) != GraphicsCheck::ok) {
        return GraphicsCheck::invalid_argument;
    }
    (*node).stroke = stroke;
    (*node).shape_stale = true;
    detail::mark(*node);
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::set_mesh_vertices(GraphicsNodeId id, std::span<const GraphicsMeshVertex> vertices) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr || (*node).kind != NodeKind::mesh || vertices.size() != (*node).mesh_vertices.count()) {
        return GraphicsCheck::invalid_argument;
    }
    for (const GraphicsMeshVertex& vertex : vertices) {
        if (!detail::finite_point(vertex.position)) {
            return GraphicsCheck::invalid_argument;
        }
    }
    // One borrow of the stored vertices (as many as given, checked above):
    // indexing the node's vector would load its storage again after every
    // vertex stored.
    const stxlib::MutableView<GraphicsMeshVertex> stored = (*node).mesh_vertices.mutable_view();
    for (std::size_t index = 0U; index < vertices.size(); ++index) {
        stored[index] = vertices[index];
    }
    (*node).shape_stale = true;
    detail::mark(*node);
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::set_visible(GraphicsNodeId id, bool visible) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr) {
        return GraphicsCheck::invalid_argument;
    }
    if ((*node).visible != visible) {
        (*node).visible = visible;
        detail::mark(*node);
    }
    return GraphicsCheck::ok;
}

bool GraphicsScene::contains(GraphicsNodeId id) const noexcept {
    return detail::node_at(*state_, id) != nullptr;
}

std::size_t GraphicsScene::node_count() const noexcept { return (*state_).live; }

void GraphicsScene::set_background(Color color) noexcept {
    GraphicsSceneState& state = *state_;
    const Color ground{color.red, color.green, color.blue, 255U};
    if (!(state.background == ground)) {
        state.background = ground;
        state.all_damaged = true;
    }
}

GraphicsCheck GraphicsScene::set_view_transform(const GraphicsTransform& transform) {
    GraphicsSceneState& state = *state_;
    if (!transform.finite()) {
        return GraphicsCheck::invalid_argument;
    }
    if (state.view == transform) {
        return GraphicsCheck::ok;
    }
    state.view = transform;
    state.all_damaged = true;
    for (Node& node : state.nodes) {
        if (node.present) {
            node.pose_stale = true;
            node.dirty = true;
        }
    }
    return GraphicsCheck::ok;
}

void GraphicsScene::set_extent(std::uint32_t width, std::uint32_t height) noexcept {
    GraphicsSceneState& state = *state_;
    if (state.width != width || state.height != height) {
        state.width = width;
        state.height = height;
        state.whole = Rect{0.0, 0.0, static_cast<double>(width), static_cast<double>(height)};
        state.all_damaged = true;
    }
}

GraphicsCheck GraphicsScene::settle() {
    GraphicsSceneState& state = *state_;
    if (state.order_stale) {
        detail::order_nodes(state);
    }
    bool short_of_memory = false;
    for (Node& node : state.nodes) {
        if (!node.present || !node.dirty) {
            continue;
        }
        const detail::PixelBox before = node.drawn ? node.drawn_box : detail::PixelBox{};
        const bool settled = detail::settle_node(state, node);
        short_of_memory = short_of_memory || !settled;
        const bool shown = settled && node.visible;
        detail::add_damage(state, before);
        if (shown) {
            detail::add_damage(state, node.box);
        }
        node.drawn = shown;
        node.drawn_box = shown ? node.box : detail::PixelBox{};
        node.dirty = !settled;
    }
    if (short_of_memory) {
        state.all_damaged = true;
        return GraphicsCheck::out_of_memory;
    }
    return GraphicsCheck::ok;
}

std::span<const Rect> GraphicsScene::damage() const& noexcept {
    const GraphicsSceneState& state = *state_;
    if (state.all_damaged) {
        if (state.width == 0U || state.height == 0U) {
            return std::span<const Rect>();
        }
        return std::span<const Rect>(&state.whole, 1U);
    }
    return std::span<const Rect>(state.damage.begin(), state.damage.count());
}

void GraphicsScene::take_damage() noexcept {
    GraphicsSceneState& state = *state_;
    state.damage.clear();
    state.all_damaged = false;
}

GraphicsCheck GraphicsScene::render(const GraphicsTarget& target, std::span<const Rect> region,
                                    GraphicsStatistics& statistics) {
    GraphicsSceneState& state = *state_;
    if (!valid_graphics_target(target)) {
        return GraphicsCheck::invalid_target;
    }
    statistics.outlines_rebuilt = statistics.outlines_rebuilt + state.rebuilt;
    statistics.outlines_moved = statistics.outlines_moved + state.moved;
    state.rebuilt = 0U;
    state.moved = 0U;
    const detail::PixelBox whole{0, 0, static_cast<std::int32_t>(target.width), static_cast<std::int32_t>(target.height)};
    GraphicsCheck outcome = GraphicsCheck::ok;
    for (const Rect& rect : region) {
        const detail::PixelBox clip = detail::intersect_boxes(detail::box_around(rect), whole);
        if (clip.empty()) {
            continue;
        }
        detail::fill_opaque(target, clip, state.background);
        statistics.rectangles_repaired = statistics.rectangles_repaired + 1U;
        statistics.pixels_repaired = statistics.pixels_repaired + static_cast<std::uint64_t>(detail::box_area(clip));
        for (const std::uint32_t slot : state.draw_order) {
            const Node& node = state.nodes[slot];
            if (!node.present || !node.drawn) {
                continue;
            }
            const detail::PixelBox inside = detail::intersect_boxes(node.box, clip);
            if (inside.empty()) {
                continue;
            }
            statistics.nodes_drawn = statistics.nodes_drawn + 1U;
            if (node.kind == NodeKind::mesh) {
                if (!detail::draw_mesh_node(state, node, inside, target)) {
                    outcome = GraphicsCheck::out_of_memory;
                }
                statistics.triangles_drawn = statistics.triangles_drawn + node.triangles.count();
                continue;
            }
            detail::draw_path_node(state, node, inside, target);
        }
    }
    return outcome;
}

} // namespace gui_forms::graphics
