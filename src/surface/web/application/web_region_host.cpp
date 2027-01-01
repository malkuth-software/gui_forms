// The static web build's host (web_region_host.hpp): the page's elements as
// the windows' surfaces, the run in turns the page makes.
#include "../../../core/host/windowing/screen_extent.hpp"
#include "../../../host/web/application/web_region_host.hpp"
#include "../../../host/web/application/web_surface_host.hpp"
#include "../../../host/web/fonts/sealed_pages_web.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/platform/web_host.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#define GF_REGION_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define GF_REGION_EXPORT
#endif

namespace gui_forms::host::web_detail {

static_assert(sizeof(void*) == 4U, "the static web host is built for wasm32");

namespace {

// A window identity as the page carries it: a JavaScript number, exact
// below 2^53 (the windowing counts identities up from 1).
double page_number(HostWindowId window) noexcept {
    const double number = static_cast<double>(window.value);
    return number;
}

// The input queue's hook: a record or a wake arrived, so the page makes a
// turn on its next animation frame.
void wake_page() noexcept { gf_region_js_wake(); }

WebRegionHost& region_host() noexcept {
    // Never destroyed (rule 1): the page may call in until it goes away.
    static gui_forms::detail::ProcessStatic<WebRegionHost> host{};
    return host.get();
}

} // namespace

HostCapabilities WebRegionHost::capabilities() const {
    HostCapabilities offered = web_capabilities();
    // A window in an element has no frame to report, no full screen, no
    // drop target of the run's own, and no host dialog (its answer would
    // need a nested loop).
    offered.available = without_capability(offered.available, HostCapability::dialogs);
    offered.available = without_capability(offered.available, HostCapability::typed_drag_destination);
    offered.available = without_capability(offered.available, HostCapability::safe_insets);
    return offered;
}

std::filesystem::path WebRegionHost::fonts_directory() const {
    const std::filesystem::path directory = web_fonts_directory();
    return directory;
}

gui_forms::detail::SealedPageFunctions WebRegionHost::sealed_pages() const noexcept {
    const gui_forms::detail::SealedPageFunctions pages = web_sealed_pages();
    return pages;
}

surface_detail::SurfaceHostStart WebRegionHost::start() {
    double width = 0.0;
    double height = 0.0;
    double ratio = 1.0;
    gf_region_js_start(&width, &height, &ratio);
    // Each window sits in a page element: its raster reserves for the window (screen_extent.hpp).
    gui_forms::detail::note_windows_in_page_elements();
    surface_detail::SurfaceHostStart start{};
    start.extent = Size{std::max(1.0, width), std::max(1.0, height)};
    start.scale = std::isfinite(ratio) && ratio > 0.0 ? ratio : 1.0;
    start.primary_framed = false;
    return start;
}

surface_detail::SurfaceInputQueue& WebRegionHost::input() noexcept { return web_input_queue(); }

surface_detail::SurfaceView WebRegionHost::acquire_surface(std::uint32_t width, std::uint32_t height) {
    static_cast<void>(width);
    static_cast<void>(height);
    return {};
}

surface_detail::SurfacePresentResult WebRegionHost::present(std::span<const surface_detail::SurfaceDeviceRect> damage,
                                                            std::span<const surface_detail::SurfaceMove> moves) {
    static_cast<void>(damage);
    static_cast<void>(moves);
    return surface_detail::SurfacePresentResult::failed;
}

std::optional<Rect> WebRegionHost::bind_window(std::string_view stable_id, HostWindowId window) {
    const std::string name(stable_id);
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    if (gf_region_js_bind(name.c_str(), page_number(window), &x, &y, &width, &height) == 0) {
        return std::nullopt;
    }
    const Rect area{x, y, std::max(1.0, width), std::max(1.0, height)};
    return area;
}

surface_detail::SurfacePresentResult WebRegionHost::present_window(
    HostWindowId window, const surface_detail::SurfaceView& raster,
    std::span<const surface_detail::SurfaceDeviceRect> damage, bool blended) {
    static_assert(sizeof(surface_detail::SurfaceDeviceRect) == 4U * sizeof(std::int32_t),
                  "the page reads a rectangle as four int32 words");
    if (raster.pixels == nullptr || damage.empty()) {
        return surface_detail::SurfacePresentResult::failed;
    }
    const std::uint32_t pixels = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(raster.pixels));
    const int uploaded = gf_region_js_present(
        page_number(window), pixels, static_cast<std::uint32_t>(raster.row_bytes), raster.width, raster.height,
        &damage.front().left, static_cast<std::uint32_t>(damage.size()), blended ? 1 : 0);
    return uploaded != 0 ? surface_detail::SurfacePresentResult::presented
                         : surface_detail::SurfacePresentResult::failed;
}

