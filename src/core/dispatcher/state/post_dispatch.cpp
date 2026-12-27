#include "dispatcher_state.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"
#include "../../failure/fail_fast.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <optional>
#include <stdexcept>
#include <stxlib/managed_thread.hpp>
#include <stxlib/threads.hpp>
#include <utility>

namespace gui_forms {
namespace detail {

namespace {

// The calling thread's revocable invokes, if it has any (a sub-surface's
// thread). A plain observer (owner rule 2: every thread_local trivially
// destructible): the thread's sub-surface channel owns them, and the thread
// clears this before it lets the channel go. Each thread reads and writes
// only its own.
thread_local RevocableInvokes* thread_revocable_invokes = nullptr;

// The calling thread's model cause (current_model_cause): a plain number,
// trivially destructible (owner rule 2).
thread_local std::uint64_t thread_model_cause = 0U;

// An operation that is already cancelled and holds no callback: what a
// refused post returns.
DispatchOperation refused_operation(const std::shared_ptr<DispatcherState>& state) {
    std::shared_ptr<DispatchWork> refused = gui_forms::detail::make_library_shared<DispatchWork>();
    (*refused).state.store(DispatchOperationState::cancelled, stxlib::MemoryOrder::release);
    (*refused).dispatcher = state;
    return DispatchOperation(std::move(refused));
}

} // namespace

void revoke_invokes(RevocableInvokes& invokes) noexcept {
    std::shared_ptr<DispatchWork> waiting;
    {
        const stxlib::ScopedLock lock(invokes.mutex);
        invokes.revoked = true;
        waiting = invokes.waiting.lock();
        invokes.waiting.reset();
    }
    if (!waiting) {
        return;
    }
    // A work that already ran (or was cancelled) keeps its state; a pending
    // one is cancelled, which wakes its waiter. The owning dispatcher's turn
    // skips it, and its callback goes with the work.
    DispatchOperationState expected = DispatchOperationState::pending;
    if ((*waiting).state.compare_exchange(expected, DispatchOperationState::cancelled,
                                                  stxlib::MemoryOrder::acquire_release,
                                                  stxlib::MemoryOrder::acquire)) {
        (*waiting).state.notify_all();
    }
}

void set_thread_revocable_invokes(RevocableInvokes* invokes) noexcept {
    thread_revocable_invokes = invokes;
}

std::uint64_t current_model_cause() noexcept { return thread_model_cause; }

ModelCauseScope::ModelCauseScope(const std::uint64_t cause) noexcept : previous_(thread_model_cause) {
    thread_model_cause = cause;
}

ModelCauseScope::~ModelCauseScope() { thread_model_cause = previous_; }

// ---- DispatchPostQueue -----------------------------------------------------------------

DispatchPostQueue::~DispatchPostQueue() {
    close();
    while (held_first_ != nullptr) {
        const std::shared_ptr<DispatchWork> released = pop_front();
        static_cast<void>(released);
    }
}

DispatchPost DispatchPostQueue::post(const std::shared_ptr<DispatchWork>& work) noexcept {
    const std::uint32_t before = pending_.fetch_add(1U, stxlib::MemoryOrder::relaxed);
    if (before >= maximum_posted_callbacks) {
        static_cast<void>(pending_.fetch_sub(1U, stxlib::MemoryOrder::relaxed));
        return DispatchPost::full;
    }
    DispatchWork& node = *work;
    node.queued = work;
    // After a placed push the work is the consumer's: nothing here reads it.
    const stxlib::detail::BatchPush pushed = queue_.push(node);
    if (pushed == stxlib::detail::BatchPush::closed) {
        node.queued.reset();
        static_cast<void>(pending_.fetch_sub(1U, stxlib::MemoryOrder::relaxed));
        return DispatchPost::closed;
    }
    // A work is posted once (each post makes its own): refused as queued
    // already, it is the queue's, its own reference too, and nothing more
    // is queued.
    if (pushed == stxlib::detail::BatchPush::queued_already) {
        static_cast<void>(pending_.fetch_sub(1U, stxlib::MemoryOrder::relaxed));
        return DispatchPost::closed;
    }
    const std::uint32_t asked = wake_asked_.exchange(1U, stxlib::MemoryOrder::acquire_release);
    const DispatchPost result = asked == 0U ? DispatchPost::queued_wake : DispatchPost::queued;
    return result;
}

void DispatchPostQueue::give_back(DispatchWork& work) noexcept {
    if (work.slot_returned.exchange(1U, stxlib::MemoryOrder::acquire_release) != 0U) {
        return;
    }
    static_cast<void>(pending_.fetch_sub(1U, stxlib::MemoryOrder::relaxed));
}

bool DispatchPostQueue::ask_wake() noexcept {
    const std::uint32_t asked = wake_asked_.exchange(1U, stxlib::MemoryOrder::acquire_release);
    const bool result = asked == 0U;
    return result;
}

void DispatchPostQueue::take() noexcept {
    // Answered first: a post this exchange reads from is in the take below.
    static_cast<void>(wake_asked_.exchange(0U, stxlib::MemoryOrder::acquire_release));
    hold(queue_.take());
}

void DispatchPostQueue::close() noexcept { hold(queue_.close()); }

void DispatchPostQueue::hold(stxlib::detail::BatchQueue<DispatchWork>::Batch batch) noexcept {
    while (DispatchWork* const work = batch.next()) {
        (*work).taken_ordinal = next_ordinal_;
        ++next_ordinal_;
        (*work).held_next = nullptr;
        if (held_last_ == nullptr) {
            held_first_ = work;
        } else {
            (*held_last_).held_next = work;
        }
        held_last_ = work;
        ++held_count_;
    }
}

std::uint64_t DispatchPostQueue::ordinal_at(const std::size_t index) const noexcept {
    const DispatchWork* work = held_first_;
    for (std::size_t at = 0U; at < index && work != nullptr; ++at) {
        work = (*work).held_next;
    }
    const std::uint64_t result = work != nullptr ? (*work).taken_ordinal : 0U;
    return result;
}

std::shared_ptr<DispatchWork> DispatchPostQueue::pop_front() noexcept {
    DispatchWork& first = *held_first_;
    held_first_ = first.held_next;
    if (held_first_ == nullptr) {
        held_last_ = nullptr;
    }
    first.held_next = nullptr;
    --held_count_;
    give_back(first);
    std::shared_ptr<DispatchWork> result = std::move(first.queued);
    first.queued.reset();
    return result;
}

std::size_t DispatchPostQueue::remove_cancelled() noexcept {
    std::size_t counted = 0U;
    DispatchWork* before = nullptr;
    DispatchWork* work = held_first_;
    while (work != nullptr) {
        DispatchWork* const following = (*work).held_next;
        if ((*work).state.load(stxlib::MemoryOrder::acquire) != DispatchOperationState::cancelled) {
            before = work;
            work = following;
            continue;
        }
        if (before == nullptr) {
            held_first_ = following;
        } else {
            (*before).held_next = following;
        }
        if (held_last_ == work) {
            held_last_ = before;
        }
        (*work).held_next = nullptr;
        --held_count_;
        give_back(*work);
        if ((*work).withdrawn.load(stxlib::MemoryOrder::relaxed) == 0U) {
            ++counted;
        }
        (*work).callback = {};
        // Last: the work may go with its own reference.
        const std::shared_ptr<DispatchWork> released = std::move((*work).queued);
        static_cast<void>(released);
        work = following;
    }
    return counted;
}

bool DispatchPostQueue::holds_waiting_invoke() const noexcept {
    for (const DispatchWork* work = held_first_; work != nullptr; work = (*work).held_next) {
        if ((*work).synchronous &&
            (*work).state.load(stxlib::MemoryOrder::acquire) == DispatchOperationState::pending) {
            return true;
        }
    }
    return false;
}

// ---- posting -------------------------------------------------------------------------------

// The wake is the host's callback: relayed, a std::exception it throws
// reaches the poster (the post fails as a whole); anything else is a defect
// and fails fast.
void wake_host_locked(DispatcherState& state) {
    if (!state.wake) {
        return;
    }
    state.wake_requests.add();
    try {
        // The dispatcher state is held by its poster across the wake: held.
        gui_forms::detail::call_out_held_relaying("dispatcher.wake", state.wake);
    } catch (const std::exception&) {
        state.wake_requests.subtract();
        state.posts.forget_wake();
        throw;
    }
}

void wake_host(DispatcherState& state) {
    const stxlib::ScopedLock lock(state.mutex);
    wake_host_locked(state);
}

namespace {

// The refusal by name: counted, and an operation already cancelled.
PostOutcome refuse(const std::shared_ptr<DispatcherState>& state, const bool teardown, DispatchOperation& operation) {
    (*state).cancelled.add();
    if (teardown) {
        (*state).teardown_refusals.add();
    }
    operation = refused_operation(state);
    return PostOutcome::refused;
}

// A post whose host wake threw: withdrawn when nothing took it yet (the
// post fails as a whole, its counts given back); true then. False when a
// turn took it already or a revocation cancelled it: the post stands.
bool withdraw(DispatcherState& state, DispatchWork& work, const bool synchronous) noexcept {
    work.withdrawn.store(1U, stxlib::MemoryOrder::relaxed);
    DispatchOperationState expected = DispatchOperationState::pending;
    const bool withdrawn = work.state.compare_exchange(expected, DispatchOperationState::cancelled,
                                                       stxlib::MemoryOrder::acquire_release,
                                                       stxlib::MemoryOrder::acquire);
    if (!withdrawn) {
        work.withdrawn.store(0U, stxlib::MemoryOrder::relaxed);
        return false;
    }
    work.state.notify_all();
    state.posts.give_back(work);
    state.posted.subtract();
    if (synchronous) {
        state.synchronous_invocations.subtract();
        state.marshalled_invocations.subtract();
    }
    return true;
}

// Queues `work` and asks the host's wake when the post is the one to ask.
// Call with `mutex` held when `locked`. The posted outcomes only; a wake
// that throws withdraws the work and rethrows: the post fails as a whole,
// its declared result. When the work had left pending already (a turn took
// it, or a revocation cancelled it, before the wake's failure came back)
// that result cannot be kept, and the failure ends at its own named site,
// failing fast (STXC-EXC: no exception is absorbed).
PostOutcome queue_work(const std::shared_ptr<DispatcherState>& state, const std::shared_ptr<DispatchWork>& work,
                       const bool synchronous, const bool refuse_when_closed, const bool locked,
                       DispatchOperation& operation) {
    const DispatchPost step = (*state).posts.post(work);
    if (step == DispatchPost::full) {
        return PostOutcome::queue_full;
    }
    if (step == DispatchPost::closed) {
        // Shut down between the check and the push: as the check would
        // have answered.
        const bool closing = (*state).closing();
        if (refuse_when_closed || closing) {
            return refuse(state, closing, operation);
        }
        return PostOutcome::closed;
    }
    (*state).posted.add();
    if (synchronous) {
        (*state).synchronous_invocations.add();
        (*state).marshalled_invocations.add();
    }
    (*state).maximum_pending.raise_to((*state).posts.pending());
    if (step == DispatchPost::queued) {
        (*state).coalesced_wakes.add();
    } else {
        try {
            if (locked) {
                wake_host_locked(*state);
            } else {
                wake_host(*state);
            }
        } catch (const std::exception& failure) {
            if (withdraw(*state, *work, synchronous)) {
                throw;
            }
            gui_forms::detail::fail_fast("dispatcher.post_wake_after_take", failure.what());
        }
    }
    operation = DispatchOperation(work);
    return PostOutcome::posted;
}

} // namespace

PostOutcome post_dispatch_outcome(const std::shared_ptr<DispatcherState>& state,
                                  std::weak_ptr<const DispatchOwner> owner,
                                  bool requires_owner,
                                  std::function<void()> callback,
                                  bool synchronous,
                                  bool refuse_when_closed,
                                  DispatchOperation& operation) {
    if (!callback) {
        throw std::invalid_argument("GUI.Forms BeginInvoke requires a callback");
    }
    if (!state) {
        throw std::logic_error(
            "GUI.Forms BeginInvoke requires an attached live dispatcher");
    }
    // A closed window: its dispatcher shut down, or its teardown began
    // (which removes the host wake, so marshalled work could never run).
    // WindowDispatcher asks for the refusal in both cases; Window's own
    // posts are refused only once a teardown has shut the dispatcher down,
    // and are refused as closed otherwise. A shutdown after these reads is
    // met at the push (queue_work).
    const bool accepting = (*state).accepting();
    const bool closing = (*state).closing();
    if ((refuse_when_closed && (!accepting || closing)) || (!accepting && closing)) {
        // The teardown refusal: an operation that is already cancelled and
        // holds no callback. The callback is released with this call's
        // argument.
        return refuse(state, true, operation);
    }
    if (!accepting) {
        return PostOutcome::closed;
    }

    // Posted from a ManagedThread (content_execution.hpp): the work, its
    // operation and its callback leave that thread, whose arena goes at a
    // kill, so they are the process heap's. The callback is copied there
    // (its captures with it) and the arena's copy released.
    std::optional<stxlib::ProcessHeapScope> process_heap{};
    if (stxlib::ManagedThread::on_managed_thread()) {
        process_heap.emplace();
        std::function<void()> process_owned(callback);
        callback = std::move(process_owned);
    }
    std::shared_ptr<DispatchWork> work = gui_forms::detail::make_library_shared<DispatchWork>();
    RevocableInvokes* const revocable = synchronous ? thread_revocable_invokes : nullptr;
    if (revocable != nullptr) {
        // Under the leaf lock, so a revocation either sees this work as
        // waiting (and cancels it: the drain then skips it) or this post
        // sees the revocation.
        const stxlib::ScopedLock revocable_lock((*revocable).mutex);
        if ((*revocable).revoked) {
            return refuse(state, false, operation);
        }
        (*revocable).waiting = work;
    }
    (*work).sequence = (*state).sequences.next();
    // On another thread the cause is that thread's: a worker's post is
    // never on the model's path.
    (*work).model_cause = thread_model_cause;
    (*work).callback = std::move(callback);
    (*work).owner = std::move(owner);
    (*work).requires_owner = requires_owner;
    (*work).synchronous = synchronous;
    (*work).dispatcher = state;
    if (!synchronous) {
        const PostOutcome outcome = queue_work(state, work, false, refuse_when_closed, false, operation);
        return outcome;
    }
    // A synchronous invoke waits for a host turn, so it is queued only
    // while a wake handler is set, under the lock its removal takes
    // (set_dispatch_wake_handler takes what was posted under it too): a
    // removal sees this work, or this post sees no handler.
    const stxlib::ScopedLock lock((*state).mutex);
    if (!(*state).wake) {
        throw std::logic_error(
            "GUI.Forms worker Invoke requires a running host dispatcher");
    }
    const PostOutcome outcome = queue_work(state, work, true, refuse_when_closed, true, operation);
    return outcome;
}

DispatchOperation post_dispatch(const std::shared_ptr<DispatcherState>& state,
                                std::weak_ptr<const DispatchOwner> owner,
                                bool requires_owner,
                                std::function<void()> callback,
                                bool synchronous,
                                bool refuse_when_closed) {
    DispatchOperation operation;
    const PostOutcome outcome = post_dispatch_outcome(state, std::move(owner), requires_owner, std::move(callback),
                                                      synchronous, refuse_when_closed, operation);
    if (outcome == PostOutcome::closed) {
        throw std::logic_error("GUI.Forms dispatcher is shut down");
    }
    if (outcome == PostOutcome::queue_full) {
        throw std::length_error("GUI.Forms posted callback limit reached");
    }
    return operation;
}

} // namespace detail
} // namespace gui_forms
