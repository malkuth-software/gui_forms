#include "gui_forms/platform/page_files.hpp"
#include "../../allocation/process_scope/process_lock.hpp"
#include "content_arrival.hpp"
#include "page_file_requests.hpp"
#include "../../failure/proven_calls.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cinttypes>
#include <cstdio>
#include <exception>
#include <limits>
#include <list>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <stxlib/casts.hpp>
#include <stxlib/clocks.hpp>
#include <stxlib/threads.hpp>
#include <utility>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <cstdlib>
#include <cstring>
#include "page_fetch.hpp"
#endif

namespace gui_forms {
namespace {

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
        if (text_slice(path, start, end - start) == "..") {
            return false;
        }
        start = end + 1U;
    }
    return true;
}

// Whether `path` names a place on the page's site for a form post: plainly
// relative to the page, or from the site's root (one leading `/`, then a
// plainly relative path), as an HTML form's action="/contact.php" is. Never
// another site: no `//`, scheme or `..`.
bool site_form_path(std::string_view path) noexcept {
    if (!path.empty() && path.front() == '/') {
        std::string_view rest = path;
        rest.remove_prefix(1U);
        return plainly_relative(rest);
    }
    return plainly_relative(path);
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
    // The bytes as one length-bearing view: empty when nothing is held.
    [[nodiscard]] std::span<const std::byte> view() const& noexcept { return {data(), size_}; }
    std::span<const std::byte> view() const&& = delete;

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
    // Whether a plain request (request_page_file, report_unusable_page_file)
    // waits for the file: its arrival then wakes every window.
    bool plain_waiting{};
    // The requesters waiting for it (request_page_file_for), answered at
    // the arrival; only while pending.
    std::vector<std::unique_ptr<detail::PageFileDelivery>> requesters;
};

struct PageFileTable final {
    stxlib::Mutex mutex;
    stxlib::ConditionVariable changed;
    std::list<PageFileEntry> entries;
    std::uint32_t next_id{1U};
};

PageFileTable& page_file_table() {
    // Never destroyed: an arrival or a lookup may come during exit.
    static gui_forms::detail::ProcessStatic<PageFileTable> table{};
    return table.get();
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

struct ArrivalWait final {
    PageFileTable* table;
    std::uint32_t id;
};

bool arrival_wait_over(const void* context) noexcept {
    const ArrivalWait& wait = *static_cast<const ArrivalWait*>(context);
    const PageFileEntry* entry = entry_by_id(*wait.table, wait.id);
    return entry == nullptr || (*entry).state != EntryState::pending;
}

// Posts the table keeps at once; past this the oldest answered one is
// forgotten, and a post past it with every one still pending is refused.
constexpr std::size_t maximum_kept_page_forms = 16U;

// One post. Its path and body stay at their addresses while it is pending:
// the page's fetch reads them there.
struct PageFormEntry final {
    std::uint32_t id{};
    std::string path;
    std::string body;
    PageFormAnswer answer{};
};

struct PageFormTable final {
    stxlib::Mutex mutex;
    std::list<PageFormEntry> entries;
    std::uint32_t next_id{1U};
};

PageFormTable& page_form_table() {
    // Never destroyed: an answer may come during exit.
    static gui_forms::detail::ProcessStatic<PageFormTable> table{};
    return table.get();
}

// Needs the table's lock.
PageFormEntry* form_by_id(PageFormTable& table, std::uint32_t id) noexcept {
    for (PageFormEntry& entry : table.entries) {
        if (entry.id == id) {
            return &entry;
        }
    }
    return nullptr;
}
#endif

// Whether `text` is well-formed UTF-8 (no overlong form, surrogate or
// scalar past U+10FFFF).
bool well_formed_utf8(std::string_view text) noexcept {
    std::string_view rest = text;
    while (!rest.empty()) {
        const unsigned char lead = static_cast<unsigned char>(rest.front());
        if (lead <= 0x7fU) {
            rest.remove_prefix(1U);
            continue;
        }
        std::size_t count = 0U;
        std::uint32_t scalar = 0U;
        std::uint32_t minimum = 0U;
        if ((lead & 0xe0U) == 0xc0U) {
            count = 2U;
            scalar = lead & 0x1fU;
            minimum = 0x80U;
        } else if ((lead & 0xf0U) == 0xe0U) {
            count = 3U;
            scalar = lead & 0x0fU;
            minimum = 0x800U;
        } else if ((lead & 0xf8U) == 0xf0U) {
            count = 4U;
            scalar = lead & 0x07U;
            minimum = 0x10000U;
        } else {
            return false;
        }
        if (rest.size() < count) {
            return false;
        }
        // The continuation bytes: the sequence's own, after its lead.
        std::string_view continuations = rest;
        continuations.remove_suffix(rest.size() - count);
        continuations.remove_prefix(1U);
        for (const char continuation : continuations) {
            const unsigned char next = static_cast<unsigned char>(continuation);
            if ((next & 0xc0U) != 0x80U) {
                return false;
            }
            scalar = (scalar << 6U) | (next & 0x3fU);
        }
        if (scalar < minimum || scalar > 0x10ffffU || (scalar >= 0xd800U && scalar <= 0xdfffU)) {
            return false;
        }
        rest.remove_prefix(count);
    }
    return true;
}

// Appends `text` in the browser's form encoding: line breaks (CR LF, a
// lone CR or a lone LF) as CR LF, then a space as `+` and every byte but
// ASCII letters, digits, `*`, `-`, `.` and `_` as %XX in capitals.
void append_form_encoded(std::string& out, std::string_view text) {
    constexpr std::string_view digits = "0123456789ABCDEF";
    std::string_view rest = text;
    while (!rest.empty()) {
        const unsigned char byte = static_cast<unsigned char>(rest.front());
        if (byte == '\r' || byte == '\n') {
            out.append("%0D%0A");
            const bool pair = byte == '\r' && rest.size() >= 2U && rest[1U] == '\n';
            rest.remove_prefix(pair ? 2U : 1U);
            continue;
        }
        const bool kept = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
                          (byte >= '0' && byte <= '9') || byte == '*' || byte == '-' || byte == '.' || byte == '_';
        if (kept) {
            out.push_back(static_cast<char>(byte));
        } else if (byte == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(digits[byte >> 4U]);
            out.push_back(digits[byte & 0x0fU]);
        }
        rest.remove_prefix(1U);
    }
}

} // namespace
} // namespace gui_forms

