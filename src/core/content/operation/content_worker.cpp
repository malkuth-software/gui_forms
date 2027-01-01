#include "gui_forms/content/operation/content_operation.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "../../allocation/process_scope/content_run.hpp"
#include "../channel/content_channel.hpp"
#include "../../failure/proven_calls.hpp"
#include "../execution/library_thread_key.hpp"
#include "../execution/managed_run.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <stxlib/clocks.hpp>
#include <stxlib/error.hpp>
#include <stxlib/managed_thread.hpp>
#include <stxlib/result.hpp>
#include <stxlib/stop_token.hpp>
#include <stxlib/threads.hpp>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <new>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace gui_forms {

namespace detail {

// What a worker's thread shares with its owner. The thread holds it by
// shared ownership, so an abandoned thread keeps it (and the program and the
// channel in it) alive after the owner is gone. `program` is touched only by
// the worker's thread once it starts; everything below `mutex` is guarded by
// it, and `finished` is signalled when `done` is set.
struct ContentWorkerShared final {
    std::unique_ptr<ContentProgram> program{};
    ContentFrameSink sink{};
    std::shared_ptr<ContentChannel> channel{};
    mutable stxlib::Mutex mutex{};
    stxlib::ConditionVariable finished{};
    bool done{};
    bool abandoned{};
    // abandon() moved the thread's start block under abandoned_worker_root
    // (the thread then frees it through the root).
    bool start_in_root{};
    ContentWorkerState state{ContentWorkerState::running};
    std::string failure{};
    // On a ManagedThread: the owner's stop or abandon condemned the run
    // (its end is the owner's to report, never noticed).
    bool condemned_by_owner{};
    // On a ManagedThread, from the run's start (begin_content_run): marked
    // let go by whatever ends the run but its own return.
    std::shared_ptr<ContentRun> run{};
};

// What a worker's thread starts from and owns: the worker's shared state.
// Made by ContentWorker's constructor and handed to the thread when it
// starts (a refused start frees it at once). From then on it belongs to the
// thread, which frees it when it returns, except while the worker is
// abandoned: abandon() moves it under abandoned_worker_root, and the
// returning thread takes it out of the root and frees it there.
struct ContentWorkerStart final : public LibraryAllocated {
    std::shared_ptr<detail::ContentWorkerShared> shared{};
    // On a ManagedThread the root's hook frees the block, never the run.
    bool managed{};
    // The context the program runs with, for the length of run: here, not
    // in the run's frames, so that a kill (which skips those frames) leaves
    // no count of the sink, and so of the channel and its LiveSurface, that
    // nothing gives back. The block's owner destroys it with the block.
    std::optional<ContentContext> context{};
};

// The thread a worker runs on: an STXlib thread (stxlib::Thread, the
// standard augmentation) on every host, so the only state the thread holds
// is ours and STXlib's (its start block and STXlib's thread state, both
// released when it returns; std::thread's runtime would add a per-thread
// record that only the thread's own storage refers to, which a leak checker
// reports for a thread abandoned until exit). STXlib ends the thread's
// records on the thread when its body ends (stxlib/threads.hpp, "Thread
// records"). `joinable` is true from a successful start until the thread is
// joined or abandoned. `start` observes the thread's start block, which the
// thread owns (or the root, once abandoned); read by the owner only under
// the shared state's mutex while the thread has not set done.
struct ContentWorkerThread final : public LibraryAllocated {
    stxlib::Thread thread{};
    ContentWorkerStart* start{};
    bool joinable{};
    // The program's choice (ContentProgram::execution): a ManagedThread
    // runs it in place of `thread`, never joined or abandoned, and is
    // condemned at a stop past its grace.
    bool managed_run{};
    stxlib::ManagedThread managed{};
};

} // namespace detail

