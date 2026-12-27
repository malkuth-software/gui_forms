// Weak-memory model check of the core fonts' start on the shared pool
// (obligation gui_forms.bundledfontset.core_decode_crew_never_deadlocks,
// src/core/resources/fonts/bundled_font_set.ic.toml): one begin_shared batch
// of a leader and its helpers sharing the eager decode's steps, beside the
// shared pool's held phase and the UI thread's finish.
//
// The protocol, from the code (keep the two in step):
//   STXlib AtomicPool (src/core/thread_pool.cpp run_worker, its "Claim
//     order" contract): a worker claims a ticket by fetch_sub on the
//     batch's remaining count and runs that task; tickets count down, so
//     the last task is claimed first. A claim of one ticket stands for a
//     claim of a block (a block runs its tickets highest first too).
//   CoreFontStart::publish (core_font_start.cpp): the helpers, then the
//     leader, last.
//   BundledFontSet::lead_core_decode (bundled_font_set.cpp): for each eager
//     group, stop once cancellation is requested; enter its gate only if it
//     is open (try_enter_gate, one compare-exchange, acquire); decode it,
//     each step through run_crew_step; finish the gate (release). CrewEnd
//     stores crew_ended in the generation (release) on every path out.
//   run_crew_step: the step stored, finished stored 0, the claim word
//     stored (generation, call count, next call 0; release), the
//     generation stored (release); calls claimed and run as a helper does;
//     then a wait until finished equals the call count.
//   help_core_decode / run_crew_calls: wait for the generation to change
//     from the one last seen; crew_ended returns; else claim calls of that
//     generation by compare-exchange on the claim word (acquire-release)
//     while its tag matches and a call is left, run each, add to finished
//     (acquire-release).
//   worker.cpp (the shared pool's phase): begin_shared claims the pool
//     (idle to busy), publishes, then moves busy to held (acquire-release)
//     and notifies. run_shared_in_turn on another thread: claim, else run
//     inline when the phase is held (or closed, closing, or the caller is a
//     shared task), else wait for the phase to change and try again.
//     SharedBatch::finish (the owner thread): waits for every task, then
//     gives the pool back (idle, release).
//     The phases of a shutdown and a reopen are
//     gui_forms_shared_pool_phases.c's.
//   ~CoreFontStart: cancellation requested, then finish.
//
// Waits. Each wait is one look at the awaited word, as in
// stxlib_pool_wake.c: a thread whose look fails records what it awaits and
// stops, as a blocked thread would. After every thread has finished or
// stopped, main judges: an execution in which some stopped thread's
// awaited condition holds at the end was a look made too early (GenMC
// explores the same execution with the look after the write), and is not a
// finished one (assume). In every other execution a stopped thread waits
// for a condition that nothing left can make true: a deadlock, the
// assertion "no_deadlock". The pool's wake is not modelled: the workers
// start after the batch is published (proved by STXlib's
// proofs/genmc/stxlib_pool_wake.c).
//
// The decode's calls write plain memory: a leader that reads a step's
// results not ordered after its calls shows as GenMC's non-atomic race or
// as the assertion "step_complete".
//
// Scenarios (-DSCENARIO=n):
//   1  one worker, a helper and the leader (more tasks than workers: the
//      claim order alone keeps a worker free for the leader); one group of
//      one step of two calls. The UI thread finishes the batch.
//   2  two workers, two helpers and the leader; one group of two steps of
//      two calls: every call of every step runs once, each step's results
//      are whole when the leader goes on, the crew ends.
//   3  the held phase: the UI thread begins the batch, then waits for
//      another thread T (the UI waits on X), then requests cancellation and
//      finishes. T runs a batch in turn meanwhile; two groups, the leader
//      stops between them once cancelled.
//   4  the UI thread holds group 0's gate (it is decoding that group for a
//      request) while it finishes the batch (its own next shared call ends
//      its batch first); the leader leaves the group to it.
// In each: no deadlock, every task of a begun batch runs once and the crew
// ends, every claimed call runs once.
// The checker is shown to see:
//   -DBROKEN_LEADER_FIRST       scenario 1: the leader is the batch's first
//                               task (claimed last): the worker holds the
//                               helper, which waits for a leader that never
//                               starts: "no_deadlock".
//   -DBROKEN_IGNORE_HELD        scenario 3: run_shared_in_turn waits behind
//                               the held phase: T waits for the UI's
//                               finish while the UI waits for T:
//                               "no_deadlock".
//   -DBROKEN_LEADER_WAITS_GATE  scenario 4: the leader waits for a busy
//                               gate (enter_gate) instead of leaving it:
//                               it waits for the UI, which waits for the
//                               batch: "no_deadlock".
//
// Run (GenMC 0.20), under RC11 (the default) and under IMM:
//   genmc --disable-estimation -- -DSCENARIO=1 proofs/genmc/gui_forms_core_decode_crew.c
//   genmc --disable-estimation --imm -- -DSCENARIO=1 proofs/genmc/gui_forms_core_decode_crew.c
// A passing run reports "No errors were detected"; a broken one reports
// "Assertion violation: <the assertion>".

