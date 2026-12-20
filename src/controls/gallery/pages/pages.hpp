#pragma once

#include "page_context.hpp"

#include "../../../core/collections/array.hpp"
#include <memory>
#include <string_view>

// One builder per Gallery page that is not one of the window form's own
// pages (demo/gallery.form), each defined in
// src/controls/gallery/pages/<page-id>.cpp; `page_builders` below lists
// them by page id, and the shell (src/controls/gallery_pages.cpp) fills each
// page body from it.
namespace gui_forms::gallery::pages {

[[nodiscard]] ShorePictures snapshot_artwork(PageContext& context);
void add_snapshot_studio(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_playback_desk(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_print_workshop(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_open_file(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_mail_desk(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_picture_properties(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_editor_preferences(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);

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

// avionics-panel, naval-panel, radio-panel and engine-room-panel: the four
// bridge panels, each in the OpenBridge and ARINC 661 styles under the
// Lodestar theme (bridge_panels.hpp holds their shared pieces). Built only
// with GUIForms::A661 (gallery_has_bridge_panels).
#if GUI_FORMS_GALLERY_BRIDGE_PANELS
void add_avionics_panel(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_naval_panel(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_radio_panel(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_engine_room_panel(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
#endif

// controls-inspection
void add_controls_inspection(const std::shared_ptr<Surface>& page,
                             const std::shared_ptr<PageContext>& context);

// lookups-and-pickers, media-and-motion, navigation-patterns,
// dashboard-pieces, workspaces-and-themes and ui-templates: the DevExpress
// "demo only" compositions (demo_parts.hpp holds their shared parts).
void add_lookups_and_pickers(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_media_and_motion(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_navigation_patterns(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_dashboard_pieces(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
// lcd-panes: the LCD pane and the LCD needle gauge in gui.material.
void add_lcd_panes(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_authoring_pieces(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_workspaces_and_themes(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
void add_ui_templates(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context);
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

struct PageBuilderEntry final {
    std::string_view id{};
    PageBuilder build{};
};

// The page list's builders, by page id. A new page is one GalleryPageSpec
// (demo/gallery_page_specs.hpp, which places it in the navigation) and one
// row here; the shell refuses a page with neither a form page nor a row
// (std::logic_error at construction).
inline constexpr stx::Array<PageBuilderEntry, gallery_has_bridge_panels ? 68U : 64U> page_builders{{
    {"control-spectrum", &add_control_spectrum},
    {"snapshot-studio", &add_snapshot_studio},
    {"playback-desk", &add_playback_desk},
    {"print-workshop", &add_print_workshop},
    {"open-file", &add_open_file},
    {"mail-desk", &add_mail_desk},
    {"picture-properties", &add_picture_properties},
    {"editor-preferences", &add_editor_preferences},
    {"ranges-and-progress", &add_ranges},
    {"containers-and-focus", &add_containers},
    {"animation-laboratory", &add_animation},
    {"states-and-diagnostics", &add_states},
    {"text-and-input", &add_text_input},
    {"collections-and-overlays", &add_collections},
    {"values-and-spinners", &add_values},
    {"images-and-drawing", &add_images_and_drawing},
    {"tabs-and-pages", &add_tabs_and_pages},
    {"checked-collections", &add_checked_collections},
    {"timing-and-tooltips", &add_timing_and_tooltips},
    {"dates-and-calendar", &add_dates_and_calendar},
    {"dialogs-and-host-services", &add_dialogs_and_host_services},
    {"retained-layout-panels", &add_layout_panels},
    {"css-layout-panels", &add_css_layout_panels},
    {"perceptual-depth", &add_perceptual_depth},
    {"dock-and-anchor", &add_dock_and_anchor},
    {"docking-workspace", &add_docking_workspace},
    {"docking-panels", &add_docking_panels},
    {"commands-and-menus", &add_commands_and_menus},
    {"tree-and-object-views", &add_tree_and_object_views},
    {"choices-and-sections", &add_choices_and_sections},
    {"value-editors", &add_value_editors},
    {"responsive-layouts", &add_responsive_layouts},
    {"anchored-overlays", &add_anchored_overlays},
    {"live-surfaces", &add_live_surfaces},
    {"typography-and-inspection", &add_typography_and_inspection},
    {"semantic-feedback", &add_semantic_feedback},
    {"notices-and-badges", &add_notices_and_badges},
    {"input-and-rules", &add_input_and_rules},
    {"theme-settings", &add_theme_settings},
    {"spinners-and-rings", &add_spinners_and_rings},
    {"instruments", &add_instruments},
    {"guided-tasks", &add_guided_tasks},
    {"help-book", &add_help_book},
    {"industrial-surfaces", &add_industrial_surfaces},
    {"node-graphs", &add_node_graphs},
    {"composite-controls", &add_composite_controls},
#if GUI_FORMS_GALLERY_BRIDGE_PANELS
    {"avionics-panel", &add_avionics_panel},
    {"naval-panel", &add_naval_panel},
    {"radio-panel", &add_radio_panel},
    {"engine-room-panel", &add_engine_room_panel},
#endif
    {"controls-inspection", &add_controls_inspection},
    {"lookups-and-pickers", &add_lookups_and_pickers},
    {"media-and-motion", &add_media_and_motion},
    {"navigation-patterns", &add_navigation_patterns},
    {"dashboard-pieces", &add_dashboard_pieces},
    {"lcd-panes", &add_lcd_panes},
    {"authoring-pieces", &add_authoring_pieces},
    {"workspaces-and-themes", &add_workspaces_and_themes},
    {"ui-templates", &add_ui_templates},
    {"graphics-polygons", &add_graphics_polygons},
    {"graphics-curves", &add_graphics_curves},
    {"graphics-paths", &add_graphics_paths},
    {"graphics-stress", &add_graphics_stress},
    {"graphics-spheres", &add_graphics_spheres},
    {"graphics-mesh", &add_graphics_mesh},
    {"graphics-surface", &add_graphics_surface},
    {"chart-marks", &add_chart_marks},
    {"hit-areas", &add_hit_areas},
}};

} // namespace gui_forms::gallery::pages
