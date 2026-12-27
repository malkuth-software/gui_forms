#pragma once

#include "gui_forms/dispatcher.hpp"
#include "gui_forms/dispatcher/dispatch_owner/dispatch_owner.hpp"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <stxlib/atomic_word.hpp>
#include <stxlib/detail/batch_queue.hpp>
#include <stxlib/threads.hpp>
#include <stxlib/types.hpp>

namespace gui_forms::detail {

struct DispatcherState;

// An operation's state on an STXlib AtomicWord (the shield: its waiters
// park on the word itself, stxlib/atomic_word.hpp, as they did on
// std::atomic's wait). The orders are the callers'.
class DispatchStateWord final {
public:
    [[nodiscard]] DispatchOperationState load(const stxlib::MemoryOrder order) const noexcept {
        const DispatchOperationState result = static_cast<DispatchOperationState>(word_.load(order));
        return result;
    }
    void store(const DispatchOperationState state, const stxlib::MemoryOrder order) noexcept {
        word_.store(static_cast<stxlib::u32>(state), order);
    }
    // Replaces `expected` with `desired`; on failure, `expected` is what was
    // there.
    [[nodiscard]] bool compare_exchange(DispatchOperationState& expected, const DispatchOperationState desired,
                                        const stxlib::MemoryOrder success,
                                        const stxlib::MemoryOrder failure) noexcept {
        stxlib::u32 seen = static_cast<stxlib::u32>(expected);
        const bool replaced = word_.compare_exchange(seen, static_cast<stxlib::u32>(desired), success, failure);
        expected = static_cast<DispatchOperationState>(seen);
        return replaced;
    }
    // Returns once the state is no longer `observed` (or spuriously; the
    // caller loads again).
    void wait(const DispatchOperationState observed, const stxlib::MemoryOrder order) const noexcept {
        static_cast<void>(word_.wait(static_cast<stxlib::u32>(observed), order));
    }
    void notify_all() noexcept { word_.notify_all(); }

private:
    stxlib::AtomicWord word_{static_cast<stxlib::u32>(DispatchOperationState::pending)};
};

struct DispatchWork final {
    std::uint64_t sequence{};
    // The model call on whose path the work was posted (current_model_cause
    // at the post), restored while it runs: a dialog it opens is the
    // model's (the MCP dialogs design, M6). 0 for other work.
    std::uint64_t model_cause{};
    DispatchStateWord state{};
    std::function<void()> callback;
    // The control the work belongs to (D11: the dispatcher sees only its
    // DispatchOwner base); empty for unowned work.
    std::weak_ptr<const DispatchOwner> owner;
    bool requires_owner{};
    bool synchronous{};
    std::weak_ptr<DispatcherState> dispatcher;
    // Written once, by the thread that ran the callback, before it stores
    // `state` faulted with release order; read only after a reader observes
    // faulted with acquire order (DispatchOperation::exception). The state
    // publishes it, so it needs no lock of its own.
    std::exception_ptr fault;
    // The posting protocol's (DispatchPostQueue). The queue's link: the
    // BatchQueue's alone, null while the work is not queued. The held
    // list's link: the consumer's, from the take that hands the work over
    // until it is popped. Two links, so neither has two meanings.
    DispatchWork* batch_next{};
    DispatchWork* held_next{};
    // The work's own reference from its post until the consumer pops it:
    // the queue's links are raw, so this keeps a queued work alive. Written
    // by the poster before the push that publishes it; then the consumer's.
    std::shared_ptr<DispatchWork> queued{};
    // The consumer's: the order it took the work in, which bounds a turn.
    std::uint64_t taken_ordinal{};
    // 1 once a post whose host wake failed withdrew the work (cancelled it
    // before anything ran it): the post failed as a whole, so the consumer
    // counts it nowhere. Relaxed: a count, not a hand-off.
    stxlib::AtomicWord withdrawn{};
    // 1 once the work's place in the post bound was given back
    // (DispatchPostQueue::give_back): by the pop, or earlier by the post
    // that withdrew it, whichever comes first. The exchange makes it once.
    stxlib::AtomicWord slot_returned{};
};

// A dispatcher count any thread may add to (relaxed: counts, read by the
// snapshot, synchronise nothing).
class DispatchCount final {
public:
    void add(const std::uint64_t amount = 1U) noexcept { __atomic_fetch_add(&value_, amount, __ATOMIC_RELAXED); }
    void subtract(const std::uint64_t amount = 1U) noexcept {
        __atomic_fetch_sub(&value_, amount, __ATOMIC_RELAXED);
    }
    // Adds one and returns the new value.
    [[nodiscard]] std::uint64_t next() noexcept {
        const std::uint64_t result = __atomic_add_fetch(&value_, 1U, __ATOMIC_RELAXED);
        return result;
    }
    // Raises the value to `seen` when it is lower.
    void raise_to(const std::uint64_t seen) noexcept {
        std::uint64_t current = __atomic_load_n(&value_, __ATOMIC_RELAXED);
        while (current < seen) {
            const bool raised =
                __atomic_compare_exchange_n(&value_, &current, seen, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
            if (raised) {
                break;
            }
        }
    }
    [[nodiscard]] std::uint64_t load() const noexcept {
        const std::uint64_t result = __atomic_load_n(&value_, __ATOMIC_RELAXED);
        return result;
    }

private:
    std::uint64_t value_{};
};

// What DispatchPostQueue::post did.
enum class DispatchPost : std::uint8_t {
    // Queued; a wake was asked already and not yet answered by a take.
    queued,
    // Queued, and the wake is this post's to ask (the host's wake).
    queued_wake,
    // maximum_posted_callbacks works are posted and not yet popped:
    // nothing queued.
    full,
    // The dispatcher shut down: nothing queued.
    closed,
};

// The window's posted work (coordinator ruling 2026-12-05, option 2: the
// dispatcher is the owner's lock-free MPSC batch queue). Producers on any
// thread post without a lock; the one consumer, the root's thread, takes
// what was posted into a list it alone holds and drains it there, honouring
// each work's cancel (a flag in its state word, set by compare-exchange from
// pending, so a cancel racing the drain either wins before the drain's own
// compare-exchange to running or loses after it).
//
// The protocol and its memory orders (proofs/genmc/gui_forms_dispatch_post.c,
// RC11 and IMM; obligation gui_forms.detail.dispatchpostqueue.
// handoff_weak_memory, dispatch_post_queue.ic.toml):
//   bound:  a post adds one to `pending` (relaxed) and refuses, taking it
//           back, when it held maximum_posted_callbacks already; the
//           consumer takes one back as it pops a work. Read-modify-writes
//           of one word: racing posts never exceed the bound.
//   post:   the work's own reference, then the push (BatchQueue::push,
//           release), then an exchange of `wake_asked` with 1 (acq_rel):
//           the post that finds 0 asks the host's wake.
//   take:   an exchange of `wake_asked` with 0 (acq_rel), then the take
//           (BatchQueue::take, acquire). A post whose exchange the take's
//           exchange reads from happened before the take, so the take holds
//           its work; a post the take misses finds `wake_asked` 0 or one a
//           later post set, whose wake is still to be answered: no work is
//           left queued with no wake asked.
//   close:  BatchQueue::close (the seal): every post either queued before
//           it, and the close holds its work, or finds the seal.
//
// Thread: post, pending(), closed() and wake_asked() from any thread; every
// other member from the consumer only.
// ic: gui_forms::detail::DispatchPostQueue: generated from src/core/dispatcher/state/dispatch_post_queue.ic.toml by
// ic: tools/ic_declarations.py; edit the declaration, not these lines. Thread: any, unless a call says otherwise.
class DispatchPostQueue final {
public:
    DispatchPostQueue() noexcept = default;
    DispatchPostQueue(const DispatchPostQueue&) = delete;
    DispatchPostQueue& operator=(const DispatchPostQueue&) = delete;
    DispatchPostQueue(DispatchPostQueue&&) = delete;
    DispatchPostQueue& operator=(DispatchPostQueue&&) = delete;
    // Closes the queue and releases every work it still holds.
    ~DispatchPostQueue();

