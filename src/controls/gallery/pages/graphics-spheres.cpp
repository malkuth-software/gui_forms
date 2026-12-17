// The graphics-spheres page: lit spheres orbiting in 3D, through the 3D
// scene the 3D plots share (stx_raster3d): a visibility buffer with exact
// depth order, back faces culled before binning, shaded once per pixel.

#include "graphics_exhibit.hpp"

#include "stxlib/math.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

namespace gui_forms::gallery::pages {
namespace {

class SpheresContent final {
public:
    [[nodiscard]] graphics::GraphicsPresented present(graphics::GraphicsPresenter& presenter) {
        return presenter.present(scene_);
    }

    void presented(const graphics::GraphicsPresented&, double) {}

    void build(std::uint32_t, std::uint32_t, double) {
        if (!spheres_.empty()) {
            return;
        }
        scene_.set_background(paper);
        static_cast<void>(scene_.set_supersample(2U));
        constexpr std::size_t count = 9U;
        for (std::size_t index = 0U; index < count; ++index) {
            graphics::GraphicsMaterial3D material{};
            material.color = exhibit_color(index);
            material.specular = 0.45;
            material.shininess = 48.0;
            const double radius = index == 0U ? 0.9 : 0.25 + 0.05 * static_cast<double>(index % 4U);
            Sphere sphere{};
            sphere.id = scene_.add_sphere(radius, 24U, 48U, material).id;
            sphere.orbit = index == 0U ? 0.0 : 1.4 + 0.35 * static_cast<double>(index);
            sphere.speed = index == 0U ? 0.0 : 1.6 / static_cast<double>(index);
            sphere.tilt = 0.25 * static_cast<double>(index % 3U);
            sphere.phase = 0.9 * static_cast<double>(index);
            spheres_.push_back(sphere);
        }
        camera_.distance = 11.0;
        camera_.elevation_degrees = 22.0;
        static_cast<void>(advance(0.0));
    }

    [[nodiscard]] bool advance(double seconds) {
        time_ += seconds;
        for (const Sphere& sphere : spheres_) {
            const double angle = sphere.phase + time_ * sphere.speed;
            const double x = sphere.orbit * stxlib::math::cos(angle);
            const double y = sphere.orbit * stxlib::math::sin(angle);
            const double z = sphere.tilt * sphere.orbit * stxlib::math::sin(angle * 0.5);
            static_cast<void>(scene_.set_transform(sphere.id, graphics::GraphicsTransform3D::translation(x, y, z)));
        }
        camera_.azimuth_degrees = -60.0 + time_ * 6.0;
        static_cast<void>(scene_.set_camera(camera_));
        return true;
    }

    [[nodiscard]] bool pointer(PointerAction, Point) { return false; }

private:
    struct Sphere final {
        graphics::GraphicsNodeId id{};
        double orbit{};
        double speed{};
        double tilt{};
        double phase{};
    };

    std::vector<Sphere> spheres_{};
    double time_{};
    graphics::GraphicsScene3D scene_{};
    graphics::GraphicsCamera3D camera_{};
};

} // namespace

void add_graphics_spheres(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    Surface& body = *page;
    add_page_heading(body, "graphics-spheres", "SHADED SPHERES",
                     "Nine lit spheres in 3D, drawn by the renderer the 3D plots use: exact depth order, back "
                     "faces culled, Lambert and Blinn shading once per pixel.");
    static_cast<void>(add_exhibit<SpheresContent>(body, *context, "gallery.graphics-spheres.view", "Shaded spheres",
                                                 Rect{24.0, 92.0, 940.0, 520.0}));
}

} // namespace gui_forms::gallery::pages
