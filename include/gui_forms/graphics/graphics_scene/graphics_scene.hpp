#pragma once

// GUI.Forms graphics: the retained 2D scene, comparable to a Direct2D
// geometry realization list or a WPF DrawingGroup kept across frames.
// Nodes (filled paths, stroked paths, shaded meshes) are written when they
// change; settle() derives what drawing needs (outlines, device bounds,
// gradient tables, mesh triangles) and the damage, and render() draws only a
// region. Nothing is laid out or rebuilt per frame: a moved node transforms
// its kept local outline; a changed path or a large scale change flattens
// again.
//
// Draw order is the order of adds (a later node above an earlier one). The
// output is opaque: every repaired pixel starts from the background, whose
// alpha is taken as 255, so the surface goes out opaque (Emission, no
// compositor blending).
//
// One thread at a time. No call throws (graphics_types.hpp) but the
// constructor, which throws std::bad_alloc when its state cannot be made. A
// moved-from scene is only destroyed or assigned.

#include "gui_forms/graphics/graphics_types/graphics_types.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"

#include <cstddef>
#include <cstdint>
#include <stxlib/view.hpp>
#include <memory>
#include <span>

namespace gui_forms::graphics {

namespace detail {
struct GraphicsSceneState;
}

// Local follows the object, drawing follows the scene view, surface is
// in device pixels, stroke uses length along and signed distance across
// the centreline. The affine map takes pattern texels into that space.
enum class BrushSpace : std::uint8_t { local, drawing, surface, stroke };

struct GUI_FORMS_API BrushPlacement final {
    BrushSpace space{BrushSpace::local};
    GraphicsTransform transform{};
};

// A row-major cell. With an empty palette the coverage modulates the
// node's paint. Otherwise the index selects a straight sRGB ink.
struct GUI_FORMS_API InkSample final {
    std::uint8_t index{};
    std::uint8_t coverage{255U};
};

// A cosmetic pen measures width, phase and intervals in device pixels.
// Bands are ordered and disjoint, in fractions of the full pen width
// from the negative to the positive normal. Gaps leave the ground alone.
struct GUI_FORMS_API PenBand final {
    double from{};
    double to{1.0};
    Color color{};
};

struct GUI_FORMS_API PenPattern final {
    bool cosmetic{};
    std::array<double, maximum_dash_intervals> dashes{};
    std::size_t dash_count{};
    double phase{};
    std::array<PenBand, 8> bands{};
    std::size_t band_count{};
};

// Device-pixel edge strip. Height is signed. Zero width disables it.
// Light is a screen-space direction, with an implicit normal component of one.
struct GUI_FORMS_API EdgeProfile final {
    double width{};
    double height{};
    Point light{-0.6, -0.8};
};

struct GUI_FORMS_API GraphicsPick final {
    GraphicsNodeId id{};
    Point local{};
};

class GUI_FORMS_API GraphicsScene final {
public:
    GraphicsScene();
    ~GraphicsScene();
    GraphicsScene(GraphicsScene&& other) noexcept;
    GraphicsScene& operator=(GraphicsScene&& other) noexcept;
    GraphicsScene(const GraphicsScene&) = delete;
    GraphicsScene& operator=(const GraphicsScene&) = delete;