#include <assert.h>
#include <genmc.h>
#include <pthread.h>
#include <stdatomic.h>

#ifndef SCENARIO
#define SCENARIO 1
#endif

#if SCENARIO == 1
#define WORKERS 1
#define HELPERS 1
#define GROUPS 1
#define STEPS 1
#elif SCENARIO == 2
#define WORKERS 2
#define HELPERS 2
#define GROUPS 1
#define STEPS 2
#elif SCENARIO == 3
#define WORKERS 1
#define HELPERS 1
#define GROUPS 2
#define STEPS 1
#else
#define WORKERS 1
#define HELPERS 1
#define GROUPS 1
#define STEPS 1
#endif

#define CALLS 2
#define TASKS (HELPERS + 1)
#define ALL_STEPS (GROUPS * STEPS)

#define LEADER 1
#define HELPER 2

// The claim word: generation << 16 | call count << 8 | next call.
#define CREW_ENDED 0xff
#define GENERATION_SHIFT 16
#define COUNT_SHIFT 8
#define FIELD_MASK 0xff

// The gate states (bundled_font_set.cpp).
#define GATE_OPEN 0
#define GATE_RUNNING 1
#define GATE_DONE 2

// The shared pool's phases (worker.cpp).
#define PHASE_IDLE 1
#define PHASE_BUSY 2
#define PHASE_HELD 5

// What a stopped thread awaits.
#define AWAIT_NOTHING 0
#define AWAIT_GENERATION_CHANGE 1
#define AWAIT_FINISHED 2
#define AWAIT_BATCH 3
#define AWAIT_OTHER_THREAD 4
#define AWAIT_PHASE_CHANGE 5
#define AWAIT_GATE 6

// Threads: the workers, then T (scenario 3), then the UI (main).
#define THREAD_T WORKERS
#define THREAD_UI (WORKERS + 1)
#define THREADS (WORKERS + 2)

static int kind[TASKS];
static _Atomic long remaining;
static _Atomic int tasks_done;
static _Atomic int task_runs[TASKS];

static _Atomic int generation;
static _Atomic int claim;
static _Atomic int finished;
static _Atomic int step;
static _Atomic int call_runs[ALL_STEPS][CALLS];
static int results[ALL_STEPS][CALLS];

static _Atomic int gate[GROUPS];
static _Atomic int cancelled;
static _Atomic int phase = PHASE_IDLE;
static _Atomic int other_done;
static _Atomic int begun;

static _Atomic int awaits[THREADS];
static _Atomic int awaited_value[THREADS];

static void stop(int thread, int what, int value) {
    atomic_store_explicit(&awaited_value[thread], value, memory_order_relaxed);
    atomic_store_explicit(&awaits[thread], what, memory_order_relaxed);
}

static void run_call(int at_step, int call) {
    results[at_step][call] = 100 + call;
    atomic_fetch_add_explicit(&call_runs[at_step][call], 1, memory_order_relaxed);
}

// run_crew_calls.
static void run_crew_calls(int seen) {
    int tag = seen << GENERATION_SHIFT;
    for (;;) {
        int word = atomic_load_explicit(&claim, memory_order_acquire);
        if ((word & ~((FIELD_MASK << COUNT_SHIFT) | FIELD_MASK)) != tag) return;
        int calls = (word >> COUNT_SHIFT) & FIELD_MASK;
        int call = word & FIELD_MASK;
        if (call >= calls) return;
        if (!atomic_compare_exchange_strong_explicit(&claim, &word, word + 1, memory_order_acq_rel,
                                                     memory_order_acquire))
            continue;
        int at_step = atomic_load_explicit(&step, memory_order_acquire);
        run_call(at_step, call);
        atomic_fetch_add_explicit(&finished, 1, memory_order_acq_rel);
    }
}

