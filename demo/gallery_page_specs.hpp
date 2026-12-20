#pragma once

// The GUI.Forms Gallery's page list. Every page has a stable kebab-case id:
// its navigation row is "gallery.page.<id>" and its retained surface is
// "gallery.surface.<id>", so tests and the automation probe can address pages
// without knowing their position. Navigation groups are derived from the
// control registry (gallery_catalog.hpp): a page sits under the catalog
// category that names it most often; a page no registry record names falls
// back to the category declared here; lab pages are grouped last under
// "Labs". Demo-facing code only: no host, renderer, or platform type here.

#include "gallery_catalog.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace gui_forms::gallery {

struct GalleryPageSpec final {
    std::string_view id;
    std::string_view title;
    // Shown in the page header strip when no registry record names the page,
    // so the program still says honestly what the page demonstrates.
    std::string_view summary;
    // True when the page is a laboratory (motion, scheduler, diagnostics) rather
    // than a demonstration of shipped controls; grouped under "Labs".
    bool lab;
    std::string_view fallback_category;
};

inline constexpr std::string_view labs_group = "Labs";
inline constexpr std::string_view navigation_id_prefix = "gallery.page.";
inline constexpr std::string_view surface_id_prefix = "gallery.surface.";
inline constexpr std::string_view body_id_prefix = "gallery.body.";

// Whether the four bridge panels are in the Gallery: the build sets it with
// GUIForms::A661 (GUI_FORMS_BUILD_A661), whose importer the panels' ARINC
// 661 halves need; without it the other pages are unchanged.
#ifndef GUI_FORMS_GALLERY_BRIDGE_PANELS
#define GUI_FORMS_GALLERY_BRIDGE_PANELS 1
#endif
inline constexpr bool gallery_has_bridge_panels = GUI_FORMS_GALLERY_BRIDGE_PANELS != 0;
inline constexpr std::array<std::string_view, 4> gallery_bridge_panel_pages{
    "avionics-panel", "naval-panel", "radio-panel", "engine-room-panel"};

