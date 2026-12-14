#include "gui_forms/content/hosted/hosted_document_state.hpp"

#include <stxlib/threads.hpp>

#include <atomic>
#include <cstdint>
#include <string>
#include <utility>

namespace gui_forms {

namespace {

// The process's one document state. The flags are atomics (the hosted
// host's pump reads none of them, but a program's worker may ask
// running_as_hosted_document); the texts are the UI thread's, under the
// mutex for the reader's copy.
struct DocumentState final {
    std::atomic<bool> hosted{false};
    std::atomic<bool> unsaved{false};
    std::atomic<std::uint64_t> generation{0U};
    stxlib::Mutex mutex{};
    std::string name{};
    std::string recovery_path{};
};

DocumentState& document_state() noexcept {
    static DocumentState state{};
    return state;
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

namespace detail {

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
