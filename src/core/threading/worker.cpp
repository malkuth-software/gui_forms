// gui_forms::AtomicThreadPool and gui_forms::Worker (gui_forms/threading.hpp)
// over STXlib's standard augmentation (owner, 2026-11-16: worker threads and
// the atomic pool live in STXlib): stxlib::AtomicPool, the owner's
// threadpool_atomic_fast algorithm with its claim sizes, memory orders and
// lock order (stxlib/thread_pool.hpp), and stxlib::Thread
// (stxlib/threads.hpp). The C copy GUI.Forms kept under
// src/core/threading/atomic_pool/ is gone; this file keeps GUI.Forms'
// throwing interface over STXlib's results.
//
// Thread records: every STXlib thread, pool workers included, ends its
// STXlib thread records on the thread when its body ends (threads.hpp,
// "Thread records"), outside the loader lock a Windows thread's exit runs
// under, as gui_forms_atomic_pool_thread_ending did here before.

#include "gui_forms/threading.hpp"
#include "gui_forms/detail/lifetime_attributes.hpp"
#include "gui_forms/detail/process_static.hpp"


#include <stxlib/error.hpp>
#include <stxlib/fail_fast.hpp>
#include <stxlib/require.hpp>
#include <stxlib/result.hpp>
#include <stxlib/text_view.hpp>
#include <stxlib/thread_pool.hpp>
#include <stxlib/threads.hpp>
#include <stxlib/types.hpp>
#include <stxlib/view.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace gui_forms {

void CancellationFlag::request() noexcept {
    requested_.store(true, std::memory_order_release);
}

bool CancellationFlag::requested() const noexcept {
    const bool result = requested_.load(std::memory_order_acquire);
    return result;
}

namespace {

// STXlib's refusal as GUI.Forms' exception: exhaustion as std::bad_alloc,
// anything else as std::runtime_error naming the operation and the record's
// code. A null record throws nothing.
void throw_failure(const stxlib::ErrorRecord* const record) {
    if (record == nullptr) {
        return;
    }
    const stxlib::ErrorRecord& failure = *record;
    if (failure.kind() == stxlib::ErrorKind::out_of_memory) {
        throw std::bad_alloc();
    }
    const stxlib::TextView operation = failure.operation().name();
    std::string message = "atomic pool operation failed: ";
    message.append(operation.data(), static_cast<std::size_t>(operation.count()));
    message.append(" (code ");
    message.append(std::to_string(failure.code()));
    message.append(")");
    throw std::runtime_error(message);
}

void check_status(const stxlib::OperationStatus& status) {
    if (!status.failed()) {
        return;
    }
    throw_failure(status.error());
}

} // namespace

// The pool and the reusable task table run hands it. `running` is true while
// run is inside the pool on the owner's thread, so a task run on the caller
// that calls run again is refused here (logic_error) before STXlib would end
// the process for it (PoolFailure::batch_still_open).
struct AtomicThreadPool::State final {
    stxlib::AtomicPool pool{};
    std::vector<stxlib::PoolTask> tasks{};
    bool running{false};
};

AtomicThreadPool::AtomicThreadPool(const std::uint32_t threads) : state_(std::make_unique<State>()) {
    stxlib::OperationResult<stxlib::AtomicPool> created = stxlib::AtomicPool::create(threads);
    if (created.failed()) {
        throw_failure(created.error());
    }
    (*state_).pool = static_cast<stxlib::OperationResult<stxlib::AtomicPool>&&>(created).take_value();
}

AtomicThreadPool::~AtomicThreadPool() = default;

std::uint32_t AtomicThreadPool::thread_count() const noexcept {
    const State& state = *state_;
    const std::uint32_t result = state.pool.thread_count();
    return result;
}

