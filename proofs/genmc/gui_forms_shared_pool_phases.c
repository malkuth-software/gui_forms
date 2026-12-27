// Weak-memory model check of the shared worker pool's phases
// (obligation gui_forms.atomicthreadpool.shared_phases_weak_memory,
// include/gui_forms/threading.ic.toml): callers claiming the pool while its
// last user shuts it down and its next user opens it again.
//
// The protocol, from src/core/threading/worker.cpp (keep the two in step):
//   claim_shared: idle to busy, or unmade to busy and then make the pool;
//     each one compare-exchange, acquire; tried again while the pool is
//     found idle or unmade, so a refusal never names either.
//   begin_shared: once published, busy to held (acquire-release).
//   release_shared: busy or held to idle; closing to joining, then join the
//     pool (close) and move joining to closed, or, when it was opened
//     meanwhile, reopening to unmade (release).
//   run_shared_in_turn: claim; else, on busy, wait for the phase to change
//     and try again; else run inline.
//   shut_down: busy or held to closing (acquire-release), the holder joins
//     it; reopening back to joining; idle or unmade to busy (acquire),
//     close the pool if it was made, store closed (release).
//   reopen: closed to unmade, closing to held, joining to reopening
//     (acquire-release). Never at the same time as shut_down: one thread
//     calls both.
//
// The pool object is plain memory (`made`): a maker, a user or a closer not
// ordered after the one before it is GenMC's non-atomic race. Making a pool
// that exists, or using or closing one that does not, is an assertion.
//
// Waits are one look, judged at the end, as in
// gui_forms_core_decode_crew.c.
//
// Scenarios (-DSCENARIO=n):
//   1  a made pool; a caller runs one batch while the lifecycle thread
//      shuts down and opens again; then a second caller in turn.
//   2  a made pool; an open batch (held) ends while the lifecycle thread
//      shuts down and opens again, beside a caller in turn.
//   3  a guest module's start: closed, and opened while a caller claims;
//      then a shutdown.
//   4  as 1, with a second shutdown after the opening.
// In 1 and 2 the pool ends open: idle with a pool, or unmade without one.
// In 3 and 4 it ends closed with no pool.
// The checker is shown to see:
//   -DBROKEN_CLOSING_TO_UNMADE  reopen lets a claim make a pool while the
//                               old one is still held: "make_once" or a race.
//   -DBROKEN_CLOSING_LEFT       reopen leaves closing: the holder closes
//                               the pool for good: "open_at_end".
//   -DBROKEN_RELAXED_CLOSE      scenario 2: closed is stored relaxed: a race on
//                               the pool.
//   -DBROKEN_CLOSE_WITHOUT_TAKING  the holder joins on a look at closing, and
//                               stores closed over a reopen: "open_at_end".
//   -DBROKEN_CLAIM_ONCE         scenario 2: a claim that finds the pool given
//                               back between its two looks answers idle, and
//                               a caller in turn waits on it: "no_deadlock".
//
// Run (GenMC 0.20), under RC11 (the default) and under IMM:
//   genmc --disable-estimation -- -DSCENARIO=1 proofs/genmc/gui_forms_shared_pool_phases.c
//   genmc --disable-estimation --imm -- -DSCENARIO=1 proofs/genmc/gui_forms_shared_pool_phases.c

#include <assert.h>
#include <genmc.h>
#include <pthread.h>
#include <stdatomic.h>

#ifndef SCENARIO
#define SCENARIO 1
#endif

#define UNMADE 0
#define IDLE 1
#define BUSY 2
#define CLOSING 3
#define CLOSED 4
#define HELD 5
#define JOINING 6
#define REOPENING 7

#if defined(BROKEN_RELAXED_CLOSE)
#define CLOSE_ORDER memory_order_relaxed
#else
#define CLOSE_ORDER memory_order_release
#endif

static _Atomic int phase;
static int made;
static _Atomic int batches;
static _Atomic int waiter_stopped;
static _Atomic int waiter_saw;

static int exchange(int* seen, int next, memory_order success) {
    return atomic_compare_exchange_strong_explicit(&phase, seen, next, success, memory_order_acquire);
}

static void make_pool(void) {
    assert(made == 0 && "make_once");
    made = 1;
}

static void close_pool(void) {
    assert(made == 1 && "close_what_was_made");
    made = 0;
}

static void run_batch(void) {
    assert(made == 1 && "a_batch_has_a_pool");
    atomic_fetch_add_explicit(&batches, 1, memory_order_relaxed);
}

// claim_shared.
static int claim(int* seen) {
    *seen = IDLE;
#if defined(BROKEN_CLAIM_ONCE)
    if (exchange(seen, BUSY, memory_order_acquire)) return 1;
    if (*seen != UNMADE) return 0;
    if (!exchange(seen, BUSY, memory_order_acquire)) return 0;
    make_pool();
    return 1;
#else
    while (*seen == IDLE || *seen == UNMADE) {
        int taken = *seen;
        if (!exchange(seen, BUSY, memory_order_acquire)) continue;
        if (taken == UNMADE) make_pool();
        return 1;
    }
    return 0;
#endif
}

