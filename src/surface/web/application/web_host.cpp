// The browser host's program half (web_surface_host.hpp): the canvas as the
// window manager's surface, and the public entry points (web_host.hpp).
#include "../../../core/collections/array.hpp"
#include "../../../core/host/windowing/screen_extent.hpp"
#include "gui_forms/detail/environment.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "../../../host/surface/manager/surface_host.hpp"
#include "../../../host/web/application/web_surface_host.hpp"
#include "../../../host/web/application/web_region_host.hpp"
#include "../../../host/web/fonts/sealed_pages_web.hpp"
#include "../../../host/offscreen_font_lookup.hpp"
#include "gui_forms/platform/web_host.hpp"
#include "../../../platform/library_files.hpp"

#if defined(GUI_FORMS_WEB_STATIC)
#include <stxlib/fixed_region.hpp>
#include "../../../core/resources/fonts/bundled_font_set.hpp"
#include "../../../render/skia/raster/skia_raster.hpp"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <emscripten/atomic.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/proxying.h>
#include <emscripten/heap.h>
#include <emscripten/threading.h>
#include <pthread.h>
#include <unistd.h>
#if defined(STXLIB_WEB_OWN_MALLOC)
#include "stxlib/web_memory.hpp"
#else
#include <malloc.h>
#endif

// The linker's end of the static data and the main stack.
extern "C" char __heap_base;
#endif

namespace gui_forms::host::web_detail {

// The browser target is wasm32 (STXlib's web profile; no MEMORY64): the
// present record hands the page the surface's address as a 32-bit word
// (web_present.hpp), and the page reads it from HEAPU32.
static_assert(sizeof(void*) == 4U && sizeof(std::uintptr_t) == 4U, "the web host is built for wasm32");

namespace {

// The present record shared with the page: static storage, so it outlives
// the run and the page may read it until the document goes away.
WebPresentFrame present_record{};

[[maybe_unused]] WebPresentVariant record_variant() noexcept {
    const WebPresentVariant variant = static_cast<WebPresentVariant>(present_record.variant.load());
    return variant;
}

[[maybe_unused]] bool presenter_variant(WebPresentVariant variant) noexcept {
    const bool presenter = variant == WebPresentVariant::presenter ||
                           variant == WebPresentVariant::presenter_page_paced || variant == WebPresentVariant::bitmap;
    return presenter;
}

#if defined(__EMSCRIPTEN__) && !defined(GUI_FORMS_WEB_STATIC)
// On the presenter's thread: a ring delivered as a proxied call.
void presenter_doorbell(void* unused) {
    static_cast<void>(unused);
    gf_web_js_presenter_doorbell();
}

// The presenter's start routine. Everything it does after this is a
// callback in its worker's event loop: it returns with the runtime kept
// alive, so the worker never blocks and goes back to the browser.
void* presenter_main(void* unused) {
    static_cast<void>(unused);
    gf_web_js_presenter_start(&present_record);
    // The page hands this thread its canvas once its listener is installed.
    const std::uint32_t self = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pthread_self()));
    gf_web_js_presenter_ready(&present_record, self);
    emscripten_runtime_keepalive_push();
    return nullptr;
}

// Starts the presenter; false when no thread could be made.
bool start_presenter() {
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0) {
        return false;
    }
    static_cast<void>(pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED));
    pthread_t thread{};
    const int created = pthread_create(&thread, &attributes, &presenter_main, nullptr);
    static_cast<void>(pthread_attr_destroy(&attributes));
    if (created != 0) {
        return false;
    }
    present_record.presenter.store(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(thread)));
    return true;
}
#endif

} // namespace

void ring_presenter() noexcept {
#if defined(__EMSCRIPTEN__) && !defined(GUI_FORMS_WEB_STATIC)
    present_record.doorbell.fetch_add(1U);
    // Read after the ring: a presenter that sets its wake mode later reads
    // the record when it starts, so it sees this ring as well.
    const WebPresenterWake wake = static_cast<WebPresenterWake>(present_record.wake_mode.load());
    if (wake == WebPresenterWake::notify) {
        static_cast<void>(emscripten_atomic_notify(&present_record.doorbell, UINT32_MAX));
        return;
    }
    const std::uint32_t thread = present_record.presenter.load();
    if (wake == WebPresenterWake::proxied && thread != 0U) {
        const pthread_t target = reinterpret_cast<pthread_t>(static_cast<std::uintptr_t>(thread));
        static_cast<void>(
            emscripten_proxy_async(emscripten_proxy_get_system_queue(), target, &presenter_doorbell, nullptr));
    }
#endif
}

