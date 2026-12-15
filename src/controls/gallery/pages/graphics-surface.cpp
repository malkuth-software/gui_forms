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
constexpr double rebuild_interval = 0.2;

// The plot drawn whole into the presenter's buffer, its transparent ground
// flattened onto the page colour so the surface goes out opaque.
class PlotSource final : public graphics::GraphicsFrameSource {
public:
    plots::Plot3DScene scene{};
    plots::Plot3DFrame frame{};
    Color ground{paper};
    bool dirty{true};

    [[nodiscard]] bool changed() const override { return dirty; }

    [[nodiscard]] graphics::GraphicsCheck draw(const graphics::GraphicsTarget& target,
                                               graphics::GraphicsStatistics& statistics) override {
        frame.width = static_cast<double>(target.width);
        frame.height = static_cast<double>(target.height);
        frame.scale = DeviceScale{1.0};
        frame.supersample = 2U;
        const plots::Plot3DCheck check = scene.render(frame, target);
        if (check != plots::Plot3DCheck::ok) {
            return check == plots::Plot3DCheck::out_of_memory ? graphics::GraphicsCheck::out_of_memory
                                                              : graphics::GraphicsCheck::invalid_argument;
        }
        const std::uint32_t blue = ground.blue;
        const std::uint32_t green = ground.green;
        const std::uint32_t red = ground.red;
        for (std::uint32_t y = 0U; y < target.height; ++y) {
            std::byte* const row = target.pixels.data() + static_cast<std::size_t>(y) * target.row_bytes;
            for (std::uint32_t x = 0U; x < target.width; ++x) {
                std::byte* const pixel = row + static_cast<std::size_t>(x) * 4U;
                const std::uint32_t remaining = 255U - std::to_integer<std::uint32_t>(pixel[3]);
                pixel[0] = static_cast<std::byte>(std::to_integer<std::uint32_t>(pixel[0]) + (blue * remaining + 127U) / 255U);
                pixel[1] = static_cast<std::byte>(std::to_integer<std::uint32_t>(pixel[1]) + (green * remaining + 127U) / 255U);
                pixel[2] = static_cast<std::byte>(std::to_integer<std::uint32_t>(pixel[2]) + (red * remaining + 127U) / 255U);
                pixel[3] = static_cast<std::byte>(255U);
            }
        }
        statistics.rectangles_repaired = statistics.rectangles_repaired + 1U;
        statistics.pixels_repaired =
            statistics.pixels_repaired + static_cast<std::uint64_t>(target.width) * static_cast<std::uint64_t>(target.height);
        dirty = false;
        return graphics::GraphicsCheck::ok;
    }
};

class SurfaceContent final : public GraphicsExhibitContent {
public:
    void build(std::uint32_t, std::uint32_t, double) override {
        source_.dirty = true;
        if (along_.empty()) {
            along_.resize(side);
            heights_.resize(side * side);
            for (std::size_t index = 0U; index < side; ++index) {
                along_[index] = -3.0 + 6.0 * static_cast<double>(index) / static_cast<double>(side - 1U);
            }
            plots::Plot3DOptions options = source_.scene.options();
            options.show_axes = false;
            source_.scene.set_options(options);
            rebuild();
        }
    }

    [[nodiscard]] bool advance(double seconds) override {
        time_ += seconds;
        since_rebuild_ += seconds;
        if (since_rebuild_ >= rebuild_interval) {
            since_rebuild_ = 0.0;
            rebuild();
        }
        plots::Plot3DCamera camera = source_.scene.camera();
        camera.azimuth = -60.0 + time_ * 12.0;
        static_cast<void>(source_.scene.set_camera(camera));
        source_.dirty = true;
        return true;
    }

    [[nodiscard]] graphics::GraphicsPresented present(graphics::GraphicsPresenter& presenter) override {
        return presenter.present(source_);
    }

private:
    void rebuild() {
        for (std::size_t row = 0U; row < side; ++row) {
            for (std::size_t column = 0U; column < side; ++column) {
                const double x = along_[column];
                const double y = along_[row];
                const double r = stxlib::math::hypot(x, y);
                heights_[row * side + column] = stxlib::math::cos(2.0 * r - time_ * 3.0) / (1.0 + 0.6 * r);
            }
        }
        source_.scene.clear();
        plots::Plot3DSurfaceSpec surface{};
        surface.x = along_;
        surface.y = along_;
        surface.z = heights_;
        surface.rows = side;
        surface.columns = side;
        surface.label = "Ripple";
        static_cast<void>(source_.scene.add_surface(surface));
    }

    PlotSource source_{};
    std::vector<double> along_{};
    std::vector<double> heights_{};
    double time_{};
    double since_rebuild_{};
};

} // namespace

void add_graphics_surface(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>&) {
    Surface& body = *page;
    add_page_heading(body, "graphics-surface", "3D PLOT SURFACE",
                     "A 3D plot's surface turning, its ripple meshed again five times a second: the 3D plots' "
                     "renderer on the graphics presenter.");
    const std::shared_ptr<GraphicsExhibitView> view = make_control<GraphicsExhibitView>(
        StableId("gallery.graphics-surface.view"), std::make_unique<SurfaceContent>());
    (*view).accessible_name = "3D plot surface";
    body.add_at(view, {24.0, 92.0, 940.0, 520.0});
}

} // namespace gui_forms::gallery::pages
