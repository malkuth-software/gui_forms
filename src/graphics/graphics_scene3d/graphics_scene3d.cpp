// The retained 3D scene (graphics_scene3d.hpp) over stx_raster3d, the
// renderer Plot3DScene draws through.
//
// A pose or membership edit invalidates the suffix of the packed mesh
// starting at the edited slot. A camera or material edit keeps geometry.
// Part numbers follow visible objects in slot order.

#include "gui_forms/graphics/graphics_scene3d/graphics_scene3d.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "raster3d_bridge.hpp"

#include <stx_raster3d/camera.hpp>
#include <stx_raster3d/executor.hpp>
#include <stx_raster3d/geometry.hpp>
#include <stx_raster3d/memory.hpp>
#include <stx_raster3d/mesh.hpp>
#include <stx_raster3d/raster.hpp>

#include <stxlib/math.hpp>
#include <stxlib/vector.hpp>

#include <cmath>
#include <limits>
#include <cstddef>
#include <cstdint>
#include <span>

namespace gui_forms::graphics {
namespace detail {

namespace r3 = stx_raster3d;

struct Object3D final {
    bool present{};
    bool visible{true};
    std::uint32_t generation{};
    bool pose_dirty{true};
    bool translucent_vertices{};
    r3::MeshMark end{};
    GraphicsTransform3D transform{};
    GraphicsMaterial3D material{};
    stxlib::Vector<GraphicsVertex3D> vertices{};
    stxlib::Vector<std::uint32_t> indices{};
};

struct GraphicsScene3DState final : public gui_forms::LibraryAllocated {
    stxlib::Vector<Object3D> objects{};
    std::size_t live{};
    GraphicsCamera3D camera{};
    Color background{255U, 255U, 255U, 255U};
    std::uint32_t supersample{2U};
    bool mesh_stale{true};
    bool visibility_valid{};
    bool materials_stale{true};
    bool flatten_alpha{};
    bool changed{true};
    r3::Mesh mesh{r3::system_allocator()};
    r3::Renderer renderer{r3::system_allocator()};
    stxlib::Vector<r3::Material> materials{};
    stxlib::Vector<r3::MeshVertex> posed{};
    stxlib::Vector<std::uint32_t> posed_indices{};
};

namespace {

[[nodiscard]] bool finite_vector(GraphicsVector3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

[[nodiscard]] bool material_valid(const GraphicsMaterial3D& material) noexcept {
    const bool valid = finite_vector(material.light_direction) && std::isfinite(material.ambient) &&
                       std::isfinite(material.diffuse) && std::isfinite(material.specular) &&
                       std::isfinite(material.shininess) && material.shininess >= 0.0;
    return valid;
}

[[nodiscard]] Object3D* object_at(GraphicsScene3DState& state, GraphicsNodeId id) noexcept {
    if (id.slot >= state.objects.count()) {
        return nullptr;
    }
    Object3D& object = state.objects[id.slot];
    if (!object.present || object.generation != id.generation) {
        return nullptr;
    }
    return &object;
}

[[nodiscard]] r3::Vec3 vec3(GraphicsVector3 v) noexcept { return r3::Vec3{v.x, v.y, v.z}; }

[[nodiscard]] r3::Material raster_material(const GraphicsMaterial3D& material) noexcept {
    r3::Material made{};
    made.source = material.vertex_colors ? r3::ColorSource::vertex_color : r3::ColorSource::uniform;
    made.color = raster3d_color(material.color);
    made.lighting.mode = material.light == GraphicsLight3D::none
                             ? r3::LightingMode::none
                             : (material.light == GraphicsLight3D::fixed ? r3::LightingMode::fixed
                                                                         : r3::LightingMode::headlight);
    made.lighting.direction = vec3(material.light_direction);
    made.lighting.ambient = static_cast<float>(material.ambient);
    made.lighting.diffuse = static_cast<float>(material.diffuse);
    made.lighting.specular = static_cast<float>(material.specular);
    made.lighting.shininess = static_cast<float>(material.shininess);
    made.cull_back_faces = material.cull_back_faces;
    return made;
}

// Adds an object of the given geometry; frees the slot again on failure.
[[nodiscard]] GraphicsAdded add_object(GraphicsScene3DState& state, std::span<const GraphicsVertex3D> vertices,
                                       std::span<const std::uint32_t> indices,
                                       const GraphicsMaterial3D& material) noexcept {
    std::size_t slot = state.objects.count();
    for (std::size_t index = 0U; index < state.objects.count(); ++index) {
        if (!state.objects[index].present &&
            state.objects[index].generation != std::numeric_limits<std::uint32_t>::max()) {
            slot = index;
            break;
        }
    }
    const bool fresh = slot == state.objects.count();
    if (fresh && state.objects.emplace().failed()) {
        return GraphicsAdded{GraphicsCheck::out_of_memory, GraphicsNodeId{}};
    }
    // invalidation: the remove_last below is on the failure path, which returns without using `object` again
    Object3D& object = state.objects[slot];
    object.vertices.clear();
    object.indices.clear();
    const bool copied =
        object.vertices.append_copies(stxlib::View<GraphicsVertex3D>(vertices.data(), vertices.size())).succeeded() &&
        object.indices.append_copies(stxlib::View<std::uint32_t>(indices.data(), indices.size())).succeeded();
    if (!copied) {
        object.vertices.release();
        object.indices.release();
        if (fresh) {
            state.objects.remove_last();
        }
        return GraphicsAdded{GraphicsCheck::out_of_memory, GraphicsNodeId{}};
    }
    object.translucent_vertices = false;
    for (const GraphicsVertex3D& vertex : vertices) {
        if (vertex.color.alpha != 255U) {
            object.translucent_vertices = true;
            break;
        }
    }
    object.present = true;
    object.pose_dirty = true;
    state.materials_stale = true;
    object.visible = true;
    object.transform = GraphicsTransform3D{};
    object.material = material;
    state.live = state.live + 1U;
    state.mesh_stale = true;
    state.changed = true;
    return GraphicsAdded{GraphicsCheck::ok, GraphicsNodeId{static_cast<std::uint32_t>(slot), object.generation}};
}

[[nodiscard]] bool pose_mesh(GraphicsScene3DState& state) noexcept {
    r3::MeshMark prefix{};
    std::uint32_t part = 0U;
    bool rebuilding = false;
    for (Object3D& object : state.objects) {
        if (!rebuilding && object.pose_dirty) {
            if (state.mesh.truncate(prefix) != r3::Status::ok) {
                return false;
            }
            rebuilding = true;
        }
        if (!object.present || !object.visible) {
            object.pose_dirty = false;
            continue;
        }
        if (!rebuilding) {
            prefix = object.end;
            ++part;
            continue;
        }
        // On refusal the partial append is never drawn. Retry from the
        // first unfinished object, keeping the successfully posed prefix.
        object.pose_dirty = true;
        const std::array<double, 12>& m = object.transform.m;
        const double determinant = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) +
                                   m[2] * (m[4] * m[9] - m[5] * m[8]);
        const std::size_t count = object.vertices.count();
        if (state.posed.resize(count).failed()) {
            return false;
        }
        const stxlib::MutableView<r3::MeshVertex> posed = state.posed.mutable_view();
        const stxlib::View<GraphicsVertex3D> local = object.vertices.view();
        const GraphicsTransform3D transform = object.transform;
        // Two passes: the twelve transform terms and nine normal terms fill
        // the vector registers, so the colour unpack's constants would spill.
        for (std::size_t index = 0U; index < count; ++index) {
            const GraphicsVertex3D& vertex = local[index];
            posed[index].position = vec3(transform.apply(vertex.position));
            posed[index].normal = vec3(transform.apply_normal(vertex.normal));
        }
        for (std::size_t index = 0U; index < count; ++index) {
            posed[index].color = raster3d_color(local[index].color);
        }
        // Local winding is already final for every orientation-preserving
        // transform. Only a mirror needs the second index buffer.
        const std::size_t corners = object.indices.count();
        std::span<const std::uint32_t> indices(object.indices.begin(), corners);
        if (determinant < 0.0) {
            if (state.posed_indices.resize(corners).failed()) {
                return false;
            }
            const stxlib::MutableView<std::uint32_t> flipped = state.posed_indices.mutable_view();
            for (std::size_t triangle = 0U; triangle < corners; triangle += 3U) {
                // index: the admitted index count is a multiple of three.
                flipped[triangle] = indices[triangle];
                // index: as the line above.
                flipped[triangle + 1U] = indices[triangle + 2U];
                // index: as the line above.
                flipped[triangle + 2U] = indices[triangle + 1U];
            }
            indices = std::span<const std::uint32_t>(flipped.data(), corners);
        }
        const r3::Status appended =
            state.mesh.append_triangles(std::span<const r3::MeshVertex>(posed.data(), count), indices, part);
        if (appended != r3::Status::ok) {
            return false;
        }
        object.end = state.mesh.mark();
        object.pose_dirty = false;
        part = part + 1U;
    }
    return true;
}

} // namespace
} // namespace detail

using detail::GraphicsScene3DState;
using detail::Object3D;

GraphicsTransform3D GraphicsTransform3D::translation(double x, double y, double z) noexcept {
    GraphicsTransform3D made{};
    made.m[3] = x;
    made.m[7] = y;
    made.m[11] = z;
    return made;
}

GraphicsTransform3D GraphicsTransform3D::scaling(double x, double y, double z) noexcept {
    GraphicsTransform3D made{};
    made.m[0] = x;
    made.m[5] = y;
    made.m[10] = z;
    return made;
}

GraphicsTransform3D GraphicsTransform3D::rotation_x(double radians) noexcept {
    const double c = stxlib::math::cos(radians);
    const double s = stxlib::math::sin(radians);
    GraphicsTransform3D made{};
    made.m = {1.0, 0.0, 0.0, 0.0, 0.0, c, -s, 0.0, 0.0, s, c, 0.0};
    return made;
}

GraphicsTransform3D GraphicsTransform3D::rotation_y(double radians) noexcept {
    const double c = stxlib::math::cos(radians);
    const double s = stxlib::math::sin(radians);
    GraphicsTransform3D made{};
    made.m = {c, 0.0, s, 0.0, 0.0, 1.0, 0.0, 0.0, -s, 0.0, c, 0.0};
    return made;
}

GraphicsTransform3D GraphicsTransform3D::rotation_z(double radians) noexcept {
    const double c = stxlib::math::cos(radians);
    const double s = stxlib::math::sin(radians);
    GraphicsTransform3D made{};
    made.m = {c, -s, 0.0, 0.0, s, c, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0};
    return made;
}

GraphicsTransform3D GraphicsTransform3D::then(const GraphicsTransform3D& after) const noexcept {
    // (after o this): rows of after times this, with this's translation
    // carried through after's linear part.
    GraphicsTransform3D made{};
    const std::array<double, 12>& a = after.m;
    for (std::size_t row = 0U; row < 3U; ++row) {
        for (std::size_t column = 0U; column < 4U; ++column) {
            // index: a fixed 3 by 4 matrix: row < 3, column < 4, inner < 3.
            double sum = column == 3U ? a[row * 4U + 3U] : 0.0;
            for (std::size_t inner = 0U; inner < 3U; ++inner) {
                // index: as above: row < 3, column < 4, inner < 3.
                sum += a[row * 4U + inner] * m[inner * 4U + column];
            }
            // index: as above: row < 3, column < 4.
            made.m[row * 4U + column] = sum;
        }
    }
    return made;
}

GraphicsVector3 GraphicsTransform3D::apply(GraphicsVector3 p) const noexcept {
    const GraphicsVector3 mapped{m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3], m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7],
                                 m[8] * p.x + m[9] * p.y + m[10] * p.z + m[11]};
    return mapped;
}