namespace {

// A batch checked and laid into `tasks` (State::tasks), as STXlib takes it;
// throws as run documents.
stxlib::View<stxlib::PoolTask> lay_batch(std::vector<stxlib::PoolTask>& table GUI_FORMS_LIFETIMEBOUND, const bool running,
                                         const bool on_worker, const std::span<const AtomicTask> tasks) {
    if (tasks.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::length_error("atomic pool batch exceeds uint32_t");
    }
    for (const AtomicTask& task : tasks) {
        if (task.entry == nullptr) {
            throw std::invalid_argument("atomic pool entry is null");
        }
    }
    if (running || on_worker) {
        throw std::logic_error("an atomic pool task cannot reenter its pool");
    }
    table.resize(tasks.size());
    // Through a local span: a PoolTask store holds pointers, which may alias
    // the vector's own data pointer, so table[index] would reload it for
    // every task.
    const std::span<stxlib::PoolTask> slots(table);
    for (std::size_t index = 0; index < tasks.size(); ++index) {
        slots[index] = stxlib::PoolTask{.function = tasks[index].entry, .argument = tasks[index].context};
    }
    const stxlib::View<stxlib::PoolTask> batch(table.data(), static_cast<stxlib::usize>(table.size()));
    return batch;
}

} // namespace

void AtomicThreadPool::run(const std::span<const AtomicTask> tasks) {
    State& state = *state_;
    const stxlib::View<stxlib::PoolTask> batch =
        lay_batch(state.tasks, state.running, state.pool.is_worker(), tasks);
    state.running = true;
    const stxlib::OperationStatus result = state.pool.run(batch);
    state.running = false;
    check_status(result);
}

void AtomicThreadPool::run_on_workers(const std::span<const AtomicTask> tasks) {
    State& state = *state_;
    const stxlib::View<stxlib::PoolTask> batch =
        lay_batch(state.tasks, state.running, state.pool.is_worker(), tasks);
    if (tasks.empty()) {
        return;
    }
    state.running = true;
    // begin publishes the batch to the workers whatever its size (run keeps
    // a batch of up to 64 tasks a worker on the caller); wait ends it.
    const stxlib::OperationStatus begun = state.pool.begin(batch);
    if (begun.failed()) {
        state.running = false;
        check_status(begun);
    }
    const stxlib::OperationStatus waited = state.pool.wait();
    state.running = false;
    check_status(waited);
}

namespace {

// The shared pool's phases (run_shared, shutdown_shared, reopen_shared). One word, so that
// every change is one compare-exchange: a claim acquires what the last
// batch's release published, and the pool object is touched only by the
// thread whose exchange moved the phase out of `unmade` or `idle`.
enum SharedPhase : std::uint32_t {
    shared_unmade = 0U,  // not made yet
    shared_idle = 1U,    // made, free to claim
    shared_busy = 2U,    // a caller is making it or running a batch on it
    shared_closing = 3U, // busy, and shut down: that caller joins it
    shared_closed = 4U,  // shut down, not opened yet or never made: callers run inline
    shared_held = 5U,    // busy with an open begin_shared batch: callers run inline
    shared_joining = 6U, // shut down, its last caller joining it: closed next
    shared_reopening = 7U, // as joining, and opened meanwhile: unmade next
};

// The phase a module starts in. A guest module's pool opens with its first
// guest (reopen_shared): with none alive no thread of it may run, as the
// host may then unload it, so a form built before the first guest runs its
// batches on its caller.
#if defined(GUI_FORMS_GUEST_BUILD)
constexpr std::uint32_t shared_first = shared_closed;
#else
constexpr std::uint32_t shared_first = shared_unmade;
#endif

// The pool lives in `bytes` from make_shared to its close (release_shared
// or shut_down after a shutdown), built and ended by the one caller whose
// exchange on `phase` holds it; every other access is by a holder too.
// Trivially destructible, so the constant-initialized static below runs no
// code at exit and the workers are never joined there.
struct SharedPool final {
    std::atomic<std::uint32_t> phase{shared_first};
    alignas(stxlib::AtomicPool) std::array<std::byte, sizeof(stxlib::AtomicPool)> bytes{};
    stxlib::AtomicPool* made{nullptr};