void web_memory_census(double* out) noexcept {
#if defined(__EMSCRIPTEN__)
    // Linear memory and its break; the heap's figures; the surface; the
    // stack a thread gets by default; which heap the figures are; and the
    // fixed region's figures, or zeros where there is none.
    // Where malloc is STXlib's (STXLIB_WEB_OWN_MALLOC: every allocation,
    // C code and Emscripten's runtime included, is its allocator's, and
    // only it moves the break) they are its census (stxlib/web_memory.hpp):
    // held, its free list's bytes, what it has reserved in all, and the
    // free list's ranges. Otherwise dlmalloc's (mallinfo): arena, mapped,
    // in use and free.
    std::fill_n(out, web_memory_census_doubles, 0.0);
    pthread_attr_t attributes;
    std::size_t stack = 0U;
    if (pthread_attr_init(&attributes) == 0) {
        static_cast<void>(pthread_attr_getstacksize(&attributes, &stack));
        static_cast<void>(pthread_attr_destroy(&attributes));
    }
    out[0] = static_cast<double>(emscripten_get_heap_size());
    out[1] = static_cast<double>(reinterpret_cast<std::uintptr_t>(sbrk(0)));
    out[2] = static_cast<double>(reinterpret_cast<std::uintptr_t>(&__heap_base));
#if defined(STXLIB_WEB_OWN_MALLOC)
    const stxlib::WebMemoryUsage usage = stxlib::web_memory_usage();
    out[3] = static_cast<double>(usage.held_bytes);
    out[4] = static_cast<double>(usage.listed_bytes);
    out[5] = static_cast<double>(usage.reserved_bytes);
    out[6] = static_cast<double>(usage.listed_ranges);
    out[9] = 1.0;
#else
    const struct mallinfo info = mallinfo();
    out[3] = static_cast<double>(static_cast<unsigned int>(info.arena));
    out[4] = static_cast<double>(static_cast<unsigned int>(info.hblkhd));
    out[5] = static_cast<double>(static_cast<unsigned int>(info.uordblks));
    out[6] = static_cast<double>(static_cast<unsigned int>(info.fordblks));
    out[9] = 0.0;
#endif
    out[7] = static_cast<double>(present_record.width) * static_cast<double>(present_record.height) * 4.0;
    out[8] = static_cast<double>(stack);
#if defined(GUI_FORMS_WEB_STATIC) && defined(STXLIB_MINMALLOCPP_FIXED_REGION)
    // out[10..15]: STXlib's fixed block, its span, what is committed now
    // and the most ever committed, and what is in use now and at most
    // (committed less the allocator's idle units, fixed_region.hpp).
    const stxlib::FixedRegionUsage region = stxlib::fixed_region_usage();
    out[10] = static_cast<double>(region.budget);
    out[11] = static_cast<double>(region.span);
    out[12] = static_cast<double>(region.committed);
    out[13] = static_cast<double>(region.committed_peak);
    out[14] = static_cast<double>(region.in_use);
    out[15] = static_cast<double>(region.in_use_peak);
    out[19] = static_cast<double>(region.refused_last);
#endif
#if defined(GUI_FORMS_WEB_STATIC)
    // out[16..18]: what the window manager's caches hold, read on the one
    // thread the static build has.
    const surface_detail::SurfaceCacheBytes caches = surface_detail::surface_cache_bytes();
    out[16] = static_cast<double>(caches.part_rasters);
    out[17] = static_cast<double>(caches.finish_tiles);
    out[18] = static_cast<double>(caches.shared_bakes);
#endif
#else
    static_cast<void>(out);
#endif
}