GraphicsVector3 GraphicsTransform3D::apply_normal(GraphicsVector3 n) const noexcept {
    // The cofactor matrix is the determinant times the inverse transpose; its
    // sign is the determinant's, so a mirror is corrected by that sign.
    const double c00 = m[5] * m[10] - m[6] * m[9];
    const double c01 = m[6] * m[8] - m[4] * m[10];
    const double c02 = m[4] * m[9] - m[5] * m[8];
    const double c10 = m[2] * m[9] - m[1] * m[10];
    const double c11 = m[0] * m[10] - m[2] * m[8];
    const double c12 = m[1] * m[8] - m[0] * m[9];
    const double c20 = m[1] * m[6] - m[2] * m[5];
    const double c21 = m[2] * m[4] - m[0] * m[6];
    const double c22 = m[0] * m[5] - m[1] * m[4];
    const double determinant = m[0] * c00 + m[1] * c01 + m[2] * c02;
    const double sign = determinant < 0.0 ? -1.0 : 1.0;
    const GraphicsVector3 mapped{sign * (c00 * n.x + c10 * n.y + c20 * n.z), sign * (c01 * n.x + c11 * n.y + c21 * n.z),
                                 sign * (c02 * n.x + c12 * n.y + c22 * n.z)};
    return mapped;
}

