#pragma once

#include "page_context.hpp"

#include <memory>
#include <string_view>

// One builder per Gallery page, each defined in
// src/controls/gallery/pages/<page-id>.cpp (the three pages of
// demo/gallery_form_pages.form in programs/controls_program.cpp). Each
// program lists its own by page id (programs/controls_program.cpp and
// programs/graphics_program.cpp), and the shell
// (src/controls/gallery_pages.cpp) fills each page body from that list.
namespace gui_forms::gallery::pages {

// basics, values and retained-rows
void add_basics(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_value_group(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_retained_rows(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);

// control-spectrum
void add_control_spectrum(const std::shared_ptr<Surface>& page,
                          const std::shared_ptr<PageContext>& context);

// ranges-and-progress
void add_ranges(const std::shared_ptr<Surface>& page,
                const std::shared_ptr<PageContext>& context);

// containers-and-focus
void add_containers(const std::shared_ptr<Surface>& page,
                    const std::shared_ptr<PageContext>& context);

// retained-layout-panels
void add_layout_panels(const std::shared_ptr<Surface>& page,
                       const std::shared_ptr<PageContext>& context);

// css-layout-panels
void add_css_layout_panels(const std::shared_ptr<Surface>& page,
                           const std::shared_ptr<PageContext>& context);

// perceptual-depth: the window's theme read for depth (read_theme_depth).
void add_perceptual_depth(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);

// dock-and-anchor
void add_dock_and_anchor(const std::shared_ptr<Surface>& page,
                         const std::shared_ptr<PageContext>& context);

// docking-workspace
void add_docking_workspace(const std::shared_ptr<Surface>& page,
                           const std::shared_ptr<PageContext>& context);

// docking-panels
void add_docking_panels(const std::shared_ptr<Surface>& page,
                        const std::shared_ptr<PageContext>& context);

// animation-laboratory
void add_animation(const std::shared_ptr<Surface>& page,
                   const std::shared_ptr<PageContext>& context);

// states-and-diagnostics
void add_states(const std::shared_ptr<Surface>& page,
                const std::shared_ptr<PageContext>& context);

// text-and-input
void add_text_input(const std::shared_ptr<Surface>& page,
                    const std::shared_ptr<PageContext>& context);

// collections-and-overlays
void add_collections(const std::shared_ptr<Surface>& page,
                     const std::shared_ptr<PageContext>& context);

// values-and-spinners
void add_values(const std::shared_ptr<Surface>& page,
                const std::shared_ptr<PageContext>& context);

// images-and-drawing
void add_images_and_drawing(const std::shared_ptr<Surface>& page,
                            const std::shared_ptr<PageContext>& context);

// tabs-and-pages
void add_tabs_and_pages(const std::shared_ptr<Surface>& page,
                        const std::shared_ptr<PageContext>& context);

// checked-collections
void add_checked_collections(const std::shared_ptr<Surface>& page,
                             const std::shared_ptr<PageContext>& context);

// timing-and-tooltips
void add_timing_and_tooltips(const std::shared_ptr<Surface>& page,
                             const std::shared_ptr<PageContext>& context);

// dates-and-calendar
void add_dates_and_calendar(const std::shared_ptr<Surface>& page,
                            const std::shared_ptr<PageContext>& context);

// dialogs-and-host-services
void add_dialogs_and_host_services(
    const std::shared_ptr<Surface>& page,
    const std::shared_ptr<PageContext>& context);

void add_commands_and_menus(const std::shared_ptr<Surface>& page,
                            const std::shared_ptr<PageContext>& context);
void add_tree_and_object_views(const std::shared_ptr<Surface>& page,
                               const std::shared_ptr<PageContext>& context);
void add_choices_and_sections(const std::shared_ptr<Surface>& page,
                              const std::shared_ptr<PageContext>& context);
void add_value_editors(const std::shared_ptr<Surface>& page,
                       const std::shared_ptr<PageContext>& context);
void add_responsive_layouts(const std::shared_ptr<Surface>& page,
                            const std::shared_ptr<PageContext>& context);
// hit-areas: the parts with hit slop and the small touch targets, in a
// mail window, with the window's hit slop switch and their outlines.
void add_hit_areas(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_anchored_overlays(const std::shared_ptr<Surface>& page,
                         const std::shared_ptr<PageContext>& context);
void add_live_surfaces(const std::shared_ptr<Surface>& page,
                       const std::shared_ptr<PageContext>& context);
void add_typography_and_inspection(const std::shared_ptr<Surface>& page,
                                   const std::shared_ptr<PageContext>& context);
void add_semantic_feedback(const std::shared_ptr<Surface>& page,
                           const std::shared_ptr<PageContext>& context);

// notices-and-badges
void add_notices_and_badges(const std::shared_ptr<Surface>& page,
                            const std::shared_ptr<PageContext>& context);

// input-and-rules
void add_input_and_rules(const std::shared_ptr<Surface>& page,
                         const std::shared_ptr<PageContext>& context);

// theme-settings
void add_theme_settings(const std::shared_ptr<Surface>& page,
                        const std::shared_ptr<PageContext>& context);

// help-book
void add_help_book(const std::shared_ptr<Surface>& page,
                   const std::shared_ptr<PageContext>& context);

// spinners-and-rings
void add_spinners_and_rings(const std::shared_ptr<Surface>& page,
                            const std::shared_ptr<PageContext>& context);

// instrument
void add_instrument(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);

// instruments
void add_instruments(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);

// guided-tasks
void add_guided_tasks(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);

// industrial-surfaces
void add_industrial_surfaces(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);

// node-graphs
void add_node_graphs(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);

// composite-controls
void add_composite_controls(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);

// controls-inspection
void add_controls_inspection(const std::shared_ptr<Surface>& page,
                             const std::shared_ptr<PageContext>& context);

// lcd-panes: the LCD pane and the LCD needle gauge in GUI.Theme.
void add_lcd_panes(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
// The graphics engine's exhibits (graphics_exhibit.hpp) and the chart marks.
void add_graphics_polygons(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_graphics_curves(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_graphics_paths(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_graphics_stress(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_graphics_spheres(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_graphics_mesh(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_graphics_surface(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_chart_marks(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);

// Fills the body `page` of one page, reading and extending the shell's
// `context` (the status line, timers, providers, the Gallery's model).
using PageBuilder = void (*)(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);

// One page's builder. A new page is one GalleryPageSpec
// (demo/gallery_page_specs.hpp, which places it in the navigation) and one
// of these in its program's list.
struct PageBuilderEntry final {
    std::string_view id{};
    PageBuilder build{};
};

} // namespace gui_forms::gallery::pages
