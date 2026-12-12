#include "gui_forms/platform/page_files.hpp"
#include "content_arrival.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <list>
#include <string>
#include <string_view>
#include <stxlib/clocks.hpp>
#include <stxlib/threads.hpp>
#include <utility>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <cstdlib>
#include <cstring>
#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/threading.h>
#endif

namespace gui_forms {
namespace {

// The largest file the page hands over.
constexpr std::size_t maximum_page_file_bytes = 64U * 1024U * 1024U;

// Whether `path` is plainly relative to the page: not empty, no leading `/`,
// no `..` part, and only ASCII letters, digits, `.`, `_`, `-` and `/` (so no
// scheme, query or escape).
bool plainly_relative(std::string_view path) noexcept {
    if (path.empty() || path.front() == '/') {
        return false;
    }
    for (const char character : path) {
        const bool allowed = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                             (character >= '0' && character <= '9') || character == '.' || character == '_' ||
                             character == '-' || character == '/';
        if (!allowed) {
            return false;
        }
    }
    std::size_t start = 0U;
    while (start <= path.size()) {
        std::size_t end = path.find('/', start);
        if (end == std::string_view::npos) {
            end = path.size();
        }
        if (path.substr(start, end - start) == "..") {
            return false;
        }
        start = end + 1U;
    }
    return true;
}

#if defined(__EMSCRIPTEN__)
// The back-off before a refused file is fetched again: 2 s, doubling with
// each refusal up to 60 s.
constexpr std::chrono::milliseconds first_back_off{2000};
constexpr std::chrono::milliseconds longest_back_off{60000};
// Files the table keeps at once; past this the oldest one not being fetched
// is forgotten.
constexpr std::size_t maximum_kept_page_files = 64U;

enum class EntryState : std::uint8_t { idle, pending, arrived, unavailable };

// One file's state. Its path stays at one address while it is pending: the
// page's fetch reads it there.
// Bytes the page handed over, in memory from malloc, freed with the holder.
class HeldBytes final {
public:
    HeldBytes() = default;
    HeldBytes(void* data, std::size_t size) noexcept : data_(data), size_(size) {}
    ~HeldBytes() { std::free(data_); }
    HeldBytes(HeldBytes&& other) noexcept : data_(std::exchange(other.data_, nullptr)), size_(std::exchange(other.size_, 0U)) {}
    HeldBytes& operator=(HeldBytes&& other) noexcept {
        if (this != &other) {
            std::free(data_);
            data_ = std::exchange(other.data_, nullptr);
            size_ = std::exchange(other.size_, 0U);
        }
        return *this;
    }
    HeldBytes(const HeldBytes&) = delete;
    HeldBytes& operator=(const HeldBytes&) = delete;

    [[nodiscard]] const std::byte* data() const noexcept { return static_cast<const std::byte*>(data_); }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }

private:
    void* data_{};
    std::size_t size_{};
};

struct PageFileEntry final {
    std::uint32_t id{};
    std::string path;
    EntryState state{EntryState::idle};
    HeldBytes bytes;
    std::uint32_t refusals{};
};

struct PageFileTable final {
    stxlib::Mutex mutex;
    stxlib::ConditionVariable changed;
    std::list<PageFileEntry> entries;
    std::uint32_t next_id{1U};
};

PageFileTable& page_file_table() {
    // Never destroyed: an arrival or a lookup may come during exit.
    static PageFileTable* const table = new PageFileTable();
    return *table;
}

// Needs the table's lock.
PageFileEntry* entry_by_path(PageFileTable& table, std::string_view path) noexcept {
    for (PageFileEntry& entry : table.entries) {
        if (entry.path == path) {
            return &entry;
        }
    }
    return nullptr;
}

PageFileEntry* entry_by_id(PageFileTable& table, std::uint32_t id) noexcept {
    for (PageFileEntry& entry : table.entries) {
        if (entry.id == id) {
            return &entry;
        }
    }
    return nullptr;
}

// Needs the table's lock: the entry for `path`, made (forgetting the oldest
// entry not being fetched when the table is full) if there is none.
PageFileEntry& kept_entry(PageFileTable& table, std::string_view path) {
    PageFileEntry* found = entry_by_path(table, path);
    if (found != nullptr) {
        return *found;
    }
    if (table.entries.size() >= maximum_kept_page_files) {
        for (std::list<PageFileEntry>::iterator at = table.entries.begin(); at != table.entries.end(); ++at) {
            if ((*at).state == EntryState::pending) {
                continue;
            }
            table.entries.erase(at);
            break;
        }
    }
    PageFileEntry made{};
    made.id = table.next_id;
    table.next_id = table.next_id == 0xffffffffU ? 1U : table.next_id + 1U;
    made.path = std::string(path);
    table.entries.push_back(std::move(made));
    return table.entries.back();
}

std::chrono::milliseconds back_off_after(std::uint32_t refusals) noexcept {
    std::chrono::milliseconds window = first_back_off;
    for (std::uint32_t step = 1U; step < refusals && window < longest_back_off; ++step) {
        window *= 2;
    }
    return std::min(window, longest_back_off);
}

// Starts the page's fetch of entry `id`, whose path is at `path` while it is
// pending, after `delay_ms`. The call is queued to the page's main thread,
// which fetches without waiting: a failure is written to the console and
// tried again on a timer (250 ms, doubling up to 60 s) until the file
// arrives; the arrival, or a file over 64 MiB, is handed to
// gf_page_file_arrived.
void start_fetch(std::uint32_t id, const char* path, int delay_ms) {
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

struct ArrivalWait final {
    PageFileTable* table;
    std::uint32_t id;
};

bool arrival_wait_over(const void* context) noexcept {
    const ArrivalWait& wait = *static_cast<const ArrivalWait*>(context);
    const PageFileEntry* entry = entry_by_id(*wait.table, wait.id);
    return entry == nullptr || (*entry).state != EntryState::pending;
}
#endif

} // namespace
} // namespace gui_forms