bool GraphicsTransform3D::finite() const noexcept {
    for (const double value : m) {
        if (!std::isfinite(value)) {
            return false;
        }
    }
    return true;
}

GraphicsScene3D::GraphicsScene3D() : state_(std::make_unique<GraphicsScene3DState>()) {}
GraphicsScene3D::~GraphicsScene3D() = default;
GraphicsScene3D::GraphicsScene3D(GraphicsScene3D&& other) noexcept = default;
GraphicsScene3D& GraphicsScene3D::operator=(GraphicsScene3D&& other) noexcept = default;

GraphicsAdded GraphicsScene3D::add_mesh(std::span<const GraphicsVertex3D> vertices,
                                        std::span<const std::uint32_t> indices, const GraphicsMaterial3D& material) {
    if (indices.size() % 3U != 0U || !detail::material_valid(material) || vertices.size() >= 0xffffffffU) {
        return GraphicsAdded{GraphicsCheck::invalid_argument, GraphicsNodeId{}};
    }
    for (const GraphicsVertex3D& vertex : vertices) {
        if (!detail::finite_vector(vertex.position) || !detail::finite_vector(vertex.normal)) {
            return GraphicsAdded{GraphicsCheck::invalid_argument, GraphicsNodeId{}};
        }
    }
    for (const std::uint32_t index : indices) {
        if (index >= vertices.size()) {
            return GraphicsAdded{GraphicsCheck::invalid_argument, GraphicsNodeId{}};
        }
    }
    return detail::add_object(*state_, vertices, indices, material);
}

