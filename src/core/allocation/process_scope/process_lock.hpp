#pragma once

// The lock of a structure that outlives any run: a process cache, a
// registry, a ProcessStatic table (docs/user/managed-threads.md, "Process
// scope"). While it is held, every allocation of the holding thread is the
// process heap's (a ProcessMemoryScope, opened before the lock and closed
// after it), so a ManagedThread that fills or grows the structure, its
// values' own allocations included, gives it no memory of its run's arena.
// Use it for every lock of such a structure; its fill and its growth are
// then process scope whatever they allocate through.

#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <stxlib/thread_safety.hpp>
#include <stxlib/threads.hpp>

namespace gui_forms::detail {

class STXLIB_EARLY_EXIT_LOCK STXLIB_SCOPED_CAPABILITY ProcessLock final {
public:
    // The analysis does not follow the member lock: the attributes say what
    // the constructor and destructor do.
    explicit ProcessLock(stxlib::Mutex& mutex) noexcept STXLIB_ACQUIRE(mutex) STXLIB_NO_THREAD_SAFETY_ANALYSIS
        : lock_(mutex) {}
    ~ProcessLock() STXLIB_RELEASE() STXLIB_NO_THREAD_SAFETY_ANALYSIS {}
    ProcessLock(const ProcessLock&) = delete;
    ProcessLock& operator=(const ProcessLock&) = delete;
    ProcessLock(ProcessLock&&) = delete;
    ProcessLock& operator=(ProcessLock&&) = delete;

    // What the lock found (stxlib::ScopedLock): torn when a crashed holder
    // left the structure half-written.
    [[nodiscard]] bool torn() const noexcept { return lock_.torn(); }
    void mark_consistent() noexcept { lock_.mark_consistent(); }
    // The held lock, for a condition wait.
    [[nodiscard]] stxlib::ScopedLock& held() noexcept { return lock_; }

private:
    ProcessMemoryScope scope_{};
    stxlib::ScopedLock lock_;
};

} // namespace gui_forms::detail
