#pragma once
// The static web build's host (GUI_FORMS_WEB_STATIC; docs/user/web-static.md):
// one thread, the page's, and every window of the run in a page element of
// its own. The page names the element a window sits in by the window's
// stable id (`data-gf-window="<stable id>"`); the window takes the
// element's box, its own canvas inside it, and its raster is uploaded
// there straight from the module's memory. Popups and menus get canvases
// of their own above the page, where the program puts them. The window
// manager's desk is the document: its logical units are the document's CSS
// pixels, so a pointer's page coordinates are desk coordinates.
//
// The manager runs in turns (start_surface_application): the page makes
// each turn on its animation frame (page-paced) when the input queue's hook
// says a record or a wake arrived, when the turn's own wait comes due, or
// on every frame while a window animates. Nothing waits and nothing nests:
// a modal window's or a dialog's nested loop fails fast.
#include "../../surface/manager/surface_host.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// web_region_host.js, the page half (an Emscripten --js-library). Every call
// runs on the page's one thread and returns at once.
extern "C" {
// Installs the page's listeners and writes the document's size (CSS pixels)
// and devicePixelRatio.
void gf_region_js_start(double* width, double* height, double* scale);
// The element whose data-gf-window is `stable_id` (UTF-8): makes the
// window's canvas in it, keeps `window` as its name, and writes its box in
// document CSS pixels. Returns 0, writing nothing, when the page has none.
int gf_region_js_bind(const char* stable_id, double window, double* x, double* y, double* width,
                      double* height);
// Window `window` is at x, y, width, height (document CSS pixels), shown or
// not (a bound window's canvas stays in its element; any other window's
// canvas is placed above the page there).
void gf_region_js_place(double window, double x, double y, double width, double height, int shown);
// Uploads `count` rectangles (four int32 each: left, top, right, bottom,
// device pixels) of window `window`'s raster (`width` by `height` BGRA
// pixels at `pixels`, `row_bytes` apart) into its canvas's texture, and
// draws the canvas after the turn. Returns 1 when uploaded.
int gf_region_js_present(double window, std::uint32_t pixels, std::uint32_t row_bytes, std::uint32_t width,
                         std::uint32_t height, const std::int32_t* rects, std::uint32_t count, int blended);
// Whether each animation frame makes a turn and posts a frame record.
void gf_region_js_want_frames(int wanted);
// Makes a turn on the next animation frame (the input queue's hook).
void gf_region_js_wake(void);
// The run has started: the page makes its first turn.
void gf_region_js_started(void);
// The CSS cursor (a CursorKind) of every canvas of the run.
void gf_region_js_set_cursor(int kind);
// navigator.clipboard.writeText, and the page's copy of the text.
void gf_region_js_write_clipboard(const char* text);
// Places the page's hidden text input at the caret (document CSS pixels)
// and says whether a text control has the keyboard there.
void gf_region_js_place_input(double x, double y, double width, double height, int editing);
// Opens `url` (validated: http, https or mailto): in this tab (same_view 1)
// or a new one. Returns 1 when the browser took it.
int gf_region_js_open_url(const char* url, int same_view);
}

namespace gui_forms::host::web_detail {

class WebRegionHost final : public surface_detail::SurfaceHost {
public:
    WebRegionHost() = default;

    [[nodiscard]] HostCapabilities capabilities() const override;
    [[nodiscard]] bool draws_cursor() const noexcept override { return true; }
    [[nodiscard]] std::string_view monitor_id() const noexcept override { return "web-page"; }
    [[nodiscard]] std::filesystem::path fonts_directory() const override;
    [[nodiscard]] gui_forms::detail::SealedPageFunctions sealed_pages() const noexcept override;
    surface_detail::SurfaceHostStart start() override;
    [[nodiscard]] surface_detail::SurfaceInputQueue& input() noexcept override;
    // Never asked: the manager composes nothing for a region host.
    surface_detail::SurfaceView acquire_surface(std::uint32_t width, std::uint32_t height) override;
    surface_detail::SurfacePresentResult present(std::span<const surface_detail::SurfaceDeviceRect> damage,
                                                 std::span<const surface_detail::SurfaceMove> moves) override;
    [[nodiscard]] bool presents_windows() const noexcept override { return true; }
    [[nodiscard]] std::optional<Rect> bind_window(std::string_view stable_id, HostWindowId window) override;
    surface_detail::SurfacePresentResult present_window(HostWindowId window, const surface_detail::SurfaceView& raster,
                                                        std::span<const surface_detail::SurfaceDeviceRect> damage,
                                                        bool blended) override;
    void place_window(HostWindowId window, Rect area, bool shown) override;
    void want_frames(bool wanted) override;
    [[nodiscard]] presentation::PresentPolicy presentation_policy() const override;
    // The document's title is the page's own.
    void set_title(std::string_view title) override;
    void set_cursor(CursorKind cursor) override;
    // The page captures the pointer on every press itself.
    void pointer_capture(bool captured) override;
    void write_clipboard(std::string_view text) override;
    void place_text_input(Rect caret, bool editing) override;
    // A window in a page element has no full screen of its own.
    void toggle_full_screen() override;
    HostServiceStatus open_url(std::string_view url, HostUrlPlacement placement) override;
    // No host dialogs: their answers would need a nested loop.
    HostServiceStatus start_dialog(const HostDialogRequest& request, std::uint64_t ticket) override;
};

// Starts the run on the page's thread (start_surface_application) and
// returns: 0 once its windows are open, else as run_web_application.
int start_region_application(std::vector<SurfaceApplicationWindow> windows, SurfaceApplicationOptions application);

} // namespace gui_forms::host::web_detail