namespace {

// A grid of (columns + 1) x (rows + 1) vertices from `vertex_at`, joined
// into triangles a, b, c and b, d, c (a at (column, row), b one column on, c
// one row on): counter-clockwise from outside when column x row points out.
template <typename VertexAt>
[[nodiscard]] GraphicsAdded add_grid(GraphicsScene3D& scene, std::uint32_t columns, std::uint32_t rows,
                                     const VertexAt& vertex_at, const GraphicsMaterial3D& material) {
    stxlib::Vector<GraphicsVertex3D> vertices{};
    stxlib::Vector<std::uint32_t> indices{};
    const std::size_t vertex_count = static_cast<std::size_t>(columns + 1U) * static_cast<std::size_t>(rows + 1U);
    if (vertices.reserve(vertex_count).failed() ||
        indices.reserve(static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows) * 6U).failed()) {
        return GraphicsAdded{GraphicsCheck::out_of_memory, GraphicsNodeId{}};
    }
    for (std::uint32_t row = 0U; row <= rows; ++row) {
        for (std::uint32_t column = 0U; column <= columns; ++column) {
            static_cast<void>(vertices.push_copy(vertex_at(column, row)));
        }
    }
    for (std::uint32_t row = 0U; row < rows; ++row) {
        for (std::uint32_t column = 0U; column < columns; ++column) {
            const std::uint32_t a = row * (columns + 1U) + column;
            const std::uint32_t b = a + 1U;
            const std::uint32_t c = a + columns + 1U;
            const std::uint32_t d = c + 1U;
            const std::array<std::uint32_t, 6> pair{a, b, c, b, d, c};
            for (const std::uint32_t index : pair) {
                static_cast<void>(indices.push_copy(index));
            }
        }
    }
    return scene.add_mesh(std::span<const GraphicsVertex3D>(vertices.begin(), vertices.count()),
                          std::span<const std::uint32_t>(indices.begin(), indices.count()), material);
}

