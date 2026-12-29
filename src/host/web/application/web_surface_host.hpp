#pragma once
// The browser as a single-surface host (owner decision, 2026-11-15): the
// canvas is the window manager's one surface (surface_host.hpp), presented
// with WebGL2 by the page half (page/web_host.js) from the present record
// (page/web_present.hpp), on the presenter's thread where the browser has
// OffscreenCanvas; DOM events arrive as the manager's records through the
// page's exports (page/web_page_exports.cpp).
#include "../page/web_present.hpp"
#include "../../surface/manager/surface_host.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// web_host.js, the page side (Emscripten --js-library). Each is proxied to
// the page's main thread: "sync" ones block the program's thread until they
// return (they take strings, read before they return), "async" ones are
// queued and return at once.
extern "C" {
// sync: binds the canvas, installs the page's listeners, gives the record's
// address to the page, and writes the canvas's CSS size and
// devicePixelRatio.
void gf_web_js_attach(gui_forms::host::web_detail::WebPresentFrame* frame, double* width, double* height,
                      double* scale);
// async: asks for an animation frame that presents the record (the page's
// main thread presents: WebPresentVariant::legacy).
void gf_web_js_request_present();
// sync: the presenter could not be started; the page's main thread takes
// the canvas and presents (WebPresentVariant::legacy).
void gf_web_js_present_on_page();
// On the presenter's thread (not proxied): sets up its half, its listener
// for the canvas the page hands it and its doorbell wait, and writes the
// record's wake_mode and final variant.
void gf_web_js_presenter_start(gui_forms::host::web_detail::WebPresentFrame* frame);
// sync, from the presenter's thread: the presenter (pthread_t `thread`) is
// listening; the page transfers the canvas to it, or takes a bitmaprenderer
// context for its frames (WebPresentVariant::bitmap).
void gf_web_js_presenter_ready(gui_forms::host::web_detail::WebPresentFrame* frame, std::uint32_t thread);
// On the presenter's thread (not proxied): a ring arrived as a proxied call.
void gf_web_js_presenter_doorbell();
// async: whether each of the page's animation frames posts a frame record
// (where the page paces; the presenter reads the record's frames_wanted).
void gf_web_js_want_frames(int wanted);
// sync: the document's title (UTF-8).
void gf_web_js_set_title(const char* title);
// async: the canvas's CSS cursor (a CursorKind), or none while hidden.
void gf_web_js_set_cursor(int kind, int hidden);
// async: releases the canvas's pointer capture (captured 0); the canvas
// captures every press itself.
void gf_web_js_pointer_capture(int captured);
// sync: navigator.clipboard.writeText, and the page's copy of the text.
void gf_web_js_write_clipboard(const char* text);
// async: places the hidden input element at the caret (CSS pixels of the
// canvas) and says whether a text control has the keyboard there.
void gf_web_js_place_input(double x, double y, double width, double height, int editing);
// async: the canvas's parent enters or leaves full screen.
void gf_web_js_full_screen();
// sync: opens `url` (validated: http, https or mailto) on the page's main
// thread: location.assign for the same view (same_view 1), else
// window.open(url, "_blank", "noopener"). Run within the browser's
// transient activation of the press or key that asked for it, so a new
// tab is not taken for a popup. Returns 1 when the browser took it.
int gf_web_js_open_url(const char* url, int same_view);
// sync: opens the browser's file chooser for request `request`; `accept` is
// an input element accept list. The choice arrives as a dialog record.
void gf_web_js_open_files(double request, const char* accept, int multiple);
// sync: asks where `name` is saved (the browser's save chooser where it has
// one, else a download), for request `request`; the file the program then
// closes at `path` is written there. The answer arrives as a dialog record.
void gf_web_js_save_file(double request, const char* path, const char* name, const char* accept);
// sync: the browser's colour chooser for request `request`, starting at
// 0xRRGGBB. The answer arrives as a dialog record ("#rrggbb").
void gf_web_js_choose_color(double request, unsigned int rgb);
// sync: the user's locale as the browser gives it, as lines written to
// `buffer` (at most `capacity` bytes, terminated): the languages joined by
// ',', the decimal and group separators, the region, the first day of the
// week (1 Monday .. 7 Sunday) or empty. Returns the bytes written, 0 when
// nothing was read.
int gf_web_js_locale(char* buffer, int capacity);
}

