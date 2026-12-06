#pragma once

#include "gui_forms/export/threading_export.hpp"

#include <atomic>
#include <memory>
#include <span>
#include <cstdint>

namespace gui_forms {

// Cooperative cancellation. A request is permanent; observing it acquires
// writes preceding request(). It does not interrupt I/O or wake a condition.
class GUI_FORMS_THREADING_API CancellationFlag final {
public:
    CancellationFlag() noexcept = default;
    CancellationFlag(const CancellationFlag&) = delete;
    CancellationFlag& operator=(const CancellationFlag&) = delete;
    void request() noexcept;
    [[nodiscard]] bool requested() const noexcept;
private:
    std::atomic<bool> requested_{false};
};

struct AtomicTask final {
    void (*entry)(void* context) noexcept{nullptr};
    void* context{nullptr};
};

// The owner's threadpool_atomic_fast algorithm: synchronous batches, reusable
// task storage, STXlib's AtomicPool workers. Small batches may run on the caller.
// Methods belong to one owner thread; entries borrow contexts until run returns.
class GUI_FORMS_THREADING_API AtomicThreadPool final {
public:
    explicit AtomicThreadPool(std::uint32_t threads);
    ~AtomicThreadPool();
    AtomicThreadPool(const AtomicThreadPool&) = delete;
    AtomicThreadPool& operator=(const AtomicThreadPool&) = delete;
    AtomicThreadPool(AtomicThreadPool&&) = delete;
    AtomicThreadPool& operator=(AtomicThreadPool&&) = delete;
    [[nodiscard]] std::uint32_t thread_count() const noexcept;
    void run(std::span<const AtomicTask> tasks);
    // As run, but every task goes to the workers, however few: for a batch
    // of a few long tasks (each a whole image decode, say), which run would
    // keep on the caller (STXlib runs a batch of up to 64 tasks a worker
    // there). The caller waits.
    void run_on_workers(std::span<const AtomicTask> tasks);

    // The process's one shared pool (owner, 2026-12-05: one pool, not one
    // built and torn down per font group or bake group), made on first use
    // with a worker per processor. Any thread. Runs every task of `tasks`
    // exactly once and returns after the last: on the shared pool's workers
    // when the caller claims it, however few the tasks (as run_on_workers),
    // else (another batch holds it, a task or worker of
    // it calls in, the pool is shut down or could not be made, or a single
    // processor) on the calling thread, in index order. Never waits for
    // another caller's batch. Every entry must be non-null. True when the
    // shared pool ran the batch.
    static bool run_shared(std::span<const AtomicTask> tasks) noexcept;
    // As run_shared, but a batch that finds the pool held waits its turn
    // for the workers instead of running on the caller (coordinator ruling
    // 2026-12-06: work worth doing is queued, not skipped or moved by
    // timing): it claims the pool as soon as the holding batch gives it
    // back. It runs on the caller only where there are no workers (one
    // processor, threads refused, shut down; a shutdown also ends the
    // wait) or the caller is itself a task of a shared batch, which could
    // be the batch holding the pool. True when the workers ran it.
    static bool run_shared_in_turn(std::span<const AtomicTask> tasks) noexcept;
    // Shuts the shared pool down for the rest of the process: later
    // run_shared calls run on their callers. Joins the workers now when the
    // pool is idle; when a batch holds it, the caller that runs that batch
    // joins them once it finishes, so nothing here waits (the wait rule:
    // the work is ended before its join, with no timeout). Any thread.
    static void shutdown_shared() noexcept;
private:
    struct State;
    std::unique_ptr<State> state_{};
};

// One asynchronous task on its own STXlib thread. The named entry borrows
// context until join or destruction finishes. Declare the worker AFTER its
// context owner. Only request_cancel is concurrent-safe; join/destruction
// belong to the creating thread, never to the worker itself.
class GUI_FORMS_THREADING_API Worker final {
public:
    using Entry = void (*)(const CancellationFlag& cancellation, void* context);
    explicit Worker(Entry entry, void* context);
    ~Worker();
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;
    Worker(Worker&&) = delete;
    Worker& operator=(Worker&&) = delete;

    void request_cancel() noexcept;
    // Waits without requesting cancellation. Rethrows an entry failure once,
    // after joining. Repeated joins are harmless. Self-join throws logic_error.
    void join();
private:
    struct State;
    std::unique_ptr<State> state_{};
};

} // namespace gui_forms
