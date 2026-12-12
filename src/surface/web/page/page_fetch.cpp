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
        var run = function() {
            attempt += 1;
            fetch(path).then(function(response) {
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

} // namespace gui_forms::detail

// Emscripten maps a pointer to the same linear-memory address passed by
// Module._malloc. Keep its pointer type across the C boundary.
extern "C" EMSCRIPTEN_KEEPALIVE void gf_page_file_arrived(int id, void* data, int size) {
    gui_forms::detail::page_file_arrived(id, data, size);
}
