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
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/detail/lifetime_attributes.hpp"

#include "../../core/raster/shaded_triangles/shaded_triangles.hpp"
#include "../coverage/coverage_raster.hpp"
#include "../paint/paint_kernels.hpp"
#include "../stroke/stroke_outline.hpp"
#include "brush_rows.hpp"
#include "stroke_runs.hpp"

#include <stxlib/vector.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <limits>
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
    std::shared_ptr<const PathSource> source{};
    std::unique_ptr<PreparedBrush> brush{};
    stxlib::Optional<Rect> clip{};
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
    PixelBox opaque_candidate{};
    // The bounds the presented frames hold for this node (damage on change).
    PixelBox drawn_box{};
    bool drawn{};
};

struct GraphicsSceneState final : public gui_forms::LibraryAllocated {
    stxlib::Vector<Node> nodes{};
    stxlib::Vector<std::uint32_t> free_slots{};
    stxlib::Vector<std::uint32_t> draw_order{};
    bool order_stale{};
    // Structural edits rebuild the order and settle by slot. Otherwise
    // only the first write to each node queues its slot.
    stxlib::Vector<std::uint32_t> dirty_slots{};
    bool scan_all{true};
    std::int64_t damage_area{};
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
    DashScratch dashes{};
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
    const std::int64_t area = box_area(clipped);
    // Once even the clears cost a frame, stop merging and draw once.
    // This also bounds bookkeeping when thousands of objects move.
    if (state.damage_area >= box_area(extent_box(state))) {
        state.all_damaged = true;
        return;
    }
    for (Rect& existing : state.damage) {
        const PixelBox held = box_around(existing);
        if (intersect_boxes(held, clipped).empty()) {
            continue;
        }
        const PixelBox merged = united_boxes(held, clipped);
        // Overlapping boxes merge when that costs less than a quarter extra.
        const std::int64_t total = box_area(held) + area;
        if (box_area(merged) <= total + total / 4) {
            state.damage_area += box_area(merged) - box_area(held);
            existing = rect_of(merged);
            return;
        }
    }
    if (state.damage.count() < GraphicsScene::maximum_damage_rectangles) {
        if (state.damage.push_copy(rect_of(clipped)).succeeded()) {
            state.damage_area += area;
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
    state.damage_area += best_growth;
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
    node.source.reset();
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
    if (state.next_sequence == std::numeric_limits<std::uint64_t>::max()) {
        return nullptr;
    }
    if (!state.free_slots.empty()) {
        const std::uint32_t slot = state.free_slots.take_last();
        Node& node = state.nodes[slot];
        id = GraphicsNodeId{slot, node.generation};
        node.brush.reset();
        node.source.reset();
        node.clip.reset();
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
        state.draw_order.reserve(state.live + 1U).failed() || state.dirty_slots.reserve(state.live + 1U).failed()) {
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
    state.scan_all = true;
    state.order_stale = true;
    return GraphicsAdded{GraphicsCheck::ok, id};
}

// Flattens the node's path at its current scale into the scene's scratch;
// false when the scratch cannot grow.
[[nodiscard]] bool flatten_node(GraphicsSceneState& state, const Node& node, double tolerance,
                                FlattenedPath& flattened) noexcept {
    const stxlib::Vector<PaintPathVerb>& verbs = node.source ? (*node.source).verbs : node.verbs;
    const stxlib::Vector<Point>& points = node.source ? (*node.source).points : node.path_points;
    const PaintPathView path{std::span<const PaintPathVerb>(verbs.begin(), verbs.count()),
                             std::span<const Point>(points.begin(), points.count())};
    std::size_t point_room = std::max<std::size_t>(64U, points.count());
    for (std::size_t attempt = 0U; attempt < 12U; ++attempt) {
        if (state.flat_points.count() < point_room && state.flat_points.resize(point_room).failed()) {
            return false;
        }
        const std::size_t contour_room = verbs.count() + 1U;
        if (state.flat_contours.count() < contour_room && state.flat_contours.resize(contour_room).failed()) {
            return false;
        }
        flattened = flatten_paint_path(path, tolerance,
                                       std::span<Point>(state.flat_points.begin(), state.flat_points.count()),
                                       std::span<FlattenedContour>(state.flat_contours.begin(), state.flat_contours.count()));
        if (!flattened.truncated) {
            return true;
        }
        if (point_room > 1048576U / 2U) {
            return false;
        }
        point_room *= 2U;
    }
    return false;
}

// A repeated boundary must be folded before area integration. Folding
// after integration would treat two identical half-pixel edges as a full
// pixel (even for even-odd). Recognise repetitions at flatten time.
// Cyclic starts and either winding are permitted for simple closed rings.
[[nodiscard]] std::span<const Point> open_ring(std::span<const Point> points GUI_FORMS_LIFETIMEBOUND) noexcept {
    if (points.size() > 1U && points.front() == points.back()) {
        return points.first(points.size() - 1U);
    }
    return points;
}

[[nodiscard]] std::int32_t direction_of(std::span<const Point> ring, std::span<const Point> next) noexcept {
    if (ring.size() != next.size() || ring.size() < 3U) {
        return 0;
    }
    const std::span<const Point>::iterator at = std::find(next.begin(), next.end(), ring.front());
    if (at == next.end()) {
        return 0;
    }
    std::size_t forward = static_cast<std::size_t>(at - next.begin());
    std::size_t backward = forward;
    bool same = true;
    bool opposite = true;
    for (const Point point : ring) {
        same = same && point == next[forward];
        opposite = opposite && point == next[backward];
        if (!same && !opposite) {
            return 0;
        }
        forward = forward + 1U == next.size() ? 0U : forward + 1U;
        backward = backward == 0U ? next.size() - 1U : backward - 1U;
    }
    return same ? 1 : -1;
}

[[nodiscard]] std::size_t distinct_contours(std::span<const Point> points, std::span<const FlattenedContour> contours,
                                            PolygonFillRule rule) noexcept {
    if (contours.size() < 2U) {
        return contours.size();
    }
    std::size_t start = contours.front().end;
    const std::span<const Point> ring = open_ring(points.first(start));
    std::int64_t winding = 1;
    for (const FlattenedContour& contour : contours.subspan(1U)) {
        const std::span<const Point> next = open_ring(points.subspan(start, contour.end - start));
        const std::int32_t direction = direction_of(ring, next);
        if (direction == 0) {
            return contours.size();
        }
        winding += direction;
        start = contour.end;
    }
    return rule == PolygonFillRule::even_odd ? contours.size() % 2U : static_cast<std::size_t>(winding != 0);
}

[[nodiscard]] bool rebuild_shape(GraphicsSceneState& state, Node& node, double scale, GraphicsTransform map) noexcept {
    node.local.clear();
    node.local_scale = scale;
    const double tolerance = GraphicsScene::flattening_tolerance / std::max(scale, 1e-9);
    FlattenedPath flattened{};
    if (!flatten_node(state, node, tolerance, flattened)) {
        return false;
    }
    const bool cosmetic = node.brush && (*node.brush).settings.pen.cosmetic;
    if (cosmetic) {
        for (std::size_t index = 0U; index < flattened.point_count; ++index) {
            state.flat_points[index] = map.apply(state.flat_points[index]);
        }
    }
    const std::span<const Point> points(state.flat_points.begin(), flattened.point_count);
    const std::span<const FlattenedContour> contours(state.flat_contours.begin(), flattened.contour_count);
    if (node.kind == NodeKind::stroke && node.brush) {
        PreparedBrush& brush = *node.brush;
        const PenPattern& pen = brush.settings.pen;
        if (brush.uses_line() || brush.settings.edge.width > 0.0) {
            brush.line.clear();
            brush.contours.clear();
            if (brush.line.append_copies(stxlib::View<Point>(points.data(), points.size())).failed() ||
                brush.contours.append_copies(stxlib::View<FlattenedContour>(contours.data(), contours.size()))
                    .failed()) {
                return false;
            }
        }
        const double pen_tolerance = cosmetic ? GraphicsScene::flattening_tolerance : tolerance;
        if (pen.dash_count != 0U) {
            return state.dashes.split(points, contours, node.stroke, pen, pen_tolerance, node.local);
        }
        return append_stroke_outline(points, contours, node.stroke, pen_tolerance, node.local);
    }
    if (node.kind == NodeKind::stroke) {
        return append_stroke_outline(points, contours, node.stroke, tolerance, node.local);
    }
    const std::size_t count = distinct_contours(points, contours, node.rule);
    return append_fill_outline(points, contours.first(count), node.local);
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

// Detect on the transformed outline, once per changed pose. An authored
// rectangle under shear must stay on the general coverage path.
[[nodiscard]] PixelBox integral_box(std::span<const Point> points) noexcept {
    const std::span<const Point> ring = open_ring(points);
    if (ring.size() != 4U) {
        return {};
    }
    const Point a = ring[0];
    const Point b = ring[1];
    const Point c = ring[2];
    const Point d = ring[3];
    const bool horizontal = a.y == b.y && b.x == c.x && c.y == d.y && d.x == a.x;
    const bool vertical = a.x == b.x && b.y == c.y && c.x == d.x && d.y == a.y;
    if ((!horizontal && !vertical) || a.x != std::floor(a.x) || a.y != std::floor(a.y) || c.x != std::floor(c.x) ||
        c.y != std::floor(c.y) || !finite_point(a) || !finite_point(c)) {
        return {};
    }
    return box_around({std::min(a.x, c.x), std::min(a.y, c.y), std::abs(a.x - c.x), std::abs(a.y - c.y)});
}

[[nodiscard]] bool pose_path(Node& node, const GraphicsTransform& to_device) noexcept {
    const std::size_t count = node.local.points.count();
    if (node.device_points.count() < count && node.device_points.resize(count).failed()) {
        return false;
    }
    const stxlib::View<Point> local = node.local.points.view();
    const stxlib::MutableView<Point> device = node.device_points.mutable_view();
    for (std::size_t index = 0U; index < count; ++index) {
        device[index] = to_device.apply(local[index]);
    }
    const std::span<const Point> points(device.data(), count);
    node.box = bounds_of(points);
    node.opaque_candidate = node.local.ends.count() == 1U ? integral_box(points) : PixelBox{};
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

[[nodiscard]] bool prepare_strip(Node& node, const GraphicsTransform& map, PixelBox viewport) noexcept {
    PreparedBrush& brush = *node.brush;
    const BrushSettings& settings = brush.settings;
    brush.have_strip = brush.uses_line() || settings.edge.width > 0.0;
    if (!brush.have_strip) {
        return true;
    }
    const PixelBox visible = intersect_boxes(node.box, viewport);
    if (!brush.strip.begin(visible)) {
        return false;
    }
    if (visible.empty()) {
        return true;
    }
    const bool stroke = node.kind == NodeKind::stroke;
    const double half = stroke ? node.stroke.width * 0.5 : 0.0;
    const double determinant = map.xx * map.yy - map.xy * map.yx;
    const double scale = std::sqrt(map.xx * map.xx + map.xy * map.xy + map.yx * map.yx + map.yy * map.yy);
    const double reach = stroke ? half * scale * (node.stroke.join == StrokeJoin::miter ? node.stroke.miter_limit : 1.5)
                                : settings.edge.width;
    const std::size_t count = stroke ? brush.contours.count() : node.local.ends.count();
    const stxlib::Vector<Point>& points = stroke ? brush.line : node.local.points;
    std::size_t first = 0U;
    for (std::size_t contour = 0U; contour < count; ++contour) {
        const std::size_t end = stroke ? brush.contours[contour].end : node.local.ends[contour];
        double start = 0.0;
        for (std::size_t index = first; index < end; ++index) {
            if (stroke && index + 1U == end) {
                break;
            }
            const Point a = points[index];
            // index: index < end, the contour's end in points; the last point wraps to first.
            const Point b = points[index + 1U == end ? first : index + 1U];
            const double length = stxlib::math::hypot(b.x - a.x, b.y - a.y);
            const Point from = map.apply(a);
            const Point to = map.apply(b);
            const double device_length = stxlib::math::hypot(to.x - from.x, to.y - from.y);
            if (length > 0.0 && device_length > 0.0 && determinant != 0.0) {
                const double normal_scale = determinant * length / device_length;
                if (!brush.strip.segment(from, to, start, length, reach, half, settings.edge.width, normal_scale)) {
                    return false;
                }
            }
            start += length;
        }
        first = end;
    }
    return true;
}

// Brings one dirty node up to date; false when storage ran out (the node
// then draws nothing until a later settle succeeds).
[[nodiscard]] bool settle_node(GraphicsSceneState& state, Node& node) noexcept {
    const GraphicsTransform to_device = node.transform.then(state.view);
    const bool cosmetic = node.brush && (*node.brush).settings.pen.cosmetic;
    const GraphicsTransform geometry = cosmetic ? GraphicsTransform{} : to_device;
    const bool geometry_changed = node.pose_stale || node.shape_stale;
    if (node.kind != NodeKind::mesh) {
        const double scale = to_device.linear_scale();
        const bool rescaled = node.local_scale > 0.0 &&
                              (scale > node.local_scale * rescale_ratio || scale * rescale_ratio < node.local_scale);
        if (node.shape_stale || rescaled || node.local_scale == 0.0 || (cosmetic && node.pose_stale)) {
            if (!rebuild_shape(state, node, scale, to_device)) {
                return false;
            }
            state.rebuilt = state.rebuilt + 1U;
            node.pose_stale = true;
            node.shape_stale = false;
        }
        if (node.pose_stale) {
            if (!pose_path(node, geometry)) {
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
        GraphicsTransform paint_map = to_device;
        if (node.brush) {
            const BrushPlacement placement = (*node.brush).settings.placement;
            paint_map = placement.transform;
            if (placement.space == BrushSpace::local) {
                paint_map = paint_map.then(to_device);
            } else if (placement.space == BrushSpace::drawing) {
                paint_map = paint_map.then(state.view);
            }
            (*node.brush).mapped = invert(paint_map, (*node.brush).coordinates);
        }
        node.paint_mappable = build_paint_map(node.paint, paint_map, node.device_paint);
        node.pose_stale = false;
    }
    if (node.brush && (geometry_changed || (*node.brush).geometry_dirty)) {
        (*node.brush).coverage.reset();
        (*node.brush).geometry_dirty = true;
        if (!prepare_strip(node, geometry, extent_box(state))) {
            return false;
        }
        (*node.brush).geometry_dirty = false;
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

void mark(GraphicsSceneState& state, Node& node, std::uint32_t slot) noexcept {
    if (node.dirty) {
        return;
    }
    node.dirty = true;
    if (!state.scan_all && state.dirty_slots.push_copy(slot).failed()) {
        state.scan_all = true;
    }
}

[[nodiscard]] bool draw_outline(GraphicsSceneState& state, const Node& node, PixelBox clip,
                                const GraphicsTarget& target, CoverageSink& sink) noexcept {
    const PolygonFillRule rule = node.kind == NodeKind::stroke ? PolygonFillRule::nonzero : node.rule;
    const std::span<const Point> points(node.device_points.begin(), node.local.points.count());
    // A partial repair of a small shape should use the same winding
    // prefix as a full redraw. Clip its output, keeping the origin fixed.
    // Large offscreen paths still pay only for the requested area.
    const std::int32_t origin = std::max(0, node.box.left);
    const std::int32_t end = std::min(static_cast<std::int32_t>(target.width), node.box.right);
    const bool compact = end - origin <= CoverageRaster::band_rows && clip.left >= origin && clip.right <= end;
    const std::int32_t left = compact ? origin : clip.left;
    const std::int32_t right = compact ? end : clip.right;
    for (std::int32_t band_top = clip.top; band_top < clip.bottom; band_top += CoverageRaster::band_rows) {
        const PixelBox band{left, band_top, right, std::min(clip.bottom, band_top + CoverageRaster::band_rows)};
        if (!state.raster.begin(band)) {
            return false;
        }
        std::size_t start = 0U;
        for (const std::uint32_t contour_end : node.local.ends) {
            state.raster.add_polygon(points.subspan(start, contour_end - start));
            start = contour_end;
        }
        state.raster.resolve(rule, sink, clip);
    }
    return true;
}

[[nodiscard]] bool draw_path_node(GraphicsSceneState& state, const Node& node, PixelBox clip,
                                  const GraphicsTarget& target) noexcept {
    if (!node.paint_mappable) {
        return true;
    }
    if (node.brush && ((*node.brush).have_strip || (*node.brush).settings.cell)) {
        if (!(*node.brush).mapped) {
            return true;
        }
        BrushRows ink(*node.brush, node.device_paint, target, node.stroke.width);
        CoverageCache& cache = (*node.brush).coverage;
        const PixelBox visible = intersect_boxes(node.box, extent_box(state));
        if (!cache.ready() && cache.prepare(visible)) {
            if (!draw_outline(state, node, visible, target, cache)) {
                return false;
            }
            cache.mark_ready();
        }
        if (cache.ready()) {
            cache.replay(clip, ink);
            return true;
        }
        return draw_outline(state, node, clip, target, ink);
    }
    PaintSink sink(node.device_paint, target);
    if (node.device_paint.opaque && !node.opaque_candidate.empty()) {
        const PixelBox box = intersect_boxes(node.opaque_candidate, clip);
        if (!box.empty()) {
            sink.opaque_box(box);
        }
        return true;
    }
    return draw_outline(state, node, clip, target, sink);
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

namespace {

[[nodiscard]] detail::PreparedBrush* brush_for(Node& node) noexcept {
    if (!node.brush) {
        node.brush.reset(new (std::nothrow) detail::PreparedBrush{});
    }
    return node.brush.get();
}

void set_inks(detail::BrushSettings& settings, stxlib::View<Color> palette) noexcept {
    settings.color_count = palette.count();
    for (std::size_t index = 0U; index < palette.count(); ++index) {
        settings.colors[index] = detail::premultiply(palette[index]);
    }
}

} // namespace

GraphicsAdded GraphicsScene::add_instance(GraphicsNodeId source, GraphicsTransform transform) {
    GraphicsSceneState& state = *state_;
    Node* const original = detail::node_at(state, source);
    if (original == nullptr || (*original).kind == NodeKind::mesh || !transform.finite()) {
        return {GraphicsCheck::invalid_argument, {}};
    }
    // Promote to shared storage only on the first instance. The source
    // remains independently editable, including after all copies vanish.
    if (!(*original).source) {
        try {
            const std::shared_ptr<detail::PathSource> saved =
                gui_forms::detail::make_library_shared<detail::PathSource>();
            (*saved).verbs = std::move((*original).verbs);
            (*saved).points = std::move((*original).path_points);
            (*original).source = saved;
        } catch (const std::bad_alloc&) {
            return {GraphicsCheck::out_of_memory, {}};
        }
    }
    std::unique_ptr<detail::PreparedBrush> prepared{};
    if ((*original).brush) {
        prepared.reset(new (std::nothrow) detail::PreparedBrush{});
        if (!prepared) {
            return {GraphicsCheck::out_of_memory, {}};
        }
        (*prepared).settings = (*(*original).brush).settings;
    }
    GraphicsNodeId id{};
    Node* const node = detail::new_node(state, id);
    if (node == nullptr) {
        return {GraphicsCheck::out_of_memory, {}};
    }
    // new_node may relocate the entire array. Fetch the source again.
    const Node& from = state.nodes[source.slot];
    (*node).kind = from.kind;
    (*node).paint = from.paint;
    (*node).rule = from.rule;
    (*node).stroke = from.stroke;
    (*node).source = from.source;
    (*node).clip = from.clip;
    (*node).brush = std::move(prepared);
    const GraphicsAdded result = detail::publish_node(state, *node, id, true);
    if (result.check == GraphicsCheck::ok) {
        (*node).transform = transform;
    }
    return result;
}

GraphicsCheck GraphicsScene::set_clip(GraphicsNodeId id, Rect clip) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr || !clip.finite() || clip.width < 0.0 || clip.height < 0.0 || !std::isfinite(clip.right()) ||
        !std::isfinite(clip.bottom())) {
        return GraphicsCheck::invalid_argument;
    }
    (*node).clip.set(clip);
    detail::mark(*state_, *node, id.slot);
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::clear_clip(GraphicsNodeId id) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr) {
        return GraphicsCheck::invalid_argument;
    }
    (*node).clip.reset();
    detail::mark(*state_, *node, id.slot);
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::set_pen_pattern(GraphicsNodeId id, const PenPattern& pattern) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr || (*node).kind != NodeKind::stroke || !detail::valid_pen(pattern)) {
        return GraphicsCheck::invalid_argument;
    }
    detail::PreparedBrush* const brush = brush_for(*node);
    if (brush == nullptr) {
        return GraphicsCheck::out_of_memory;
    }
    (*brush).settings.pen = pattern;
    (*node).shape_stale = true;
    detail::mark(*state_, *node, id.slot);
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::set_brush_placement(GraphicsNodeId id, BrushPlacement placement) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr || (*node).kind == NodeKind::mesh ||
        !detail::valid_placement(placement, (*node).kind == NodeKind::stroke)) {
        return GraphicsCheck::invalid_argument;
    }
    detail::PreparedBrush* const brush = brush_for(*node);
    if (brush == nullptr) {
        return GraphicsCheck::out_of_memory;
    }
    const bool followed = (*brush).uses_line();
    (*brush).settings.placement = placement;
    if (followed != (*brush).uses_line()) {
        (*node).shape_stale = true;
    }
    (*node).pose_stale = true;
    detail::mark(*state_, *node, id.slot);
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::set_texture(GraphicsNodeId id, std::uint32_t width, std::uint32_t height,
                                         stxlib::View<InkSample> samples, stxlib::View<Color> palette) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr || (*node).kind == NodeKind::mesh || width > 1024U || height > 1024U ||
        (width == 0U) != (height == 0U) || samples.count() != width * height || palette.count() > 256U || (width == 0U && !palette.empty())) {
        return GraphicsCheck::invalid_argument;
    }
    std::shared_ptr<detail::InkCell> cell{};
    if (width != 0U) {
        std::size_t required = 0U;
        for (std::size_t i = 0U; i < samples.count(); ++i) {
            const InkSample sample = samples[i];
            required = std::max(required, static_cast<std::size_t>(sample.index) + 1U);
        }
        if (!palette.empty() && palette.count() < required) {
            return GraphicsCheck::invalid_argument;
        }
        try {
            cell = gui_forms::detail::make_library_shared<detail::InkCell>();
        } catch (const std::bad_alloc&) {
            return GraphicsCheck::out_of_memory;
        }
        (*cell).width = width;
        (*cell).height = height;
        (*cell).required = required;
        if ((*cell).samples.append_copies(samples).failed()) {
            return GraphicsCheck::out_of_memory;
        }
    }
    detail::PreparedBrush* const brush = brush_for(*node);
    if (brush == nullptr) {
        return GraphicsCheck::out_of_memory;
    }
    (*brush).settings.cell = std::move(cell);
    set_inks((*brush).settings, palette);
    (*node).pose_stale = true;
    detail::mark(*state_, *node, id.slot);
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::set_palette(GraphicsNodeId id, stxlib::View<Color> palette) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr || !(*node).brush || palette.count() > 256U) {
        return GraphicsCheck::invalid_argument;
    }
    detail::BrushSettings& settings = (*(*node).brush).settings;
    if (!settings.cell || (!palette.empty() && palette.count() < (*settings.cell).required)) {
        return GraphicsCheck::invalid_argument;
    }
    set_inks(settings, palette);
    detail::mark(*state_, *node, id.slot);
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::set_edge_profile(GraphicsNodeId id, EdgeProfile profile) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr || (*node).kind == NodeKind::mesh || !detail::finite_point(profile.light) ||
        !(profile.width == 0.0 || (profile.width >= 1.0 / 256.0 && profile.width <= 128.0)) ||
        !(std::abs(profile.height) <= 128.0) || std::abs(profile.light.x) > 1024.0 ||
        std::abs(profile.light.y) > 1024.0) {
        return GraphicsCheck::invalid_argument;
    }
    detail::PreparedBrush* const brush = brush_for(*node);
    if (brush == nullptr) {
        return GraphicsCheck::out_of_memory;
    }
    // The cubic profile has a fixed derivative. Height and lighting only
    // scale the cached slopes, so neither causes another contour walk.
    if ((*brush).settings.edge.width != profile.width) {
        (*brush).geometry_dirty = true;
        if ((*node).kind == NodeKind::stroke) {
            (*node).shape_stale = true;
        }
    }
    (*brush).settings.edge = profile;
    detail::mark(*state_, *node, id.slot);
    return GraphicsCheck::ok;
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
    (*node).brush.reset();
    (*node).source.reset();
    (*node).present = false;
    (*node).drawn = false;
    (*node).dirty = false;
    if ((*node).generation != std::numeric_limits<std::uint32_t>::max()) {
        ++(*node).generation;
        // Room was reserved for every slot at add.
        static_cast<void>(state.free_slots.push_copy(id.slot));
    }
    state.live = state.live - 1U;
    state.scan_all = true;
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
        node.brush.reset();
        node.source.reset();
        node.present = false;
        node.drawn = false;
        if (node.generation != std::numeric_limits<std::uint32_t>::max()) {
            ++node.generation;
            static_cast<void>(state.free_slots.push_copy(static_cast<std::uint32_t>(slot)));
        }
    }
    state.live = 0U;
    state.scan_all = true;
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
        detail::mark(*state_, *node, id.slot);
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
    detail::mark(*state_, *node, id.slot);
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
    detail::mark(*state_, *node, id.slot);
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::set_stroke(GraphicsNodeId id, const GraphicsStroke& stroke) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr || (*node).kind != NodeKind::stroke || detail::check_stroke(stroke) != GraphicsCheck::ok) {
        return GraphicsCheck::invalid_argument;
    }
    (*node).stroke = stroke;
    (*node).shape_stale = true;
    detail::mark(*state_, *node, id.slot);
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
    detail::mark(*state_, *node, id.slot);
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene::set_visible(GraphicsNodeId id, bool visible) {
    Node* const node = detail::node_at(*state_, id);
    if (node == nullptr) {
        return GraphicsCheck::invalid_argument;
    }
    if ((*node).visible != visible) {
        (*node).visible = visible;
        detail::mark(*state_, *node, id.slot);
    }
    return GraphicsCheck::ok;
}

namespace {

struct Crossing final {
    std::int64_t winding{};
    bool close{};