struct SphereVertex final {
    double radius{};
    std::uint32_t rings{};
    std::uint32_t segments{};
    Color color{};
    // Column: around +z (east); row: from the south pole up, so that east x
    // north points out.
    [[nodiscard]] GraphicsVertex3D operator()(std::uint32_t column, std::uint32_t row) const noexcept {
        constexpr double pi_value = 3.14159265358979323846;
        const double around = 2.0 * pi_value * static_cast<double>(column) / static_cast<double>(segments);
        const double latitude = -0.5 * pi_value + pi_value * static_cast<double>(row) / static_cast<double>(rings);
        const double flat = stxlib::math::cos(latitude);
        const GraphicsVector3 normal{flat * stxlib::math::cos(around), flat * stxlib::math::sin(around),
                                     stxlib::math::sin(latitude)};
        const GraphicsVertex3D vertex{GraphicsVector3{normal.x * radius, normal.y * radius, normal.z * radius}, normal,
                                      color};
        return vertex;
    }
};

struct TorusVertex final {
    double major{};
    double minor{};
    std::uint32_t rings{};
    std::uint32_t segments{};
    Color color{};
    // Column: around +z; row: round the tube, outward then up.
    [[nodiscard]] GraphicsVertex3D operator()(std::uint32_t column, std::uint32_t row) const noexcept {
        constexpr double pi_value = 3.14159265358979323846;
        const double around = 2.0 * pi_value * static_cast<double>(column) / static_cast<double>(segments);
        const double tube = 2.0 * pi_value * static_cast<double>(row) / static_cast<double>(rings);
        const double ca = stxlib::math::cos(around);
        const double sa = stxlib::math::sin(around);
        const double ct = stxlib::math::cos(tube);
        const double st = stxlib::math::sin(tube);
        const double reach = major + minor * ct;
        const GraphicsVertex3D vertex{GraphicsVector3{reach * ca, reach * sa, minor * st},
                                      GraphicsVector3{ct * ca, ct * sa, st}, color};
        return vertex;
    }
};

} // namespace

GraphicsAdded GraphicsScene3D::add_sphere(double radius, std::uint32_t rings, std::uint32_t segments,
                                          const GraphicsMaterial3D& material) {
    if (!std::isfinite(radius) || !(radius > 0.0) || rings < 3U || rings > 512U || segments < 3U || segments > 1024U) {
        return GraphicsAdded{GraphicsCheck::invalid_argument, GraphicsNodeId{}};
    }
    const SphereVertex vertex_at{radius, rings, segments, material.color};
    return add_grid(*this, segments, rings, vertex_at, material);
}