// Form-document pages first (their content is declared in gallery.form), then the
// pages migrated from the retired Complete Showcase in their former order.
inline constexpr std::array<GalleryPageSpec, gallery_has_bridge_panels ? 72U : 68U> gallery_pages {{
    {"basics", "Basic controls",
     "Form-document group of public TextBox, Button, CheckBox, RadioButton, LinkLabel and Label instances plus a composed UserControl lifecycle card.",
     false, "Information display"},
    {"values", "Values and state",
     "Form-document group binding one retained model value to public TrackBar, ProgressBar and Label instances.",
     false, "Value setting"},
    {"retained-rows", "Retained rows",
     "Form-document ListBox subclass with exclusive selection over stable row IDs and a typed copy drop target (an application type) that adds a row for each dropped file, text or data item.",
     false, "Selection from a list"},
    {"instrument", "Custom instrument",
     "Form-document custom control (a UserControl application type) on a paint-gated 30 fps animation timer.",
     false, "Drawing"},
    {"control-spectrum", "Control spectrum",
     "Stock button family: default, disabled, visual styles, image list, check and radio indicators.",
     false, "Commands"},
    {"snapshot-studio", "Snapshot studio",
     "Browse an in-memory version history, compare previews and restore a copy with the ribbon.",
     false, "Commands"},
    {"playback-desk", "Playback desk",
     "Select an input and adjust its gain and balance. The meters show the mix without opening an audio device.",
     false, "Commands"},
    {"print-workshop", "Print workshop",
     "Preview a booklet, change page ranges and count sheets. Print jobs stay in memory.",
     false, "Commands"},
    {"open-file", "Open file",
     "Browse a sample library, filter by name or kind and open a document without reading the disk.",
     false, "Commands"},
    {"mail-desk", "Mail desk",
     "Search the inbox, move messages between folders and keep a reply with each conversation. Everything stays in memory.",
     false, "Commands"},
    {"picture-properties", "Picture properties",
     "Inspect a picture, resize a proof and edit its catalog entry. Each picture keeps its own settings.",
     false, "Commands"},
    {"editor-preferences", "Editor preferences",
     "Try editing options on a live document. Apply keeps them for this session and Revert recalls the last settings.",
     false, "Commands"},
    {"ranges-and-progress", "Ranges and progress",
     "Sliders, progress bars and scroll bars sharing one retained value.",
     false, "Value setting"},
    {"containers-and-focus", "Containers and focus",
     "Container controls, split containers, focus scopes and a docked workspace.",
     false, "Grouping"},
    {"animation-laboratory", "Animation laboratory",
     "Easing preview and animated progress under the motion policy.",
     true, "Diagnostics"},
    {"states-and-diagnostics", "States and diagnostics",
     "Enabled, visible and busy states beside the live MetricsView and UI dispatcher.",
     true, "Diagnostics"},
    {"text-and-input", "Text and input",
     "Single and multi-line TextBox editing, selection and validation.",
     false, "Text editing"},
    {"collections-and-overlays", "Collections and overlays",
     "ListBox and ComboBox selection with owned drop-down overlays.",
     false, "Selection from a list"},
    {"values-and-spinners", "Values and spinners",
     "NumericUpDown, PropertyGrid and data binding through BindingSource.",
     false, "Value setting"},
    {"images-and-drawing", "Images and drawing",
     "PictureBox scaling, MaterialPanel fills, DrawingSurface and RasterCanvas painting.",
     false, "Drawing"},
    {"tabs-and-pages", "Tabs and pages",
     "TabControl with retained TabPage content.",
     false, "Grouping"},
    {"checked-collections", "Checked collections",
     "CheckedListBox with per-item check state.",
     false, "Selection from a list"},
    {"timing-and-tooltips", "Timing and tooltips",
     "UI Timer, ToolTip, ErrorProvider and HelpProvider components.",
     false, "Components"},
    {"dates-and-calendar", "Dates and calendar",
     "DateTimePicker with a localized format provider and drop-down calendar.",
     false, "Date setting"},
    {"dialogs-and-host-services", "Dialogs and host services",
     "Owned host dialogs, clipboard, monitor and sound services through public Window seams.",
     false, "Dialogs and overlays"},
    {"css-layout-panels", "CSS layout panels",
     "FlexPanel, GridPanel, BlockPanel: CSS containers over retained children.",
     false, "Layout"},
    {"retained-layout-panels", "Compatibility layout panels",
     "For Windows Forms migration: FlowLayoutPanelCompat and TableLayoutPanelCompat; use FlexPanel and GridPanel for new work.",
     false, "Layout"},
    {"dock-and-anchor", "Dock and anchor",
     "Dock and Anchor layout policy on public Panel and Button instances.",
     false, "Layout"},
    {"docking-workspace", "Docking workspace",
     "DockWorkspace and DockSite: tool panels, documents, pins, closing prompts and saved layouts.",
     false, "Layout"},
    {"docking-panels", "Docking panels",
     "Every docking operation driven on one DockWorkspace: docking to each side, tabbed groups, floating, auto-hide flyouts, side restrictions, splitters, closing and reopening, saved layouts, keys and MCP reachability.",
     false, "Layout"},
    // Pages added for the registry records the migrated Showcase did not demonstrate.
    {"commands-and-menus", "Commands and menus",
     "CommandBar, DropDownButton, MenuStrip and ContextMenu driven by shared Commands.",
     false, "Menus and commands"},
    {"tree-and-object-views", "Trees and object views",
     "TreeView, ObjectView, CorrespondenceView and BreadcrumbTrail over one fixture.",
     false, "Selection from a list"},
    {"choices-and-sections", "Choices and sections",
     "ChoiceGroup, ExpandableSections, GroupBox, Card and ReviewCard bound to shared values.",
     false, "Grouping"},
    {"value-editors", "Value editors",
     "ColorValueEditor, FlagsValueEditor, PropertyList and InstrumentRack editing one bound record.",
     false, "Value setting"},
    {"responsive-layouts", "Responsive layouts",
     "ResponsiveTrackPanel, CommandOverflowPanel, MasterDetailView and ScrollableControl under resize.",
     false, "Layout"},
    {"anchored-overlays", "Anchored overlays",
     "AnchoredOverlayLayer placement, flipping and dismissal.",
     false, "Dialogs and overlays"},
    {"live-surfaces", "Live surfaces",
     "LiveSurface publication, damage-limited presentation and reconfigure.",
     false, "Drawing"},
    {"typography-and-inspection", "Typography and inspection",
     "TypographySpecimen and the VisualInspectorView overlay.",
     true, "Diagnostics"},
    {"semantic-feedback", "Semantic feedback",
     "SemanticFeedback announcements and sound cues through the host.",
     false, "Components"},
    {"notices-and-badges", "Notices and badges",
     "InfoBanner severities, Badge counts and dots, and EmptyState.",
     false, "Information display"},
    {"input-and-rules", "Input and rules",
     "The WinForms mouse events and context requests, logged live, a context menu with a submenu, and window rules.",
     false, "Components"},
    {"theme-settings", "Theme settings",
     "The running Gallery's theme, color scheme and high contrast, for every window, this window or one preview.",
     false, "Components"},
    {"perceptual-depth", "Perceptual depth",
     "The window's theme read for depth: each layer's ground and ink, back to front, and every relation it states.",
     false, "Components"},
    {"spinners-and-rings", "Spinners and rings",
     "Spinner at three sizes and ProgressRing determinate and indeterminate, on the motion clock and still under reduced motion.",
     false, "Information display"},
    {"instruments", "Instruments",
     "SevenSegmentDisplay readouts, LinearGauge and RadialGauge with scale marks and alarms, and a Dial driving a readout and a gauge.",
     false, "Information display"},
    {"guided-tasks", "Guided tasks",
     "A Wizard with a gated page and a StepIndicator, a multi-column LookupComboBox, a Callout, an in-window ModalLayer and an AboutDialog.",
     false, "Dialogs and overlays"},
    {"help-book", "Help book",
     "Help on the program's own records: the viewer, docked beside its contents, index and search, Show me and a paper popup.",
     false, "Information display"},
    {"industrial-surfaces", "Industrial surfaces",
     "Paint and metal finishes per device pixel, lamps lit from baked light planes, and the industrial theme over GOST paints.",
     false, "Information display"},
    {"node-graphs", "Node graphs",
     "A NodeCanvas over a small fixed graph: nodes, ports, a lamp and links on the theme's canvas look, with selection, moves, links and undo.",
     false, "Drawing"},
    {"composite-controls", "Composite controls",
     "TogglePill and CardWithAction written as .control documents, generated at build time and placed by a form that fills the card's slot.",
     false, "Components"},
    // The four bridge panels: OpenBridge-style composites (demo/bridge/
    // controls) and ARINC 661 widgets imported from definition files on one
    // page each, under the Lodestar theme (demo/themes/lodestar).
#if GUI_FORMS_GALLERY_BRIDGE_PANELS
    {"avionics-panel", "Avionics panel",
     "A flight deck panel in the OpenBridge and ARINC 661 styles: heading, attitude, air data, an engine gauge, mode keys and an alert.",
     false, "Information display"},
    {"naval-panel", "Naval panel",
     "A ship's conning panel in the OpenBridge and ARINC 661 styles: heading, rudder, rate of turn, propeller levers, brilliance and an alert.",
     false, "Information display"},
    {"radio-panel", "Radio panel",
     "A radio management panel in the OpenBridge and ARINC 661 styles: channels with active and standby frequencies, receive keys and an alert.",
     false, "Information display"},
    {"engine-room-panel", "Engine room panel",
     "An engine control room panel in the OpenBridge and ARINC 661 styles: the engine lever, gauges, pumps and valves, tanks and alerts.",
     false, "Information display"},
#endif
    {"controls-inspection", "Controls inspection",
     "Every stock control at rest in a fixed labeled grid of states, drawn by the window's theme alone.",
     true, "Diagnostics"},
    // The DevExpress "demo only" takes (notes: planning/audits/
    // DEVEXPRESS_OVERKILL_SURVEY_2026-11-22.md), composed from stock parts.
    {"lookups-and-pickers", "Lookups and pickers",
     "A zoom slider, a duration box, a date range, grid and tree lookups in popups, and a star rating, composed from stock controls.",
     false, "Value setting"},
    {"media-and-motion", "Media and motion",
     "An image slider, a thumbnail gallery, scene transitions and a carousel on DrawingSurface, moved by Timers and still under reduced motion.",
     false, "Drawing"},
    {"navigation-patterns", "Navigation patterns",
     "An accordion, a drawer, a guided tour, a floating mini toolbar, command search and a radial menu, composed from stock controls.",
     false, "Menus and commands"},
    {"dashboard-pieces", "Dashboard pieces",
     "A widget view, a treemap, a bar gauge and a card view whose cards come from an editable markup template.",
     false, "Information display"},
    {"lcd-panes", "LCD panes",
     "A reflective dot-matrix pane and a needle gauge on one pearly film, in GUI.Theme: the lamp off and on, each lamp mode, and the gauge at several values.",
     false, "Information display"},
    {"authoring-pieces", "Authoring pieces",
     "A vector field scrubbed as one, a checkbox sweep, a pie menu, a color ramp, a curve editor and other authoring controls, composed from stock parts.",
     false, "Value setting"},
    {"workspaces-and-themes", "Workspaces and themes",
     "Named docking workspaces, a live-preview theme gallery and a streaming chat panel that points to the chat stress demonstrator.",
     false, "Layout"},
    {"ui-templates", "UI templates",
     "Sign-in, settings, record and dashboard screens written as form documents, ready to copy into an application.",
     false, "Components"},
    // The graphics engine's exhibits and the chart marks.
    {"graphics-polygons", "Moving polygons",
     "Polygons orbiting and turning on a LiveSurface: each frame sets transforms, the engine repairs old and new bounds in a recycled buffer.",
     false, "Drawing"},
    {"graphics-curves", "Bezier curves",
     "Cubic curves with draggable control points; only the dragged curve is flattened again, and the surface idles when nothing moves.",
     false, "Drawing"},
    {"graphics-paths", "Paths and gradients",
     "Fill rules, joins, caps and gradient spreads from the engine's exact-area rasterizer, stops mixed in linear light.",
     false, "Drawing"},
    {"graphics-stress", "Graphics stress",
     "Up to 4000 moving shapes with a counter of the engine's draw time, nodes drawn and pixels repaired per frame.",
     false, "Drawing"},
    {"graphics-spheres", "Shaded spheres",
     "Lit spheres orbiting in 3D on the renderer the 3D plots share: exact depth, back faces culled, shaded once per pixel.",
     false, "Drawing"},
    {"graphics-mesh", "Rotating mesh",
     "A torus and a ring of spheres turning in 3D; drag to orbit the camera.",
     false, "Drawing"},
    {"graphics-surface", "3D plot surface",
     "A 3D plot surface turning, its ripple meshed again five times a second, on the graphics presenter.",
     false, "Drawing"},
    {"chart-marks", "Candlestick, radar, Sankey",
     "Three chart marks as PlotView series, with the plot's axes, pan, zoom, fit and theme.",
     false, "Drawing"},
    // The parts that take presses outside what they draw, and those small
    // for a finger, in a mail window (owner, 2026-12-15).
    {"hit-areas", "Hit areas",
     "A mail window's seams, column dividers, expanders, check box and small buttons, tried with and without "
     "their hit slop, with their hit areas and touch padding outlined.",
     true, "Diagnostics"},
}};