namespace gui_forms::host::web_detail {

// Wakes the presenter (the record's doorbell): a notify where it waits with
// Atomics.waitAsync, a proxied call otherwise. Called from any thread; does
// nothing while the presenter has not started (it reads the record then).
void ring_presenter() noexcept;

// The census's length in doubles, in every web build, defined here only:
// the caller's buffer (gfMemory in web_host.js, the site's embeds.js) holds
// this many, which the page reads through gf_web_memory_census_length.
inline constexpr std::size_t web_memory_census_doubles = 20U;

// A memory census for a test (gfMemory), web_memory_census_doubles
// doubles: out[0..9] are the linear memory's size, the
// break, the static data's end, four heap figures, the surface's bytes, a
// thread's default stack, and 1 when the heap figures are STXlib's
// allocator's (held, free-listed and reserved bytes, free ranges) or 0 when
// they are dlmalloc's (arena, mapped, in use and free bytes); out[10..13]
// are the fixed region's budget, span, committed and peak committed bytes,
// and out[14..15] its bytes in use now and at most (committed less the
// allocator's idle units), or zeros where the build has no fixed region;
// out[16..18] are the window manager's cache bytes over its windows (part
// rasters, finish tiles, shared bakes with image variants;
// surface_cache_bytes), in the one-thread static build, zeros elsewhere;
// out[19] is the size of the latest request the fixed region refused (0
// before any, or without one).
void web_memory_census(double* out) noexcept;

// A one-shot memory dump, as text, into `out` (at most capacity - 1 bytes
// and a terminating zero; the length written, without it): where the fixed
// region's bytes in use are, by owner. STXlib's: per size class its pages'
// bytes, live bytes and pages; the pages of one block; each mapping of its
// own; the regions' committed tables, idle units and free runs, with the
// longest (stxlib::fixed_region_census). GUI.Forms': the window manager's
// caches, stx_skia's resource cache and its limit, the sealed font faces
// and the surface. For a page to call when it asks (gfMemoryDump), never
// per frame: the census walks every region. Empty where the build has no
// fixed region.
std::size_t web_memory_dump(char* out, std::size_t capacity) noexcept;

// Notes that the page posted an input record (the frame-record ring's
// input_at): the first since the last present is kept.
void note_web_input() noexcept;

// The process's one input queue: the page's exports post to it from the
// browser's main thread and the presenter's before and during the run.
[[nodiscard]] surface_detail::SurfaceInputQueue& web_input_queue() noexcept;

// The fonts the run's rasters read: /gui_forms/fonts in the program's file
// system (the page's font packs mount there), or GUI_FORMS_FONT_DIR; empty
// when neither is a directory.
[[nodiscard]] std::filesystem::path web_fonts_directory();

// An input element's accept list from a dialog's filters: ".png,.jpg";
// empty (every file) when a filter holds `*` or `*.*`, or there is none.
[[nodiscard]] std::string web_accept_list(const std::vector<HostFileDialogFilter>& filters);
// A file name the program's file system and a download both take: the
// request's base name without separators, "untitled" when empty, with the
// default extension where it has none.
[[nodiscard]] std::string web_save_name(const HostSaveFileDialogRequest& save);

class WebSurfaceHost final : public surface_detail::SurfaceHost {
public:
    WebSurfaceHost() = default;

    [[nodiscard]] HostCapabilities capabilities() const override;
    // The canvas's CSS cursor is the browser's.
    [[nodiscard]] bool draws_cursor() const noexcept override { return true; }
    [[nodiscard]] std::string_view monitor_id() const noexcept override { return "web-canvas"; }
    [[nodiscard]] std::filesystem::path fonts_directory() const override;
    [[nodiscard]] gui_forms::detail::SealedPageFunctions sealed_pages() const noexcept override;
    surface_detail::SurfaceHostStart start() override;
    [[nodiscard]] surface_detail::SurfaceInputQueue& input() noexcept override { return web_input_queue(); }
    surface_detail::SurfaceView acquire_surface(std::uint32_t width, std::uint32_t height) override;
    surface_detail::SurfacePresentResult present(std::span<const surface_detail::SurfaceDeviceRect> damage,
                                                 std::span<const surface_detail::SurfaceMove> moves) override;
    // The page reads the window's raster itself where it covers the
    // canvas (surface_host.hpp), and the surface is let go meanwhile.
    [[nodiscard]] bool presents_from_raster() const noexcept override { return true; }
    surface_detail::SurfacePresentResult present_from(const surface_detail::SurfaceView& source,
                                                      std::span<const surface_detail::SurfaceDeviceRect> damage,
                                                      std::span<const surface_detail::SurfaceMove> moves) override;
    void want_frames(bool wanted) override;
    // The manager's present trace, recorded for the frame-record ring
    // (timing only: the trace records, it decides nothing).
    [[nodiscard]] presentation::PresentTrace* presentation_trace() noexcept override;
    // Host scroll on: the page moves what it shows (web_present.hpp).
    [[nodiscard]] presentation::PresentPolicy presentation_policy() const override;
    void set_title(std::string_view title) override;
    void set_cursor(CursorKind cursor) override;
    void pointer_capture(bool captured) override;
    void write_clipboard(std::string_view text) override;
    void place_text_input(Rect caret, bool editing) override;
    void toggle_full_screen() override;
    // This tab (HostUrlPlacement::this_view) or a new one.
    HostServiceStatus open_url(std::string_view url, HostUrlPlacement placement) override;
    // The browser's file chooser, save chooser (or download) and colour
    // input; the folder dialog is unsupported (a page cannot choose a
    // folder of the program's file system).
    HostServiceStatus start_dialog(const HostDialogRequest& request, std::uint64_t ticket) override;

private:
    // Hands `view`'s pixels to the page half: the record, then the ring
    // (or the main thread's animation frame).
    surface_detail::SurfacePresentResult publish(const surface_detail::SurfaceView& view,
                                                 std::span<const surface_detail::SurfaceDeviceRect> damage,
                                                 std::span<const surface_detail::SurfaceMove> moves);
    // Fills the frame-record ring's entry for the present being handed over.
    void record_frame(std::span<const surface_detail::SurfaceDeviceRect> damage,
                      std::span<const surface_detail::SurfaceMove> moves) noexcept;

    // The surface the page uploads from; reallocated only on a new size,
    // never while the page holds a present (the manager does not acquire
    // then).
    std::vector<std::uint8_t> surface_;
    // A present's rectangles with the moves past the record's (reused).
    std::vector<surface_detail::SurfaceDeviceRect> joined_;
    std::uint32_t width_{};
    std::uint32_t height_{};
    // The frame-record ring's inputs: when the surface was last acquired,
    // the trace and how many of its records the last present read.
    double acquired_at_{};
    presentation::PresentTrace trace_{};
    std::uint64_t trace_read_{};
    std::array<presentation::PresentTraceRecord, presentation::PresentTrace::capacity> trace_records_{};
};

} // namespace gui_forms::host::web_detail