namespace {

#if defined(GUI_FORMS_WEB_STATIC) && defined(STXLIB_MINMALLOCPP_FIXED_REGION)
// A byte count in KiB, rounded down, for the dump.
void add_kib(std::string& text, const std::size_t bytes) {
    text += std::to_string(bytes / 1024U);
    text += " KiB";
}

void add_line(std::string& text, const std::string_view name, const std::size_t bytes) {
    text += name;
    text += ' ';
    add_kib(text, bytes);
    text += '\n';
}

// web_memory_dump's text.
[[nodiscard]] std::string memory_dump_text() {
    stxlib::FixedRegionCensus census{};
    stxlib::fixed_region_census(census);
    const stxlib::FixedRegionUsage usage = stxlib::fixed_region_usage();
    std::string text;
    add_line(text, "fixed region: budget", usage.budget);
    add_line(text, "  committed", usage.committed);
    add_line(text, "  in use", usage.in_use);
    add_line(text, "  in use at most", usage.in_use_peak);
    add_line(text, "  latest refused request", usage.refused_last);
    text += "stxlib: " + std::to_string(static_cast<std::uint64_t>(census.regions)) + " regions\n";
    add_line(text, "  region tables", census.region_table_bytes);
    add_line(text, "  idle units", census.idle_bytes);
    add_line(text, "  free runs", census.free_run_bytes);
    add_line(text, "  longest free run", census.longest_free_run);
    text += "  class block pages page-bytes live-bytes\n";
    std::size_t page_total = 0U;
    for (std::size_t row = 0U; row < stxlib::FixedRegionCensus::classes; ++row) {
        if (census.class_pages[row] == 0U) continue;
        page_total += census.class_page_bytes[row];
        const bool singletons = row + 1U == stxlib::FixedRegionCensus::classes;
        text += singletons ? std::string("  one-block") : "  " + std::to_string(row);
        text += ' ';
        text += singletons ? std::string("-") : std::to_string(static_cast<std::uint64_t>(census.class_block_bytes[row]));
        text += ' ';
        text += std::to_string(static_cast<std::uint64_t>(census.class_pages[row]));
        text += ' ';
        add_kib(text, census.class_page_bytes[row]);
        text += ' ';
        add_kib(text, census.class_live_bytes[row]);
        text += '\n';
    }
    add_line(text, "  pages in all", page_total);
    text += "  mappings: " + std::to_string(census.mappings) + ", ";
    add_kib(text, census.mapping_total);
    for (std::size_t index = 0U; index < census.mappings && index < stxlib::FixedRegionCensus::mappings_listed;
         ++index) {
        text += index == 0U ? ": " : ", ";
        add_kib(text, census.mapping_bytes[index]);
    }
    text += '\n';
    const surface_detail::SurfaceCacheBytes caches = surface_detail::surface_cache_bytes();
    const render::SkiaCacheBytes skia = render::skia_cache_bytes();
    text += "gui_forms:\n";
    add_line(text, "  part rasters", caches.part_rasters);
    add_line(text, "  finish tiles", caches.finish_tiles);
    add_line(text, "  shared bakes", caches.shared_bakes);
    add_line(text, "  skia resource cache", skia.used);
    add_line(text, "  skia resource cache limit", skia.limit);
    add_line(text, "  sealed font faces", gui_forms::detail::SealedFontFace::held_bytes());
    add_line(text, "  surface",
             static_cast<std::size_t>(present_record.width) * static_cast<std::size_t>(present_record.height) * 4U);
    return text;
}
#endif

} // namespace

std::size_t web_memory_dump(char* const out, const std::size_t capacity) noexcept {
    if (out == nullptr || capacity == 0U) return 0U;
    std::size_t length = 0U;
#if defined(GUI_FORMS_WEB_STATIC) && defined(STXLIB_MINMALLOCPP_FIXED_REGION)
    try {
        const std::string text = memory_dump_text();
        length = std::min(text.size(), capacity - 1U);
        std::copy_n(text.data(), length, out);
    } catch (...) {
        // Refused memory itself: an empty dump.
        length = 0U;
    }
#endif
    out[length] = '\0';
    return length;
}

void note_web_input() noexcept {
#if defined(__EMSCRIPTEN__)
    double none = 0.0;
    static_cast<void>(present_record.input_at.compare_exchange_strong(none, emscripten_get_now()));
#endif
}

namespace {

// The program's slots in the record's stats (web_host.js names them).
enum class ProgramStat : std::size_t {
    damage_pixels = 20U,
    moved_pixels = 21U,
    scrolls_refused = 22U,
    scroll_refused_pixels = 23U,
    unused = 24U,
    turn_ms = 25U,
    scrolls = 26U,
    presents = 27U,
};

void add_stat(ProgramStat slot, double value) noexcept {
    present_record.stats[static_cast<std::size_t>(slot)] += value;
}

void set_frame(std::size_t entry, WebFrameField field, double value) noexcept {
    present_record.frames[entry][static_cast<std::size_t>(field)] = value;
}

} // namespace

surface_detail::SurfaceInputQueue& web_input_queue() noexcept {
    // Never destroyed (rule 1: process termination releases none of our state).
    static gui_forms::detail::ProcessStatic<surface_detail::SurfaceInputQueue> queue{};
    return queue.get();
}

