#pragma once

#include "gui_forms/export/application_export.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace gui_forms {

// Files of a browser program's site, fetched when the program first needs
// them rather than packed into its module or its asset packs (owner ruling
// 2026-12-06: languages and fallback faces load on demand). GUI.Forms
// fetches its own fallback faces this way (GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND);
// a program fetches its own files, such as the translation the user chose.
//
// No fetch holds the program's thread. A request starts the browser's fetch
// on the page's main thread (which never waits on it) and answers at once:
// pending until the file has arrived. The page retries a failed fetch on a
// timer, after 250 ms and then twice as long each time up to 60 s, for as
// long as the file is wanted, and writes each failure to the console. An
// arrival is a change: every window of the program lays out again
// (ApplicationResources::relayout_for_arrived_content), so text that drew a
// missing face is shaped again with it at the next settle, and a requester
// asked again then gets the bytes.
enum class PageFileStatus : std::uint8_t {
    arrived,     // `bytes` holds the file, handed over to the caller
    pending,     // requested; asked again after the arrival, it is there
    unavailable, // never on this platform, an unusable path, or over 64 MiB
};

struct GUI_FORMS_API PageFileAnswer final {
    PageFileStatus status{PageFileStatus::unavailable};
    std::vector<std::byte> bytes{};
};

// On the web: the file at `path`, relative to the page (such as
// "languages/de-de.json"), when it has arrived; otherwise pending, and the
// fetch is started if it is not under way. The bytes are handed over once:
// a later request fetches the file again. Unavailable for a path that is
// not plainly relative: empty, absolute, with a scheme, a `..` part, or a
// character other than ASCII letters, digits, `.`, `_`, `-` and `/`; for a
// file over 64 MiB; and off the web, where a program reads its files beside
// it. A server that sends the file gzip-encoded is decoded by the browser.
// Any thread.
[[nodiscard]] GUI_FORMS_API PageFileAnswer request_page_file(std::string_view path);

// request_page_file, then, while pending, waits up to `limit` for the
// arrival. For a program's start, before its first window, when the first
// window needs the file (Plan Paint's chosen translation): the wait is on
// the arrival event, never on a fetch, which runs and retries on the page's
// timers meanwhile. Never on a window's thread once windows are shown, and
// never on the page's main thread (answered pending at once there).
[[nodiscard]] GUI_FORMS_API PageFileAnswer await_page_file(std::string_view path, std::chrono::milliseconds limit);

// For a caller that refuses what arrived (a digest that does not match, a
// file that does not parse): logged, and the file is fetched again after a
// back-off of 2 s, doubling with each refusal up to 60 s; its arrival lays
// the windows out again as any arrival does. Nothing off the web.
GUI_FORMS_API void report_unusable_page_file(std::string_view path, std::string_view why);

} // namespace gui_forms