namespace {

using detail::ContentWorkerStart;

// stop's wait predicate, under the worker's mutex: the thread set done.
bool worker_done(const void* const context) noexcept {
    const detail::ContentWorkerShared& shared = *static_cast<const detail::ContentWorkerShared*>(context);
    return shared.done;
}

// Threads abandoned and still running, process-wide. A constant-initialized
// atomic of a trivial type: no destructor runs at exit, so an abandoned
// thread that ends during static destruction may still decrement it.
std::atomic<std::uint64_t> abandoned_worker_count{0U};

// The abandoned workers' start blocks, their threads still running: a
// process-lifetime root, created on first use and deliberately never
// destroyed or freed. An abandoned thread is left to the operating system,
// which reclaims it, its start block and its program at process exit (the
// answer STXlib gives for a record never released). Holding each start
// block here keeps all the thread owns reachable from a named root, so a
// leak checker sees the abandonment as the deliberate ownership it is
// rather than lost memory. The vector and its mutex live in the leaked
// object, so threads that end during static destruction still find them.
struct AbandonedWorkerRoot final {
    stxlib::Mutex mutex{};
    std::vector<std::unique_ptr<ContentWorkerStart>> starts{};
};

// Built once behind the fail-fast gate: running out of memory for it is a
// defect, and the accessor is noexcept.
// Built in place on the first call and never destroyed (process_static.hpp);
// the caller's gate covers the build, where only memory can fail.
using HeldAbandonedWorkerRoot = gui_forms::detail::ProcessStatic<AbandonedWorkerRoot>;
static_assert(std::is_trivially_destructible_v<HeldAbandonedWorkerRoot>);

AbandonedWorkerRoot* make_abandoned_worker_root() {
    static const HeldAbandonedWorkerRoot held{};
    return &held.get();
}

AbandonedWorkerRoot& abandoned_worker_root() noexcept {
    static AbandonedWorkerRoot* const root =
        detail::call_failing_fast("content_worker.abandoned_root", &make_abandoned_worker_root);
    return *root;
}

// Moves an abandoned worker's start block under the root. Returns false,
// leaving it with its thread, when the root cannot grow; the block is never
// freed here.
bool keep_abandoned_start(ContentWorkerStart* start) noexcept {
    AbandonedWorkerRoot& root = abandoned_worker_root();
    const stxlib::ScopedLock lock(root.mutex);
    try {
        root.starts.reserve(root.starts.size() + 1U);
    } catch (const std::exception&) {
        return false;
    }
    // Within the reserved capacity: no reallocation, nothing throws.
    push_within_capacity(root.starts, std::unique_ptr<ContentWorkerStart>(start), "content_worker.keep_abandoned");
    return true;
}

struct SameStart final {
    const ContentWorkerStart* start{};
    bool operator()(const std::unique_ptr<ContentWorkerStart>& held) const noexcept {
        return held.get() == start;
    }
};

// Takes a returning abandoned thread's start block out of the root and
// frees it.
void release_abandoned_start(const ContentWorkerStart* start) noexcept {
    std::unique_ptr<ContentWorkerStart> released{};
    {
        AbandonedWorkerRoot& root = abandoned_worker_root();
        const stxlib::ScopedLock lock(root.mutex);
        const std::vector<std::unique_ptr<ContentWorkerStart>>::iterator found =
            std::find_if(root.starts.begin(), root.starts.end(), SameStart{start});
        if (found != root.starts.end()) {
            released = std::move(*found);
            root.starts.erase(found);
        }
    }
    // Freed outside the root's lock.
    released.reset();
}

// Tells the surface's listener that the worker ended; false when the notice
// could not be posted (an allocation), which the surface's next check
// covers.
bool post_content_notice(detail::ContentChannel& channel) noexcept {
    try {
        detail::notify_content_listener(channel);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// The managed run's record, begun on the run's thread before the program
// runs. A run its owner killed first is let go from the start.
void begin_content_run(detail::ContentWorkerShared& shared) {
    const std::shared_ptr<detail::ContentRun> run = detail::ContentRun::begin();
    const stxlib::ScopedLock lock(shared.mutex);
    shared.run = run;
    if (shared.state != ContentWorkerState::running) {
        (*run).let_go();
    }
}

// The run was killed, crashed or let go: what it made is gone or may go at
// any time. The caller holds the worker's mutex. Nothing before the run
// began, or on a GUI.Forms thread, whose memory is the process heap's.
void let_go_content_run_locked(const detail::ContentWorkerShared& shared) noexcept {
    if (shared.run) {
        (*shared.run).let_go();
    }
}

// The program returned and is destroyed: the record ends on the run's
// thread. The worker keeps it, for a kill that finds the run before its
// thread has returned (content_worker_reclaimed).
void end_content_run(detail::ContentWorkerShared& shared) noexcept {
    std::shared_ptr<detail::ContentRun> run;
    {
        const stxlib::ScopedLock lock(shared.mutex);
        run = shared.run;
    }
    if (run) {
        (*run).end();
    }
}

// The worker thread's body: runs the program, destroys it on this thread,
// then records the outcome and signals. An abandoned worker's outcome is not
// recorded (its owner already reported abandoned); it only leaves the count.
// Frees `start` last, through the root when the worker was abandoned and its
// block is there.
void run_content_worker(ContentWorkerStart* start) noexcept {
    // On a thread, kept by this frame: the start block may be freed before
    // the end. On a ManagedThread the block outlives the run (the root's
    // hook frees it), and this frame holds no count: a kill skips it, and a
    // count held here would keep the shared state, the channel and its
    // buffers for the process's life.
    std::shared_ptr<detail::ContentWorkerShared> held{};
    if (!(*start).managed) {
        held = (*start).shared;
    }
    detail::ContentWorkerShared& shared = *(*start).shared;
    ContentWorkerState outcome = ContentWorkerState::finished;
    std::string failure{};
    // Exceptions end at this boundary: they never cross into the owner's
    // thread, and a thread's entry would terminate the process on one.
    try {
        if ((*start).managed) {
            begin_content_run(shared);
        }
        (*start).context.emplace(shared.sink);
        (*shared.program).run(*(*start).context);
    } catch (const std::exception& error) {
        outcome = ContentWorkerState::failed;
        keep_failure_message(failure, error.what());
    } catch (...) {
        outcome = ContentWorkerState::failed;
        keep_failure_message(failure, "the content program threw a value that is not a std::exception");
    }
    // Valid for the length of run only (ContentContext).
    (*start).context.reset();
    // The program's destructor runs here, inside the bounded wait.
    shared.program.reset();
    end_content_run(shared);
    // The outcome reaches the owner: the process heap's on a ManagedThread
    // (content_execution.hpp).
    const stxlib::ProcessHeapScope process_heap;
    bool abandoned = false;
    bool start_in_root = false;
    {
        const stxlib::ScopedLock lock(shared.mutex);
        shared.done = true;
        abandoned = shared.abandoned;
        start_in_root = shared.start_in_root;
        if (!abandoned) {
            shared.state = outcome;
            // Copied into the process heap; a copy that cannot allocate
            // leaves the failure without its text.
            keep_failure_message(shared.failure, failure.c_str());
        }
    }
    shared.finished.notify_all();
    if ((*start).managed) {
        // Freed by the root's hook (content_worker_reclaimed).
    } else if (start_in_root) {
        release_abandoned_start(start);
    } else {
        std::unique_ptr<ContentWorkerStart> owned(start);
        owned.reset();
    }
    if (abandoned) {
        abandoned_worker_count.fetch_sub(1U, std::memory_order_acq_rel);
        return;
    }
    // Tells the surface without waiting for its next check. A notice that
    // cannot be posted is not an error: the check finds the state.
    static_cast<void>(post_content_notice(*shared.channel));
}

// The STXlib thread's body: runs the worker on its start block (which it
// owns from here). STXlib's stop signal is not used: a stop reaches the
// program through its channel (request_content_stop).
void content_worker_thread_main(const stxlib::StopSignal& stop, void* argument) noexcept {
    static_cast<void>(stop);
    run_content_worker(static_cast<ContentWorkerStart*>(argument));
}

// The ManagedThread's body: runs the worker as a thread does.
void content_worker_managed_main(const stxlib::StopSignal& stop, void* argument) noexcept {
    static_cast<void>(stop);
    run_content_worker(static_cast<ContentWorkerStart*>(argument));
}

// The ManagedThread root's hook: on the run's thread (or the supervisor's),
// with every allocation the process heap's. A run that ended by itself set
// done; one cut before that was killed or crashed: its program is leaked
// with the arena (no destructor of it runs), the end recorded, and the
// surface told unless the owner's stop or abandon asked for it. Frees the
// start block last.
void content_worker_reclaimed(void* const context, const stxlib::ManagedThreadState state) noexcept {
    std::unique_ptr<ContentWorkerStart> start(static_cast<ContentWorkerStart*>(context));
    const std::shared_ptr<detail::ContentWorkerShared> held = (*start).shared;
    detail::ContentWorkerShared& shared = *held;
    bool notice = false;
    {
        const stxlib::ScopedLock lock(shared.mutex);
        // Any end but the entry's return takes the arena with it, one that
        // found the thread between done and its return included.
        if (state != stxlib::ManagedThreadState::ended) {
            let_go_content_run_locked(shared);
        }
        if (!shared.done) {
            static_cast<void>(shared.program.release());
            shared.done = true;
            if (state == stxlib::ManagedThreadState::crashed) {
                shared.state = ContentWorkerState::crashed;
                keep_failure_message(shared.failure,
                                     "the content program crashed (ContentWorker::managed_diagnostics)");
            } else {
                shared.state = ContentWorkerState::killed;
            }
            notice = !shared.condemned_by_owner;
        }
    }
    shared.finished.notify_all();
    if (notice) {
        static_cast<void>(post_content_notice(*shared.channel));
    }
}

// Gives a started thread up: it runs until its code returns or the process
// exits, and STXlib releases its thread state when it returns.
void detach_thread(detail::ContentWorkerThread& thread) noexcept {
    if (!thread.joinable) {
        return;
    }
    thread.joinable = false;
    static_cast<void>(thread.thread.abandon());
}

// Joins a started thread. A join STXlib refuses (only a thread joining
// itself, which a content program cannot do through its own worker) gives
// the thread up instead.
void join_thread(detail::ContentWorkerThread& thread) noexcept {
    if (!thread.joinable) {
        return;
    }
    const stxlib::JoinResult joined = thread.thread.join();
    if (joined == stxlib::JoinResult::joined) {
        thread.joinable = false;
        return;
    }
    detach_thread(thread);
}

} // namespace

std::string_view content_worker_state_name(ContentWorkerState state) noexcept {
    switch (state) {
    case ContentWorkerState::running: return "running";
    case ContentWorkerState::finished: return "finished";
    case ContentWorkerState::failed: return "failed";
    case ContentWorkerState::abandoned: return "abandoned";
    case ContentWorkerState::killed: return "killed";
    case ContentWorkerState::crashed: return "crashed";
    }
    return "unknown";
}

std::uint64_t abandoned_content_workers() noexcept {
    const std::uint64_t count = abandoned_worker_count.load(std::memory_order_acquire);
    return count;
}

ContentExecution ContentProgram::execution() const {
    const ContentExecution result = ContentExecution::managed_thread();
    return result;
}

const detail::LibraryThreadKey* ContentProgram::library_thread_key() const noexcept { return nullptr; }

ContentContext::ContentContext(ContentFrameSink sink) noexcept : sink_(std::move(sink)) {}

stxlib::StopToken ContentContext::stop_token() const noexcept {
    stxlib::StopToken token = sink_.stop_token();
    return token;
}

bool ContentContext::stop_requested() const noexcept {
    const bool result = sink_.stop_requested();
    return result;
}

ContentRequest ContentContext::wait_for_request(std::uint64_t seen_generation, std::chrono::milliseconds timeout) const {
    const ContentRequest result = sink_.wait_for_request(seen_generation, timeout);
    return result;
}

ContentWorker::ContentWorker(std::unique_ptr<ContentProgram> program, ContentFrameSink sink) {
    if (!program) {
        throw std::invalid_argument("ContentWorker needs a program");
    }
    std::shared_ptr<detail::ContentChannel> channel = detail::ContentSinkAccess::channel(sink);
    if (!channel) {
        throw std::invalid_argument("ContentWorker needs an open sink");
    }
    // The program's type chooses its thread (content_execution.hpp), read
    // before it moves.
    const ContentExecution execution = (*program).execution();
    const ContentThread chosen = detail::chosen_thread(execution, (*program).library_thread_key());
    shared_ = gui_forms::detail::make_library_shared<detail::ContentWorkerShared>();
    (*shared_).program = std::move(program);
    (*shared_).sink = std::move(sink);
    (*shared_).channel = std::move(channel);
    thread_ = std::make_unique<detail::ContentWorkerThread>();
    // std::system_error escapes when the system refuses a GUI.Forms thread
    // (std::bad_alloc when STXlib's allocator is exhausted); the program is
    // released with shared_ then. A refused ManagedThread start is the
    // program's failure instead, below.
    std::unique_ptr<ContentWorkerStart> start = std::make_unique<ContentWorkerStart>();
    (*start).shared = shared_;
    if (chosen == ContentThread::managed_thread) {
        (*start).managed = true;
        (*thread_).managed_run = true;
        (*thread_).managed.set_reclaimed(&content_worker_reclaimed);
        const std::string refused =
            detail::start_managed_run((*thread_).managed, &content_worker_managed_main, start.get(),
                                      execution.budget(), "ContentWorker could not start its ManagedThread");
        if (!refused.empty()) {
            // Nothing ran: recorded as a program that failed, and told as
            // its end is (run_content_worker). The start block goes here.
            {
                const stxlib::ScopedLock lock((*shared_).mutex);
                (*shared_).done = true;
                (*shared_).state = ContentWorkerState::failed;
                (*shared_).failure.assign(refused.data(), refused.size());
            }
            (*shared_).finished.notify_all();
            static_cast<void>(post_content_notice(*(*shared_).channel));
            return;
        }
        // The run, then its root's hook, own the start block from here.
        (*thread_).start = start.release();
        return;
    }
    stxlib::OperationResult<stxlib::Thread> started = stxlib::Thread::start(&content_worker_thread_main, start.get());
    if (started.failed()) {
        // The thread never ran: the start block is still ours, freed here.
        if ((*started.error()).kind() == stxlib::ErrorKind::out_of_memory) {
            throw std::bad_alloc();
        }
        throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again),
                                "ContentWorker could not start its thread");
    }
    (*thread_).thread = static_cast<stxlib::OperationResult<stxlib::Thread>&&>(started).take_value();
    // The thread owns the start block from here (run_content_worker).
    (*thread_).start = start.release();
    (*thread_).joinable = true;
}

