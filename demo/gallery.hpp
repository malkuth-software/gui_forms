#pragma once

#include "gui_forms/application.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"

#include <memory>
#include <optional>
#include <string_view>

namespace gui_forms::gallery {

// Default window size: the larger of the two retired demonstration windows,
// so every migrated page keeps its design scale. Hosts still honour
// `--size`/`capture_size`.
inline constexpr Size gallery_default_size {1280.0, 820.0};
inline constexpr Size gallery_minimum_size {980.0, 680.0};

// What a program shows: its name, its page table, its page builders and
// what it adds to the shell (src/controls/gallery/program_pages.hpp).
struct GalleryProgramPages;

// One of the two programs the Gallery's shell serves. GUI.Forms Controls
// shows the control set, page by page; GUI.Forms Graphics shows the graphics
// engine, the live surfaces and the instruments drawn with them. Each
// program is a named constant that its own library defines, so a program
// links the pages of the one it names and no others:
//   GalleryProgram::controls  in GUIForms::GalleryControls
//   GalleryProgram::graphics  in GUIForms::GalleryGraphics
// A value names its program for the life of the process. It is a run-time
// value: neither a constant expression nor a switch label.
class GalleryProgram final {
public:
    static const GalleryProgram controls;
    static const GalleryProgram graphics;

    // `pages` is static data of the program's library.
    explicit constexpr GalleryProgram(const GalleryProgramPages& pages GUI_FORMS_LIFETIMEBOUND) noexcept
        : pages_(&pages) {}

    // lifetimebound: none, the pages are static
    [[nodiscard]] constexpr const GalleryProgramPages& pages() const noexcept { return *pages_; }

private:
    const GalleryProgramPages* pages_;
};

// The program's name, as its window title gives it: "GUI.Forms Controls" or
// "GUI.Forms Graphics".
// lifetimebound: none, the names are static
[[nodiscard]] std::string_view gallery_program_name(GalleryProgram program) noexcept;

// Compile the Gallery's feature classes over the selected treatment.
// A failure returns diagnostics and leaves the installed theme alone.
[[nodiscard]] ThemeCompileResult compile_gallery_theme(ApplicationResources& resources, const GuiThemeSeed& seed);

// Gallery startup uses the same program sheet on the chosen base.
[[nodiscard]] std::unique_ptr<Application> create_gallery_application(ThemeBase base = default_theme_base);

// An empty id or "gui-theme" chooses the current base. Accept the
// compatibility bases by name. Unknown ids have no value.
[[nodiscard]] std::optional<ThemeBase> gallery_theme_base(std::string_view id) noexcept;

// Builds `program`'s window: the one generated from demo/gallery.form
// (GalleryWindow, bound to its GalleryModel), its shell completed from the
// program's page table (navigation derived from manifests/controls.json, one
// page from each builder), and the diagnostics overlay. The window
// owns the model and the program state through its root, so callers own
// only the Window. It joins the current application
// (create_gallery_application) and takes its theme, or the process default.
[[nodiscard]] std::unique_ptr<Window> make_gallery(GalleryProgram program);

// Hands the Gallery the run's handle to its window when the program runs
// it as an application (Application::run): call it from the window's
// ApplicationWindowOptions::ready with the window make_gallery made, the
// handle, and the ApplicationWindow::stable_id the run gave the window
// ("main" for Application::run(window, options)). Pages that open windows
// of their own attach to it: docking-panels' workspace attaches its
// floating windows (DockWorkspace::attach_windows), so Float opens a
// floating window. A single-window run (run_macos and the other
// single-window hosts) has no handle and never calls it; those pages then
// keep their window-less behaviour. Returns false, changing nothing, when
// `window` is not a Gallery, the handle is inactive, the id is empty, or a
// window was attached already. UI thread.
bool attach_gallery_window(Window& window, const ApplicationWindowHandle& handle, std::string_view stable_id);

// Selects a page by its stable id (see demo/gallery_page_specs.hpp), exactly as the
// navigation row "gallery.page.<id>" does. Returns false for an id that is not
// one of the window's program.
bool select_gallery_page(Window& window, std::string_view page_id);

// The id of the page currently shown, or empty when `window` is not a Gallery.
[[nodiscard]] std::string_view selected_gallery_page(const Window& window GUI_FORMS_LIFETIMEBOUND);

// Capture staging (the Gallery's --reveal, --open-menu and --check options), applied
// after select_gallery_page and before the window is shown, so the first
// captured frame shows them.
//
// reveal_gallery_control scrolls the shown page so the control with
// `stable_id` sits at the top of its viewport (eight units below it).
// Returns false when no control of the shown page has that id or the page
// does not scroll that far; the page then stays where the scroll left it.
bool reveal_gallery_control(Window& window, std::string_view stable_id);

// open_gallery_menu opens a menu of the control with `stable_id`: a
// MenuStrip's menu at index `item` ("0" when empty), or a ToolStrip's or a
// Ribbon's drop-down named `item`. Returns false when there is no such
// control, it is of another kind, or the menu did not open.
bool open_gallery_menu(Window& window, std::string_view stable_id, std::string_view item);

// check_gallery_control sets the check box with `stable_id` on the shown
// page, as a click would, so its page reacts (the industrial-surfaces
// page's industrial theme). Returns false when the shown page has no
// check box of that id; one already set stays set.
bool check_gallery_control(Window& window, std::string_view stable_id);

}  // namespace gui_forms::gallery