    // Queues `work` within the bound, or refuses it.
    // ic: Returns DispatchPost. Transfers a reference to the work from caller to queue.
    [[nodiscard]] DispatchPost post(const std::shared_ptr<DispatchWork>& work) noexcept;
    // Gives back `work`'s place in the bound, once however many ask: the
    // pop does, and a post that withdrew its work does at once, so a
    // failed post leaves nothing pending while its work waits for the
    // consumer to drop it.
    void give_back(DispatchWork& work) noexcept;
    // A post whose host wake failed: the next post asks again.
    void forget_wake() noexcept { wake_asked_.store(0U, stxlib::MemoryOrder::release); }
    // Asks for a wake on the consumer's behalf (work left behind a turn):
    // true when none was asked, so the wake is the caller's to ask.
    [[nodiscard]] bool ask_wake() noexcept;
    [[nodiscard]] bool wake_asked() const noexcept {
        const bool result = wake_asked_.load(stxlib::MemoryOrder::acquire) != 0U;
        return result;
    }
    // Works posted and not yet popped, held or queued, less those a failed
    // post withdrew.
    [[nodiscard]] std::size_t pending() const noexcept {
        const std::size_t result = pending_.load(stxlib::MemoryOrder::relaxed);
        return result;
    }
    // Whether the queue was closed (true stays true).
    [[nodiscard]] bool closed() const noexcept { return queue_.closed(); }

