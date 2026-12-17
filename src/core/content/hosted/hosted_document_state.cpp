#include "gui_forms/content/hosted/hosted_document_state.hpp"

#include "gui_forms/detail/process_static.hpp"
#include "../../../platform/library_files.hpp"

#include <stxlib/casts.hpp>
#include <stxlib/files.hpp>
#include <stxlib/threads.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <string>
#include <type_traits>
#include <utility>

namespace gui_forms {

namespace {

// The largest recovery copy read back: a document's state, not its media.
constexpr std::size_t maximum_recovery_bytes = std::size_t{256} * 1024U * 1024U;

// The process's one document state. The flags are atomics (the hosted
// host's pump reads none of them, but a program's worker may ask
// running_as_hosted_document); the texts are the UI thread's, under the
// mutex for the reader's copy.
struct DocumentState final {
    std::atomic<bool> hosted{false};
    std::atomic<bool> unsaved{false};
    std::atomic<std::uint64_t> generation{0U};
    // Counts changes (note_hosted_document_change).
    std::atomic<std::uint64_t> changes{0U};
    stxlib::Mutex mutex{};
    std::string name{};
    std::string recovery_path{};
    // The UI thread's: the writer, and what was last written.
    HostedRecoveryWriter writer{};
    void* writer_context{};
    std::uint64_t written_changes{};
    bool copy_written{};
    std::chrono::steady_clock::time_point last_write{};
};

std::filesystem::path utf8_path(const std::string& text) {
    const std::u8string spelled(text.begin(), text.end());
    std::filesystem::path path(spelled);
    return path;
}

// Writes the copy through STXlib's replace (a temporary file beside it,
// flushed, renamed over the last one), so a crash mid-write leaves the last
// whole copy. A failure leaves the last.
bool write_copy(const std::string& path, const std::string& contents) {
    const stxlib::OperationResult<stxlib::Path> target = platform::stxlib_path(utf8_path(path));
    if (target.failed()) {
        return false;
    }
    const stxlib::View<stxlib::Byte> bytes(stxlib::byte_view<const stxlib::Byte>(contents.data()),
                                           static_cast<stxlib::usize>(contents.size()));
    const stxlib::OperationStatus written = stxlib::write_file(*target.value(), bytes, stxlib::Durability::ordered);
    return written.succeeded();
}

// Built once and never destroyed: a worker may still ask at exit.
using HeldDocumentState = detail::ProcessStatic<DocumentState>;
static_assert(std::is_trivially_destructible_v<HeldDocumentState>);

DocumentState& document_state() noexcept {
    static const HeldDocumentState state{};
    return state.get();
}

} // namespace

bool running_as_hosted_document() noexcept {
    const bool hosted = document_state().hosted.load(std::memory_order_acquire);
    return hosted;
}

void set_hosted_document_unsaved(bool unsaved) noexcept {
    DocumentState& state = document_state();
    if (state.unsaved.exchange(unsaved, std::memory_order_acq_rel) != unsaved) {
        state.generation.fetch_add(1U, std::memory_order_acq_rel);
    }
}

bool hosted_document_unsaved() noexcept {
    const bool unsaved = document_state().unsaved.load(std::memory_order_acquire);
    return unsaved;
}

std::string hosted_document_name() {
    DocumentState& state = document_state();
    const stxlib::ScopedLock lock(state.mutex);
    std::string name = state.name;
    return name;
}

std::string hosted_document_recovery_path() {
    DocumentState& state = document_state();
    const stxlib::ScopedLock lock(state.mutex);
    std::string path = state.recovery_path;
    return path;
}

void set_hosted_recovery_writer(HostedRecoveryWriter writer, void* context) noexcept {
    DocumentState& state = document_state();
    state.writer = writer;
    state.writer_context = context;
}

void note_hosted_document_change() noexcept {
    DocumentState& state = document_state();
    state.changes.fetch_add(1U, std::memory_order_acq_rel);
    set_hosted_document_unsaved(true);
}

bool read_hosted_recovery(std::string& contents) {
    const std::string path = hosted_document_recovery_path();
    if (path.empty()) {
        return false;
    }
    const stxlib::OperationResult<stxlib::Buffer<stxlib::Byte>> read =
        platform::read_whole_file(utf8_path(path), maximum_recovery_bytes);
    if (read.failed()) {
        return false;
    }
    const stxlib::View<stxlib::Byte> view = (*read.value()).view();
    contents.assign(stxlib::byte_view<const char>(view.data()), static_cast<std::size_t>(view.count()));
    return true;
}

void discard_hosted_recovery() noexcept {
    // The edge of a noexcept call: a path that cannot be built is no copy.
    try {
        const std::string path = hosted_document_recovery_path();
        if (path.empty()) {
            return;
        }
        static_cast<void>(platform::remove_file(utf8_path(path)));
        document_state().copy_written = false;
    } catch (const std::exception&) {
        return;
    }
}

namespace detail {

void settle_hosted_recovery(bool final_copy) {
    DocumentState& state = document_state();
    const std::string path = hosted_document_recovery_path();
    if (path.empty() || state.writer == nullptr) {
        return;
    }
    const bool unsaved = state.unsaved.load(std::memory_order_acquire);
    if (!unsaved) {
        if (state.copy_written) {
            discard_hosted_recovery();
        }
        return;
    }
    const std::uint64_t changes = state.changes.load(std::memory_order_acquire);
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    const bool changed = changes != state.written_changes || !state.copy_written;
    const bool due = !state.copy_written || now - state.last_write >= hosted_recovery_interval;
    if (!changed || (!due && !final_copy)) {
        return;
    }
    std::string contents{};
    state.writer(state.writer_context, contents);
    if (write_copy(path, contents)) {
        state.written_changes = changes;
        state.copy_written = true;
        state.last_write = now;
    }
}

void note_hosted_document(std::string name, std::string recovery_path) {
    DocumentState& state = document_state();
    {
        const stxlib::ScopedLock lock(state.mutex);
        state.name = std::move(name);
        state.recovery_path = std::move(recovery_path);
    }
    state.hosted.store(true, std::memory_order_release);
}

std::uint64_t hosted_document_state_generation() noexcept {
    const std::uint64_t generation = document_state().generation.load(std::memory_order_acquire);
    return generation;
}

} // namespace detail

} // namespace gui_forms