std::filesystem::path web_fonts_directory() {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // A high-integrity build reads no environment variable (cmake/HighIntegrity.cmake).
    std::filesystem::path directory("/gui_forms/fonts");
#else
    const std::string_view override_path =
        gui_forms::detail::start_value(gui_forms::detail::StartVariable::font_directory);
    std::filesystem::path directory =
        !override_path.empty() ? std::filesystem::path(std::string(override_path))
                               : std::filesystem::path("/gui_forms/fonts");
#endif
    if (!platform::names_directory(directory)) {
        directory.clear();
    }
    return directory;
}

#if !defined(GUI_FORMS_WEB_STATIC)
// The threaded page's host. The static build's is WebRegionHost
// (web_region_host.cpp).
HostCapabilities WebSurfaceHost::capabilities() const {
    const HostCapabilities offered = web_capabilities();
    return offered;
}

std::filesystem::path WebSurfaceHost::fonts_directory() const {
    const std::filesystem::path directory = web_fonts_directory();
    return directory;
}

gui_forms::detail::SealedPageFunctions WebSurfaceHost::sealed_pages() const noexcept {
    const gui_forms::detail::SealedPageFunctions pages = web_sealed_pages();
    return pages;
}

surface_detail::SurfaceHostStart WebSurfaceHost::start() {
    double width = 0.0;
    double height = 0.0;
    double ratio = 1.0;
    gf_web_js_attach(&present_record, &width, &height, &ratio);
    // Each window sits in a page element: its raster reserves for the window (screen_extent.hpp).
    gui_forms::detail::note_windows_in_page_elements();
    // The page chose who presents by its features (web_host.js,
    // pageVariant). A presenter that cannot be made leaves the page's main
    // thread presenting, as where there is no OffscreenCanvas.
    if (presenter_variant(record_variant())) {
        bool started = false;
#if defined(__EMSCRIPTEN__)
        started = start_presenter();
#endif
        if (!started) {
            present_record.variant.store(static_cast<std::uint32_t>(WebPresentVariant::legacy));
            gf_web_js_present_on_page();
        }
    }
    surface_detail::SurfaceHostStart start{};
    start.extent = Size{std::max(1.0, width), std::max(1.0, height)};
    start.scale = std::isfinite(ratio) && ratio > 0.0 ? ratio : 1.0;
    return start;
}

surface_detail::SurfaceView WebSurfaceHost::acquire_surface(std::uint32_t width, std::uint32_t height) {
    surface_detail::SurfaceView view{};
    if (width == 0U || height == 0U || width > 32768U || height > 32768U) {
        return view;
    }
    // The page reads the old buffer until it has presented; the manager
    // acquires only after that.
    if (present_record.pending.load(std::memory_order_acquire) != 0U) {
        return view;
    }
    // Counted in 64 bits: 32768 x 32768 x 4 is 4 GiB, past a 32-bit size_t.
    const std::uint64_t wanted = static_cast<std::uint64_t>(width) * height * 4U;
    if (wanted > static_cast<std::uint64_t>(SIZE_MAX)) {
        return view;
    }
    const std::size_t bytes = static_cast<std::size_t>(wanted);
    // Kept across presents: a compose writes only its rectangles, and the
    // page uploads only those, so clearing the whole buffer each frame (12
    // MB at 1024x768 and a scale of 2) bought nothing. A new size starts
    // clear.
    if (surface_.size() != bytes) {
        surface_.assign(bytes, 0U);
    }
    width_ = width;
    height_ = height;
#if defined(__EMSCRIPTEN__)
    acquired_at_ = emscripten_get_now();
#endif
    view.pixels = surface_.data();
    view.row_bytes = static_cast<std::size_t>(width) * 4U;
    view.width = width;
    view.height = height;
    return view;
}

surface_detail::SurfacePresentResult WebSurfaceHost::present(std::span<const surface_detail::SurfaceDeviceRect> damage,
                                                             std::span<const surface_detail::SurfaceMove> moves) {
    if (surface_.empty() || present_record.pending.load(std::memory_order_acquire) != 0U) {
        return surface_detail::SurfacePresentResult::failed;
    }
    surface_detail::SurfaceView view{};
    view.pixels = surface_.data();
    view.row_bytes = static_cast<std::size_t>(width_) * 4U;
    view.width = width_;
    view.height = height_;
    const surface_detail::SurfacePresentResult result = publish(view, damage, moves);
    return result;
}