    // The consumer: holds what was posted since its last take, after what
    // it holds, and answers the wake asked for it.
    // ic: Thread: ui. Transfers every queued work from queue to the consumer's held list.
    void take() noexcept;
    // The consumer: closes the queue (every later post refuses) and holds
    // what was posted.
    // ic: Thread: ui. Transfers every queued work from queue to the consumer's held list.
    void close() noexcept;
    // The consumer's held works, in the order taken.
    [[nodiscard]] std::size_t held() const noexcept { return held_count_; }
    [[nodiscard]] const DispatchWork* front() const noexcept { return held_first_; }
    // The taken ordinal of the held work at `index` (below held()).
    [[nodiscard]] std::uint64_t ordinal_at(std::size_t index) const noexcept;
    // Pops the first held work (held() is not 0), giving back its place in
    // the bound and its own reference.
    // ic: Thread: ui. Returns std::shared_ptr<DispatchWork>, owned by the caller.
    [[nodiscard]] std::shared_ptr<DispatchWork> pop_front() noexcept;
    // Pops every held work that was cancelled, releasing its callback;
    // returns how many, those a failed post withdrew left uncounted.
    [[nodiscard]] std::size_t remove_cancelled() noexcept;
    // Whether a held synchronous invoke is still pending.
    [[nodiscard]] bool holds_waiting_invoke() const noexcept;

private:
    void hold(stxlib::detail::BatchQueue<DispatchWork>::Batch batch) noexcept;

    stxlib::detail::BatchQueue<DispatchWork> queue_{};
    stxlib::AtomicWord pending_{};
    stxlib::AtomicWord wake_asked_{};
    DispatchWork* held_first_{};
    DispatchWork* held_last_{};
    std::size_t held_count_{};
    std::uint64_t next_ordinal_{1U};
};

struct DispatcherState final {
    explicit DispatcherState(stxlib::ThreadIdentity thread) : ui_thread(thread) {}

    // Orders the host's wake against its removal (wake_host_locked), and a
    // synchronous post against a removal of the wake handler. Nothing else.
    mutable stxlib::Mutex mutex;
    DispatchPostQueue posts;
    // Under `mutex`.
    std::function<void()> wake;
    stxlib::ThreadIdentity ui_thread;
    DispatchCount sequences;
    DispatchCount posted;
    DispatchCount invoked;
    DispatchCount cancelled;
    DispatchCount faulted;
    DispatchCount wake_requests;
    DispatchCount coalesced_wakes;
    DispatchCount synchronous_invocations;
    DispatchCount inline_invocations;
    DispatchCount marshalled_invocations;
    DispatchCount maximum_pending;
    // Work refused while the window is being destroyed (see closing()).
    DispatchCount teardown_refusals;

