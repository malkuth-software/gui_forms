#include "../../../core/resources/page_files/page_fetch.hpp"

#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/threading.h>

namespace gui_forms::detail {

bool on_page_thread() noexcept {
    return emscripten_is_main_browser_thread() != 0;
}

// Starts the page's fetch of entry `id`, whose path is at `path` while it is
// pending, after `delay_ms`. The call is queued to the page's main thread,
// which fetches without waiting: a failure is written to the console and
// tried again on a timer (250 ms, doubling up to 60 s) until the file
// arrives; the arrival, or a file over 64 MiB, is handed to
// gf_page_file_arrived.
void start_page_fetch(std::uint32_t id, const char* path, int delay_ms) {
    // clang-format off
    MAIN_THREAD_ASYNC_EM_ASM({
        var id = $0;
        var path = UTF8ToString($1);
        var attempt = 0;
        var deliver = function(bytes) {
            var size = -1;
            var at = 0;
            if (bytes) {
                at = _malloc(Math.max(bytes.length, 1));
                if (at) {
                    HEAPU8.set(bytes, at);
                    size = bytes.length;
                }
            }
            Module['_gf_page_file_arrived'](id, at, size);
        };
        // The page's own URL for the file (Module.gfPageFileUrl: the
        // shell's compressed copy and version), else the path as it is.
        var url = Module['gfPageFileUrl'] ? Module['gfPageFileUrl'](path) : path;
        var run = function() {
            attempt += 1;
            fetch(url).then(function(response) {
                if (!response.ok) throw new Error('HTTP ' + response.status);
                return response.arrayBuffer();
            }).then(function(buffer) {
                if (buffer.byteLength > 67108864) {
                    console.error('GUI.Forms: the page file ' + path + ' is over 64 MiB and is not used.');
                    deliver(null);
                    return;
                }
                deliver(new Uint8Array(buffer));
            }).catch(function(error) {
                var wait = Math.min(250 * Math.pow(2, Math.min(attempt - 1, 16)), 60000);
                console.warn('GUI.Forms: fetching the page file ' + path + ' failed (' +
                             ((error && error.message) || error) + ', attempt ' + attempt + '); retrying in ' +
                             wait + ' ms.');
                setTimeout(run, wait);
            });
        };
        if ($2 > 0) setTimeout(run, $2); else run();
    }, static_cast<int>(id), path, delay_ms);
    // clang-format on
}

// Posts `body` to `path` for ticket `id`, queued to the page's main thread,
// which never waits on it: fetch with method POST and the form content
// type, following redirects, the site's cookies sent as a form's are. The
// status, whether it redirected, the final address and the body's first
// 64 KiB are handed to gf_page_form_answered; a request that fails is
// handed over as status 0 and never retried.
void start_page_form_post(std::uint32_t id, const char* path, const char* body) {
    // The body is a macro argument: a comma outside parentheses would end
    // it, so the array literals below are parenthesised.
    // clang-format off
    MAIN_THREAD_ASYNC_EM_ASM({
        var id = $0;
        var path = UTF8ToString($1);
        var body = UTF8ToString($2);
        var copy = function(bytes) {
            if (!bytes || bytes.length == 0) return ([0, 0]);
            var at = _malloc(bytes.length);
            if (!at) return ([0, 0]);
            HEAPU8.set(bytes, at);
            return ([at, bytes.length]);
        };
        var answer = function(status, redirected, url, bytes) {
            var address = copy(url ? new TextEncoder().encode(url) : null);
            var text = copy(bytes);
            Module['_gf_page_form_answered'](id, status, redirected ? 1 : 0, address[0], address[1], text[0], text[1]);
        };
        fetch(path, {
            method: 'POST',
            headers: {'Content-Type': 'application/x-www-form-urlencoded'},
            body: body,
            credentials: 'same-origin',
            redirect: 'follow'
        }).then(function(response) {
            return response.arrayBuffer().then(function(buffer) {
                var bytes = new Uint8Array(buffer, 0, Math.min(buffer.byteLength, 65536));
                answer(response.status, response.redirected, response.url, bytes);
            });
        }).catch(function(error) {
            console.warn('GUI.Forms: posting the form to ' + path + ' failed (' +
                         ((error && error.message) || error) + ').');
            answer(0, false, null, null);
        });
    }, static_cast<int>(id), path, body);
    // clang-format on
}

} // namespace gui_forms::detail

// Emscripten maps a pointer to the same linear-memory address passed by
// Module._malloc. Keep its pointer type across the C boundary.
extern "C" EMSCRIPTEN_KEEPALIVE void gf_page_file_arrived(int id, void* data, int size) {
    gui_forms::detail::page_file_arrived(id, data, size);
}

extern "C" EMSCRIPTEN_KEEPALIVE void gf_page_form_answered(int id, int status, int redirected, void* url,
                                                           int url_size, void* body, int body_size) {
    gui_forms::detail::page_form_answered(id, status, redirected, url, url_size, body, body_size);
}