    [[nodiscard]] stxlib::AtomicPool& pool() noexcept { return *made; }
    void make(stxlib::AtomicPool&& created) noexcept {
        made = ::new (static_cast<void*>(bytes.data())) stxlib::AtomicPool(static_cast<stxlib::AtomicPool&&>(created));
    }
    void close() noexcept {
        if (made == nullptr) {
            return;
        }
        (*made).~AtomicPool();
        made = nullptr;
    }
};
static_assert(std::is_trivially_destructible_v<SharedPool>);

// Never destroyed (exit releases nothing): a process that wants its workers
// joined calls shutdown_shared; at exit, idle workers end with the process.
// Constant-initialized, so no thread builds it on a first call and no
// initialization guard exists: a guarded local static's guard is
// libc++abi's, linked statically, and its release is invisible to
// ThreadSanitizer, which then reported the first calls of two threads as a
// race.
SharedPool& shared_pool() noexcept {
    using HeldPool = detail::ProcessStatic<SharedPool>;
    static_assert(std::is_trivially_destructible_v<HeldPool>);
    static constinit HeldPool shared{};
    return shared.get();
}

// Whether this thread is running a task of a shared batch (a worker, or a
// caller running a refused batch inline): such a thread never waits for
// the pool, which may be held by its own batch.
thread_local bool in_shared_task = false;

// Marks the thread as in a shared task while a task runs.
class SharedTaskScope final {
public:
    SharedTaskScope() noexcept : outer_(in_shared_task) { in_shared_task = true; }
    SharedTaskScope(const SharedTaskScope&) = delete;
    SharedTaskScope& operator=(const SharedTaskScope&) = delete;
    SharedTaskScope(SharedTaskScope&&) = delete;
    SharedTaskScope& operator=(SharedTaskScope&&) = delete;
    ~SharedTaskScope() { in_shared_task = outer_; }

private:
    bool outer_;
};

// A shared batch's pool task: the caller's AtomicTask, run marked.
void run_shared_task(void* const address) noexcept {
    const AtomicTask& task = *static_cast<AtomicTask*>(address);
    const SharedTaskScope scope;
    (*task.entry)(task.context);
}

// Runs `tasks` on the calling thread, in index order.
void run_inline(const std::span<const AtomicTask> tasks) noexcept {
    const SharedTaskScope scope;
    for (const AtomicTask& task : tasks) {
        (*task.entry)(task.context);
    }
}

// The caller that held the pool gives it back: idle again, or, when a
// shutdown came while it ran, joined here and closed.
void release_shared(SharedPool& shared) noexcept {
    std::uint32_t expected = shared.phase.load(std::memory_order_acquire);
    for (;;) {
        // Closing is taken by an exchange too: a reopen may turn it back to
        // held until this thread has it.
        const std::uint32_t next = expected == shared_closing ? shared_joining : shared_idle;
        if (shared.phase.compare_exchange_weak(expected, next, std::memory_order_acq_rel,
                                               std::memory_order_acquire)) {
            if (next == shared_joining) {
                break;
            }
            // A caller waiting its turn (run_shared_in_turn) claims it now.
            shared.phase.notify_all();
            return;
        }
    }
    // Only this thread touches the pool now.
    shared.close();
    // Opened during the join (reopening), it is unmade: the next claim makes
    // it. A later shutdown turns reopening back, so each look is exchanged.
    expected = shared_joining;
    while (!shared.phase.compare_exchange_weak(expected,
                                               expected == shared_reopening ? shared_unmade : shared_closed,
                                               std::memory_order_release, std::memory_order_relaxed)) {
    }
    shared.phase.notify_all();
}

// Makes the pool for the caller that moved the phase from unmade to busy;
// false, the phase closed, when there is to be none.
bool make_shared(SharedPool& shared) noexcept {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    const std::uint32_t threads = 1U;
#else
    const std::uint32_t threads = std::min<std::uint32_t>(stxlib::processor_count(), stxlib::maximum_pool_threads);
#endif
    if (threads >= 2U) {
        stxlib::OperationResult<stxlib::AtomicPool> created = stxlib::AtomicPool::create(threads);
        if (!created.failed()) {
            shared.make(static_cast<stxlib::OperationResult<stxlib::AtomicPool>&&>(created).take_value());
            return true;
        }
    }
    // No pool: shut down for good, or, when a shutdown came meanwhile,
    // closed all the same.
    shared.phase.store(shared_closed, std::memory_order_release);
    shared.phase.notify_all();
    return false;
}

void shut_down(SharedPool& shared) noexcept {
    std::uint32_t seen = shared.phase.load(std::memory_order_acquire);
    while (seen != shared_closed && seen != shared_closing && seen != shared_joining) {
        if (seen == shared_busy || seen == shared_held || seen == shared_reopening) {
            // The caller holding it joins it after its batch, or is joining it.
            const std::uint32_t closing = seen == shared_reopening ? shared_joining : shared_closing;
            if (shared.phase.compare_exchange_weak(seen, closing, std::memory_order_acq_rel,
                                                   std::memory_order_acquire)) {
                return;
            }
            continue;
        }
        // unmade or idle: this thread takes it and joins the workers.
        const std::uint32_t taken = seen;
        if (!shared.phase.compare_exchange_weak(seen, shared_busy, std::memory_order_acquire,
                                                std::memory_order_acquire)) {
            continue;
        }
        if (taken == shared_idle) {
            shared.close();
        }
        shared.phase.store(shared_closed, std::memory_order_release);
        shared.phase.notify_all();
        return;
    }
}

// Opens a pool that was shut down: the next claim makes it again. A caller
// still holding the old one (closing) keeps it and gives it back idle
// instead of joining it: held is right for either hold, as a caller in turn
// then runs its own batch and waits for no one. One already joining it
// leaves it unmade instead of closed. Nothing here waits.
void reopen(SharedPool& shared) noexcept {
    std::uint32_t seen = shared.phase.load(std::memory_order_acquire);
    while (seen == shared_closed || seen == shared_closing || seen == shared_joining) {
        std::uint32_t opened = shared_unmade;
        if (seen == shared_closing) {
            opened = shared_held;
        } else if (seen == shared_joining) {
            opened = shared_reopening;
        }
        if (shared.phase.compare_exchange_weak(seen, opened, std::memory_order_acq_rel,
                                               std::memory_order_acquire)) {
            shared.phase.notify_all();
            return;
        }
    }
}

// Claims the pool for the caller: true when it holds it (made now if it
// was not), false with `seen` the phase that refused it: never idle or
// unmade, which a caller could otherwise wait on with no one to change it
// (the pool made, used and given back between this caller's two looks).
bool claim_shared(SharedPool& shared, std::uint32_t& seen) noexcept {
    seen = shared_idle;
    while (seen == shared_idle || seen == shared_unmade) {
        const std::uint32_t taken = seen;
        if (!shared.phase.compare_exchange_strong(seen, shared_busy, std::memory_order_acquire,
                                                  std::memory_order_acquire)) {
            continue;
        }
        if (taken == shared_idle) {
            return true;
        }
        break;
    }
    if (seen != shared_unmade) {
        return false;
    }
    if (make_shared(shared)) {
        return true;
    }
    seen = shared_closed;
    return false;
}

// Runs `tasks` on the claimed pool's workers and gives the pool back: true
// when the workers ran them; a refused batch (no memory for its table, or
// STXlib's refusal, which runs nothing) runs here, false.
bool run_claimed(SharedPool& shared, const std::span<const AtomicTask> tasks) noexcept {
    std::vector<stxlib::PoolTask> slots{};
    // The batch's own copy, which the pool tasks point at (run_shared_task).
    std::vector<AtomicTask> entries{};
    bool stored = tasks.size() <= std::numeric_limits<std::uint32_t>::max();
    if (stored) {
        try {
            entries.assign(tasks.begin(), tasks.end());
            slots.resize(tasks.size());
        } catch (const std::exception&) {
            // std::bad_alloc or std::length_error: the batch runs inline.
            stored = false;
        }
    }
    stxlib::OperationStatus result = stxlib::OperationStatus::success();
    if (stored) {
        for (std::size_t index = 0; index < tasks.size(); ++index) {
            slots[index] = stxlib::PoolTask{.function = &run_shared_task, .argument = &entries[index]};
        }
        const stxlib::View<stxlib::PoolTask> batch(slots.data(), static_cast<stxlib::usize>(slots.size()));
        // begin publishes the batch to the workers whatever its size, as
        // run_on_workers does (run would keep a batch of up to 64 tasks a
        // worker on the caller: a font group's few decode steps, a frame
        // level's few slots, a bake group's tiles); wait ends it. A refused
        // begin ran nothing; a refused wait would leave tasks unaccounted
        // for, and cannot happen to the thread that began the batch.
        result = shared.pool().begin(batch);
        if (!result.failed()) {
            const stxlib::OperationStatus waited = shared.pool().wait();
            // STXlib's fail-fast, not GUI.Forms': GUIForms::Threading links no
            // GUI.Forms core library.
            stxlib::check_or_fail_fast(waited);
        }
    }
    release_shared(shared);
    if (!stored || result.failed()) {
        run_inline(tasks);
        return false;
    }
    return true;
}

} // namespace