    // -- nodes ----------------------------------------------------------------
    // A filled path (local coordinates), copied. invalid_argument for a path
    // valid_paint_path refuses or a paint the scene cannot draw.
    [[nodiscard]] GraphicsAdded add_fill(PaintPathView path, PolygonFillRule rule, const GraphicsPaint& paint);
    // A stroked path: its outline `stroke` wide, filled with `paint`.
    [[nodiscard]] GraphicsAdded add_stroke(PaintPathView path, const GraphicsStroke& stroke,
                                           const GraphicsPaint& paint);
    // A shaded mesh: `indices` three per triangle into `vertices`.
    [[nodiscard]] GraphicsAdded add_mesh(std::span<const GraphicsMeshVertex> vertices,
                                         std::span<const std::uint32_t> indices);
    // Instances of paths share an immutable source. Each has its own
    // placement, clip, paint and hit identity. Later edits detach.
    [[nodiscard]] GraphicsAdded add_instance(GraphicsNodeId source, GraphicsTransform transform);
    [[nodiscard]] GraphicsCheck set_clip(GraphicsNodeId node, Rect device_clip);
    [[nodiscard]] GraphicsCheck clear_clip(GraphicsNodeId node);
    [[nodiscard]] GraphicsCheck set_pen_pattern(GraphicsNodeId node, const PenPattern& pattern);
    [[nodiscard]] GraphicsCheck set_brush_placement(GraphicsNodeId node, BrushPlacement placement);
    // Samples and palette are copied on success. At most 1024 x 1024,
    // 256 inks. Two zero extents and empty inputs remove the cell.
    [[nodiscard]] GraphicsCheck set_texture(GraphicsNodeId node, std::uint32_t width, std::uint32_t height,
                                            stxlib::View<InkSample> samples, stxlib::View<Color> palette);
    [[nodiscard]] GraphicsCheck set_palette(GraphicsNodeId node, stxlib::View<Color> palette);
    [[nodiscard]] GraphicsCheck set_edge_profile(GraphicsNodeId node, EdgeProfile profile);
    // Geometric, front to back, after settle. Transparent paint does
    // not confer input authority. Hidden and singular nodes are skipped.
    [[nodiscard]] stxlib::Optional<GraphicsPick> pick(Point device, double tolerance = 0.0) const noexcept;
    [[nodiscard]] GraphicsCheck remove(GraphicsNodeId node);
    // Removes every node; the background and view stay.
    void clear() noexcept;

    [[nodiscard]] GraphicsCheck set_transform(GraphicsNodeId node, const GraphicsTransform& transform);
    [[nodiscard]] GraphicsCheck set_paint(GraphicsNodeId node, const GraphicsPaint& paint);
    // A new shape for a fill or stroke node (its rule or stroke kept).
    [[nodiscard]] GraphicsCheck set_path(GraphicsNodeId node, PaintPathView path);
    [[nodiscard]] GraphicsCheck set_stroke(GraphicsNodeId node, const GraphicsStroke& stroke);
    // New corner colours and positions for a mesh node (same counts).
    [[nodiscard]] GraphicsCheck set_mesh_vertices(GraphicsNodeId node, std::span<const GraphicsMeshVertex> vertices);
    [[nodiscard]] GraphicsCheck set_visible(GraphicsNodeId node, bool visible);
    [[nodiscard]] bool contains(GraphicsNodeId node) const noexcept;
    [[nodiscard]] std::size_t node_count() const noexcept;

    // -- the view ---------------------------------------------------------------
    // The opaque ground every repaired pixel starts from.
    void set_background(Color color) noexcept;
    // Local-to-device for the whole scene (the surface's device scale, a
    // pan or zoom), applied after each node's own transform.
    [[nodiscard]] GraphicsCheck set_view_transform(const GraphicsTransform& transform);
    // The device size drawn: a change damages everything.
    void set_extent(std::uint32_t width, std::uint32_t height) noexcept;

    // -- settle and draw ----------------------------------------------------------
    // Derives what changed since the last settle and adds its device pixels
    // (old bounds and new) to the pending damage. out_of_memory leaves the
    // damage covering the whole extent, so the next render repairs all.
    [[nodiscard]] GraphicsCheck settle();
    // The damage settled since the last take_damage, in whole device pixels,
    // at most GraphicsScene::maximum_damage_rectangles (merged beyond it);
    // the whole extent after a new extent, background or view, or a settle
    // short of memory.
    [[nodiscard]] std::span<const Rect> damage() const& noexcept;
    std::span<const Rect> damage() const&& = delete;
    // Clears the pending damage (the presenter took it into a frame).
    void take_damage() noexcept;
    // Draws `region` (device pixels, clipped to the target) into `target`
    // from the settled scene: background first, then the nodes meeting each
    // rectangle in draw order. A rectangle drawn twice gives the same pixels.
    // invalid_target writes nothing; out_of_memory may leave a rectangle part
    // drawn (the caller repairs it whole next frame).
    [[nodiscard]] GraphicsCheck render(const GraphicsTarget& target, std::span<const Rect> region,
                                       GraphicsStatistics& statistics);

    static constexpr std::size_t maximum_damage_rectangles = 32U;
    // Device pixels of tolerance between a curve and its flattened chords.
    static constexpr double flattening_tolerance = 0.2;

private:
    std::unique_ptr<detail::GraphicsSceneState> state_;
};

} // namespace gui_forms::graphics
