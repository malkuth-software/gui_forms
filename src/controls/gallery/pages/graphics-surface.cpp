// The graphics-surface page: a 3D plot surface (Plot3DScene, the scene
// Plot3DView draws) turning on a LiveSurface through the graphics
// presenter, with its ripple rebuilt five times a second: the 3D plots' own
// workload (a CONV surface meshed again, then drawn by stx_raster3d) on the
// engine's presentation path.

#include "graphics_exhibit.hpp"

#include "gui_forms/plots/plot3d_scene/plot3d_scene.hpp"

#include "stxlib/math.hpp"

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
    void build(std::uint32_t, std::uint32_t, double) {
        if (along_.empty()) {
            along_.resize(side);
            heights_.resize(grid_cells);
            for (std::size_t index = 0U; index < side; ++index) {
                along_[index] = -3.0 + 6.0 * static_cast<double>(index) / static_cast<double>(side - 1U);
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
            since_rebuild_ = 0.0;
            rebuild();
        }
        plots::Plot3DCamera camera = scene_.camera();
        camera.azimuth = -60.0 + time_ * 12.0;
        static_cast<void>(scene_.set_camera(camera));
        return true;
    }

    [[nodiscard]] graphics::GraphicsPresented present(graphics::GraphicsPresenter& presenter) {
        return plots::present_plot3d(presenter, scene_, 2U, paper);
    }

    void presented(const graphics::GraphicsPresented&, double) {}

    [[nodiscard]] bool pointer(PointerAction, Point) { return false; }

private:
    void rebuild() {
        for (std::size_t row = 0U; row < side; ++row) {
            for (std::size_t column = 0U; column < side; ++column) {
                const double x = along_[column];
                const double y = along_[row];
                const double r = stxlib::math::hypot(x, y);
                // index: row and column < side, and heights_ holds side * side values.
                heights_[row * side + column] = stxlib::math::cos(2.0 * r - time_ * 3.0) / (1.0 + 0.6 * r);
            }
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
    double time_{};
    double since_rebuild_{};
};

} // namespace

void add_graphics_surface(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    Surface& body = *page;
    add_page_heading(body, "graphics-surface", "3D PLOT SURFACE",
                     "A 3D plot's surface turning, its ripple meshed again five times a second: the 3D plots' "
                     "renderer on the graphics presenter.");
    static_cast<void>(add_exhibit<SurfaceContent>(body, *context, "gallery.graphics-surface.view", "3D plot surface",
                                                 Rect{24.0, 92.0, 940.0, 520.0}));
}

} // namespace gui_forms::gallery::pages