// An open begin_shared batch: its own copy of the tasks, which the pool's
// tasks point at, and whether it is still open.
struct SharedBatch::State final {
    std::vector<AtomicTask> entries{};
    std::vector<stxlib::PoolTask> slots{};
    bool open{false};
};

namespace {

// This thread's open begin_shared batch, which its next shared call
// finishes first (STXlib lets only the beginning thread wait for it).
thread_local SharedBatch::State* owner_open_batch = nullptr;

// Waits for `batch` and gives the shared pool back.
void finish_open_batch(SharedBatch::State& batch) noexcept {
    if (!batch.open) {
        return;
    }
    SharedPool& shared = shared_pool();
    const stxlib::OperationStatus waited = shared.pool().wait();
    // STXlib's fail-fast, not GUI.Forms': GUIForms::Threading links no
    // GUI.Forms core library. A refused wait means a wait on another
    // thread than the batch's, which finish's contract rules out.
    stxlib::check_or_fail_fast(waited);
    batch.open = false;
    if (owner_open_batch == &batch) {
        owner_open_batch = nullptr;
    }
    release_shared(shared);
}

// Finishes this thread's open batch, so the thread never waits on its own.
void end_owner_batch() noexcept {
    SharedBatch::State* const open = owner_open_batch;
    if (open != nullptr) {
        finish_open_batch(*open);
    }
}

void require_entries(const std::span<const AtomicTask> tasks) noexcept {
    for (const AtomicTask& task : tasks) {
        STXLIB_REQUIRE(task.entry != nullptr, "AtomicThreadPool::run_shared: a task has no entry");
    }
}

} // namespace

