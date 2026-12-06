#include "gui_forms/platform/page_files.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <stxlib/clocks.hpp>
#include <stxlib/threads.hpp>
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

#if defined(__EMSCRIPTEN__)
// Retries within one fetch_page_file call: at most this many requests, for a
// failure that may pass (no answer, 408, 429 or 5xx), waiting the matching
// pause before each retry; 1.25 s of waiting at most.
constexpr int attempts_per_call = 3;
constexpr std::array<int, 2> pauses_within_call_ms{250, 1000};

// Back-off across calls for a path that failed: the next call within the
// window answers empty without a request; the window starts at 2 s and doubles
// with each failure up to 60 s, so a failed asset is asked for again on a
// later request for the whole run, and a page that cannot reach it is not
// flooded. A success forgets the path.
constexpr std::chrono::milliseconds first_back_off{2000};
constexpr std::chrono::milliseconds longest_back_off{60000};
// Paths with a back-off kept at once; the oldest is forgotten past this.
constexpr std::size_t maximum_backed_off_paths = 64U;

struct BackedOffPath final {
    std::string path;
    std::uint32_t failures{};
    std::chrono::steady_clock::time_point next_request{};
};

struct BackOffTable final {
    stxlib::Mutex mutex;
    std::vector<BackedOffPath> paths;
};

BackOffTable& back_off_table() {
    static BackOffTable table;
    return table;
}

std::chrono::milliseconds back_off_after(std::uint32_t failures) noexcept {
    std::chrono::milliseconds window = first_back_off;
    for (std::uint32_t step = 1U; step < failures && window < longest_back_off; ++step) window *= 2;
    return std::min(window, longest_back_off);
}

// Whether a request for `path` may be made now (no back-off, or its window
// has passed).
bool request_allowed(std::string_view path) {
    BackOffTable& table = back_off_table();
    const stxlib::ScopedLock lock(table.mutex);
    for (const BackedOffPath& entry : table.paths) {
        if (entry.path == path) return std::chrono::steady_clock::now() >= entry.next_request;
    }
    return true;
}

// Records one failed request (or unusable answer) for `path` and logs it with
// the time until the next request.
void record_failure(std::string_view path, std::string_view why) {
    BackOffTable& table = back_off_table();
    std::uint32_t failures{};
    std::chrono::milliseconds window{};
    {
        const stxlib::ScopedLock lock(table.mutex);
        BackedOffPath* found = nullptr;
        for (BackedOffPath& entry : table.paths) {
            if (entry.path == path) found = &entry;
        }
        if (found == nullptr) {
            if (table.paths.size() >= maximum_backed_off_paths) table.paths.erase(table.paths.begin());
            table.paths.push_back(BackedOffPath{std::string(path), 0U, {}});
            found = &table.paths.back();
        }
        failures = ++(*found).failures;
        window = back_off_after(failures);
        (*found).next_request = std::chrono::steady_clock::now() + window;
    }
    const std::string shown(path);
    const std::string reason(why);
    std::fprintf(stderr, "GUI.Forms: the page file %s could not be used (%s, failure %u); asked again on a request after %lld s.\n",
                 shown.c_str(), reason.c_str(), static_cast<unsigned int>(failures),
                 static_cast<long long>(window.count() / 1000));
}

void forget_failures(std::string_view path) {
    BackOffTable& table = back_off_table();
    const stxlib::ScopedLock lock(table.mutex);
    for (std::size_t index = 0U; index < table.paths.size(); ++index) {
        if (table.paths[index].path != path) continue;
        table.paths.erase(table.paths.begin() + static_cast<std::ptrdiff_t>(index));
        return;
    }
}

// Whether a request answered `status` may succeed if made again soon.
bool may_pass(int status) noexcept {
    return status <= 0 || status == 408 || status == 429 || (status >= 500 && status <= 599);
}

std::string status_text(int status) {
    if (status <= 0) return "no answer";
    std::string text = "HTTP ";
    text.append(std::to_string(status));
    return text;
}
#endif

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
    if (!request_allowed(path)) return bytes;
    const std::string terminated(path);
    int data = 0;
    int size = 0;
    int status = 0;
    for (int attempt = 1; attempt <= attempts_per_call; ++attempt) {
        status = gf_fetch_page_file(terminated.c_str(), &data, &size);
        if (status == 200) break;
        if (attempt == attempts_per_call || !may_pass(status)) break;
        const int pause = pauses_within_call_ms[static_cast<std::size_t>(attempt - 1)];
        std::fprintf(stderr, "GUI.Forms: fetching the page file %s failed (%s, attempt %d of %d); retrying in %d ms.\n",
                     terminated.c_str(), status_text(status).c_str(), attempt, attempts_per_call, pause);
        stxlib::sleep_for(stxlib::Duration::milliseconds(pause));
    }
    if (status != 200) {
        record_failure(path, status_text(status));
        return bytes;
    }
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
    if (count > maximum_page_file_bytes) {
        record_failure(path, "over 64 MiB");
        return bytes;
    }
    forget_failures(path);
#else
    static_cast<void>(maximum_page_file_bytes);
#endif
    return bytes;
}

void report_unusable_page_file(std::string_view path, std::string_view why) {
    if (!plainly_relative(path)) return;
#if defined(__EMSCRIPTEN__)
    record_failure(path, why);
#else
    static_cast<void>(why);
#endif
}

} // namespace gui_forms