#if defined(__EMSCRIPTEN__)
// The page's fetch of entry `id` ended: `size` bytes at `data` (from malloc,
// freed here), or, for a size below 0, a file the page will not hand over.
// On the page's main thread, which takes the table's lock only to store the
// bytes, then asks the program's thread to lay its windows out.
namespace gui_forms {
namespace {

// Hands `bytes` (null when the file is unavailable) to each requester, a
// copy each. A copy that cannot be made answers that requester unavailable.
// On the page's main thread, outside the table's lock: the requesters only
// post.
void answer_requesters(std::vector<std::unique_ptr<detail::PageFileDelivery>>& requesters, const std::byte* const bytes,
                       const std::size_t size) noexcept {
    for (std::unique_ptr<detail::PageFileDelivery>& requester : requesters) {
        PageFileAnswer answer{};
        if (bytes != nullptr) {
            try {
                answer.bytes.assign(bytes, bytes + size);
                answer.status = PageFileStatus::arrived;
            } catch (const std::exception&) {
                answer = PageFileAnswer{};
            }
        }
        (*requester).deliver(std::move(answer));
    }
    requesters.clear();
}

} // namespace
} // namespace gui_forms

void gui_forms::detail::page_file_arrived(int id, void* data, int size) {
    // The bytes are kept where the page put them; only a requester's copy
    // allocates (answer_requesters).
    gui_forms::HeldBytes held(data,
                              size >= 0 ? static_cast<std::size_t>(size) : 0U);
    gui_forms::PageFileTable& table = gui_forms::page_file_table();
    bool stored = false;
    bool usable = false;
    std::vector<std::unique_ptr<gui_forms::detail::PageFileDelivery>> requesters{};
    // The requesters' copy when the entry keeps the bytes for a plain request.
    std::vector<std::byte> shared{};
    {
        const gui_forms::detail::ProcessLock lock(table.mutex);
        gui_forms::PageFileEntry* entry = gui_forms::entry_by_id(table, static_cast<std::uint32_t>(id));
        if (entry != nullptr && (*entry).state == gui_forms::EntryState::pending) {
            requesters.swap((*entry).requesters);
            usable = size >= 0 && held.data() != nullptr;
            const bool kept = usable && ((*entry).plain_waiting || requesters.empty());
            if (kept) {
                // A plain request waits (or nobody asked by requester): the
                // file stays for it, and every window lays out again.
                if (!requesters.empty()) {
                    try {
                        const std::span<const std::byte> bytes = held.view();
                        shared.assign(bytes.begin(), bytes.end());
                    } catch (const std::exception&) {
                        usable = false;
                    }
                }
                (*entry).bytes = std::move(held);
                (*entry).state = gui_forms::EntryState::arrived;
                stored = true;
            } else if (usable) {
                // Only requesters wanted it: they take it, and the entry is
                // idle again.
                (*entry).state = gui_forms::EntryState::idle;
            } else {
                (*entry).state = gui_forms::EntryState::unavailable;
            }
        }
        table.changed.notify_all();
    }
    if (!requesters.empty()) {
        const bool from_shared = stored;
        const std::byte* const bytes = !usable ? nullptr : (from_shared ? shared.data() : held.data());
        const std::size_t count = from_shared ? shared.size() : held.size();
        gui_forms::answer_requesters(requesters, bytes, count);
    }
    if (stored) {
        gui_forms::detail::wake_for_arrived_content();
    }
}
#endif

