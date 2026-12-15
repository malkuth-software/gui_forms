// The graphics-mesh page: a torus and a ring of spheres turning; drag to
// orbit the camera. A turn re-poses the mesh into the renderer; a camera
// drag only draws again.

#include "graphics_exhibit.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <vector>

namespace gui_forms::gallery::pages {
namespace {

class MeshContent final {
public:
    [[nodiscard]] graphics::GraphicsPresented present(graphics::GraphicsPresenter& presenter) {
        return presenter.present(scene_);
    }

    void presented(const graphics::GraphicsPresented&, double) {}

    void build(std::uint32_t, std::uint32_t, double) {
        if (built_) {
            return;
        }
        built_ = true;
        scene_.set_background(Color::rgba(236, 241, 246));
        static_cast<void>(scene_.set_supersample(2U));
        graphics::GraphicsMaterial3D ring{};
        ring.color = orange;
        ring.specular = 0.5;
        ring.shininess = 64.0;
        torus_ = scene_.add_torus(1.6, 0.45, 32U, 96U, ring).id;
        for (std::size_t index = 0U; index < 8U; ++index) {
            graphics::GraphicsMaterial3D bead{};
            bead.color = exhibit_color(index);
            beads_.push_back(scene_.add_sphere(0.28, 16U, 32U, bead).id);
        }
        camera_.distance = 8.0;
        camera_.elevation_degrees = 28.0;
        static_cast<void>(scene_.set_camera(camera_));
        static_cast<void>(advance(0.0));
    }

    [[nodiscard]] bool advance(double seconds) {
        time_ += seconds;
        const graphics::GraphicsTransform3D turn =
            graphics::GraphicsTransform3D::rotation_x(time_ * 0.7).then(graphics::GraphicsTransform3D::rotation_z(time_ * 0.4));
        static_cast<void>(scene_.set_transform(torus_, turn));
        for (std::size_t index = 0U; index < beads_.size(); ++index) {
            const double angle = 6.283185307179586 * static_cast<double>(index) / static_cast<double>(beads_.size());
            const graphics::GraphicsTransform3D place =
                graphics::GraphicsTransform3D::translation(1.6, 0.0, 0.0)
                    .then(graphics::GraphicsTransform3D::rotation_z(angle - time_ * 1.1))
                    .then(turn);
            static_cast<void>(scene_.set_transform(beads_[index], place));
        }
        return true;
    }

    [[nodiscard]] bool pointer(PointerAction action, Point device) {
        if (action == PointerAction::down) {
            dragging_ = true;
            last_ = device;
            return false;
        }
        if (action == PointerAction::up) {
            dragging_ = false;
            return false;
        }
        if (!dragging_) {
            return false;
        }
        camera_.azimuth_degrees -= (device.x - last_.x) * 0.4;
        camera_.elevation_degrees = std::clamp(camera_.elevation_degrees + (device.y - last_.y) * 0.4, -85.0, 85.0);
        last_ = device;
        static_cast<void>(scene_.set_camera(camera_));
        return true;
    }

private:
    bool built_{};
    graphics::GraphicsNodeId torus_{};
    std::vector<graphics::GraphicsNodeId> beads_{};
    double time_{};
    bool dragging_{};
    Point last_{};
    graphics::GraphicsScene3D scene_{};
    graphics::GraphicsCamera3D camera_{};
};

} // namespace

void add_graphics_mesh(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    Surface& body = *page;
    add_page_heading(body, "graphics-mesh", "ROTATING MESH",
                     "A torus and a ring of spheres turning in 3D. Drag to orbit the camera.");
    static_cast<void>(add_exhibit<MeshContent>(body, *context, "gallery.graphics-mesh.view", "Rotating mesh",
                                                 Rect{24.0, 92.0, 940.0, 520.0}));
}

} // namespace gui_forms::gallery::pages
