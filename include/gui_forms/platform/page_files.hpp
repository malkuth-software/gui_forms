#pragma once

#include "gui_forms/export/application_export.hpp"

#include <cstddef>
#include <string_view>
#include <vector>

namespace gui_forms {

// Files of a browser program's site, fetched when the program first needs
// them rather than packed into its module or its asset packs (owner ruling
// 2026-12-06: languages and fallback faces load on demand). GUI.Forms
// fetches its own fallback faces this way (GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND);
// a program fetches its own files, such as the translation the user chose.
//
// On the web: the bytes of `path`, relative to the page (such as
// "languages/de-de.json"), read from the site with one blocking request on
// the calling thread. The program's thread may block (a GUI.Forms page runs
// the program on a worker, PROXY_TO_PTHREAD); the page's main thread never
// does, so a call there answers empty. Empty as well when the server has no
// such file or the request fails, for a file over 64 MiB, and for a path
// that is not plainly relative: empty, absolute, with a scheme, a `..` part,
// or a character other than ASCII letters, digits, `.`, `_`, `-` and `/`.
// A server that sends the file gzip-encoded is decoded by the browser.
// Elsewhere always empty: a desktop program reads its files beside it.
// The caller keeps what it needs; no bytes are cached.
//
// A failure never stays for the run. Within one call a failure that may pass
// (no answer, 408, 429, 5xx) is retried twice, after 250 ms and 1 s. A call
// that still fails puts the path in a back-off of 2 s, doubling with each
// failure up to 60 s: a call inside the window answers empty at once, and the
// first call after it asks the site again. A success ends the back-off. Each
// failed request is written to stderr (the page's console).
[[nodiscard]] GUI_FORMS_API std::vector<std::byte> fetch_page_file(std::string_view path);

// For a caller that refuses what fetch_page_file answered (a digest that does
// not match, a file that does not parse): counts as a failure of `path` for
// its back-off and is logged, so the next request after the window fetches it
// again. Nothing off the web.
GUI_FORMS_API void report_unusable_page_file(std::string_view path, std::string_view why);

} // namespace gui_forms