// run_crew_step: 0 when the leader's look at finished failed (it stopped).
static int run_crew_step(int thread, int at_step) {
    int next = atomic_load_explicit(&generation, memory_order_relaxed) + 1;
    atomic_store_explicit(&step, at_step, memory_order_release);
    atomic_store_explicit(&finished, 0, memory_order_release);
    atomic_store_explicit(&claim, (next << GENERATION_SHIFT) | (CALLS << COUNT_SHIFT), memory_order_release);
    atomic_store_explicit(&generation, next, memory_order_release);
    run_crew_calls(next);
    if (atomic_load_explicit(&finished, memory_order_acquire) != CALLS) {
        stop(thread, AWAIT_FINISHED, CALLS);
        return 0;
    }
    for (int call = 0; call < CALLS; ++call) assert(results[at_step][call] == 100 + call && "step_complete");
    return 1;
}

// lead_core_decode: 0 when it stopped in a wait.
static int lead(int thread) {
    int going = 1;
    for (int group = 0; group < GROUPS && going; ++group) {
        if (atomic_load_explicit(&cancelled, memory_order_relaxed)) break;
#if defined(BROKEN_LEADER_WAITS_GATE)
        // Not the code: enter_gate, which waits for a running gate.
        int state = GATE_OPEN;
        if (!atomic_compare_exchange_strong_explicit(&gate[group], &state, GATE_RUNNING, memory_order_acquire,
                                                     memory_order_acquire)) {
            if (state == GATE_RUNNING &&
                atomic_load_explicit(&gate[group], memory_order_acquire) == GATE_RUNNING) {
                stop(thread, AWAIT_GATE, group);
                return 0;
            }
            continue;
        }
#else
        int state = GATE_OPEN;
        if (!atomic_compare_exchange_strong_explicit(&gate[group], &state, GATE_RUNNING, memory_order_acquire,
                                                     memory_order_acquire))
            continue;
#endif
        for (int at = 0; at < STEPS && going; ++at) going = run_crew_step(thread, group * STEPS + at);
        if (!going) return 0;
        atomic_store_explicit(&gate[group], GATE_DONE, memory_order_release);
    }
    // CrewEnd.
    atomic_store_explicit(&generation, CREW_ENDED, memory_order_release);
    return 1;
}

// help_core_decode: 0 when it stopped in a wait.
static int help(int thread) {
    int seen = 0;
    for (int round = 0; round <= ALL_STEPS; ++round) {
        int now = atomic_load_explicit(&generation, memory_order_acquire);
        if (now == seen) {
            stop(thread, AWAIT_GENERATION_CHANGE, seen);
            return 0;
        }
        seen = now;
        if (seen == CREW_ENDED) return 1;
        run_crew_calls(seen);
    }
    return 1;
}

// A pool worker (run_worker): tickets until none is left; a task that
// stopped in a wait blocks its worker for good.
static void* worker(void* argument) {
    int thread = (int)(long)argument;
    for (;;) {
        long ticket = atomic_fetch_sub_explicit(&remaining, 1, memory_order_acquire);
        if (ticket <= 0) return 0;
        int task = (int)ticket - 1;
        atomic_fetch_add_explicit(&task_runs[task], 1, memory_order_relaxed);
        int ended = kind[task] == LEADER ? lead(thread) : help(thread);
        if (!ended) return 0;
        atomic_fetch_add_explicit(&tasks_done, 1, memory_order_release);
    }
}

#if SCENARIO == 3
// T: run_shared_in_turn of a batch of its own.
static void* other_thread(void* argument) {
    (void)argument;
    for (int round = 0; round < 2; ++round) {
        int seen = PHASE_IDLE;
        if (atomic_compare_exchange_strong_explicit(&phase, &seen, PHASE_BUSY, memory_order_acquire,
                                                    memory_order_acquire)) {
            // Its batch on the workers, as a run: finite; then given back.
            atomic_store_explicit(&phase, PHASE_IDLE, memory_order_release);
            atomic_store_explicit(&other_done, 1, memory_order_release);
            return 0;
        }
#if !defined(BROKEN_IGNORE_HELD)
        if (seen == PHASE_HELD) {
            // Inline, on this thread.
            atomic_store_explicit(&other_done, 1, memory_order_release);
            return 0;
        }
#endif
        if (atomic_load_explicit(&phase, memory_order_acquire) == seen) {
            stop(THREAD_T, AWAIT_PHASE_CHANGE, seen);
            return 0;
        }
    }
    // A bound of the model: a third look is not needed by any scenario.
    __VERIFIER_assume(0);
    return 0;
}
#endif

