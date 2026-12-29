#include "theme_strip.hpp"
#include "../context/gallery_context.hpp"
#include "../program_pages.hpp"

#include "gallery.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <array>
#include <memory>
#include <string_view>
#include <vector>

#include "gallery_graphics_page_sources.inc"

namespace gui_forms::gallery {
namespace {

// GUI.Forms Graphics' part of the Gallery. Its pages keep their own state;
// the part drives the command strip's theme selectors.
class GraphicsProgram final : public GalleryProgramPart, public gui_forms::LibraryAllocated {
public:
    void attach(GalleryContext& gallery, GalleryWindow& window) override {
        static_cast<void>(gallery);
        window_ = &window;
    }

    void synchronize(const std::string_view cause) override { static_cast<void>(cause); }

    void append_styled_controls(std::vector<Control::Ptr>& controls) const override { static_cast<void>(controls); }

    void start(Window& window, const std::shared_ptr<pages::PageContext>& pages) override {
        static_cast<void>(window);
        const std::shared_ptr<ThemeStrip> strip = gui_forms::detail::make_library_shared<ThemeStrip>(*window_);
        (*pages).components.add(strip);
        (*strip).connect();
        (*(*pages).navigation).tool_tip_text = "Open a page: click it, or press Enter.";
    }

private:
    // The window whose root owns this part; set by attach().
    GalleryWindow* window_{};
};

constexpr std::array<pages::PageBuilderEntry, gallery_graphics_pages.size()> graphics_builders{{
    {"instrument", &pages::add_instrument},
    {"animation-laboratory", &pages::add_animation},
    {"live-surfaces", &pages::add_live_surfaces},
    {"instruments", &pages::add_instruments},
    {"industrial-surfaces", &pages::add_industrial_surfaces},
    {"node-graphs", &pages::add_node_graphs},
    {"lcd-panes", &pages::add_lcd_panes},
    {"graphics-polygons", &pages::add_graphics_polygons},
    {"graphics-curves", &pages::add_graphics_curves},
    {"graphics-paths", &pages::add_graphics_paths},
    {"graphics-stress", &pages::add_graphics_stress},
    {"graphics-spheres", &pages::add_graphics_spheres},
    {"graphics-mesh", &pages::add_graphics_mesh},
    {"graphics-surface", &pages::add_graphics_surface},
    {"chart-marks", &pages::add_chart_marks},
}};

static_assert(builders_cover_pages(gallery_graphics_pages, graphics_builders));

[[nodiscard]] std::unique_ptr<GalleryProgramPart> make_graphics_part(GalleryModel& model) {
    static_cast<void>(model);
    std::unique_ptr<GalleryProgramPart> part = std::make_unique<GraphicsProgram>();
    return part;
}

constexpr GalleryProgramPages graphics_pages{
    .name = "GUI.Forms Graphics",
    .pages = gallery_graphics_pages,
    .builders = graphics_builders,
    .sources = page_sources::embedded,
    .make_part = &make_graphics_part,
};

} // namespace

constinit const GalleryProgram GalleryProgram::graphics{graphics_pages};

} // namespace gui_forms::gallery