    // Whether the dispatcher still accepts work: not shut down
    // (close_dispatcher closes `posts`).
    [[nodiscard]] bool accepting() const noexcept { return !posts.closed(); }
    // Set when the window's destructor starts. A post that finds the
    // dispatcher shut down while this holds is refused by name (the
    // operation is returned already cancelled) instead of throwing: work
    // posted from a teardown notification could never run, so it meets the
    // fate it would have met a moment earlier, when shutdown cancelled
    // everything pending. Outside teardown, posting after shutdown throws.
    [[nodiscard]] bool closing() const noexcept {
        const bool result = closing_word.load(stxlib::MemoryOrder::acquire) != 0U;
        return result;
    }
    stxlib::AtomicWord closing_word{};
};

// The blocking invokes of one thread that its owner may revoke: a
// sub-surface's thread, which its parent joins on the parent's UI thread
// (SubSurfaceThread::stop). While the parent is in that join it cannot run a
// synchronous invoke the sub-surface made onto it, so the stop revokes them:
// the invoke waiting now is cancelled, and every later one is refused as
// cancelled, never queued. `mutex` guards the other fields and is a leaf
// lock: post_dispatch takes it under a dispatcher's, and nothing is taken
// under it.
struct RevocableInvokes final {
    stxlib::Mutex mutex;
    bool revoked{};
    // The synchronous invoke this thread queued last; expired or terminal
    // once it ran.
    std::weak_ptr<DispatchWork> waiting{};
};

// Revokes `invokes` (see RevocableInvokes). Any thread; idempotent.
void revoke_invokes(RevocableInvokes& invokes) noexcept;

// Seals `state`: removes the host wake, closes the queue (every later post
// refuses) and cancels everything posted, notifying synchronous waiters.
// SurfaceRoot::close_dispatcher on the window's own thread; the root of a
// killed ManagedThread (sub_surface.cpp) for a consumer that is gone, on
// whichever thread reclaims it. Idempotent.
void close_dispatcher_state(DispatcherState& state) noexcept;

// Names the calling thread's revocable invokes (null: none, the default).
// Set by the thread itself, at its start, and cleared before it ends; an
// observer, so the caller keeps them alive until it clears them.
void set_thread_revocable_invokes(RevocableInvokes* invokes) noexcept;

// The model's causal path (the MCP dialogs design, M6). The model call
// whose own code the calling thread runs now: its act, synchronously, or
// work that act posted (the post carries the call, DispatchWork), or a
// close it asked for. 0 on every other path: a timer's tick, a frame
// callback, a worker's post, the user's input, any post made off the path.
// Only a dialog opened on the path is the model's; any other is the
// program's. Each thread reads and writes only its own.
[[nodiscard]] std::uint64_t current_model_cause() noexcept;
// Sets the calling thread's model cause for its lifetime and restores the
// one before (0 clears it: a nested loop, a timer's tick).
class ModelCauseScope final {
public:
    explicit ModelCauseScope(std::uint64_t cause) noexcept;
    ~ModelCauseScope();
    ModelCauseScope(const ModelCauseScope&) = delete;
    ModelCauseScope& operator=(const ModelCauseScope&) = delete;
    ModelCauseScope(ModelCauseScope&&) = delete;
    ModelCauseScope& operator=(ModelCauseScope&&) = delete;

private:
    std::uint64_t previous_{};
};

// Calls the host's wake, counting the request; nothing without a wake
// handler (one set later wakes for what is pending,
// set_dispatch_wake_handler). Call with `mutex` held: a host removing its
// handler (set_dispatch_wake_handler, begin_dispatcher_teardown) waits for a
// wake already under way and is never called after it returns. Every host's
// wake only signals (a flag, a posted message, a pipe byte, a queued block)
// and never re-enters the dispatcher. A wake that throws (it could not
// allocate its message or block) leaves the request uncounted and the wake
// unasked (DispatchPostQueue::forget_wake), so the next post wakes again,
// and the exception leaves to the caller.
void wake_host_locked(DispatcherState& state);
// wake_host_locked under `mutex`.
void wake_host(DispatcherState& state);

// What a post did (post_dispatch_outcome). Only `posted` and `refused`
// fill the caller's operation.
enum class PostOutcome : std::uint8_t {
    posted,
    // Refused by name: the window's teardown began, or the calling thread's
    // blocking invokes were revoked. The operation is already cancelled.
    refused,
    // The dispatcher shut down; nothing was posted.
    closed,
    // maximum_posted_callbacks works are pending; nothing was posted.
    queue_full,
};

// Posts like post_dispatch, but returns the expected outcomes (a full queue,
// a closed dispatcher, a refusal) instead of throwing them, for a caller that
// must tell them apart (the background worker's thread). `operation`
// receives the posted or refused work. A missing callback or dispatcher, a
// synchronous post without a running host, and a failed host wake still
// throw, as in post_dispatch, and leave nothing posted.
[[nodiscard]] PostOutcome post_dispatch_outcome(
    const std::shared_ptr<DispatcherState>& state,
    std::weak_ptr<const DispatchOwner> owner,
    bool requires_owner,
    std::function<void()> callback,
    bool synchronous,
    bool refuse_when_closed,
    DispatchOperation& operation);

// post_dispatch_outcome for callers that treat a closed dispatcher and a full
// queue as errors: they throw std::logic_error and std::length_error.
[[nodiscard]] DispatchOperation post_dispatch(
    const std::shared_ptr<DispatcherState>& state,
    std::weak_ptr<const DispatchOwner> owner,
    bool requires_owner,
    std::function<void()> callback,
    bool synchronous = false,
    bool refuse_when_closed = false);

} // namespace gui_forms::detail
