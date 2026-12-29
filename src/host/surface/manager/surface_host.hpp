#pragma once
// What a single-surface host supplies to the window manager (owner
// decision, 2026-11-15): one surface, its input, and a present call. The
// manager (surface_manager_internal.hpp) does the rest: every window of the
// run is a layer it composes into the surface, with frames, title bars,
// stacking, focus, modal blocking, popups and, where the host has none, a
// drawn cursor.
//
// Hosts: the browser (src/host/web/, a WebGL2 texture in a canvas), the
// planned FreeBSD framebuffer appliance (STXlib's display and input
// surface), and any later host with one surface. A test host
// (tests/surface_window_manager_tests.cpp) keeps the surface in memory.
//
// Threads: every call is made on the manager's thread (the run's UI
// thread), except that the host's input queue is posted to from any thread.
// The host outlives the run, and its queue outlives every model's wake
// handlers (the manager clears them when a window closes).

#include "../compose/surface_compose.hpp"
#include "../input/surface_input.hpp"
#include "../../../core/host/presentation/presentation_shim.hpp"
#include "../../../core/resources/fonts/bundled_font_set.hpp"
#include "gui_forms/host.hpp"
#include "gui_forms/platform/surface_host.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace gui_forms::host::surface_detail {

// The host's surface: `height` rows of `width` premultiplied BGRA8 pixels,
// `row_bytes` apart, owned by the host. The pixels stay valid, and keep
// what the manager wrote, until the next acquire_surface with another size.
struct SurfaceView final {
    std::uint8_t* pixels{};
    std::size_t row_bytes{};
    std::uint32_t width{};
    std::uint32_t height{};
};

enum class SurfacePresentResult : std::uint8_t {
    // The damaged pixels are on screen (or copied out); the surface may be
    // written again at once.
    presented,
    // The host reads the surface later (a browser presents on its next
    // animation frame): the manager writes no pixel of it until a
    // SurfaceInputKind::presented record arrives.
    pending,
    // Another surface holds the screen (a virtual terminal switch): nothing
    // was shown, and the manager keeps its damage until an activation record
    // composes everything again.
    inactive,
    // The present failed; the damage is kept and tried again.
    failed,
};

// The surface's logical size (the desktop's units) and device scale when
// the run begins.
struct SurfaceHostStart final {
    Size extent{1.0, 1.0};
    double scale{1.0};
    // The primary window has a frame (title bar, window controls, grips)
    // and opens centred at its initial size: for a host that is the whole
    // screen, with no chrome of its own around the surface (a framebuffer).
    // Off, the primary window fills the surface without one, under the
    // chrome of a host that has it (a browser tab).
    bool primary_framed{};
};

class SurfaceHost {
public:
    SurfaceHost() = default;
    SurfaceHost(const SurfaceHost&) = delete;
    SurfaceHost& operator=(const SurfaceHost&) = delete;
    virtual ~SurfaceHost();

    // What the host offers, reported to every window and the windowing.
    [[nodiscard]] virtual HostCapabilities capabilities() const = 0;
    // Whether the host shows a pointer cursor of its own (set_cursor); when
    // it does not, the manager draws one into the surface.
    [[nodiscard]] virtual bool draws_cursor() const noexcept = 0;
    // The monitor's identity in HostMonitor::id.
    [[nodiscard]] virtual std::string_view monitor_id() const noexcept = 0;
    // The interface fonts every raster reads, and the font set's page
    // capability on this platform.
    [[nodiscard]] virtual std::filesystem::path fonts_directory() const = 0;
    [[nodiscard]] virtual gui_forms::detail::SealedPageFunctions sealed_pages() const noexcept = 0;
    // Binds the host's surface and input at the run's start.
    virtual SurfaceHostStart start() = 0;
    // The queue the host posts its input to.
    [[nodiscard]] virtual SurfaceInputQueue& input() noexcept = 0;