[[nodiscard]] constexpr const GalleryPageSpec* find_gallery_page(std::string_view id) noexcept
{
    for (const GalleryPageSpec& page : gallery_pages) {
        if (page.id == id) {
            return &page;
        }
    }
    return nullptr;
}

// Number of registry records that name this page.
[[nodiscard]] constexpr std::size_t catalog_entries_on_page(std::string_view page_id) noexcept
{
    std::size_t count = 0;
    for (const CatalogEntry& entry : control_catalog) {
        if (entry.gallery_page == page_id) {
            ++count;
        }
    }
    return count;
}

// The navigation group a page belongs to: "Labs" for lab pages, otherwise the
// catalog category naming the page most often (ties resolve in catalog order),
// otherwise the page's declared fallback category.
// lifetimebound: none, the group names are static
[[nodiscard]] constexpr std::string_view gallery_page_group(const GalleryPageSpec& page) noexcept
{
    if (page.lab) {
        return labs_group;
    }
    std::string_view best = page.fallback_category;
    std::size_t best_count = 0;
    for (const std::string_view category : catalog_categories) {
        std::size_t count = 0;
        for (const CatalogEntry& entry : control_catalog) {
            if (entry.gallery_page == page.id && entry.category == category) {
                ++count;
            }
        }
        if (count > best_count) {
            best = category;
            best_count = count;
        }
    }
    return best;
}

[[nodiscard]] consteval bool gallery_page_ids_are_unique()
{
    for (std::size_t left = 0; left < gallery_pages.size(); ++left) {
        if (gallery_pages[left].id.empty() || gallery_pages[left].title.empty() ||
            gallery_pages[left].summary.empty()) {
            return false;
        }
        for (std::size_t right = left + 1; right < gallery_pages.size(); ++right) {
            if (gallery_pages[left].id == gallery_pages[right].id) {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] consteval bool catalog_pages_resolve()
{
    for (const CatalogEntry& entry : control_catalog) {
        if (!entry.gallery_page.empty() && find_gallery_page(entry.gallery_page) == nullptr) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] consteval bool fallback_categories_resolve()
{
    for (const GalleryPageSpec& page : gallery_pages) {
        bool found = false;
        for (const std::string_view category : catalog_categories) {
            found = found || category == page.fallback_category;
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

static_assert(gallery_page_ids_are_unique());
static_assert(catalog_pages_resolve());
static_assert(fallback_categories_resolve());

}  // namespace gui_forms::gallery