ContentWorker::~ContentWorker() {
    static_cast<void>(stop(default_content_termination_grace));
}

void ContentWorker::request_stop() noexcept {
    if (!shared_) {
        return;
    }
    detail::request_content_stop(*(*shared_).channel);
}

bool ContentWorker::done() const noexcept {
    if (!shared_) {
        return true;
    }
    const stxlib::ScopedLock lock((*shared_).mutex);
    const bool result = (*shared_).done;
    return result;
}

bool ContentWorker::join_if_done() noexcept {
    if (thread_ && (*thread_).managed_run) {
        // Never joined: done is the run's end (or its reclaim).
        const bool result = done();
        return result;
    }
    if (!thread_ || !(*thread_).joinable) {
        return true;
    }
    if (!done()) {
        return false;
    }
    // The thread has set done and returns without taking another lock (a
    // worker abandoned meanwhile takes the root's, briefly), so the join
    // waits only for its return.
    join_thread(*thread_);
    return true;
}

bool ContentWorker::condemned_by_owner() const noexcept {
    const stxlib::ScopedLock lock((*shared_).mutex);
    const bool result = (*shared_).condemned_by_owner;
    return result;
}

void ContentWorker::kill() noexcept {
    {
        const stxlib::ScopedLock lock((*shared_).mutex);
        // An end already recorded (a let-go crash or kill) is kept.
        if ((*shared_).done || (*shared_).state != ContentWorkerState::running) {
            return;
        }
        (*shared_).condemned_by_owner = true;
        (*shared_).state = ContentWorkerState::killed;
        let_go_content_run_locked(*shared_);
    }
    // Nothing the run does from now on reaches what the interface reads,
    // whether the preempt lands at once or the run is out of reach a while.
    detail::revoke_content_channel(*(*shared_).channel);
    (*thread_).managed.condemn();
}

