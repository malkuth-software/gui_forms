#pragma once

// The ManagedThread run a drawing handle was made on. Its object is in the
// run's arena, which goes with a killed run, so the handles of a killed run
// answer GD_ERROR_STALE_HANDLE from then on and their objects are never
// touched again (drawing_c_api.cpp, Registry).
//
// HandleRegistry keeps one per sub-surface domain: begin_domain makes it on
// the run's thread, end_domain ends it there, and abandon_domain marks it
// let go (stable/registry/abi_registry.cpp). The drawing registry reads the
// calling thread's when it makes a handle, and the handle's at every use.
// Marking is one atomic store: it takes no lock, so it never waits for a
// run that may hold one for ever.

#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <atomic>
#include <memory>
#include <utility>

namespace gui_drawing::abi {

class DrawingRun final {
public:
    DrawingRun() noexcept {}
    ~DrawingRun() = default;
    DrawingRun(const DrawingRun&) = delete;
    DrawingRun& operator=(const DrawingRun&) = delete;
    DrawingRun(DrawingRun&&) = delete;
    DrawingRun& operator=(DrawingRun&&) = delete;

    // The run of the calling thread, from here to end(). It holds itself:
    // a killed run never reaches end(), so its record is kept for the
    // process, and its thread may read it for as long as it still runs.
    // Throws std::bad_alloc, changing nothing.
    [[nodiscard]] static DrawingRun& begin();

    // The run ended by itself: on its thread, before it returns. Its handles
    // stay valid until released (drawing_c_api.h: any thread may use them),
    // and hold this record for as long.
    void end() noexcept;

    // The run was killed, crashed or let go: on any thread, waiting for
    // nothing.
    void let_go() noexcept { let_go_.store(true, std::memory_order_seq_cst); }
    [[nodiscard]] bool gone() const noexcept {
        const bool result = let_go_.load(std::memory_order_seq_cst);
        return result;
    }

    // The calling thread's run, or null outside one.
    [[nodiscard]] static std::shared_ptr<const DrawingRun> current() noexcept;

private:
    std::atomic<bool> let_go_{false};
    // Written on the run's thread only.
    std::shared_ptr<DrawingRun> held_{};
};

// The calling thread's run. A plain pointer: a thread_local is trivially
// destructible (owner rule 2), and a run's thread may end in its root.
inline thread_local DrawingRun* calling_drawing_run = nullptr;

inline DrawingRun& DrawingRun::begin() {
    std::shared_ptr<DrawingRun> made = gui_forms::detail::make_process_shared<DrawingRun>();
    DrawingRun& run = *made;
    run.held_ = std::move(made);
    calling_drawing_run = &run;
    return run;
}

inline void DrawingRun::end() noexcept {
    calling_drawing_run = nullptr;
    // The last reference may go here: nothing of the run is read after.
    const std::shared_ptr<DrawingRun> last = std::move(held_);
}

inline std::shared_ptr<const DrawingRun> DrawingRun::current() noexcept {
    std::shared_ptr<const DrawingRun> result;
    if (calling_drawing_run != nullptr) {
        result = (*calling_drawing_run).held_;
    }
    return result;
}

} // namespace gui_drawing::abi