surface_detail::SurfacePresentResult WebSurfaceHost::present_from(
    const surface_detail::SurfaceView& source, std::span<const surface_detail::SurfaceDeviceRect> damage,
    std::span<const surface_detail::SurfaceMove> moves) {
    if (source.pixels == nullptr || present_record.pending.load(std::memory_order_acquire) != 0U) {
        return surface_detail::SurfacePresentResult::failed;
    }
    // The page reads the window's raster, so the surface, which would hold
    // a copy of it, goes: a window's worth of memory (6 MB at 1024 by 768
    // and a scale of 2). The manager acquires it anew, and composes it
    // whole, when something is drawn over the window again.
    if (!surface_.empty()) {
        std::vector<std::uint8_t>().swap(surface_);
    }
    const surface_detail::SurfacePresentResult result = publish(source, damage, moves);
    return result;
}

surface_detail::SurfacePresentResult WebSurfaceHost::publish(const surface_detail::SurfaceView& view,
                                                             std::span<const surface_detail::SurfaceDeviceRect> damage,
                                                             std::span<const surface_detail::SurfaceMove> moves) {
    present_record.width = view.width;
    present_record.height = view.height;
    present_record.pixels = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(view.pixels));
    present_record.row_bytes = static_cast<std::uint32_t>(view.row_bytes);
    static_cast<void>(fill_web_present(present_record, damage, moves, joined_));
#if defined(__EMSCRIPTEN__)
    present_record.published_at = emscripten_get_now();
#endif
    record_frame(damage, moves);
    present_record.published.fetch_add(1U);
    present_record.pending.store(1U, std::memory_order_release);
    if (presenter_variant(record_variant())) {
        // The presenter uploads on the ring and releases the pixels with
        // the presented record: the wait is one upload, not a display frame.
        ring_presenter();
    } else {
        gf_web_js_request_present();
    }
    return surface_detail::SurfacePresentResult::pending;
}