#if defined(__EMSCRIPTEN__)
// The page's post of ticket `id` was answered (or failed, `status` 0). On
// the page's main thread: the address and body (from malloc) are copied
// into the entry and freed, then the program's windows lay out again.
void gui_forms::detail::page_form_answered(int id, int status, int redirected, void* url, int url_size, void* body,
                                           int body_size) {
    const gui_forms::HeldBytes held_url(url, url_size > 0 ? static_cast<std::size_t>(url_size) : 0U);
    const gui_forms::HeldBytes held_body(body, body_size > 0 ? static_cast<std::size_t>(body_size) : 0U);
    gui_forms::PageFormTable& table = gui_forms::page_form_table();
    bool stored = false;
    {
        const gui_forms::detail::ProcessLock lock(table.mutex);
        gui_forms::PageFormEntry* entry = gui_forms::form_by_id(table, static_cast<std::uint32_t>(id));
        if (entry != nullptr && (*entry).answer.status == gui_forms::PageFormStatus::pending) {
            gui_forms::PageFormAnswer& answer = (*entry).answer;
            if (status <= 0 || status > 999) {
                answer.status = gui_forms::PageFormStatus::failed;
            } else {
                answer.status = gui_forms::PageFormStatus::answered;
                answer.http_status = static_cast<std::uint16_t>(status);
                answer.redirected = redirected != 0;
                if (held_url.data() != nullptr) {
                    const char* const first = stxlib::byte_view<const char>(held_url.data());
                    answer.url.assign(first, held_url.size());
                }
                if (held_body.data() != nullptr) {
                    const std::span<const std::byte> kept =
                        held_body.view().first(std::min(held_body.size(), gui_forms::maximum_page_form_answer_bytes));
                    answer.body.assign(kept.begin(), kept.end());
                }
            }
            // The page no longer reads them.
            (*entry).path = std::string{};
            (*entry).body = std::string{};
            stored = true;
        }
    }
    if (stored) {
        gui_forms::detail::wake_for_arrived_content();
    }
}
#endif

namespace gui_forms {

std::string encode_page_form(std::span<const PageFormField> fields, bool& fits) {
    fits = false;
    std::string encoded{};
    if (fields.size() > maximum_page_form_fields) {
        return encoded;
    }
    for (const PageFormField& field : fields) {
        if (!well_formed_utf8(field.name) || !well_formed_utf8(field.value)) {
            encoded.clear();
            return encoded;
        }
        if (!encoded.empty()) {
            encoded.push_back('&');
        }
        append_form_encoded(encoded, field.name);
        encoded.push_back('=');
        append_form_encoded(encoded, field.value);
        if (encoded.size() > maximum_page_form_bytes) {
            encoded.clear();
            return encoded;
        }
    }
    fits = true;
    return encoded;
}

PageFormTicket post_page_form(std::string_view path, std::span<const PageFormField> fields) {
    if (!site_form_path(path)) {
        return 0U;
    }
    bool fits = false;
    std::string body = encode_page_form(fields, fits);
    if (!fits) {
        return 0U;
    }
#if defined(__EMSCRIPTEN__)
    PageFormTable& table = page_form_table();
    std::uint32_t started = 0U;
    const char* started_path = nullptr;
    const char* started_body = nullptr;
    {
        const gui_forms::detail::ProcessLock lock(table.mutex);
        if (table.entries.size() >= maximum_kept_page_forms) {
            for (std::list<PageFormEntry>::iterator at = table.entries.begin(); at != table.entries.end(); ++at) {
                if ((*at).answer.status == PageFormStatus::pending) {
                    continue;
                }
                table.entries.erase(at);
                break;
            }
            if (table.entries.size() >= maximum_kept_page_forms) {
                return 0U;
            }
        }
        PageFormEntry made{};
        made.id = table.next_id;
        table.next_id = table.next_id == 0xffffffffU ? 1U : table.next_id + 1U;
        made.path = std::string(path);
        made.body = std::move(body);
        made.answer.status = PageFormStatus::pending;
        table.entries.push_back(std::move(made));
        PageFormEntry& entry = table.entries.back();
        started = entry.id;
        started_path = entry.path.c_str();
        started_body = entry.body.c_str();
    }
    // The path and body stay where they are while the post is pending.
    detail::start_page_form_post(started, started_path, started_body);
    return started;
#else
    static_cast<void>(body);
    return 0U;
#endif
}

PageFormAnswer page_form_answer(PageFormTicket ticket) {
    PageFormAnswer answer{};
#if defined(__EMSCRIPTEN__)
    if (ticket == 0U) {
        return answer;
    }
    PageFormTable& table = page_form_table();
    const gui_forms::detail::ProcessLock lock(table.mutex);
    for (std::list<PageFormEntry>::iterator at = table.entries.begin(); at != table.entries.end(); ++at) {
        if ((*at).id != ticket) {
            continue;
        }
        if ((*at).answer.status == PageFormStatus::pending) {
            answer.status = PageFormStatus::pending;
            return answer;
        }
        answer = std::move((*at).answer);
        table.entries.erase(at);
        return answer;
    }
#else
    static_cast<void>(ticket);
#endif
    return answer;
}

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
        const gui_forms::detail::ProcessLock lock(table.mutex);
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
            entry.plain_waiting = false;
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
        entry.plain_waiting = true;
        answer.status = PageFileStatus::pending;
    }
    // The path stays where it is while the entry is pending.
    if (started != 0U) {
        detail::start_page_fetch(started, started_path, 0);
    }
