#ifndef GUI_FORMS_CORE_THREADING_START_THREAD_HPP
#define GUI_FORMS_CORE_THREADING_START_THREAD_HPP

// Starting a library thread on STXlib (stxlib/threads.hpp; the shield,
// 2026-11-22: every thread GUI.Forms starts is an stxlib::Thread). The
// thread ends its STXlib thread records itself when its entry returns
// (threads.hpp, "Thread records"), so an entry needs no ThreadRecordsEnd.
//
// start_library_thread fails as std::thread's constructor did, so callers
// keep their documented failures: std::bad_alloc when STXlib's allocator is
// exhausted, std::system_error (resource_unavailable_try_again) when the
// host refuses the thread. A started thread's entry must not throw (it is
// noexcept: an escaping exception ends the process, as it did from a
// std::thread's function).
//
// STXlib's record of the thread is process scope: the thread reads it until it
// ends, which a ManagedThread run that starts one does not wait for.

#include "../failure/fail_fast.hpp"
#include "gui_forms/threading/process_memory_scope.hpp"

#include <stxlib/error.hpp>
#include <stxlib/result.hpp>
#include <stxlib/threads.hpp>

#include <new>
#include <system_error>

namespace gui_forms::detail {

[[nodiscard]] inline stxlib::Thread start_library_thread(const stxlib::Thread::Entry entry, void* const context,
                                                         const char* const what) {
    const ProcessMemoryScope process;
    stxlib::OperationResult<stxlib::Thread> started = stxlib::Thread::start(entry, context);
    if (started.failed()) {
        if ((*started.error()).kind() == stxlib::ErrorKind::out_of_memory) {
            throw std::bad_alloc();
        }
        throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again), what);
    }
    stxlib::Thread thread = static_cast<stxlib::OperationResult<stxlib::Thread>&&>(started).take_value();
    return thread;
}

// Joins `thread` when it is running; an empty or joined thread is left.
// A thread joining itself is a defect (std::thread::join's deadlock error
// was): it fails fast at "thread.join" (STXC-CPP-6), so the destructors that
// join their worker stay noexcept (STXC A5, class (b)).
inline void join_library_thread(stxlib::Thread& thread) noexcept {
    if (!thread.identity().present()) {
        return;
    }
    const stxlib::JoinResult joined = thread.join();
    if (joined == stxlib::JoinResult::self_join) {
        detail::fail_fast("thread.join", "a library thread cannot join itself");
    }
}

} // namespace gui_forms::detail

#endif
