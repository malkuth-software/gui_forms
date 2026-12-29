// The page's entry points (web_host.js calls them on the browser's main
// thread): each turns one DOM event into the window manager's record
// (surface_input.hpp) and posts it to the web host's input queue
// (web_input_queue). Strings are UTF-8 in the module's memory, read before
// the call returns; the page frees them afterwards.
//
// A record the queue refuses (it is full) is dropped and counted; nothing
// here blocks beyond the queue's short lock.
#include "../../../host/web/application/web_surface_host.hpp"
#include "../../../host/web/input/web_input_rules.hpp"
#include "../../../core/resources/page_files/content_arrival.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#define GF_WEB_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define GF_WEB_EXPORT
#endif

namespace {

using gui_forms::host::surface_detail::SurfaceInputKind;
using gui_forms::host::surface_detail::SurfaceInputRecord;
using gui_forms::host::surface_detail::SurfacePointerAction;

std::string text_of(const char* text) {
    std::string copied = text == nullptr ? std::string{} : std::string(text);
    return copied;
}

// Appends each non-empty line of `joined` to `lines`.
void split_lines(const char* joined, std::vector<std::string>& lines) {
    const std::string text = text_of(joined);
    std::size_t start = 0U;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) {
            end = text.size();
        }
        if (end > start) {
            lines.push_back(text.substr(start, end - start));
        }
        start = end + 1U;
    }
}

void post(SurfaceInputRecord record) {
    if (record.kind == SurfaceInputKind::pointer || record.kind == SurfaceInputKind::wheel ||
        record.kind == SurfaceInputKind::key || record.kind == SurfaceInputKind::text) {
        gui_forms::host::web_detail::note_web_input();
    }
    static_cast<void>(gui_forms::host::web_detail::web_input_queue().post(std::move(record)));
}

// A page file arrived (page_files.cpp, on the page's main thread): the
// window manager announces it on its own thread, as for a font group.
void post_arrived_content() noexcept {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::fonts;
    record.text = "page file";
    post(std::move(record));
}

bool install_arrival_wake() noexcept {
    gui_forms::detail::set_content_arrival_wake(&post_arrived_content);
    return true;
}

// Installed when the page half is linked, before main.
[[maybe_unused]] const bool arrival_wake_installed = install_arrival_wake();

} // namespace

extern "C" {

// A pointer event: action as web_pointer_action numbers it, x and y CSS
// pixels of the canvas, button the DOM button, modifiers a bit set, time
// the event's timestamp in milliseconds.
GF_WEB_EXPORT void gf_web_post_pointer(int action, double x, double y, int button, int pointer,
                                       unsigned int modifiers, double time) {
    static_cast<void>(pointer);
    const std::optional<SurfacePointerAction> known = gui_forms::host::web_detail::web_pointer_action(action);
    if (!known.has_value()) {
        return;
    }
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::pointer;
    record.action = *known;
    record.position = gui_forms::Point{x, y};
    record.button = gui_forms::host::web_detail::web_pointer_button(button);
    record.modifiers = gui_forms::host::web_detail::web_modifiers(modifiers);
    record.time = time;
    post(std::move(record));
}

// A wheel event: mode is the DOM deltaMode.
GF_WEB_EXPORT void gf_web_post_wheel(double x, double y, double delta_x, double delta_y, int mode,
                                     unsigned int modifiers) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::wheel;
    record.position = gui_forms::Point{x, y};
    record.wheel_delta = gui_forms::host::web_detail::web_wheel_delta(delta_x, delta_y);
    record.wheel_unit = gui_forms::host::web_detail::web_wheel_unit(mode);
    record.modifiers = gui_forms::host::web_detail::web_modifiers(modifiers);
    post(std::move(record));
}

// A key: code is KeyboardEvent.code.
GF_WEB_EXPORT void gf_web_post_key(int down, int repeat, const char* code, unsigned int modifiers) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::key;
    record.down = down != 0;
    record.repeat = repeat != 0;
    record.physical_key = gui_forms::host::web_detail::web_physical_key(text_of(code));
    record.modifiers = gui_forms::host::web_detail::web_modifiers(modifiers);
    post(std::move(record));
}

// Committed text (composing 0) or the composition's marked text (1).
GF_WEB_EXPORT void gf_web_post_text(const char* text, int composing) {
    SurfaceInputRecord record;
    record.kind = composing != 0 ? SurfaceInputKind::composition : SurfaceInputKind::text;
    record.text = text_of(text);
    post(std::move(record));
}

GF_WEB_EXPORT void gf_web_post_clipboard(const char* text) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::clipboard;
    record.text = text_of(text);
    post(std::move(record));
}

GF_WEB_EXPORT void gf_web_post_resize(double width, double height, double scale) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::resize;
    record.extent = gui_forms::Size{width, height};
    record.scale = scale;
    post(std::move(record));
}

