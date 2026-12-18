// The graphics-mesh page: a torus and a ring of spheres turning; drag to
// orbit the camera. A turn re-poses the mesh into the renderer; a camera
// drag only draws again.

#include "graphics_exhibit.hpp"

#include "gui_forms/controls/check_box.hpp"
#include "stxlib/math.hpp"
#include "gui_forms/diagnostics/fail_fast/fail_fast.hpp"

#include <algorithm>
#include <array>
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

    void build(std::uint32_t width, std::uint32_t height, double scale) {
        scale_ = scale;
        camera_.distance = exhibit_distance(orbit + bead_radius, width, height);
        if (built_) {
            static_cast<void>(scene_.set_camera(camera_));
            return;
        }

        scene_.set_background(Color::rgba(21, 32, 47));
        static_cast<void>(scene_.set_supersample(2U));
        graphics::GraphicsMaterial3D& ring = ring_;
        ring.color = Color::rgba(226, 145, 69);
        ring.light = graphics::GraphicsLight3D::fixed;
        ring.light_direction = {-0.7, -0.9, 1.4};
        ring.ambient = 0.36;
        ring.specular = 0.5;
        ring.shininess = 64.0;
        const graphics::GraphicsAdded body = scene_.add_torus(1.6, 0.45, 32U, 96U, ring);
        if (body.check != graphics::GraphicsCheck::ok) {
            gui_forms::fail_fast("gallery.graphics.mesh", "torus creation failed");
        }
        torus_ = body.id;
        constexpr std::array<Color, 4> enamel{Color::rgba(73, 204, 200), Color::rgba(255, 236, 193),
                                              Color::rgba(235, 98, 92), Color::rgba(112, 168, 245)};
        for (std::size_t index = 0U; index < 8U; ++index) {
            graphics::GraphicsMaterial3D& bead = enamel_[index];
            bead.color = enamel[index % enamel.size()];
            bead.light = ring.light;
            bead.light_direction = ring.light_direction;
            bead.specular = 0.8;
            bead.ambient = 0.36;
            const graphics::GraphicsAdded ball = scene_.add_sphere(bead_radius, 16U, 32U, bead);
            if (ball.check != graphics::GraphicsCheck::ok) {
                gui_forms::fail_fast("gallery.graphics.mesh", "bead creation failed");
            }
            beads_.push_back(ball.id);
        }
        built_ = true;
        camera_.elevation_degrees = 38.0;
        static_cast<void>(scene_.set_camera(camera_));
        static_cast<void>(advance(0.0));
    }

    void set_light_only(bool enabled) noexcept { light_only_ = enabled; }

    [[nodiscard]] bool advance(double seconds) {
        if (dragging_) {
            return false;
        }
        if (light_only_) {
            angle_ += seconds * 1.4;
            const graphics::GraphicsVector3 light{1.24 * stxlib::math::sin(angle_), -1.24 * stxlib::math::cos(angle_),
                                                  0.95};
            ring_.light_direction = light;
            static_cast<void>(scene_.set_material(torus_, ring_));
            for (std::size_t i = 0U; i < beads_.size(); ++i) {
                enamel_[i].light_direction = light;
                static_cast<void>(scene_.set_material(beads_[i], enamel_[i]));
            }
            return true;
        }
        time_ += seconds;
        const graphics::GraphicsTransform3D turn =
            graphics::GraphicsTransform3D::rotation_x(time_ * 0.7).then(graphics::GraphicsTransform3D::rotation_z(time_ * 0.4));
        static_cast<void>(scene_.set_transform(torus_, turn));
        for (std::size_t index = 0U; index < beads_.size(); ++index) {
            const double angle = 6.283185307179586 * static_cast<double>(index) / static_cast<double>(beads_.size());
            const graphics::GraphicsTransform3D place =
                graphics::GraphicsTransform3D::translation(orbit, 0.0, 0.0)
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
            return true;
        }
        if (!dragging_) {
            return false;
        }
        camera_.azimuth_degrees -= (device.x - last_.x) * 0.4 / scale_;
        camera_.elevation_degrees =
            std::clamp(camera_.elevation_degrees + (device.y - last_.y) * 0.4 / scale_, -85.0, 85.0);
        last_ = device;
        static_cast<void>(scene_.set_camera(camera_));
        return true;
    }

private:
    bool built_{};
    bool light_only_{};
    double angle_{-0.66};
    graphics::GraphicsMaterial3D ring_{};
    std::array<graphics::GraphicsMaterial3D, 8> enamel_{};
    // The torus reaches 2.05 from the axis. Keep the beads outside it.
    static constexpr double orbit = 2.8;
    static constexpr double bead_radius = 0.32;
    double scale_{1.0};
    graphics::GraphicsNodeId torus_{};
    std::vector<graphics::GraphicsNodeId> beads_{};
    double time_{};
    bool dragging_{};
    Point last_{};
    graphics::GraphicsScene3D scene_{};
    graphics::GraphicsCamera3D camera_{};
};

class MeshPage final : public Component {
public:
    MeshPage(Surface& body, PageContext& context) {
        add_page_heading(body, "graphics-mesh", "ROTATING MESH",
                         "Drag to orbit. Hold the geometry still to see the light move across it.");
        exhibit_ = add_exhibit<MeshContent>(body, context, "gallery.graphics-mesh.view", "Rotating mesh",
                                            Rect{24.0, 92.0, 940.0, 520.0});
        (*(*exhibit_).view()).hit_test_visible = true;
        const std::shared_ptr<CheckBox> light =
            make_control<CheckBox>(StableId("gallery.graphics-mesh.light"), "Move light only");
        body.add_at(light, {752.0, 20.0, 210.0, 28.0});
        on((*light).checked_changed(), *this, &MeshPage::on_light);
    }

private:
    void on_light(bool checked) {
        (*exhibit_).content().set_light_only(checked);
        (*exhibit_).wake();
    }
    std::shared_ptr<GraphicsExhibit<MeshContent>> exhibit_{};
};

} // namespace

void add_graphics_mesh(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<MeshPage>(*page, *context));
}

} // namespace gui_forms::gallery::pages