void WebSurfaceHost::record_frame(std::span<const surface_detail::SurfaceDeviceRect> damage,
                                  std::span<const surface_detail::SurfaceMove> moves) noexcept {
    const std::uint32_t seq = present_record.published.load() + 1U;
    const std::size_t entry = (seq - 1U) % WebPresentFrame::frame_entries;
    present_record.frames[entry].fill(0.0);
    const double presented_at = present_record.published_at;
    const double input_at = present_record.input_at.exchange(0.0);
    set_frame(entry, WebFrameField::seq, static_cast<double>(seq));
    set_frame(entry, WebFrameField::acquired_at, acquired_at_);
    set_frame(entry, WebFrameField::presented_at, presented_at);
    set_frame(entry, WebFrameField::previous_release_at, present_record.released_at);
    set_frame(entry, WebFrameField::input_at, input_at);
    double area = 0.0;
    std::int32_t left = INT32_MAX;
    std::int32_t top = INT32_MAX;
    std::int32_t right = INT32_MIN;
    std::int32_t bottom = INT32_MIN;
    for (const surface_detail::SurfaceDeviceRect& rect : damage) {
        area += static_cast<double>(rect.right - rect.left) * static_cast<double>(rect.bottom - rect.top);
        left = std::min(left, rect.left);
        top = std::min(top, rect.top);
        right = std::max(right, rect.right);
        bottom = std::max(bottom, rect.bottom);
    }
    set_frame(entry, WebFrameField::rect_count, static_cast<double>(damage.size()));
    set_frame(entry, WebFrameField::damage_pixels, area);
    if (!damage.empty()) {
        set_frame(entry, WebFrameField::damage_left, left);
        set_frame(entry, WebFrameField::damage_top, top);
        set_frame(entry, WebFrameField::damage_right, right);
        set_frame(entry, WebFrameField::damage_bottom, bottom);
    }
    double moved = 0.0;
    for (const surface_detail::SurfaceMove& move : moves) {
        moved += static_cast<double>(move.source.right - move.source.left) *
                 static_cast<double>(move.source.bottom - move.source.top);
    }
    // The first three rectangles, four fields each from first_rects, written
    // in order through the entry's own cursor.
    constexpr std::size_t recorded_rects = 3U;
    const std::span<double> rect_fields = std::span<double>(present_record.frames[entry])
                                              .subspan(static_cast<std::size_t>(WebFrameField::first_rects),
                                                       recorded_rects * 4U);
    std::span<double>::iterator field = rect_fields.begin();
    for (const surface_detail::SurfaceDeviceRect& rect :
         damage.first(std::min<std::size_t>(damage.size(), recorded_rects))) {
        *field++ = static_cast<double>(rect.left);
        *field++ = static_cast<double>(rect.top);
        *field++ = static_cast<double>(rect.right);
        *field++ = static_cast<double>(rect.bottom);
    }
    if (!moves.empty()) {
        set_frame(entry, WebFrameField::move_left, moves[0].source.left);
        set_frame(entry, WebFrameField::move_top, moves[0].source.top);
        set_frame(entry, WebFrameField::move_right, moves[0].source.right);
        set_frame(entry, WebFrameField::move_bottom, moves[0].source.bottom);
        set_frame(entry, WebFrameField::move_dx, moves[0].dx);
        set_frame(entry, WebFrameField::move_dy, moves[0].dy);
    }
    set_frame(entry, WebFrameField::move_count, static_cast<double>(moves.size()));
    set_frame(entry, WebFrameField::moved_pixels, moved);
    // The trace's records of this compose: those after the last present read.
    const std::size_t kept = trace_.fill(trace_records_);
    const std::uint64_t total = trace_.total();
    const std::uint64_t fresh = std::min<std::uint64_t>(total - trace_read_, kept);
    trace_read_ = total;
    double scrolls = 0.0;
    double scroll_pixels = 0.0;
    double refused = 0.0;
    double refused_pixels = 0.0;
    for (std::size_t index = kept - static_cast<std::size_t>(fresh); index < kept; ++index) {
        const presentation::PresentTraceRecord& record = trace_records_[index];
        if (record.event == presentation::PresentTraceEvent::scroll) {
            scrolls += 1.0;
            scroll_pixels += static_cast<double>(record.pixel_count);
        } else if (record.event == presentation::PresentTraceEvent::scroll_refused) {
            refused += 1.0;
            refused_pixels += static_cast<double>(record.pixel_count);
        }
    }
    set_frame(entry, WebFrameField::scrolls, scrolls);
    set_frame(entry, WebFrameField::scroll_pixels, scroll_pixels);
    set_frame(entry, WebFrameField::scrolls_refused, refused);
    set_frame(entry, WebFrameField::scroll_refused_pixels, refused_pixels);
    set_frame(entry, WebFrameField::surface_pixels,
              static_cast<double>(present_record.width) * static_cast<double>(present_record.height));
    add_stat(ProgramStat::presents, 1.0);
    add_stat(ProgramStat::damage_pixels, area);
    add_stat(ProgramStat::moved_pixels, moved);
    add_stat(ProgramStat::scrolls, scrolls);
    add_stat(ProgramStat::scrolls_refused, refused);
    add_stat(ProgramStat::scroll_refused_pixels, refused_pixels);
    // From the later of the last release and the first input since: the
    // records handled, the windows' paint and the compose.
    add_stat(ProgramStat::turn_ms, presented_at - std::max(present_record.released_at, input_at));
}

presentation::PresentTrace* WebSurfaceHost::presentation_trace() noexcept {
    trace_.set_enabled(true);
    return &trace_;
}

void WebSurfaceHost::want_frames(bool wanted) {
    present_record.frames_wanted.store(wanted ? 1U : 0U);
    // The pacing thread posts the frame records: the presenter reads the
    // word on the ring (and tells the page where the page paces), or the
    // page's main thread hears it here.
    if (presenter_variant(record_variant())) {
        ring_presenter();
        return;
    }
    gf_web_js_want_frames(wanted ? 1 : 0);
}

presentation::PresentPolicy WebSurfaceHost::presentation_policy() const {
    // The page applies a present's moves on its texture and uploads only
    // the exposed bands and the damage, so a scroll copy saves both the
    // window's paint and the upload. GUI_FORMS_PRESENT adds nothing here.
    presentation::PresentPolicy policy = SurfaceHost::presentation_policy();
    policy.host_scroll = true;
    return policy;
}

void WebSurfaceHost::set_title(std::string_view title) {
    const std::string text(title);
    gf_web_js_set_title(text.c_str());
}

void WebSurfaceHost::set_cursor(CursorKind cursor) { gf_web_js_set_cursor(static_cast<int>(cursor), 0); }

void WebSurfaceHost::pointer_capture(bool captured) { gf_web_js_pointer_capture(captured ? 1 : 0); }