#if defined(__EMSCRIPTEN__)
// The page's fetch of entry `id` ended: `size` bytes at `data` (from malloc,
// freed here), or, for a size below 0, a file the page will not hand over.
// On the page's main thread, which takes the table's lock only to store the
// bytes, then asks the program's thread to lay its windows out.
extern "C" EMSCRIPTEN_KEEPALIVE void gf_page_file_arrived(int id, int data, int size) {
    // The bytes are kept where the page put them: nothing here allocates.
    gui_forms::HeldBytes held(reinterpret_cast<void*>(static_cast<std::uintptr_t>(static_cast<unsigned int>(data))),
                              size >= 0 ? static_cast<std::size_t>(size) : 0U);
    gui_forms::PageFileTable& table = gui_forms::page_file_table();
    bool stored = false;
    {
        const stxlib::ScopedLock lock(table.mutex);
        gui_forms::PageFileEntry* entry = gui_forms::entry_by_id(table, static_cast<std::uint32_t>(id));
        if (entry != nullptr && (*entry).state == gui_forms::EntryState::pending) {
            if (size >= 0 && held.data() != nullptr) {
                (*entry).bytes = std::move(held);
                (*entry).state = gui_forms::EntryState::arrived;
                stored = true;
            } else {
                (*entry).state = gui_forms::EntryState::unavailable;
            }
        }
        table.changed.notify_all();
    }
    if (stored) {
        gui_forms::detail::wake_for_arrived_content();
    }
}
#endif

namespace gui_forms {

PageFileAnswer request_page_file(std::string_view path) {
    PageFileAnswer answer{};
    if (!plainly_relative(path)) {
        return answer;
    }
#if defined(__EMSCRIPTEN__)
    PageFileTable& table = page_file_table();
    std::uint32_t started = 0U;
    const char* started_path = nullptr;
    {
        const stxlib::ScopedLock lock(table.mutex);
        PageFileEntry& entry = kept_entry(table, path);
        switch (entry.state) {
        case EntryState::arrived: {
            // Copied out before the entry changes, so a copy that fails
            // leaves the file there for the next request.
            const std::byte* const first = entry.bytes.data();
            answer.bytes.assign(first, first + entry.bytes.size());
            answer.status = PageFileStatus::arrived;
            entry.bytes = HeldBytes{};
            entry.state = EntryState::idle;
            return answer;
        }
        case EntryState::unavailable:
            return answer;
        case EntryState::pending:
            break;
        case EntryState::idle:
            entry.state = EntryState::pending;
            started = entry.id;
            started_path = entry.path.c_str();
            break;
        }
        answer.status = PageFileStatus::pending;
    }
    // The path stays where it is while the entry is pending.
    if (started != 0U) {
        start_fetch(started, started_path, 0);
    }
#else
    static_cast<void>(maximum_page_file_bytes);
#endif
    return answer;
}

PageFileAnswer await_page_file(std::string_view path, std::chrono::milliseconds limit) {
    PageFileAnswer answer = request_page_file(path);
#if defined(__EMSCRIPTEN__)
    if (answer.status != PageFileStatus::pending || emscripten_is_main_browser_thread()) {
        return answer;
    }
    PageFileTable& table = page_file_table();
    {
        stxlib::ScopedLock lock(table.mutex);
        const PageFileEntry* entry = entry_by_path(table, path);
        if (entry == nullptr) {
            return answer;
        }
        const ArrivalWait wait{.table = &table, .id = (*entry).id};
        static_cast<void>(table.changed.wait_for(lock, &arrival_wait_over, &wait,
                                                 stxlib::Duration::milliseconds(limit.count())));
    }
    answer = request_page_file(path);
#else
    static_cast<void>(limit);
#endif
    return answer;
}

void report_unusable_page_file(std::string_view path, std::string_view why) {
    if (!plainly_relative(path)) {
        return;
    }
#if defined(__EMSCRIPTEN__)
    PageFileTable& table = page_file_table();
    std::uint32_t started = 0U;
    const char* started_path = nullptr;
    std::uint32_t refusals = 0U;
    std::chrono::milliseconds window{};
    {
        const stxlib::ScopedLock lock(table.mutex);
        PageFileEntry& entry = kept_entry(table, path);
        entry.refusals += entry.refusals == 0xffffffffU ? 0U : 1U;
        refusals = entry.refusals;
        window = back_off_after(refusals);
        if (entry.state != EntryState::pending) {
            entry.bytes = HeldBytes{};
            entry.state = EntryState::pending;
            started = entry.id;
            started_path = entry.path.c_str();
        }
    }
    const std::string shown(path);
    const std::string reason(why);
    std::fprintf(stderr, "GUI.Forms: the page file %s is not used (%s, refusal %u); fetched again in %lld s.\n",
                 shown.c_str(), reason.c_str(), static_cast<unsigned int>(refusals),
                 static_cast<long long>(window.count() / 1000));
    if (started != 0U) {
        start_fetch(started, started_path, static_cast<int>(window.count()));
    }
#else
    static_cast<void>(why);
#endif
}

} // namespace gui_forms
