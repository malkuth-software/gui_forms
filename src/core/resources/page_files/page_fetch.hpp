#pragma once

#include <cstdint>

namespace gui_forms::detail {

// Page requests are asynchronous. The browser owns scheduling. The table
// owns the path until completion, then takes ownership of the malloc block.
void start_page_fetch(std::uint32_t id, const char* path, int delay_ms);
[[nodiscard]] bool on_page_thread() noexcept;
void page_file_arrived(int id, void* data, int size);
// Posts `body` (application/x-www-form-urlencoded) to `path` for ticket
// `id`; the answer is handed to page_form_answered. Both strings stay at
// their addresses until the answer.
void start_page_form_post(std::uint32_t id, const char* path, const char* body);
// The post's answer on the page's main thread: `status` the HTTP status
// (0 when the request failed), `redirected` 1 after a redirect, then the
// final address and the body's first bytes, each from malloc (null for
// none) and taken over here.
void page_form_answered(int id, int status, int redirected, void* url, int url_size, void* body, int body_size);

} // namespace gui_forms::detail