GraphicsAdded GraphicsScene3D::add_torus(double major, double minor, std::uint32_t rings, std::uint32_t segments,
                                         const GraphicsMaterial3D& material) {
    if (!std::isfinite(major) || !std::isfinite(minor) || !(minor > 0.0) || !(major > minor) || rings < 3U ||
        rings > 512U || segments < 3U || segments > 1024U) {
        return GraphicsAdded{GraphicsCheck::invalid_argument, GraphicsNodeId{}};
    }
    const TorusVertex vertex_at{major, minor, rings, segments, material.color};
    return add_grid(*this, segments, rings, vertex_at, material);
}

GraphicsCheck GraphicsScene3D::remove(GraphicsNodeId id) {
    GraphicsScene3DState& state = *state_;
    Object3D* const object = detail::object_at(state, id);
    if (object == nullptr) {
        return GraphicsCheck::invalid_argument;
    }
    (*object).present = false;
    (*object).pose_dirty = true;
    state.materials_stale = true;
    ++(*object).generation;
    (*object).vertices.release();
    (*object).indices.release();
    state.live = state.live - 1U;
    state.mesh_stale = true;
    state.changed = true;
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene3D::set_transform(GraphicsNodeId id, const GraphicsTransform3D& transform) {
    GraphicsScene3DState& state = *state_;
    Object3D* const object = detail::object_at(state, id);
    if (object == nullptr || !transform.finite()) {
        return GraphicsCheck::invalid_argument;
    }
    if ((*object).transform.m == transform.m) {
        return GraphicsCheck::ok;
    }
    (*object).pose_dirty = true;
    (*object).transform = transform;
    state.mesh_stale = true;
    state.changed = true;
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene3D::set_material(GraphicsNodeId id, const GraphicsMaterial3D& material) {
    GraphicsScene3DState& state = *state_;
    Object3D* const object = detail::object_at(state, id);
    if (object == nullptr || !detail::material_valid(material)) {
        return GraphicsCheck::invalid_argument;
    }
    // Uniform colour belongs to the material. Vertex colours survive
    // arbitrary changes of the selected source.
    if ((*object).material.cull_back_faces != material.cull_back_faces) {
        state.visibility_valid = false;
    }
    (*object).material = material;
    state.materials_stale = true;
    state.changed = true;
    return GraphicsCheck::ok;
}

GraphicsCheck GraphicsScene3D::set_visible(GraphicsNodeId id, bool visible) {
    GraphicsScene3DState& state = *state_;
    Object3D* const object = detail::object_at(state, id);
    if (object == nullptr) {
        return GraphicsCheck::invalid_argument;
    }
    if ((*object).visible != visible) {
        (*object).pose_dirty = true;
        state.materials_stale = true;
        (*object).visible = visible;
        state.mesh_stale = true;
        state.changed = true;
    }
    return GraphicsCheck::ok;
}

bool GraphicsScene3D::contains(GraphicsNodeId id) const noexcept { return detail::object_at(*state_, id) != nullptr; }

std::size_t GraphicsScene3D::object_count() const noexcept { return (*state_).live; }

GraphicsCheck GraphicsScene3D::set_camera(const GraphicsCamera3D& camera) {
    const bool valid = detail::finite_vector(camera.target) && std::isfinite(camera.distance) && camera.distance > 0.0 &&
                       std::isfinite(camera.elevation_degrees) && std::isfinite(camera.azimuth_degrees);
    if (!valid) {
        return GraphicsCheck::invalid_argument;
    }
    GraphicsScene3DState& state = *state_;
    state.visibility_valid = false;
    state.camera = camera;
    state.changed = true;
    return GraphicsCheck::ok;
}

void GraphicsScene3D::set_background(Color color) noexcept {
    GraphicsScene3DState& state = *state_;
    state.background = Color{color.red, color.green, color.blue, 255U};
    state.changed = true;
}

GraphicsCheck GraphicsScene3D::set_supersample(std::uint32_t samples) {
    if (samples < 1U || samples > detail::r3::Renderer::maximum_supersample) {
        return GraphicsCheck::invalid_argument;
    }
    GraphicsScene3DState& state = *state_;
    state.visibility_valid = false;
    state.supersample = samples;
    state.changed = true;
    return GraphicsCheck::ok;
}

bool GraphicsScene3D::changed() const noexcept { return (*state_).changed; }

GraphicsCheck GraphicsScene3D::render(const GraphicsTarget& target, GraphicsStatistics& statistics) {
    namespace r3 = detail::r3;
    GraphicsScene3DState& state = *state_;
    if (!valid_graphics_target(target) || target.width == 0U || target.height == 0U) {
        return GraphicsCheck::invalid_target;
    }
    if (state.mesh_stale) {
        state.visibility_valid = false;
        if (!detail::pose_mesh(state)) {
            return GraphicsCheck::out_of_memory;
        }
        state.mesh_stale = false;
    }
    if (state.materials_stale) {
        if (state.materials.reserve(state.live).failed()) {
            return GraphicsCheck::out_of_memory;
        }
        state.materials.clear();
        state.flatten_alpha = false;
        for (const Object3D& object : state.objects) {
            if (object.present && object.visible) {
                const bool translucent =
                    object.material.vertex_colors ? object.translucent_vertices : object.material.color.alpha != 255U;
                state.flatten_alpha = state.flatten_alpha || translucent;
                static_cast<void>(state.materials.push_copy(detail::raster_material(object.material)));
            }
        }
        state.materials_stale = false;
    }
    const GraphicsCamera3D& camera = state.camera;
    const r3::Camera placed =
        r3::orbit_camera(detail::vec3(camera.target), camera.distance, camera.elevation_degrees, camera.azimuth_degrees,
                         0.0, camera.orthographic ? r3::Projection::orthographic : r3::Projection::perspective);
    r3::View view{};
    if (r3::make_view(placed, target.width, target.height, view) != r3::Status::ok) {
        return GraphicsCheck::invalid_argument;
    }
    r3::Scene scene{};
    scene.mesh = &state.mesh;
    scene.materials = std::span<const r3::Material>(state.materials.begin(), state.materials.count());
    scene.background = detail::raster3d_color(state.background);
    bool relit = false;
    r3::Status drawn = r3::Status::invalid_argument;
    relit =
        state.visibility_valid && state.renderer.width() == target.width && state.renderer.height() == target.height;
    if (relit) {
        drawn = state.renderer.relight(scene, r3::inline_executor());
    }
    if (!relit) {
        drawn = state.renderer.render(scene, view, state.supersample, r3::inline_executor());
    }
    if (drawn != r3::Status::ok) {
        return drawn == r3::Status::out_of_memory ? GraphicsCheck::out_of_memory : GraphicsCheck::invalid_argument;
    }
    if (state.flatten_alpha) {
        detail::flatten_raster3d_picture(state.renderer.picture(), target, state.background);
    } else {
        detail::copy_raster3d_picture(state.renderer.picture(), target.width, target.height, target.pixels.data(),
                                      target.row_bytes);
    }
    state.visibility_valid = true;
    if (!relit) {
        const r3::RenderStatistics& visibility = state.renderer.statistics();
        statistics.triangles_drawn += visibility.triangles_drawn + visibility.triangles_clipped;
        statistics.triangles_culled += visibility.triangles_culled;
    }
    statistics.nodes_drawn = statistics.nodes_drawn + state.materials.count();
    statistics.rectangles_repaired = statistics.rectangles_repaired + 1U;
    statistics.pixels_repaired =
        statistics.pixels_repaired + static_cast<std::uint64_t>(target.width) * static_cast<std::uint64_t>(target.height);
    state.changed = false;
    return GraphicsCheck::ok;
}

} // namespace gui_forms::graphics