void WebRegionHost::place_window(HostWindowId window, Rect area, bool shown) {
    gf_region_js_place(page_number(window), area.x, area.y, area.width, area.height, shown ? 1 : 0);
}

void WebRegionHost::want_frames(bool wanted) { gf_region_js_want_frames(wanted ? 1 : 0); }

presentation::PresentPolicy WebRegionHost::presentation_policy() const {
    // Each window's raster holds its scroll copies already; the page shows
    // the damage, so there is nothing for host scroll to move.
    presentation::PresentPolicy policy = SurfaceHost::presentation_policy();
    policy.host_scroll = false;
    return policy;
}

void WebRegionHost::set_title(std::string_view title) { static_cast<void>(title); }

void WebRegionHost::set_cursor(CursorKind cursor) { gf_region_js_set_cursor(static_cast<int>(cursor)); }

void WebRegionHost::pointer_capture(bool captured) { static_cast<void>(captured); }

void WebRegionHost::write_clipboard(std::string_view text) {
    const std::string copied(text);
    gf_region_js_write_clipboard(copied.c_str());
}

void WebRegionHost::place_text_input(Rect caret, bool editing) {
    gf_region_js_place_input(caret.x, caret.y, caret.width, caret.height, editing ? 1 : 0);
}

void WebRegionHost::toggle_full_screen() {}

HostServiceStatus WebRegionHost::open_url(std::string_view url, HostUrlPlacement placement) {
    const std::string address(url);
    const int same_view = placement == HostUrlPlacement::this_view ? 1 : 0;
    if (gf_region_js_open_url(address.c_str(), same_view) == 0) {
        return {HostServiceError::backend_failure};
    }
    return {};
}

HostServiceStatus WebRegionHost::start_dialog(const HostDialogRequest& request, std::uint64_t ticket) {
    static_cast<void>(request);
    static_cast<void>(ticket);
    return {HostServiceError::unsupported};
}

int start_region_application(std::vector<SurfaceApplicationWindow> windows, SurfaceApplicationOptions application) {
    WebRegionHost& host = region_host();
    web_input_queue().set_ready_hook(&wake_page);
    const std::int32_t code =
        surface_detail::start_surface_application(host, std::move(windows), std::move(application));
    if (code == 0) {
        gf_region_js_started();
    }
    return static_cast<int>(code);
}

} // namespace gui_forms::host::web_detail

extern "C" {

// One turn of the run (turn_surface_application), made by the page on its
// animation frame. Returns the milliseconds until the next turn is owed: 0
// for at once (the next frame), -1 when only a record or a wake will make
// one, -2 when the run has ended (the primary window closed; the page makes
// no more).
GF_REGION_EXPORT double gf_region_turn(void) {
    std::optional<std::chrono::milliseconds> next{};
    if (!gui_forms::host::surface_detail::turn_surface_application(next)) {
        return -2.0;
    }
    if (!next.has_value()) {
        return -1.0;
    }
    const double wait = static_cast<double>((*next).count());
    return wait;
}

// A bound window's element moved or changed size: its new box in document
// CSS pixels.
GF_REGION_EXPORT void gf_region_post_area(double window, double x, double y, double width, double height) {
    gui_forms::host::surface_detail::SurfaceInputRecord record;
    record.kind = gui_forms::host::surface_detail::SurfaceInputKind::region;
    double integral = 0.0;
    const bool whole = window >= 1.0 && window < 9007199254740992.0 && std::modf(window, &integral) == 0.0;
    if (!whole) {
        return;
    }
    record.request = static_cast<std::uint64_t>(window);
    record.position = gui_forms::Point{x, y};
    record.extent = gui_forms::Size{std::max(1.0, width), std::max(1.0, height)};
    static_cast<void>(gui_forms::host::web_detail::web_input_queue().post(std::move(record)));
}

} // extern "C"