void ContentWorker::abandon() noexcept {
    if (shared_ && thread_ && (*thread_).managed_run) {
        kill();
        return;
    }
    if (!shared_ || !thread_ || !(*thread_).joinable) {
        return;
    }
    {
        const stxlib::ScopedLock lock((*shared_).mutex);
        if (!(*shared_).done) {
            (*shared_).abandoned = true;
            (*shared_).state = ContentWorkerState::abandoned;
            abandoned_worker_count.fetch_add(1U, std::memory_order_acq_rel);
            // Left to the operating system under a named root: the thread's
            // start block moves under abandoned_worker_root. Done under the
            // worker's mutex, so the thread, which reads start_in_root under
            // it after setting done, frees the block through the root only
            // after it was put there, and itself otherwise. Lock order: the
            // worker's mutex, then the root's; the thread never holds both.
            ContentWorkerStart* const start = (*thread_).start;
            (*shared_).start_in_root = keep_abandoned_start(start);
        }
    }
    if (join_if_done()) {
        return;
    }
    // Nothing the thread does from now on reaches what the interface reads.
    detail::revoke_content_channel(*(*shared_).channel);
    detach_thread(*thread_);
}

ContentWorkerState ContentWorker::stop(std::chrono::milliseconds grace) noexcept {
    if (!shared_) {
        return ContentWorkerState::finished;
    }
    // A managed run already at an end (crashed or killed, let go by STXlib
    // or by an earlier stop): nothing to wait for or change.
    if (thread_ && (*thread_).managed_run) {
        const ContentWorkerState seen = state();
        if (seen == ContentWorkerState::crashed || seen == ContentWorkerState::killed) {
            return seen;
        }
    }
    request_stop();
    if (thread_ && (*thread_).managed_run && !done() && !condemned_by_owner()) {
        const std::chrono::milliseconds bounded =
            std::clamp(grace, std::chrono::milliseconds(0), maximum_content_termination_grace);
        {
            stxlib::ScopedLock lock((*shared_).mutex);
            static_cast<void>((*shared_).finished.wait_for(lock, &worker_done, shared_.get(),
                                                           stxlib::Duration::milliseconds(bounded.count())));
        }
        kill();
    } else if (thread_ && (*thread_).joinable) {
        const std::chrono::milliseconds bounded =
            std::clamp(grace, std::chrono::milliseconds(0), maximum_content_termination_grace);
        {
            stxlib::ScopedLock lock((*shared_).mutex);
            static_cast<void>((*shared_).finished.wait_for(lock, &worker_done, shared_.get(),
                                                           stxlib::Duration::milliseconds(bounded.count())));
        }
        if (!join_if_done()) {
            abandon();
        }
    }
    if (thread_ && (*thread_).managed_run && done() && !condemned_by_owner()) {
        // The program ended by itself: the run has only to return.
        (*thread_).managed.await_end();
    }
    const ContentWorkerState result = state();
    return result;
}