void WebSurfaceHost::write_clipboard(std::string_view text) {
    const std::string copied(text);
    gf_web_js_write_clipboard(copied.c_str());
}

void WebSurfaceHost::place_text_input(Rect caret, bool editing) {
    gf_web_js_place_input(caret.x, caret.y, caret.width, caret.height, editing ? 1 : 0);
}

void WebSurfaceHost::toggle_full_screen() { gf_web_js_full_screen(); }

HostServiceStatus WebSurfaceHost::open_url(std::string_view url, HostUrlPlacement placement) {
    const std::string address(url);
    const int same_view = placement == HostUrlPlacement::this_view ? 1 : 0;
    if (gf_web_js_open_url(address.c_str(), same_view) == 0) {
        const HostServiceStatus refused{HostServiceError::backend_failure};
        return refused;
    }
    return {};
}

HostServiceStatus WebSurfaceHost::start_dialog(const HostDialogRequest& request, std::uint64_t ticket) {
    // The page carries the ticket as a JavaScript number, exact below 2^53.
    constexpr std::uint64_t largest_exact_ticket = std::uint64_t{1} << 53U;
    if (ticket > largest_exact_ticket) {
        return {HostServiceError::backend_failure};
    }
    const double number = static_cast<double>(ticket);
    if (const HostOpenFileDialogRequest* open = std::get_if<HostOpenFileDialogRequest>(&request.payload)) {
        const std::string accept = web_accept_list((*open).filters);
        gf_web_js_open_files(number, accept.c_str(), (*open).allow_multiple ? 1 : 0);
        return {};
    }
    if (const HostSaveFileDialogRequest* save = std::get_if<HostSaveFileDialogRequest>(&request.payload)) {
        const std::string name = web_save_name(*save);
        const std::filesystem::path directory = std::filesystem::path("/web/save") / std::to_string(ticket);
        if (!platform::create_directories(directory)) {
            return {HostServiceError::backend_failure};
        }
        const std::string path = (directory / name).string();
        const std::string accept = web_accept_list((*save).filters);
        gf_web_js_save_file(number, path.c_str(), name.c_str(), accept.c_str());
        return {};
    }
    if (const HostColorDialogRequest* color = std::get_if<HostColorDialogRequest>(&request.payload)) {
        // The browser's colour input has no alpha.
        const unsigned int rgb = static_cast<unsigned int>((*color).initial_rgba >> 8U);
        gf_web_js_choose_color(number, rgb);
        return {};
    }
    return {HostServiceError::unsupported};
}
#endif

} // namespace gui_forms::host::web_detail