bool AtomicThreadPool::run_shared(const std::span<const AtomicTask> tasks) noexcept {
    require_entries(tasks);
    if (tasks.empty()) {
        return false;
    }
    end_owner_batch();
    SharedPool& shared = shared_pool();
    std::uint32_t seen = shared_idle;
    if (claim_shared(shared, seen)) {
        const bool pooled = run_claimed(shared, tasks);
        return pooled;
    }
    run_inline(tasks);
    return false;
}

bool AtomicThreadPool::run_shared_in_turn(const std::span<const AtomicTask> tasks) noexcept {
    require_entries(tasks);
    if (tasks.empty()) {
        return false;
    }
    end_owner_batch();
    SharedPool& shared = shared_pool();
    for (;;) {
        std::uint32_t seen = shared_idle;
        if (claim_shared(shared, seen)) {
            const bool pooled = run_claimed(shared, tasks);
            return pooled;
        }
        // No pool for the rest of the process, the caller is a task of a
        // shared batch (whose own batch may hold the pool), or an open
        // begin_shared batch holds it (held), which only its owner thread
        // can end: here, now. A shutdown during an open batch (closing, or
        // its join) runs here too, as its owner may be the batch's.
        if (seen != shared_busy || in_shared_task) {
            break;
        }
        // stxc-wait: join the holding caller's run batch ends it, finite as every batch is (release_shared notifies); a begin_shared claim moves busy to held at once and notifies, so a waiter never stays behind an open batch, whose end only its owner decides; a caller inside a shared batch never waits (in_shared_task)
        shared.phase.wait(seen, std::memory_order_acquire); // std-rules: allow(std-atomic-wait) the shared pool's phase is a std::atomic word; its move to stxlib::AtomicWord is open
    }
    run_inline(tasks);
    return false;
}

SharedBatch AtomicThreadPool::begin_shared(const std::span<const AtomicTask> tasks) noexcept {
    require_entries(tasks);
    end_owner_batch();
    SharedBatch none{};
    if (tasks.empty() || in_shared_task || tasks.size() > std::numeric_limits<std::uint32_t>::max()) {
        return none;
    }
    std::unique_ptr<SharedBatch::State> batch{};
    try {
        batch = std::make_unique<SharedBatch::State>();
        (*batch).entries.assign(tasks.begin(), tasks.end());
        (*batch).slots.resize(tasks.size());
    } catch (const std::exception&) {
        // std::bad_alloc or std::length_error: nothing begun.
        return none;
    }
    SharedPool& shared = shared_pool();
    std::uint32_t seen = shared_idle;
    if (!claim_shared(shared, seen)) {
        return none;
    }
    for (std::size_t index = 0; index < tasks.size(); ++index) {
        (*batch).slots[index] = stxlib::PoolTask{.function = &run_shared_task, .argument = &(*batch).entries[index]};
    }
    const stxlib::View<stxlib::PoolTask> published((*batch).slots.data(),
                                                   static_cast<stxlib::usize>((*batch).slots.size()));
    const stxlib::OperationStatus begun = shared.pool().begin(published);
    if (begun.failed()) {
        // A refused begin ran nothing.
        release_shared(shared);
        return none;
    }
    // Held: a caller in turn that waits on the busy phase wakes and runs its
    // batch itself (no thread waits for this one to finish the batch). A
    // shutdown meanwhile (closing) is answered the same way.
    std::uint32_t claimed = shared_busy;
    if (shared.phase.compare_exchange_strong(claimed, shared_held, std::memory_order_acq_rel,
                                             std::memory_order_acquire)) {
        shared.phase.notify_all();
    }
    (*batch).open = true;
    owner_open_batch = batch.get();
    SharedBatch result(std::move(batch));
    return result;
}