#endif
    return answer;
}

PageFileAnswer await_page_file(std::string_view path, std::chrono::milliseconds limit) {
    PageFileAnswer answer = request_page_file(path);
#if defined(__EMSCRIPTEN__)
    if (answer.status != PageFileStatus::pending || detail::on_page_thread()) {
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

namespace detail {

void request_page_file_for(std::string_view path, std::unique_ptr<PageFileDelivery> delivery) {
    if (!delivery) {
        return;
    }
    PageFileAnswer answer{};
    if (!plainly_relative(path)) {
        (*delivery).deliver(std::move(answer));
        return;
    }
#if defined(__EMSCRIPTEN__)
    PageFileTable& table = page_file_table();
    std::uint32_t started = 0U;
    const char* started_path = nullptr;
    {
        const gui_forms::detail::ProcessLock lock(table.mutex);
        PageFileEntry& entry = kept_entry(table, path);
        switch (entry.state) {
        case EntryState::arrived: {
            // Copied for the requester; kept for a plain request that
            // waits for it, else handed over.
            const std::byte* const first = entry.bytes.data();
            answer.bytes.assign(first, first + entry.bytes.size());
            answer.status = PageFileStatus::arrived;
            if (!entry.plain_waiting) {
                entry.bytes = HeldBytes{};
                entry.state = EntryState::idle;
            }
            break;
        }
        case EntryState::unavailable:
            break;
        case EntryState::pending:
            entry.requesters.push_back(std::move(delivery));
            break;
        case EntryState::idle:
            entry.state = EntryState::pending;
            entry.requesters.push_back(std::move(delivery));
            started = entry.id;
            started_path = entry.path.c_str();
            break;
        }
    }
    // The path stays where it is while the entry is pending.
    if (started != 0U) {
        start_page_fetch(started, started_path, 0);
    }
#endif
    // Answered now (arrived, unavailable, off the web); a requester added
    // to the entry has been moved from, and waits for the arrival.
    if (delivery) {
        (*delivery).deliver(std::move(answer));
    }
}

} // namespace detail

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
        const gui_forms::detail::ProcessLock lock(table.mutex);
        PageFileEntry& entry = kept_entry(table, path);
        entry.refusals += entry.refusals == 0xffffffffU ? 0U : 1U;
        refusals = entry.refusals;
        window = back_off_after(refusals);
        // Its arrival lays the windows out, as a plain request's does.
        entry.plain_waiting = true;
        if (entry.state != EntryState::pending) {
            entry.bytes = HeldBytes{};
            entry.state = EntryState::pending;
            started = entry.id;
            started_path = entry.path.c_str();
        }
    }
    const std::string shown(path);
    const std::string reason(why);
    std::fprintf(stderr, "GUI.Forms: the page file %s is not used (%s, refusal %u); fetched again in %" PRId64 " s.\n",
                 shown.c_str(), reason.c_str(), static_cast<unsigned int>(refusals),
                 static_cast<std::int64_t>(window.count() / 1000));
    // back_off_after never exceeds longest_back_off, which fits the fetch's int.
    static_assert(longest_back_off.count() <= std::numeric_limits<int>::max());
    if (started != 0U) {
        detail::start_page_fetch(started, started_path, static_cast<int>(window.count()));
    }
#else
    static_cast<void>(why);
#endif
}

} // namespace gui_forms
