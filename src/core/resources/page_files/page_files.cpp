#include "gui_forms/platform/page_files.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <cstdlib>
#include <cstring>
#include <emscripten/em_js.h>
#include <emscripten/threading.h>
#endif

namespace gui_forms {
namespace {

// The largest file fetch_page_file reads.
constexpr std::size_t maximum_page_file_bytes = 64U * 1024U * 1024U;

// Whether `path` is plainly relative to the page: not empty, no leading `/`,
// no `..` part, and only ASCII letters, digits, `.`, `_`, `-` and `/` (so no
// scheme, query or escape).
bool plainly_relative(std::string_view path) noexcept {
    if (path.empty() || path.front() == '/') return false;
    for (const char character : path) {
        const bool allowed = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                             (character >= '0' && character <= '9') || character == '.' || character == '_' ||
                             character == '-' || character == '/';
        if (!allowed) return false;
    }
    std::size_t start = 0U;
    while (start <= path.size()) {
        std::size_t end = path.find('/', start);
        if (end == std::string_view::npos) end = path.size();
        if (path.substr(start, end - start) == "..") return false;
        start = end + 1U;
    }
    return true;
}

} // namespace
} // namespace gui_forms

#if defined(__EMSCRIPTEN__)
// One blocking GET of `path` on the calling worker (a synchronous request,
// which a worker may make and the page's main thread may not). On 200 the
// bytes are copied into memory from malloc, named by `data` and `size`, and
// 200 is returned; otherwise the HTTP status, or -1 when the request could
// not be made, and nothing is allocated.
// clang-format off
EM_JS(int, gf_fetch_page_file, (const char* path, int* data, int* size), {
    if (typeof XMLHttpRequest === 'undefined') return -1;
    try {
        var request = new XMLHttpRequest();
        request.open('GET', UTF8ToString(path), false);
        request.responseType = 'arraybuffer';
        request.send(null);
        if (request.status !== 200) return request.status || -1;
        var bytes = new Uint8Array(request.response);
        var at = _malloc(Math.max(bytes.length, 1));
        if (!at) return -1;
        HEAPU8.set(bytes, at);
        HEAP32[data >> 2] = at;
        HEAP32[size >> 2] = bytes.length;
        return 200;
    } catch (error) {
        return -1;
    }
});
// clang-format on
#endif

namespace gui_forms {

std::vector<std::byte> fetch_page_file(std::string_view path) {
    std::vector<std::byte> bytes{};
    if (!plainly_relative(path)) return bytes;
#if defined(__EMSCRIPTEN__)
    if (emscripten_is_main_browser_thread()) return bytes;
    const std::string terminated(path);
    int data = 0;
    int size = 0;
    if (gf_fetch_page_file(terminated.c_str(), &data, &size) != 200) return bytes;
    void* const fetched = reinterpret_cast<void*>(static_cast<std::uintptr_t>(static_cast<unsigned int>(data)));
    const std::size_t count = static_cast<std::size_t>(static_cast<unsigned int>(size));
    if (count <= maximum_page_file_bytes) {
        try {
            bytes.resize(count);
            if (count != 0U) std::memcpy(bytes.data(), fetched, count);
        } catch (...) {
            bytes.clear();
            std::free(fetched);
            throw;
        }
    }
    std::free(fetched);
#else
    static_cast<void>(maximum_page_file_bytes);
#endif
    return bytes;
}

} // namespace gui_forms