// release_shared.
static void release_pool(void) {
    int expected = atomic_load_explicit(&phase, memory_order_acquire);
#if defined(BROKEN_CLOSE_WITHOUT_TAKING)
    while (expected == BUSY || expected == HELD) {
        if (exchange(&expected, IDLE, memory_order_release)) return;
    }
    close_pool();
    // An exchange, as GenMC refuses a store unordered with a compare-exchange.
    atomic_exchange_explicit(&phase, CLOSED, memory_order_release);
#else
    for (;;) {
        assert((expected == BUSY || expected == HELD || expected == CLOSING) && "a_holder_sees_its_phase");
        int next = expected == CLOSING ? JOINING : IDLE;
        if (exchange(&expected, next, memory_order_acq_rel)) {
            if (next == JOINING) break;
            return;
        }
    }
    close_pool();
    expected = JOINING;
    while (!atomic_compare_exchange_strong_explicit(&phase, &expected, expected == REOPENING ? UNMADE : CLOSED,
                                                    CLOSE_ORDER, memory_order_relaxed)) {
        assert((expected == REOPENING || expected == JOINING) && "only_the_lifecycle_moves_a_join");
    }
#endif
}

// shut_down.
static void shut_down(void) {
    int seen = atomic_load_explicit(&phase, memory_order_acquire);
    while (seen != CLOSED && seen != CLOSING && seen != JOINING) {
        if (seen == BUSY || seen == HELD || seen == REOPENING) {
            if (exchange(&seen, seen == REOPENING ? JOINING : CLOSING, memory_order_acq_rel)) return;
            continue;
        }
        int taken = seen;
        if (!exchange(&seen, BUSY, memory_order_acquire)) continue;
        if (taken == IDLE) close_pool();
        atomic_store_explicit(&phase, CLOSED, CLOSE_ORDER);
        return;
    }
}

// reopen.
static void reopen(void) {
    int seen = atomic_load_explicit(&phase, memory_order_acquire);
#if defined(BROKEN_CLOSING_LEFT)
    while (seen == CLOSED) {
        if (exchange(&seen, UNMADE, memory_order_acq_rel)) return;
    }
#elif defined(BROKEN_CLOSING_TO_UNMADE)
    while (seen == CLOSED || seen == CLOSING) {
        if (exchange(&seen, UNMADE, memory_order_acq_rel)) return;
    }
#else
    while (seen == CLOSED || seen == CLOSING || seen == JOINING) {
        int opened = seen == CLOSED ? UNMADE : seen == CLOSING ? HELD : REOPENING;
        if (exchange(&seen, opened, memory_order_acq_rel)) return;
    }
#endif
}

// run_shared (scenarios 1 and 3), or begin_shared and finish (2).
static void* caller(void* argument) {
    (void)argument;
    int seen;
    if (!claim(&seen)) return 0;
#if SCENARIO == 2
    int claimed = BUSY;
    exchange(&claimed, HELD, memory_order_acq_rel);
#endif
    run_batch();
    release_pool();
    return 0;
}

// run_shared_in_turn.
static void in_turn(void) {
    for (int round = 0; round < 3; ++round) {
        int seen;
        if (claim(&seen)) {
            run_batch();
            release_pool();
            return;
        }
#if defined(BROKEN_CLAIM_ONCE)
        if (seen == CLOSED || seen == HELD || seen == CLOSING || seen == JOINING || seen == REOPENING) return;
#else
        if (seen != BUSY) return;
#endif
        if (atomic_load_explicit(&phase, memory_order_acquire) == seen) {
            atomic_store_explicit(&waiter_saw, seen, memory_order_relaxed);
            atomic_store_explicit(&waiter_stopped, 1, memory_order_relaxed);
            return;
        }
    }
    // A bound of the model.
    __VERIFIER_assume(0);
}

static void* turn_caller(void* argument) {
    (void)argument;
    in_turn();
    return 0;
}

static void* lifecycle(void* argument) {
    (void)argument;
#if SCENARIO == 3
    reopen();
#else
    shut_down();
    reopen();
#if SCENARIO == 4
    shut_down();
#endif
#endif
    return 0;
}

int main(void) {
#if SCENARIO == 3
    atomic_store_explicit(&phase, CLOSED, memory_order_relaxed);
#else
    made = 1;
    atomic_store_explicit(&phase, IDLE, memory_order_relaxed);
#endif
    pthread_t holder;
    pthread_t life;
    pthread_create(&holder, 0, caller, 0);
    pthread_create(&life, 0, lifecycle, 0);
#if SCENARIO == 2 || SCENARIO == 3
    pthread_t turn;
    pthread_create(&turn, 0, turn_caller, 0);
    pthread_join(turn, 0);
#endif
    pthread_join(holder, 0);
    pthread_join(life, 0);

    // A look made too early is not a finished execution.
    if (atomic_load(&waiter_stopped)) __VERIFIER_assume(atomic_load(&phase) == atomic_load(&waiter_saw));
    assert(!atomic_load(&waiter_stopped) && "no_deadlock");

    int ended = atomic_load(&phase);
#if SCENARIO == 4
    assert(ended == CLOSED && made == 0 && "closed_with_no_pool");
#else
    assert((ended == IDLE || ended == UNMADE) && "open_at_end");
    assert(made == (ended == IDLE ? 1 : 0) && "the_pool_matches_its_phase");
#endif
#if SCENARIO == 1
    // The next user's batch has the workers.
    int before = atomic_load(&batches);
    in_turn();
    assert(atomic_load(&batches) == before + 1 && "reopened");
#endif
#if SCENARIO == 3
    shut_down();
    assert(atomic_load(&phase) == CLOSED && made == 0 && "closed_with_no_pool");
#endif
    return 0;
}
