#pragma once

#include "gui_forms/export/application_export.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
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
// asked again then gets the bytes. That suits content that changes what is
// measured (a face, a language). A file whose arrival changes only one
// control, such as a picture whose box is already sized, is asked for on
// that control's behalf instead (SurfaceRoot::request_page_file's owned
// form): its arrival is handed to the control alone, and no window lays out
// again.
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

// A form a browser program sends to its own site, as an HTML form with
// method="post" sends it: the fields encoded as
// application/x-www-form-urlencoded (the browser's form encoding: UTF-8,
// a space as `+`, every byte but ASCII letters, digits, `*`, `-`, `.` and
// `_` as %XX, and each line break in a value as CR LF), posted to a path of
// the page's site. The post is the page main thread's fetch, never waited
// on: post_page_form answers at once with a ticket, and the answer arrives
// later, as a page file does (every window lays out again,
// ApplicationResources::relayout_for_arrived_content), for the caller to
// read with page_form_answer. A post is never retried: sending a form
// twice may do its work twice.
struct GUI_FORMS_API PageFormField final {
    std::string name{};
    std::string value{};
};

enum class PageFormStatus : std::uint8_t {
    answered,    // the site answered: `http_status`, `url` and `body` are set
    pending,     // sent; not answered yet
    failed,      // the request did not reach the site, or no answer came back
    unavailable, // never on this platform, an unusable path or form, or an unknown ticket
};

struct GUI_FORMS_API PageFormAnswer final {
    PageFormStatus status{PageFormStatus::unavailable};
    // The answer's HTTP status after redirects (200 for a page a 303 led to).
    std::uint16_t http_status{};
    // Whether the site redirected the post (a 303 to a thanks page).
    bool redirected{};
    // The address the answer came from: the redirect's target when
    // `redirected`, else the post's own.
    std::string url{};
    // The answer's first maximum_page_form_answer_bytes, as the site sent
    // them (decoded where it compressed them).
    std::vector<std::byte> body{};
};

// The most a form's encoded fields may take, and the most of an answer's
// body kept.
inline constexpr std::size_t maximum_page_form_bytes = 1024U * 1024U;
inline constexpr std::size_t maximum_page_form_answer_bytes = 64U * 1024U;
// The most fields one form sends.
inline constexpr std::size_t maximum_page_form_fields = 256U;

// A ticket for one post; 0 is none.
using PageFormTicket = std::uint32_t;

// Posts `fields` to `path` on the web: a path plainly relative to the page,
// as request_page_file takes (such as "contact.php"), or one from the site's
// root (such as "/contact.php", as an HTML form's action names it), never
// another site. Returns its ticket,
// or 0, posting nothing, for an unusable path, more than
// maximum_page_form_fields fields or more than maximum_page_form_bytes
// encoded, a field name or value that is not valid UTF-8, and off the web.
// Any thread.
[[nodiscard]] GUI_FORMS_API PageFormTicket post_page_form(std::string_view path,
                                                          std::span<const PageFormField> fields);

// The post's answer once it has come, handed over once: after an answered
// or failed answer the ticket is forgotten, and asking again is
// unavailable. Pending until then. Any thread.
[[nodiscard]] GUI_FORMS_API PageFormAnswer page_form_answer(PageFormTicket ticket);

// The fields encoded as post_page_form sends them (exposed for tests and
// for a host that posts by other means); empty with `fits` false when they
// break post_page_form's limits.
[[nodiscard]] GUI_FORMS_API std::string encode_page_form(std::span<const PageFormField> fields, bool& fits);

} // namespace gui_forms