SharedBatch::SharedBatch() noexcept = default;

SharedBatch::SharedBatch(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

SharedBatch::SharedBatch(SharedBatch&& other) noexcept = default;

SharedBatch& SharedBatch::operator=(SharedBatch&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    finish();
    state_ = std::move(other.state_);
    return *this;
}

SharedBatch::~SharedBatch() { finish(); }

bool SharedBatch::begun() const noexcept { return state_ != nullptr; }

bool SharedBatch::open() const noexcept { return state_ != nullptr && (*state_).open; }

void SharedBatch::finish() noexcept {
    if (state_ != nullptr) {
        finish_open_batch(*state_);
    }
}

void AtomicThreadPool::shutdown_shared() noexcept {
    shut_down(shared_pool());
}

void AtomicThreadPool::reopen_shared() noexcept {
    reopen(shared_pool());
}

// One STXlib thread running the entry. The thread borrows this state until
// it is joined; the Thread is the last member, so it is destroyed (and
// joined, if wait never ran) before what it borrows. An entry's exception
// stays on the thread and is rethrown by join on the owner's.
struct Worker::State final {
    State(const Entry function, void* const address) : entry(function), context(address) {
        if (entry == nullptr) {
            throw std::invalid_argument("Worker requires a named entry");
        }
        stxlib::OperationResult<stxlib::Thread> started = stxlib::Thread::start(State::run, this);
        if (started.failed()) {
            throw_failure(started.error());
        }
        thread = static_cast<stxlib::OperationResult<stxlib::Thread>&&>(started).take_value();
    }
    ~State() {
        cancellation.request();
        try {
            wait();
        } catch (...) {
            // STXlib's requirement, not GUI.Forms' fail_fast: GUIForms::Threading links
            // no GUI.Forms core library (an installed consumer of it alone has none).
            STXLIB_REQUIRE(false, "worker.destroy: a worker's entry failed and its owner was destroyed without join");
        }
    }
    State(const State&) = delete;
    State& operator=(const State&) = delete;
    State(State&&) = delete;
    State& operator=(State&&) = delete;

    void wait() {
        if (joined) {
            return;
        }
        const stxlib::JoinResult result = thread.join();
        if (result == stxlib::JoinResult::self_join) {
            throw std::logic_error("Worker cannot join itself");
        }
        joined = true;
    }

    // The thread's body. STXlib's stop signal is not used: the entry reads
    // the worker's own CancellationFlag.
    static void run(const stxlib::StopSignal& stop, void* const address) noexcept {
        static_cast<void>(stop);
        State& state = *static_cast<State*>(address);
        try {
            state.entry(state.cancellation, state.context);
        } catch (...) {
            state.failure = std::current_exception();
        }
    }

    CancellationFlag cancellation{};
    Entry entry{nullptr};
    void* context{nullptr};
    std::exception_ptr failure{};
    bool joined{false};
    // Declared last (see above).
    stxlib::Thread thread{};
};

Worker::Worker(const Entry entry, void* const context) : state_(std::make_unique<State>(entry, context)) {}
Worker::~Worker() = default;

void Worker::request_cancel() noexcept {
    State& state = *state_;
    state.cancellation.request();
}

void Worker::join() {
    State& state = *state_;
    state.wait();
    const std::exception_ptr failure = std::exchange(state.failure, {});
    if (failure) {
        std::rethrow_exception(failure);
    }
}

} // namespace gui_forms