// The part of the canvas the browser does not show, CSS pixels from each
// edge (stage VA): the canvas less the visual viewport (web_host.js).
GF_WEB_EXPORT void gf_web_post_safe_insets(double left, double top, double right, double bottom) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::safe_insets;
    record.insets = gui_forms::SafeInsets{left, top, right, bottom};
    post(std::move(record));
}

GF_WEB_EXPORT void gf_web_post_focus(int focused) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::focus;
    record.down = focused != 0;
    post(std::move(record));
}

GF_WEB_EXPORT void gf_web_post_visibility(int hidden) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::visibility;
    record.down = hidden != 0;
    post(std::move(record));
}

// The page drew the surface `age` milliseconds ago (its present's draw, on
// the page's clock): stamped here on the manager's steady clock, which every
// thread of the program shares, so the windows are timed by the frames the
// page showed.
GF_WEB_EXPORT void gf_web_post_presented(double age) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::presented;
    const double milliseconds = std::isfinite(age) && age > 0.0 ? std::min(age, 1000.0) : 0.0;
    const std::chrono::nanoseconds before(static_cast<std::int64_t>(milliseconds * 1.0e6));
    record.presented_at = std::chrono::steady_clock::now() - before;
    post(std::move(record));
}

// The presenter uploaded the present and released the surface. The record
// carries no draw time: the presenter draws on its next animation frame,
// whose frame records time the windows.
GF_WEB_EXPORT void gf_web_post_released(void) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::presented;
    post(std::move(record));
}

// A memory census into gf_web_memory_census_length() doubles at `out`
// (web_memory_census; gfMemory).
GF_WEB_EXPORT void gf_web_memory_census(double* out) { gui_forms::host::web_detail::web_memory_census(out); }

// A one-shot memory dump, as text, into `capacity` bytes at `out`; the
// length written (web_memory_dump; gfMemoryDump).
GF_WEB_EXPORT int gf_web_memory_dump(char* out, int capacity) {
    const std::size_t room = capacity > 0 ? static_cast<std::size_t>(capacity) : 0U;
    return static_cast<int>(gui_forms::host::web_detail::web_memory_dump(out, room));
}

// The census's length in doubles (web_surface_host.hpp,
// web_memory_census_doubles), so a page sizes its buffer from the program.
GF_WEB_EXPORT int gf_web_memory_census_length(void) {
    return static_cast<int>(gui_forms::host::web_detail::web_memory_census_doubles);
}

// The page's animation frame rings the presenter (where the page paces).
GF_WEB_EXPORT void gf_web_ring_presenter(void) { gui_forms::host::web_detail::ring_presenter(); }

// The canvas lost its pixels (a restored WebGL context): every pixel is
// composed and uploaded again.
GF_WEB_EXPORT void gf_web_post_activation(int active) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::activation;
    record.down = active != 0;
    post(std::move(record));
}

GF_WEB_EXPORT void gf_web_post_frame(double time) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::frame;
    record.time = time;
    post(std::move(record));
}

// A browser dialog's answer. paths is the written files, joined by '\n'
// (file names never hold one here: the page replaces it); text the chosen
// value.
GF_WEB_EXPORT void gf_web_post_dialog(double request, int outcome, const char* paths, const char* text) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::dialog;
    // The page's number: converted only when it is a whole id a double
    // holds exactly; anything else names no request (A-gf-host-03-F14).
    const bool whole = request >= 0.0 && request < 9007199254740992.0 && request == std::floor(request);
    record.request = whole ? static_cast<std::uint64_t>(request) : 0U;
    record.outcome = gui_forms::host::web_detail::web_dialog_outcome(outcome);
    record.text = text_of(text);
    split_lines(paths, record.paths);
    post(std::move(record));
}

#if !defined(GUI_FORMS_HIGH_INTEGRITY)
// Files dropped at x, y, already written to the program's file system. Not
// compiled in a high-integrity build (cmake/HighIntegrity.cmake); the page
// then installs no drop listener (web_host.js).
GF_WEB_EXPORT void gf_web_post_drop(double x, double y, const char* paths, unsigned int modifiers) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::drop;
    record.position = gui_forms::Point{x, y};
    record.modifiers = gui_forms::host::web_detail::web_modifiers(modifiers);
    split_lines(paths, record.paths);
    post(std::move(record));
}
#endif

GF_WEB_EXPORT void gf_web_post_fonts(const char* group) {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::fonts;
    record.text = text_of(group);
    post(std::move(record));
}

// The browser's languages changed (languagechange): the host's locale is
// read again on the program's thread (SurfaceInputKind::locale).
GF_WEB_EXPORT void gf_web_post_locale() {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::locale;
    post(std::move(record));
}

GF_WEB_EXPORT void gf_web_post_close_page() {
    SurfaceInputRecord record;
    record.kind = SurfaceInputKind::close;
    post(std::move(record));
}

} // extern "C"
