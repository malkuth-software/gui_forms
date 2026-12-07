// Weak-memory model check of the dispatcher's posting protocol (obligation
// gui_forms.detail.dispatchpostqueue.handoff_weak_memory,
// src/core/dispatcher/state/dispatch_post_queue.ic.toml; coordinator ruling
// 2026-12-05, option 2: posting goes through STXlib's BatchQueue, the
// consumer keeps the bound, cancel and remove).
//
// The protocol, from the code (keep the two in step):
//   post (DispatchPostQueue::post, post_dispatch.cpp): the callback's data
//     written; the bound reserved by a relaxed add to `pending`, given back
//     when it held BOUND already (full); the push (BatchQueue::push: a
//     compare-exchange of the head, release on success; the seal refuses,
//     and the reservation is given back); then an acq_rel exchange of
//     `wake_asked` with 1: the post that finds 0 asks the host's wake.
//   take (DispatchPostQueue::take): an acq_rel exchange of `wake_asked`
//     with 0; then BatchQueue::take (nothing if the head is the seal, else
//     an acquire exchange of the head with null), reversed into the held
//     list.
//   turn (SurfaceRoot::drain_posted_work): take, then each held work
//     popped (pop_front: give_back, an acq_rel exchange of the work's
//     `slot_returned` with 1, and, when it found 0, a relaxed subtraction
//     from `pending`) and run only
//     if its state goes from pending to running by compare-exchange
//     (acq_rel); a work found cancelled is skipped.
//   cancel (DispatchOperation::cancel, revoke_invokes): a compare-exchange
//     of the state from pending to cancelled (acq_rel).
//   close (SurfaceRoot::close_dispatcher, DispatchPostQueue::close):
//     BatchQueue::close (an acquire exchange of the head with the seal),
//     then every held work popped and cancelled.
// A post whose host wake failed withdraws its work (a cancel) and gives its
// place back by the same give_back, which the exchange makes once with the
// pop's; the wake's failure is outside the model with the wake.
// The host's wake is under the dispatcher's mutex and outside the model: a
// wake asked is a wake the host will answer with another turn, so a work
// the turn missed while the flag is asked is not stranded.
//
// Why no work is stranded: every post's exchange and the take's exchange
// are read-modify-writes of `wake_asked`, so the take's reads the latest
// post's before it in the flag's modification order, and the release
// sequence of every earlier post's exchange reaches it: each post before
// the take's exchange happened before the take, whose acquire exchange of
// the head then holds its work; each post after it finds 0, or 1 from a
// post after it, and the wake is asked. A clear by store reads from no post
// (BROKEN_STORE_CLEAR).
//
// The callback's data are relaxed atomics, not plain fields, so that a
// missing synchronisation shows as a stale value the assertion names
// rather than as a race report.
//
// Scenarios (-DSCENARIO=n):
//   1  posting racing a turn: two posts racing one turn. Every work the
//      turn ran it ran with its poster's data, and every work it did not
//      run leaves the wake asked.
//   2  a cancel racing a turn: one post, one cancel, one turn; main's turn
//      after the joins. The work is run or cancelled, never both, never
//      neither.
//   3  the bound under racing posts: three posts for a bound of two. Two
//      are admitted, one refused full; main's turn runs the two and the
//      count returns to zero.
//   4  a post racing the close: two posts racing the close. Every admitted
//      work is held by the close and cancelled; every other post refused.
// The checker is shown to see:
//   -DBROKEN_STORE_CLEAR         scenario 1: the take clears the flag with
//                                a release store: "no_stranded_work".
//   -DBROKEN_CANCEL_STORE        scenario 2: the cancel loads pending and
//                                then stores cancelled: "one_fate".
//   -DBROKEN_CHECK_THEN_ADD      scenario 3: the bound is checked by a
//                                load before the add: "within_bound".
//   -DBROKEN_FLAG_CLOSE          scenario 4: the close sets a flag the post
//                                reads before an unsealed push, then takes:
//                                "no_stranded_work".
//
// Run (GenMC 0.20), under RC11 (the default) and under IMM:
//   genmc --disable-estimation -- -DSCENARIO=1 proofs/genmc/gui_forms_dispatch_post.c
//   genmc --disable-estimation --imm -- -DSCENARIO=1 proofs/genmc/gui_forms_dispatch_post.c
// A passing run reports "No errors were detected"; a broken one reports
// "Assertion violation: <the assertion>".

#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>

#ifndef SCENARIO
#define SCENARIO 1
#endif

#define WORKS 3
#define NONE (-1)
// The closed head: no work's index.
#define SEAL WORKS
#define BOUND 2
// More attempts than there are other writes to the head in any scenario.
#define ATTEMPTS 8

#define PENDING 0
#define RUNNING 1
#define DONE 2
#define CANCELLED 3

