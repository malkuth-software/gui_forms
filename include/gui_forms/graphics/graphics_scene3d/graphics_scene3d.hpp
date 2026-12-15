#pragma once

// GUI.Forms graphics: the retained 3D scene. Objects (meshes, with spheres
// and tori built in) keep their local geometry; a pose or camera change
// re-poses them into the renderer's mesh and draws a frame. The renderer is
// the one GUI.Forms' 3D plots draw through (Plot3DScene): a deterministic
// visibility buffer with integer edge functions and a top-left rule, binned
// by bands of rows, shaded once per pixel (Lambert and Blinn in the
// conv-teapot line), with back faces of closed solids culled before binning.
//
// A frame redraws the whole picture (every pixel can change when the camera
// moves); the 2D scene is the one that repairs regions. Output opaque: the
// background's alpha is taken as 255.
//
// One thread at a time. No call throws but the constructor (std::bad_alloc).

#include "gui_forms/graphics/graphics_types/graphics_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace gui_forms::graphics {

namespace detail {
struct GraphicsScene3DState;
}

struct GUI_FORMS_API GraphicsVector3 final {
    double x{};
    double y{};
    double z{};
};

// A mesh corner: position, normal (need not be unit) and colour.
struct GUI_FORMS_API GraphicsVertex3D final {
    GraphicsVector3 position{};
    GraphicsVector3 normal{0.0, 0.0, 1.0};
    Color color{};
};

// An affine map of space, row-major: x' = m[0] x + m[1] y + m[2] z + m[3],
// and so on for y' (m[4..7]) and z' (m[8..11]).
struct GUI_FORMS_API GraphicsTransform3D final {
    std::array<double, 12> m{1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0};

    [[nodiscard]] static GraphicsTransform3D translation(double x, double y, double z) noexcept;
    [[nodiscard]] static GraphicsTransform3D scaling(double x, double y, double z) noexcept;
    // Right-handed turns of `radians` about each axis.
    [[nodiscard]] static GraphicsTransform3D rotation_x(double radians) noexcept;
    [[nodiscard]] static GraphicsTransform3D rotation_y(double radians) noexcept;
    [[nodiscard]] static GraphicsTransform3D rotation_z(double radians) noexcept;
    // This map followed by `after`.
    [[nodiscard]] GraphicsTransform3D then(const GraphicsTransform3D& after) const noexcept;
    [[nodiscard]] GraphicsVector3 apply(GraphicsVector3 point) const noexcept;
    // A normal under the map (the inverse transpose of its linear part, so a
    // non-uniform scale keeps normals perpendicular), not normalised.
    [[nodiscard]] GraphicsVector3 apply_normal(GraphicsVector3 normal) const noexcept;
    [[nodiscard]] bool finite() const noexcept;
};

enum class GraphicsLight3D : std::uint8_t {
    none,      // the colour as it is
    headlight, // from the eye
    fixed,     // from `light_direction` in world space
};

// How an object is shaded: one colour, or its vertices' colours, lit by
// ambient + diffuse * max(0, n.l) plus a Blinn highlight.
struct GUI_FORMS_API GraphicsMaterial3D final {
    Color color{40U, 110U, 200U, 255U};
    bool vertex_colors{};
    GraphicsLight3D light{GraphicsLight3D::headlight};
    GraphicsVector3 light_direction{-0.5, -0.5, 1.0};
    double ambient{0.3};
    double diffuse{0.7};
    double specular{0.25};
    double shininess{32.0};
    // Closed solids: leave out the faces turned away from the eye (half the
    // triangles). Off for open surfaces seen from both sides.
    bool cull_back_faces{true};
};

// An orbit camera, as the 3D plots' (matplotlib's azim/elev): looking at
// `target` from `distance`, turned `azimuth_degrees` about +z and raised
// `elevation_degrees`; +z up.
struct GUI_FORMS_API GraphicsCamera3D final {
    GraphicsVector3 target{};
    double distance{6.0};
    double elevation_degrees{25.0};
    double azimuth_degrees{-60.0};
    bool orthographic{};
};

class GUI_FORMS_API GraphicsScene3D final {
public:
    GraphicsScene3D();
    ~GraphicsScene3D();
    GraphicsScene3D(GraphicsScene3D&& other) noexcept;
    GraphicsScene3D& operator=(GraphicsScene3D&& other) noexcept;
    GraphicsScene3D(const GraphicsScene3D&) = delete;
    GraphicsScene3D& operator=(const GraphicsScene3D&) = delete;

    // A mesh in local space: `indices` three per triangle into `vertices`,
    // counter-clockwise seen from outside when the material culls.
    [[nodiscard]] GraphicsAdded add_mesh(std::span<const GraphicsVertex3D> vertices,
                                         std::span<const std::uint32_t> indices, const GraphicsMaterial3D& material);
    // A sphere of `radius` about the origin, `rings` (3 to 512) by
    // `segments` (3 to 1024).
    [[nodiscard]] GraphicsAdded add_sphere(double radius, std::uint32_t rings, std::uint32_t segments,
                                           const GraphicsMaterial3D& material);
    // A torus about +z: tube of `minor` radius round a circle of `major`.
    [[nodiscard]] GraphicsAdded add_torus(double major, double minor, std::uint32_t rings, std::uint32_t segments,
                                          const GraphicsMaterial3D& material);
    [[nodiscard]] GraphicsCheck remove(GraphicsNodeId object);
    [[nodiscard]] GraphicsCheck set_transform(GraphicsNodeId object, const GraphicsTransform3D& transform);
    [[nodiscard]] GraphicsCheck set_material(GraphicsNodeId object, const GraphicsMaterial3D& material);
    [[nodiscard]] GraphicsCheck set_visible(GraphicsNodeId object, bool visible);
    [[nodiscard]] bool contains(GraphicsNodeId object) const noexcept;
    [[nodiscard]] std::size_t object_count() const noexcept;

    [[nodiscard]] GraphicsCheck set_camera(const GraphicsCamera3D& camera);
    void set_background(Color color) noexcept;
    // Samples per pixel along each axis, 1 to 4 (anti-aliasing).
    [[nodiscard]] GraphicsCheck set_supersample(std::uint32_t samples);

    // Whether anything changed since the last render (a presenter skips the
    // frame otherwise).
    [[nodiscard]] bool changed() const noexcept;
    // Draws the whole frame into `target`. A failed render leaves the
    // target as it was.
    [[nodiscard]] GraphicsCheck render(const GraphicsTarget& target, GraphicsStatistics& statistics);

private:
    std::unique_ptr<detail::GraphicsScene3DState> state_;
};

} // namespace gui_forms::graphics
