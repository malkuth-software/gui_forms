// The graphics-spheres page: lit spheres orbiting in 3D, through the 3D
// scene the 3D plots share (stx_raster3d): a visibility buffer with exact
// depth order, back faces culled before binning, shaded once per pixel.

#include "graphics_exhibit.hpp"

#include "stxlib/math.hpp"
#include "gui_forms/diagnostics/fail_fast/fail_fast.hpp"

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

    void build(std::uint32_t width, std::uint32_t height, double scale) {
        scale_ = scale;
        // Inclination rotates each circular orbit without increasing its radius.
        camera_.distance = exhibit_distance(4.45, width, height);
        if (!spheres_.empty()) {
            static_cast<void>(scene_.set_camera(camera_));
            return;
        }
        scene_.set_background(Color::rgba(19, 28, 43));
        static_cast<void>(scene_.set_supersample(2U));
        // The rails and centre form a retained prefix of the packed mesh.
        // Only the eight satellites that follow need new positions.
        constexpr std::array<double, 4> radii{1.52, 2.36, 3.22, 4.05};
        constexpr std::array<double, 4> tilts{0.31, -0.12, 0.16, -0.28};
        constexpr std::array<Color, 8> palette{Color::rgba(239, 102, 72),  Color::rgba(82, 209, 204),
                                               Color::rgba(114, 149, 255), Color::rgba(221, 175, 103),
                                               Color::rgba(185, 199, 217), Color::rgba(229, 140, 178),
                                               Color::rgba(124, 214, 164), Color::rgba(137, 106, 194)};
        for (std::size_t i = 0U; i < radii.size(); ++i) {
            graphics::GraphicsMaterial3D track{};
            track.light = graphics::GraphicsLight3D::none;
            track.color = Color::rgba(73, 98, 124);
            const graphics::GraphicsAdded rail = scene_.add_torus(radii[i], 0.016, 5U, 120U, track);
            if (rail.check != graphics::GraphicsCheck::ok ||
                scene_.set_transform(rail.id, graphics::GraphicsTransform3D::rotation_x(tilts[i])) !=
                    graphics::GraphicsCheck::ok) {
                gui_forms::fail_fast("gallery.graphics.spheres", "orbit creation failed");
            }
        }
        graphics::GraphicsMaterial3D sun{};
        sun.color = Color::rgba(255, 172, 64);
        sun.ambient = 0.67;
        sun.diffuse = 0.50;
        sun.specular = 0.56;
        sun.shininess = 8.0;
        if (scene_.add_sphere(0.91, 26U, 52U, sun).check != graphics::GraphicsCheck::ok) {
            gui_forms::fail_fast("gallery.graphics.spheres", "central sphere creation failed");
        }
        spheres_.reserve(palette.size());
        for (std::size_t i = 0U; i < palette.size(); ++i) {
            graphics::GraphicsMaterial3D material{};
            material.color = palette[i];
            material.light = graphics::GraphicsLight3D::fixed;
            material.light_direction = {-0.35, -0.9, 1.1};
            material.ambient = 0.39;
            material.specular = 0.64;
            material.shininess = 48.0;
            const double radius = 0.18 + 0.052 * static_cast<double>((i * 3U) % 4U);
            const std::uint32_t rings = radius < 0.25 ? 12U : 16U;
            const graphics::GraphicsAdded ball = scene_.add_sphere(radius, rings, 2U * rings, material);
            if (ball.check != graphics::GraphicsCheck::ok) {
                gui_forms::fail_fast("gallery.graphics.spheres", "sphere creation failed");
            }
            const std::size_t orbit = i / 2U;
            Sphere sphere{};
            sphere.id = ball.id;
            sphere.orbit = radii[orbit];
            sphere.speed = 1.6 / sphere.orbit;
            sphere.cos_tilt = stxlib::math::cos(tilts[orbit]);
            sphere.sin_tilt = stxlib::math::sin(tilts[orbit]);
            sphere.phase = 0.93 * static_cast<double>(orbit) + 3.141592653589793 * static_cast<double>(i % 2U);
            spheres_.push_back(sphere);
        }
        camera_.elevation_degrees = 37.0;
        static_cast<void>(advance(0.0));
    }

    [[nodiscard]] bool advance(double seconds) {
        time_ += seconds;
        for (const Sphere& sphere : spheres_) {
            const double angle = sphere.phase + time_ * sphere.speed;
            const double x = sphere.orbit * stxlib::math::cos(angle);
            const double lateral = sphere.orbit * stxlib::math::sin(angle);
            const double y = sphere.cos_tilt * lateral;
            const double z = sphere.sin_tilt * lateral;
            static_cast<void>(scene_.set_transform(sphere.id, graphics::GraphicsTransform3D::translation(x, y, z)));
        }
        if (!dragging_) {
            camera_.azimuth_degrees += seconds * 4.0;
        }
        static_cast<void>(scene_.set_camera(camera_));
        return true;
    }

    [[nodiscard]] bool pointer(PointerAction action, Point at) {
        if (action == PointerAction::move && dragging_) {
            camera_.azimuth_degrees -= (at.x - last_.x) * 0.4 / scale_;
            camera_.elevation_degrees =
                std::clamp(camera_.elevation_degrees + (at.y - last_.y) * 0.4 / scale_, -85.0, 85.0);
        } else {
            dragging_ = action == PointerAction::down;
        }
        last_ = at;
        return dragging_;
    }

private:
    struct Sphere final {
        graphics::GraphicsNodeId id{};
        double orbit{};
        double speed{};
        double cos_tilt{};
        double sin_tilt{};
        double phase{};
    };

    std::vector<Sphere> spheres_{};
    double scale_{1.0};
    bool dragging_{};
    Point last_{};
    double time_{};
    graphics::GraphicsScene3D scene_{};
    graphics::GraphicsCamera3D camera_{};
};

} // namespace

void add_graphics_spheres(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    Surface& body = *page;
    add_page_heading(body, "graphics-spheres", "SHADED SPHERES",
                     "Drag to orbit. Eight moving spheres cross four fixed tracks and a stationary central sphere.");
    const std::shared_ptr<GraphicsExhibit<SpheresContent>> exhibit = add_exhibit<SpheresContent>(
        body, *context, "gallery.graphics-spheres.view", "Shaded spheres", Rect{24.0, 92.0, 940.0, 520.0});
    (*(*exhibit).view()).hit_test_visible = true;
}

} // namespace gui_forms::gallery::pages
