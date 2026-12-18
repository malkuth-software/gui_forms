#pragma once

// GUI.Forms graphics: the vocabulary of the retained 2D and 3D scenes
// (graphics_scene.hpp, graphics_scene3d.hpp) and their presenter
// (graphics_presenter.hpp). Plain std types and GUI.Forms value types; the
// engine's storage and rasterizers are private.
//
// Failure contract (STXC-EXC): no call throws. A write that cannot be taken
// returns a GraphicsCheck and changes nothing; a render that cannot finish
// returns one and leaves the target as it was where the call says so.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_marks/paint_marks.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace gui_forms::graphics {

// The outcome of a scene write, a settle or a render.
enum class GraphicsCheck : std::uint8_t {
    ok,
    invalid_argument, // a non-finite coordinate, a bad count, an unknown node, a malformed path or paint
    out_of_memory,    // storage could not grow; nothing changed
    invalid_target,   // the pixels do not hold the stated rows
};

// A node of a scene: its slot and the slot's generation, so a removed
// node's id never names the node that takes its slot.
struct GUI_FORMS_API GraphicsNodeId final {
    std::uint32_t slot{};
    std::uint32_t generation{};
    friend constexpr bool operator==(GraphicsNodeId left, GraphicsNodeId right) noexcept {
        return left.slot == right.slot && left.generation == right.generation;
    }
};

// An add's outcome: the new node's id when check is ok.
struct GUI_FORMS_API GraphicsAdded final {
    GraphicsCheck check{GraphicsCheck::invalid_argument};
    GraphicsNodeId id{};
};

// An affine map of the plane, as Direct2D's Matrix3x2F and System.Drawing's
// Matrix: x' = xx x + xy y + dx, y' = yx x + yy y + dy.
struct GUI_FORMS_API GraphicsTransform final {
    double xx{1.0};
    double yx{};
    double xy{};
    double yy{1.0};
    double dx{};
    double dy{};

    [[nodiscard]] static constexpr GraphicsTransform identity() noexcept { return GraphicsTransform{}; }
    [[nodiscard]] static constexpr GraphicsTransform translation(double x, double y) noexcept {
        return GraphicsTransform{1.0, 0.0, 0.0, 1.0, x, y};
    }
    [[nodiscard]] static constexpr GraphicsTransform scaling(double x, double y) noexcept {
        return GraphicsTransform{x, 0.0, 0.0, y, 0.0, 0.0};
    }
    // A turn of `radians` about the origin, clockwise on a y-down surface.
    [[nodiscard]] static GraphicsTransform rotation(double radians) noexcept;
    // This map followed by `after`.
    [[nodiscard]] constexpr GraphicsTransform then(const GraphicsTransform& after) const noexcept {
        const GraphicsTransform combined{after.xx * xx + after.xy * yx, after.yx * xx + after.yy * yx,
                                         after.xx * xy + after.xy * yy, after.yx * xy + after.yy * yy,
                                         after.xx * dx + after.xy * dy + after.dx,
                                         after.yx * dx + after.yy * dy + after.dy};
        return combined;
    }
    [[nodiscard]] constexpr Point apply(Point point) const noexcept {
        const Point mapped{xx * point.x + xy * point.y + dx, yx * point.x + yy * point.y + dy};
        return mapped;
    }
    // The map's area scale's square root: how many device units one local
    // unit spans on average (the flattening tolerance follows it).
    [[nodiscard]] double linear_scale() const noexcept;
    [[nodiscard]] bool finite() const noexcept;

    friend constexpr bool operator==(const GraphicsTransform& left, const GraphicsTransform& right) noexcept {
        return left.xx == right.xx && left.yx == right.yx && left.xy == right.xy && left.yy == right.yy &&
               left.dx == right.dx && left.dy == right.dy;
    }
};

enum class GraphicsPaintKind : std::uint8_t { solid, linear_gradient, radial_gradient };

// How a node is filled, in the node's local space (a gradient moves and turns
// with its node), as Direct2D's solid, linear and radial brushes. Stops mix
// in `interpolation`'s space (linear light by default, as the material
// kernel does); colours are straight (not premultiplied) sRGB.
struct GUI_FORMS_API GraphicsPaint final {
    GraphicsPaintKind kind{GraphicsPaintKind::solid};
    Color color{};
    // Linear: from `start` (offset 0) to `end` (offset 1). Radial: centred
    // on `start`, offset 1 at `radius`.
    Point start{};
    Point end{};
    double radius{};
    std::array<GradientStop, maximum_gradient_stops> stops{};
    std::size_t stop_count{};
    GradientSpreadMode spread{GradientSpreadMode::pad};
    GradientInterpolation interpolation{GradientInterpolation::linear_light};

    [[nodiscard]] static GraphicsPaint solid(Color color) noexcept;
    // Stops past maximum_gradient_stops are left out; the scene refuses
    // stops valid_gradient_stops refuses.
    [[nodiscard]] static GraphicsPaint linear(Point start, Point end, std::span<const GradientStop> stops,
                                              GradientSpreadMode spread) noexcept;
    [[nodiscard]] static GraphicsPaint radial(Point centre, double radius, std::span<const GradientStop> stops,
                                              GradientSpreadMode spread) noexcept;
};

// A stroke's default outline, in local units. GraphicsScene::set_pen_pattern
// can switch to device pixels and supply dashes and ordered ink bands.
struct GUI_FORMS_API GraphicsStroke final {
    double width{1.0};
    StrokeJoin join{StrokeJoin::miter};
    double miter_limit{4.0};
    StrokeCap cap{StrokeCap::butt};
};

// A corner of a shaded mesh: a local position and its colour, interpolated
// across each triangle in linear light (GUI.Drawing's fill_triangles).
struct GUI_FORMS_API GraphicsMeshVertex final {
    Point position{};
    Color color{};
};

// What one render did, for the stress exhibit's counter and the integrator's
// timing: nodes and triangles drawn, rectangles repaired, pixels written.
struct GUI_FORMS_API GraphicsStatistics final {
    std::uint64_t nodes_drawn{};
    std::uint64_t triangles_drawn{};
    std::uint64_t triangles_culled{};
    std::uint64_t rectangles_repaired{};
    std::uint64_t pixels_repaired{};
    // Paths flattened again (a shape or a large scale change), against
    // nodes only moved (their outlines transformed).
    std::uint64_t outlines_rebuilt{};
    std::uint64_t outlines_moved{};
};

// Pixels a render writes: `height` rows of `width` BGRA8 premultiplied sRGB
// pixels (GUI.Forms' one pixel format), `row_bytes` apart.
struct GUI_FORMS_API GraphicsTarget final {
    std::span<std::byte> pixels{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::size_t row_bytes{};
};

// Whether `target`'s pixels hold its rows: row_bytes a whole number of
// pixels no shorter than a row, and the span long enough.
[[nodiscard]] GUI_FORMS_API bool valid_graphics_target(const GraphicsTarget& target) noexcept;

} // namespace gui_forms::graphics