#define QUEUED 0
#define FULL 1
#define CLOSED 2

#define DATA(work) (10 * ((work) + 1))

static _Atomic int head = NONE;
static _Atomic int link_of[WORKS];
static _Atomic int data_of[WORKS];
static _Atomic int state_of[WORKS];
static _Atomic int pending;
static _Atomic int slot_returned[WORKS];
static _Atomic int wake_asked;
#ifdef BROKEN_FLAG_CLOSE
static _Atomic int closed_flag;
#endif

// The consumer's (the root's thread, then main after the joins).
static int held[2 * WORKS];
static int held_count;
static int held_first;
static int ran[WORKS];
static int skipped[WORKS];
static int closed_held[WORKS];

// DispatchPostQueue::post. Returns QUEUED, FULL or CLOSED.
static int post(int work) {
    atomic_store_explicit(&data_of[work], DATA(work), memory_order_relaxed);
#ifdef BROKEN_CHECK_THEN_ADD
    if (atomic_load_explicit(&pending, memory_order_relaxed) >= BOUND) return FULL;
    atomic_fetch_add_explicit(&pending, 1, memory_order_relaxed);
#else
    int before = atomic_fetch_add_explicit(&pending, 1, memory_order_relaxed);
    if (before >= BOUND) {
        atomic_fetch_sub_explicit(&pending, 1, memory_order_relaxed);
        return FULL;
    }
#endif
#ifdef BROKEN_FLAG_CLOSE
    if (atomic_load_explicit(&closed_flag, memory_order_acquire)) {
        atomic_fetch_sub_explicit(&pending, 1, memory_order_relaxed);
        return CLOSED;
    }
#endif
    int expected = atomic_load_explicit(&head, memory_order_relaxed);
    int placed = 0;
    for (int attempt = 0; attempt < ATTEMPTS && !placed; ++attempt) {
        if (expected == SEAL) {
            atomic_fetch_sub_explicit(&pending, 1, memory_order_relaxed);
            return CLOSED;
        }
        atomic_store_explicit(&link_of[work], expected, memory_order_relaxed);
        placed = atomic_compare_exchange_strong_explicit(&head, &expected, work, memory_order_release,
                                                         memory_order_relaxed);
    }
    assert(placed);
    (void)atomic_exchange_explicit(&wake_asked, 1, memory_order_acq_rel);
    return QUEUED;
}

// Reverses a detached list onto the held list.
static void hold(int detached) {
    int ordered = NONE;
    int steps = 0;
    while (detached != NONE && steps < WORKS) {
        int following = atomic_load_explicit(&link_of[detached], memory_order_relaxed);
        atomic_store_explicit(&link_of[detached], ordered, memory_order_relaxed);
        ordered = detached;
        detached = following;
        ++steps;
    }
    assert(detached == NONE);
    while (ordered != NONE) {
        held[held_count] = ordered;
        ++held_count;
        ordered = atomic_load_explicit(&link_of[ordered], memory_order_relaxed);
    }
}

// DispatchPostQueue::take.
static void take(void) {
#ifdef BROKEN_STORE_CLEAR
    atomic_store_explicit(&wake_asked, 0, memory_order_release);
#else
    (void)atomic_exchange_explicit(&wake_asked, 0, memory_order_acq_rel);
#endif
    if (atomic_load_explicit(&head, memory_order_relaxed) == SEAL) return;
    hold(atomic_exchange_explicit(&head, NONE, memory_order_acquire));
}

// DispatchPostQueue::give_back.
static void give_back(int work) {
    if (atomic_exchange_explicit(&slot_returned[work], 1, memory_order_acq_rel) != 0) return;
    atomic_fetch_sub_explicit(&pending, 1, memory_order_relaxed);
}

// DispatchPostQueue::pop_front.
static int pop_front(void) {
    int work = held[held_first];
    ++held_first;
    give_back(work);
    return work;
}

// SurfaceRoot::drain_posted_work.
static void turn(void) {
    take();
    while (held_first < held_count) {
        int work = pop_front();
        int expected = PENDING;
        if (!atomic_compare_exchange_strong_explicit(&state_of[work], &expected, RUNNING, memory_order_acq_rel,
                                                     memory_order_acquire)) {
            ++skipped[work];
            continue;
        }
        int data_intact = atomic_load_explicit(&data_of[work], memory_order_relaxed) == DATA(work);
        assert(data_intact);
        ++ran[work];
        atomic_store_explicit(&state_of[work], DONE, memory_order_release);
    }
}

// DispatchOperation::cancel. Returns 1 when it cancelled the work.
static int cancel(int work) {
#ifdef BROKEN_CANCEL_STORE
    if (atomic_load_explicit(&state_of[work], memory_order_acquire) != PENDING) return 0;
    atomic_store_explicit(&state_of[work], CANCELLED, memory_order_release);
    return 1;
#else
    int expected = PENDING;
    return atomic_compare_exchange_strong_explicit(&state_of[work], &expected, CANCELLED, memory_order_acq_rel,
                                                   memory_order_acquire);
#endif
}