    void edge(Point a, Point b, Point point, double tolerance) noexcept {
        const double x = b.x - a.x;
        const double y = b.y - a.y;
        const double px = point.x - a.x;
        const double py = point.y - a.y;
        const double area = x * py - y * px;
        if (a.y <= point.y && b.y > point.y && area > 0.0) {
            ++winding;
        } else if (a.y > point.y && b.y <= point.y && area < 0.0) {
            --winding;
        }
        const double length2 = x * x + y * y;
        if (length2 > 0.0) {
            const double t = std::clamp((px * x + py * y) / length2, 0.0, 1.0);
            const double rx = px - x * t;
            const double ry = py - y * t;
            close = close || rx * rx + ry * ry <= tolerance * tolerance;
        }
    }
};

[[nodiscard]] bool covers(const Node& node, GraphicsTransform map, Point point, double tolerance) noexcept {
    if (node.kind == NodeKind::mesh) {
        for (std::size_t i = 0U; i < node.mesh_indices.count(); i += 3U) {
            // index: a mesh admits triples of indices into its own vertex list.
            const Point a = map.apply(node.mesh_vertices[node.mesh_indices[i]].position);
            // index: as the line above.
            const Point b = map.apply(node.mesh_vertices[node.mesh_indices[i + 1U]].position);
            // index: as the line above.
            const Point c = map.apply(node.mesh_vertices[node.mesh_indices[i + 2U]].position);
            if ((b.x - a.x) * (c.y - a.y) == (b.y - a.y) * (c.x - a.x)) {
                continue;
            }
            Crossing hit{};
            hit.edge(a, b, point, tolerance);
            hit.edge(b, c, point, tolerance);
            hit.edge(c, a, point, tolerance);
            if (hit.close || hit.winding != 0) {
                return true;
            }
        }
        return false;
    }
    Crossing hit{};
    std::size_t start = 0U;
    for (const std::uint32_t end : node.local.ends) {
        if (end > start) {
            // index: end > start >= 0, tested above; end is a contour end in device_points.
            Point last = node.device_points[end - 1U];
            for (std::size_t i = start; i < end; ++i) {
                const Point next = node.device_points[i];
                hit.edge(last, next, point, tolerance);
                last = next;
            }
        }
        start = end;
    }
    if (hit.close) {
        return true;
    }
    if (node.kind == NodeKind::fill && node.rule == PolygonFillRule::even_odd) {
        return hit.winding % 2 != 0;
    }
    return hit.winding != 0;
}

} // namespace

stxlib::Optional<GraphicsPick> GraphicsScene::pick(Point device, double tolerance) const noexcept {
    using Result = stxlib::Optional<GraphicsPick>;
    const GraphicsSceneState& state = *state_;
    if (!detail::finite_point(device) || !std::isfinite(tolerance) || tolerance < 0.0 || state.order_stale ||
        !state.whole.contains(device)) {
        return Result::none();
    }
    for (std::size_t i = state.draw_order.count(); i != 0U; --i) {
        // index: i != 0, the loop's test, and i <= draw_order.count().
        const std::uint32_t slot = state.draw_order[i - 1U];
        const Node& node = state.nodes[slot];
        if (!node.drawn || node.dirty || node.box.empty() || device.x < node.box.left - tolerance ||
            device.x > node.box.right + tolerance || device.y < node.box.top - tolerance ||
            device.y > node.box.bottom + tolerance || (node.clip.present() && !(*node.clip.value()).contains(device))) {
            continue;
        }
        const GraphicsTransform map = node.transform.then(state.view);
        GraphicsTransform inverse{};
        if (detail::invert(map, inverse) && covers(node, map, device, tolerance)) {
            return Result::of(GraphicsPick{GraphicsNodeId{slot, node.generation}, inverse.apply(device)});
        }
    }
    return Result::none();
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
    state.scan_all = true;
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
        // Brush tiles and their coverage were clipped to the old view.
        for (std::size_t slot = 0U; slot < state.nodes.count(); ++slot) {
            Node& node = state.nodes[slot];
            if (node.present && node.brush) {
                (*node.brush).geometry_dirty = true;
                detail::mark(state, node, static_cast<std::uint32_t>(slot));
            }
        }
    }
}

GraphicsCheck GraphicsScene::settle() {
    GraphicsSceneState& state = *state_;
    if (state.order_stale) {
        detail::order_nodes(state);
    }
    bool short_of_memory = false;
    const bool scan = state.scan_all;
    const std::size_t count = scan ? state.nodes.count() : state.dirty_slots.count();
    for (std::size_t index = 0U; index < count; ++index) {
        const std::size_t slot = scan ? index : state.dirty_slots[index];
        Node& node = state.nodes[slot];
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
    state.dirty_slots.clear();
    state.scan_all = short_of_memory;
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
    state.damage_area = 0;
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
            detail::PixelBox inside = detail::intersect_boxes(node.box, clip);
            if (node.clip.present()) {
                inside = detail::intersect_boxes(inside, detail::box_around(*node.clip.value()));
            }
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
            if (!detail::draw_path_node(state, node, inside, target)) {
                return GraphicsCheck::out_of_memory;
            }
        }
    }
    return outcome;
}

} // namespace gui_forms::graphics
