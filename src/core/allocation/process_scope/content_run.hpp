#pragma once

// The ManagedThread run of a piece of content, for what must know that the
// run was killed: its memory is in the run's arena, which goes with a kill.
// GUI.Drawing's C handles use it: those of a killed run answer
// GD_ERROR_STALE_HANDLE from then on and their objects are never touched
// again (src/abi/drawing_c_api.cpp, Registry).
//
// Each runner of content keeps one per run, begun and ended on the run's
// thread and marked let go wherever the run is lost: ContentWorker
// (../../content/operation/content_worker.cpp), and the C ABI's
// HandleRegistry for a sub-surface domain (begin_domain, end_domain,
// abandon_domain). Marking is one atomic store: it takes no lock, so it
// never waits for a run that may hold one for ever.

#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <atomic>
#include <memory>
#include <utility>

namespace gui_forms::detail {

class ContentRun final {
public:
    ContentRun() noexcept {}
    ~ContentRun() = default;
    ContentRun(const ContentRun&) = delete;
    ContentRun& operator=(const ContentRun&) = delete;
    ContentRun(ContentRun&&) = delete;
    ContentRun& operator=(ContentRun&&) = delete;

    // The run of the calling thread, from here to end(). It holds itself:
    // a killed run never reaches end(), so its record is kept for the
    // process, and its thread may read it for as long as it still runs.
    // Throws std::bad_alloc, changing nothing.
    [[nodiscard]] static std::shared_ptr<ContentRun> begin();

    // The run's content ended by itself: on its thread, before it returns.
    // What the run handed out stays valid, holding this record for as long
    // as it needs it.
    void end() noexcept;

    // The run was killed, crashed or let go: on any thread, waiting for
    // nothing.
    void let_go() noexcept { let_go_.store(true, std::memory_order_seq_cst); }
    [[nodiscard]] bool gone() const noexcept {
        const bool result = let_go_.load(std::memory_order_seq_cst);
        return result;
    }

    // The calling thread's run, or null outside one.
    [[nodiscard]] static std::shared_ptr<const ContentRun> current() noexcept;

private:
    std::atomic<bool> let_go_{false};
    // Written on the run's thread only.
    std::shared_ptr<ContentRun> held_{};
};

// The calling thread's run. A plain pointer: a thread_local is trivially
// destructible (owner rule 2), and a run's thread may end in its root.
inline thread_local ContentRun* calling_content_run = nullptr;

inline std::shared_ptr<ContentRun> ContentRun::begin() {
    std::shared_ptr<ContentRun> made = make_process_shared<ContentRun>();
    (*made).held_ = made;
    calling_content_run = made.get();
    return made;
}

inline void ContentRun::end() noexcept {
    calling_content_run = nullptr;
    // The last reference may go here: nothing of the run is read after.
    const std::shared_ptr<ContentRun> last = std::move(held_);
}

inline std::shared_ptr<const ContentRun> ContentRun::current() noexcept {
    std::shared_ptr<const ContentRun> result;
    if (calling_content_run != nullptr) {
        result = (*calling_content_run).held_;
    }
    return result;
}

} // namespace gui_forms::detail
