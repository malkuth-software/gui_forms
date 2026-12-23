// The Gallery run as an application (Application::run), so that its menus,
// drop-downs and pickers open in warm Popup windows as a program's do: the
// single-window Gallery runner has no application run and shows them as
// overlays. A development probe for gui_forms_tests tools/menu_probe.py, which
// drives it with an automation script (--mcp-script, the library's MCP automation)
// and captures the owner with its Popups composed:
//
//   GUI_FORMS_WINDOWS_SCALE=2 gui_forms_menu_probe_windows [page] --mcp-script probe.jsonl
//
// `page` is a Gallery page id, commands-and-menus by default; the
// automation's arguments are the library's and are skipped here.
#include "gallery.hpp"
#include "gui_forms/automation/marks/automation_marks.hpp"

#include <cstdio>
#include <memory>
#include <string>
#include <utility>

namespace {

// The window's ready callback: hands the Gallery its window, so the pages
// that open windows of their own (docking-panels' floating windows) do.
struct AttachGalleryWindow final {
    void operator()(gui_forms::Window& window, gui_forms::ApplicationWindowHandle handle) const {
        static_cast<void>(gui_forms::gallery::attach_gallery_window(window, handle, "main"));
    }
};

}  // namespace

int main(int argc, char** argv) {
    gui_forms::automation::take_mcp_arguments(argc, argv);
    const std::unique_ptr<gui_forms::Application> application = gui_forms::gallery::create_gallery_application();
    const std::string page = argc > 1 ? std::string(argv[1]) : std::string("commands-and-menus");
    std::unique_ptr<gui_forms::Window> window = gui_forms::gallery::make_gallery(gui_forms::gallery::GalleryProgram::controls);
    if (!gui_forms::gallery::select_gallery_page(*window, page)) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "unknown Gallery page: %s\n", page.c_str()));
        return 2;
    }
    gui_forms::ApplicationWindowOptions options;
    options.title = "GUI.Forms menu probe";
    options.initial_size = gui_forms::gallery::gallery_default_size;
    options.minimum_size = gui_forms::gallery::gallery_minimum_size;
    options.ready = AttachGalleryWindow{};
    const gui_forms::ApplicationResult result = (*application).run(std::move(window), std::move(options));
    const int code = result.error == gui_forms::ApplicationError::none ? result.native_exit_code : 1;
    return code;
}