    // A surface of `width` by `height` device pixels (both at least 1).
    // Returns null pixels when the host cannot supply it; the manager then
    // composes nothing and tries again on the next turn.
    virtual SurfaceView acquire_surface(std::uint32_t width, std::uint32_t height) = 0;
    // Shows the surface last acquired: first its `moves`, in order (none
    // unless host scroll is on), then the damaged rectangles (at least one
    // rectangle or move, all within it). A move's source and destination
    // are not among the rectangles: a host that cannot move what it shows
    // copies each move's destination as one more rectangle.
    virtual SurfacePresentResult present(std::span<const SurfaceDeviceRect> damage,
                                         std::span<const SurfaceMove> moves) = 0;
    // Presents a window's raster in place of the surface, where the surface
    // would only hold a copy of it: one opaque window covering the whole
    // surface at its origin, nothing drawn over it (no frame, popup, tab,
    // snap preview or drawn cursor). Each move first, then the damaged
    // rectangles, read from `source`, exactly as present reads the surface.
    // Until the present is taken (presented, or the presented record of a
    // pending one) the manager writes none of `source`'s pixels, as for the
    // surface. The host may let its own surface go meanwhile: the manager
    // composes the whole surface again when it next acquires it. Asked only
    // where presents_from_raster() is true; a host that presents from a
    // surface of its own (the framebuffer's shadow pixels, Haiku's BBitmap)
    // keeps presenting that surface.
    [[nodiscard]] virtual bool presents_from_raster() const noexcept;
    virtual SurfacePresentResult present_from(const SurfaceView& source, std::span<const SurfaceDeviceRect> damage,
                                              std::span<const SurfaceMove> moves);
    // Region hosts (a web page whose windows sit in its elements; the
    // static web host): every window is a surface of its own, placed by the
    // host, and the manager composes nothing. Each window presents its own
    // raster (present_window), with no frame, cursor or tab drawn over it;
    // the desk is the host's area (a document), in which bound windows sit
    // where the host says (bind_window) and their popups where the program
    // puts them, and input arrives in its coordinates. Off by default.
    [[nodiscard]] virtual bool presents_windows() const noexcept;
    // Asked once as a window opens, before its first layout: the area the
    // host binds it to (surface logical units), or none, when the window is
    // placed as on any single-surface host. A bound window has no frame;
    // the host reports each new area with a SurfaceInputKind::region record.
    [[nodiscard]] virtual std::optional<Rect> bind_window(std::string_view stable_id, HostWindowId window);
    // Where presents_windows(): shows `damage` (device pixels of the raster,
    // at least one rectangle, all within it) of window `window`'s raster
    // `raster`. `blended` says the raster has transparent pixels (a popup's
    // rounded corners). The manager writes none of the raster's pixels until
    // the call returns; only presented and failed are answered.
    virtual SurfacePresentResult present_window(HostWindowId window, const SurfaceView& raster,
                                                std::span<const SurfaceDeviceRect> damage, bool blended);
    // Where presents_windows(): window `window` is at `area` (surface logical
    // units) and shown or not. Made before its first present, and again
    // whenever either changes; a closed window is placed hidden, once.
    virtual void place_window(HostWindowId window, Rect area, bool shown);
    // Whether the host should post SurfaceInputKind::frame on each display
    // frame (a live surface animates).
    virtual void want_frames(bool wanted) = 0;
    // The manager is the presentation shim's reference
    // (docs/user/presentation.md): the surface is its direct path, every
    // compose acquires and presents it through the shim, and its trace is
    // the reference trace. A host (a test, a probe) may supply a trace it
    // owns, which must outlive the run; the default is none.
    [[nodiscard]] virtual presentation::PresentTrace* presentation_trace() noexcept;
    // What the manager may use beyond composing damage: host scroll moves
    // the surface's pixels for a window's scroll copy, and present carries
    // the moves. The default reads GUI_FORMS_PRESENT; the browser's host,
    // whose page moves what it shows, and a test host turn it on directly.
    [[nodiscard]] virtual presentation::PresentPolicy presentation_policy() const;

    // The primary window's title (a document title, a terminal's name).
    virtual void set_title(std::string_view title) = 0;
    // The host's own cursor; called only when draws_cursor().
    virtual void set_cursor(CursorKind cursor) = 0;
    // Keeps the pointer's events coming while a press lasts outside the
    // surface (a browser's pointer capture); a host without one ignores it.
    virtual void pointer_capture(bool captured) = 0;
    // Writes the host's clipboard; the manager keeps its own copy too.
    virtual void write_clipboard(std::string_view text) = 0;
    // Where text input is composed (surface logical units) and whether a
    // text control has the keyboard there (a browser places its hidden
    // input element, a framebuffer host its candidate window).
    virtual void place_text_input(Rect caret, bool editing) = 0;
    // The primary window's full-screen toggle; a host that is always full
    // screen ignores it.
    virtual void toggle_full_screen() = 0;
    // Starts the host's own dialog for `request` (an open, save or colour
    // chooser), answered later by a SurfaceInputKind::dialog record naming
    // `ticket`. A refusal (unsupported, a failure) is returned at once and
    // no record follows. Message boxes are drawn by the manager and never
    // reach here.
    virtual HostServiceStatus start_dialog(const HostDialogRequest& request, std::uint64_t ticket) = 0;

    // The answer to a close_query record. The default ignores it.
    virtual void close_answered(std::uint64_t query, bool allowed);
    // Opens `url` (HostServices::open_url validated it: http, https or
    // mailto) where `placement` says, returning once the host has it. Only
    // a host that reports HostCapability::open_url is asked; the default
    // refuses as unsupported.
    virtual HostServiceStatus open_url(std::string_view url, HostUrlPlacement placement);
};

// Runs the windows on `host` until the primary window closes, on the
// calling thread: 0 after an ordinary close, 1 when the run failed, 2 when a
// window could not be opened.
std::int32_t run_surface_application(SurfaceHost& host, std::vector<SurfaceApplicationWindow> windows,
                            SurfaceApplicationOptions application);

// The same run in turns a host makes itself, for a host whose only thread
// must return to its caller between events (a page with no worker: the
// static web host). start_surface_application opens the windows and
// returns without waiting; each turn_surface_application handles what has
// arrived, updates and presents, never waits, and returns how long until
// the next turn is owed (zero: at once; none: only when the queue's ready
// hook says). A modal window's or a dialog's nested loop cannot run in
// turns: it fails fast with a diagnostic. end_surface_application closes
// the windows and ends the run. start returns 0, or as
// run_surface_application does (1 failed, 2 a window could not be opened);
// turn returns false once the primary window has closed.
struct SurfaceTurnRun;
std::int32_t start_surface_application(SurfaceHost& host, std::vector<SurfaceApplicationWindow> windows,
                                       SurfaceApplicationOptions application);
[[nodiscard]] bool turn_surface_application(std::optional<std::chrono::milliseconds>& next_turn);
void end_surface_application() noexcept;

// The bytes the running window manager's caches hold, summed over its
// windows (EnginePartTable's RasterCacheStatistics): part rasters, finish
// tiles, and shared bakes with image variants; zeros while no run lasts.
// Read on the run's thread (the web census reads it in the one-thread
// static build).
struct SurfaceCacheBytes final {
    std::size_t part_rasters{};
    std::size_t finish_tiles{};
    std::size_t shared_bakes{};
};
[[nodiscard]] SurfaceCacheBytes surface_cache_bytes() noexcept;

} // namespace gui_forms::host::surface_detail