// A managed run STXlib let go unreclaimed (abandoned outside a safe point,
// or crashed) is ended here, at the owner's first look: killed or crashed,
// its channel revoked, as kill() does. Its root's hook, if it ever runs,
// finds the end recorded.
ContentWorkerState ContentWorker::state() const noexcept {
    if (!shared_) {
        return ContentWorkerState::finished;
    }
    const detail::ManagedLetGo let_go = thread_ && (*thread_).managed_run ? detail::managed_let_go((*thread_).managed)
                                                                          : detail::ManagedLetGo::no;
    bool revoke = false;
    ContentWorkerState result = ContentWorkerState::running;
    {
        const stxlib::ScopedLock lock((*shared_).mutex);
        if (let_go != detail::ManagedLetGo::no && !(*shared_).done &&
            (*shared_).state == ContentWorkerState::running) {
            if (let_go == detail::ManagedLetGo::crashed) {
                (*shared_).state = ContentWorkerState::crashed;
                keep_failure_message((*shared_).failure,
                                     "the content program crashed (ContentWorker::managed_diagnostics)");
            } else {
                (*shared_).state = ContentWorkerState::killed;
            }
            let_go_content_run_locked(*shared_);
            revoke = true;
        }
        result = (*shared_).state;
    }
    if (revoke) {
        detail::revoke_content_channel(*(*shared_).channel);
    }
    return result;
}

stxlib::ManagedThreadDiagnostics ContentWorker::managed_diagnostics() const noexcept {
    if (!thread_) {
        const stxlib::ManagedThreadDiagnostics none{};
        return none;
    }
    const stxlib::ManagedThreadDiagnostics result = (*thread_).managed.diagnostics();
    return result;
}

std::string ContentWorker::failure() const {
    if (!shared_) {
        return std::string{};
    }
    const stxlib::ScopedLock lock((*shared_).mutex);
    std::string result = (*shared_).failure;
    return result;
}

} // namespace gui_forms