namespace gui_forms::host {

// OffscreenRaster::create's lookup, and bundled_face_bytes' (offscreen_font_lookup.hpp): the
// windows' own source, found as the run finds it (surface_manager.cpp): the page's font
// directory where a development build honours it, else the embedded pack.
gui_forms::detail::BundledFontLocation offscreen_bundled_font_location() {
    std::array<gui_forms::detail::BundledFontCandidate, 1> candidates{};
    candidates[0].source = gui_forms::BundledFontSource::environment;
    candidates[0].directory = web_detail::web_fonts_directory();
    const gui_forms::detail::BundledFontLocation location = gui_forms::detail::locate_bundled_fonts(candidates);
    return location;
}

namespace {

#if defined(__EMSCRIPTEN__)
// The lines of the page's locale answer (gf_web_js_locale), split at '\n'.
std::vector<std::string> answer_lines(std::string_view answer) {
    std::vector<std::string> lines;
    std::size_t start = 0U;
    while (start <= answer.size()) {
        const std::size_t end = std::min(answer.find('\n', start), answer.size());
        lines.emplace_back(answer.substr(start, end - start));
        if (end == answer.size()) {
            break;
        }
        start = end + 1U;
    }
    return lines;
}

// The comma-separated languages of the answer's first line.
std::vector<std::string> answer_languages(std::string_view line) {
    std::vector<std::string> languages;
    std::size_t start = 0U;
    while (start < line.size()) {
        const std::size_t end = std::min(line.find(',', start), line.size());
        if (end > start) {
            languages.emplace_back(line.substr(start, end - start));
        }
        start = end + 1U;
    }
    return languages;
}

#endif

// The browser's locale (navigator.languages and Intl): the languages, the
// number separators, the region and the first day of the week. The browser
// gives no date and time patterns or names a page can read whole, so those
// keep the portable default. Empty when the page answers nothing or the
// record is not valid_host_locale.
std::optional<HostLocale> read_web_locale() {
#if defined(__EMSCRIPTEN__)
    stx::Array<char, 4096> buffer{};
    const int written = gf_web_js_locale(buffer.data(), static_cast<int>(buffer.size()));
    if (written <= 0 || static_cast<std::size_t>(written) >= buffer.size()) {
        return std::nullopt;
    }
    const std::vector<std::string> lines =
        answer_lines(std::string_view(buffer.data(), static_cast<std::size_t>(written)));
    if (lines.empty()) {
        return std::nullopt;
    }
    HostLocale record = portable_host_locale();
    const std::vector<std::string> languages = answer_languages(lines[0]);
    if (languages.empty()) {
        return std::nullopt;
    }
    record.name = languages[0];
    if (lines.size() > 2U && !lines[1].empty() && lines[1] != lines[2]) {
        record.decimal_separator = lines[1];
        record.group_separator = lines[2];
    }
    if (lines.size() > 3U) {
        record.region = language_tag_region("und-" + lines[3]);
    }
    if (lines.size() > 4U && lines[4].size() == 1U && lines[4][0] >= '1' && lines[4][0] <= '7') {
        // Intl counts Monday as 1 and Sunday as 7; HostWeekday counts Sunday as 0.
        record.first_day_of_week = static_cast<HostWeekday>((lines[4][0] - '0') % 7);
    }
    set_host_languages(record, languages);
    if (!valid_host_locale(record)) {
        return std::nullopt;
    }
    return record;
#else
    return std::nullopt;
#endif
}

} // namespace

// What a page offers, and what it does not: no accessibility publication
// yet, no frame capture, no sound cues, no clipboard images, no tray, no
// window backdrops beyond the layer's alpha, and no window state reports.
// The key map is the PC convention's in every browser (an open decision for
// Apple keyboards, which a page cannot tell apart reliably).
HostCapabilities web_capabilities() {
    HostCapabilities capabilities{HostCapabilities::current_protocol_version, "web-emscripten",
            HostCapability::lifecycle | HostCapability::scale_notifications | HostCapability::monitor_geometry |
                HostCapability::occlusion | HostCapability::scheduled_wake | HostCapability::pointer_input |
                HostCapability::keyboard_input | HostCapability::text_composition |
                HostCapability::pointer_capture | HostCapability::cursor | HostCapability::clipboard |
                HostCapability::dialogs | HostCapability::typed_drag_destination |
                HostCapability::runtime_windows | HostCapability::window_frames |
                HostCapability::screen_pointer | HostCapability::window_at_point |
                HostCapability::window_ordering | HostCapability::transparent_windows |
                HostCapability::compositor_notifications | HostCapability::transient_surfaces |
                // The canvas outside the browser's visual viewport (stage VA).
                HostCapability::safe_insets |
                // Addresses open in this tab or a new one (open_url).
                HostCapability::open_url,
            pc_key_map()};
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
    capabilities.available = without_capability(capabilities.available,
                                                high_integrity_compiled_out_capabilities);
#else
    // locale: the browser's languages and number conventions
    // (read_web_locale); a high-integrity build reads none of the user's
    // settings.
    const std::optional<HostLocale> locale = read_web_locale();
    if (locale.has_value()) {
        capabilities.locale = *locale;
        capabilities.available = capabilities.available | HostCapability::locale;
    }
#endif
    return capabilities;
}

int run_web_application(std::vector<WebApplicationWindow> windows, WebApplicationOptions application) {
#if defined(GUI_FORMS_WEB_STATIC)
    // The static build has one thread, the page's: the run is started here
    // and made in turns the page schedules (web_region_host.cpp), and this
    // returns once its windows are open.
    const int code = web_detail::start_region_application(std::move(windows), std::move(application));
    return code;
#else
#if defined(__EMSCRIPTEN__)
    if (emscripten_is_main_browser_thread()) {
        return 3;
    }
#endif
    web_detail::WebSurfaceHost host;
    const int code = surface_detail::run_surface_application(host, std::move(windows), std::move(application));
    return code;
#endif
}

int run_web(std::unique_ptr<Window> window, WebHostOptions options) {
    std::vector<WebApplicationWindow> windows;
    WebApplicationWindow entry;
    entry.stable_id = "main";
    entry.model = std::move(window);
    entry.options = std::move(options);
    windows.push_back(std::move(entry));
    const int code = run_web_application(std::move(windows));
    return code;
}

} // namespace gui_forms::host