// SurfaceRoot::close_dispatcher.
static void close_dispatcher(void) {
#ifdef BROKEN_FLAG_CLOSE
    atomic_store_explicit(&closed_flag, 1, memory_order_release);
    hold(atomic_exchange_explicit(&head, NONE, memory_order_acquire));
#else
    int detached = atomic_exchange_explicit(&head, SEAL, memory_order_acquire);
    if (detached != SEAL) hold(detached);
#endif
    while (held_first < held_count) {
        int work = pop_front();
        (void)cancel(work);
        ++closed_held[work];
    }
}

static int outcome[WORKS];

static void* poster(void* argument) {
    int work = (int)(long)argument;
    outcome[work] = post(work);
    return 0;
}

static void init(void) {
    for (int work = 0; work < WORKS; ++work) {
        atomic_init(&link_of[work], NONE);
        atomic_init(&state_of[work], PENDING);
    }
}

#if SCENARIO == 1

static void* consumer(void* argument) {
    (void)argument;
    turn();
    return 0;
}

int main(void) {
    init();
    pthread_t threads[3];
    pthread_create(&threads[0], 0, poster, (void*)0L);
    pthread_create(&threads[1], 0, poster, (void*)1L);
    pthread_create(&threads[2], 0, consumer, 0);
    for (int t = 0; t < 3; ++t) pthread_join(threads[t], 0);
    int asked = atomic_load_explicit(&wake_asked, memory_order_relaxed);
    for (int work = 0; work < 2; ++work) {
        int no_stranded_work = ran[work] == 1 || asked == 1;
        assert(no_stranded_work);
    }
    // The wake's turn: everything posted runs once.
    turn();
    for (int work = 0; work < 2; ++work) {
        int ran_once = ran[work] == 1;
        assert(ran_once);
    }
    return 0;
}

#elif SCENARIO == 2

static int cancel_won;

static void* canceller(void* argument) {
    (void)argument;
    cancel_won = cancel(0);
    return 0;
}

static void* consumer(void* argument) {
    (void)argument;
    turn();
    return 0;
}

int main(void) {
    init();
    pthread_t threads[3];
    pthread_create(&threads[0], 0, poster, (void*)0L);
    pthread_create(&threads[1], 0, canceller, 0);
    pthread_create(&threads[2], 0, consumer, 0);
    for (int t = 0; t < 3; ++t) pthread_join(threads[t], 0);
    turn();
    int one_fate = (ran[0] == 1) != (cancel_won == 1) && ran[0] + skipped[0] == 1;
    assert(one_fate);
    int all_given_back = atomic_load_explicit(&pending, memory_order_relaxed) == 0;
    assert(all_given_back);
    return 0;
}

#elif SCENARIO == 3

int main(void) {
    init();
    pthread_t threads[3];
    for (long work = 0; work < 3; ++work) pthread_create(&threads[work], 0, poster, (void*)work);
    for (int t = 0; t < 3; ++t) pthread_join(threads[t], 0);
    int admitted = 0;
    for (int work = 0; work < 3; ++work) admitted += outcome[work] == QUEUED;
    int within_bound = admitted <= BOUND;
    assert(within_bound);
    int bound_filled = admitted == BOUND;
    assert(bound_filled);
    turn();
    int ran_admitted = 1;
    for (int work = 0; work < 3; ++work) ran_admitted = ran_admitted && ran[work] == (outcome[work] == QUEUED);
    assert(ran_admitted);
    int all_given_back = atomic_load_explicit(&pending, memory_order_relaxed) == 0;
    assert(all_given_back);
    return 0;
}

#elif SCENARIO == 4

static void* closer(void* argument) {
    (void)argument;
    close_dispatcher();
    return 0;
}

int main(void) {
    init();
    pthread_t threads[3];
    pthread_create(&threads[0], 0, poster, (void*)0L);
    pthread_create(&threads[1], 0, poster, (void*)1L);
    pthread_create(&threads[2], 0, closer, 0);
    for (int t = 0; t < 3; ++t) pthread_join(threads[t], 0);
    for (int work = 0; work < 2; ++work) {
        int no_stranded_work = outcome[work] == CLOSED || (closed_held[work] == 1 &&
                               atomic_load_explicit(&state_of[work], memory_order_relaxed) == CANCELLED);
        assert(no_stranded_work);
    }
    int all_given_back = atomic_load_explicit(&pending, memory_order_relaxed) == 0;
    assert(all_given_back);
    return 0;
}

#else
#error "SCENARIO must be 1, 2, 3 or 4"
#endif
