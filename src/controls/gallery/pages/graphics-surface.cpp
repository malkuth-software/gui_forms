// The graphics-surface page: a 3D plot surface (Plot3DScene, the scene
// Plot3DView draws) turning on a LiveSurface through the graphics
// presenter, with its ripple rebuilt five times a second: the 3D plots' own
// workload (a CONV surface meshed again, then drawn by stx_raster3d) on the
// engine's presentation path.

#include "graphics_exhibit.hpp"

#include "gui_forms/plots/plot3d_scene/plot3d_scene.hpp"

#include "stxlib/math.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace gui_forms::gallery::pages {
namespace {

constexpr std::size_t side = 48U;
// The grid's heights, side by side: 2304, a constant.
constexpr std::size_t grid_cells = side * side;
constexpr double rebuild_interval = 0.2;

class SurfaceContent final {
public:
    void build(std::uint32_t, std::uint32_t, double scale) {
        scale_ = scale;
        if (along_.empty()) {
            along_.resize(side);
            heights_.resize(grid_cells);
            for (std::size_t index = 0U; index < side; ++index) {
                along_[index] = -3.0 + 6.0 * static_cast<double>(index) / static_cast<double>(side - 1U);
            }
            // cos(2r - 3t) separates into two spatial fields and one
            // phase. The two fields share the same row-major layout as z.
            // Only this demonstration permits last-bit differences from
            // the original direct cosine, never the renderer's depth keys.
            cosine_.resize(grid_cells);
            sine_.resize(grid_cells);
            for (std::size_t row = 0U; row < side; ++row) {
                for (std::size_t column = 0U; column < side; ++column) {
                    const double r = stxlib::math::hypot(along_[column], along_[row]);
                    const double envelope = 1.0 / (1.0 + 0.6 * r);
                    // index: row and column below side, storage side squared.
                    const std::size_t index = row * side + column;
                    cosine_[index] = stxlib::math::cos(2.0 * r) * envelope;
                    sine_[index] = stxlib::math::sin(2.0 * r) * envelope;
                }
            }
            plots::Plot3DOptions options = scene_.options();
            options.show_axes = false;
            scene_.set_options(options);
            rebuild();
        }
    }

    [[nodiscard]] bool advance(double seconds) {
        time_ += seconds;
        since_rebuild_ += seconds;
        if (since_rebuild_ >= rebuild_interval) {
            since_rebuild_ -= rebuild_interval;
            rebuild();
        }
        plots::Plot3DCamera camera = scene_.camera();
        if (!dragging_) {
            azimuth_ += seconds * 12.0;
        }
        camera.azimuth = azimuth_;
        camera.elevation = elevation_;
        camera.zoom = 1.26;
        static_cast<void>(scene_.set_camera(camera));
        return true;
    }

    [[nodiscard]] graphics::GraphicsPresented present(graphics::GraphicsPresenter& presenter) {
        return plots::present_plot3d(presenter, scene_, 2U, paper);
    }

    void presented(const graphics::GraphicsPresented&, double) {}

    [[nodiscard]] bool pointer(PointerAction action, Point at) {
        if (action == PointerAction::move && dragging_) {
            azimuth_ -= (at.x - last_.x) * 0.4 / scale_;
            elevation_ = std::clamp(elevation_ + (at.y - last_.y) * 0.4 / scale_, -80.0, 80.0);
        } else {
            dragging_ = action == PointerAction::down;
        }
        last_ = at;
        return dragging_;
    }

private:
    void rebuild() {
        const double c = stxlib::math::cos(time_ * 3.0);
        const double s = stxlib::math::sin(time_ * 3.0);
        for (std::size_t i = 0U; i < grid_cells; ++i) {
            heights_[i] = c * cosine_[i] + s * sine_[i];
        }
        scene_.clear();
        plots::Plot3DSurfaceSpec surface{};
        surface.x = along_;
        surface.y = along_;
        surface.z = heights_;
        surface.rows = side;
        surface.columns = side;
        surface.label = "Ripple";
        static_cast<void>(scene_.add_surface(surface));
    }

    plots::Plot3DScene scene_{};
    std::vector<double> along_{};
    std::vector<double> heights_{};
    std::vector<double> cosine_{};
    std::vector<double> sine_{};
    double azimuth_{-60.0};
    double elevation_{33.0};
    double scale_{1.0};
    bool dragging_{};
    Point last_{};
    double time_{};
    double since_rebuild_{};
};

} // namespace

void add_graphics_surface(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    Surface& body = *page;
    add_page_heading(
        body, "graphics-surface", "3D PLOT SURFACE",
        "Drag to orbit the surface. The wave updates five times a second while the camera moves continuously.");
    const std::shared_ptr<GraphicsExhibit<SurfaceContent>> exhibit = add_exhibit<SurfaceContent>(
        body, *context, "gallery.graphics-surface.view", "3D plot surface", Rect{24.0, 92.0, 940.0, 520.0});
    (*(*exhibit).view()).hit_test_visible = true;
}

} // namespace gui_forms::gallery::pages