// The condition a stopped thread awaits, now.
static int awaited_holds(int thread) {
    int value = atomic_load(&awaited_value[thread]);
    switch (atomic_load(&awaits[thread])) {
    case AWAIT_GENERATION_CHANGE: return atomic_load(&generation) != value;
    case AWAIT_FINISHED: return atomic_load(&finished) == value;
    case AWAIT_BATCH: return atomic_load(&tasks_done) == TASKS;
    case AWAIT_OTHER_THREAD: return atomic_load(&other_done) == 1;
    case AWAIT_PHASE_CHANGE: return atomic_load(&phase) != value;
    case AWAIT_GATE: return atomic_load(&gate[value]) != GATE_RUNNING;
    default: return 1;
    }
}

int main(void) {
    for (int task = 0; task < TASKS; ++task) kind[task] = HELPER;
#if defined(BROKEN_LEADER_FIRST)
    kind[0] = LEADER;
#else
    kind[TASKS - 1] = LEADER;
#endif
    pthread_t threads[WORKERS + 1];
#if SCENARIO == 3
    pthread_create(&threads[THREAD_T], 0, other_thread, 0);
#endif
#if SCENARIO == 4
    // A request on the UI thread decodes group 0: it holds the gate.
    atomic_store_explicit(&gate[0], GATE_RUNNING, memory_order_relaxed);
#endif
    // begin_shared: claim the pool, publish, held.
    int idle = PHASE_IDLE;
    int claimed = atomic_compare_exchange_strong_explicit(&phase, &idle, PHASE_BUSY, memory_order_acquire,
                                                          memory_order_acquire);
    if (claimed) {
        atomic_store_explicit(&remaining, TASKS, memory_order_release);
        atomic_store_explicit(&begun, 1, memory_order_relaxed);
        int busy = PHASE_BUSY;
        atomic_compare_exchange_strong_explicit(&phase, &busy, PHASE_HELD, memory_order_acq_rel,
                                                memory_order_acquire);
        for (int index = 0; index < WORKERS; ++index) pthread_create(&threads[index], 0, worker, (void*)(long)index);
    }
    int going = 1;
#if SCENARIO == 3
    // The UI waits on T.
    if (atomic_load_explicit(&other_done, memory_order_acquire) != 1) {
        stop(THREAD_UI, AWAIT_OTHER_THREAD, 1);
        going = 0;
    }
    // ~CoreFontStart: cancellation first.
    if (going) atomic_store_explicit(&cancelled, 1, memory_order_relaxed);
#endif
    if (going && claimed) {
        // SharedBatch::finish.
        if (atomic_load_explicit(&tasks_done, memory_order_acquire) != TASKS) {
            stop(THREAD_UI, AWAIT_BATCH, TASKS);
            going = 0;
        } else {
            atomic_store_explicit(&phase, PHASE_IDLE, memory_order_release);
        }
    }
#if SCENARIO == 4
    if (going) atomic_store_explicit(&gate[0], GATE_DONE, memory_order_release);
#endif
    if (claimed) {
        for (int index = 0; index < WORKERS; ++index) pthread_join(threads[index], 0);
    }
#if SCENARIO == 3
    pthread_join(threads[THREAD_T], 0);
#endif

    // A look made too early: not a finished execution.
    for (int thread = 0; thread < THREADS; ++thread) {
        if (atomic_load(&awaits[thread]) != AWAIT_NOTHING) __VERIFIER_assume(!awaited_holds(thread));
    }
    int stopped = 0;
    for (int thread = 0; thread < THREADS; ++thread) stopped = stopped || atomic_load(&awaits[thread]) != AWAIT_NOTHING;
    assert(!stopped && "no_deadlock");

    if (atomic_load(&begun)) {
        for (int task = 0; task < TASKS; ++task) assert(atomic_load(&task_runs[task]) == 1 && "each_task_once");
        assert(atomic_load(&generation) == CREW_ENDED && "crew_ended");
    }
    for (int at = 0; at < ALL_STEPS; ++at) {
        for (int call = 0; call < CALLS; ++call) assert(atomic_load(&call_runs[at][call]) <= 1 && "each_call_once");
    }
#if SCENARIO == 2
    for (int at = 0; at < ALL_STEPS; ++at) {
        for (int call = 0; call < CALLS; ++call) assert(atomic_load(&call_runs[at][call]) == 1 && "every_call_ran");
    }
#endif
    return 0;
}
