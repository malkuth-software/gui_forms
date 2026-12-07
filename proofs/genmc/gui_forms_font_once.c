// Weak-memory model check of the font set's once gates (obligation
// gui_forms.bundledfontset.face_once_weak_memory,
// src/core/resources/fonts/bundled_font_set.ic.toml; owner, 2026-12-05:
// a once flag and an atomic pointer per face in place of the one mutex
// over every group decode).
//
// The protocol, from the code (bundled_font_set.cpp; keep the two in step):
//   result_of (a pack set): the face's pointer loaded (acquire): set, it is
//     the answer; else the face's group decoded through the group's gate,
//     and the pointer loaded again (acquire).
//   enter_gate: the gate loaded (acquire): done, nothing to do; open, a
//     compare-exchange to running (acquire) makes the caller the decoder;
//     running, the caller waits for it to change (AtomicWord::wait) and
//     looks again.
//   GateRun::finish: done stored (release) and the waiters woken.
//   decode_group: every face of the group kept (keep) unless its pointer is
//     set already.
//   keep: the face's claim from 0 to 1 by compare-exchange (acquire); the
//     winner writes the result, publishes the pointer (release), stores 2
//     (release) and wakes; a loser waits while the claim is 1.
// A wait is modelled as an await (the execution where the awaited word
// does not change is not a finished one: GenMC's assume); in scenario 2 a
// wait on another group's gate is recorded instead, since no wait may
// happen there at all.
//
// A face's result is plain (non-atomic) memory: a reader that is not
// ordered after its writing shows as GenMC's non-atomic race or as the
// assertion "result_whole".
//
// Scenarios (-DSCENARIO=n):
//   1  three requests racing on one group: faces 0 and 1 of group 0, face 0
//      asked twice. The group is decoded once and every request answers
//      with its face's whole result.
//   2  a request for face 2 (group 1) while group 0's decode runs (main
//      holds its gate running): it neither waits on group 0's gate nor
//      waits at all, and answers.
//   3  two groups both holding face 0, decoded at once: the face is kept
//      once and every request answers with the one result.
// The checker is shown to see:
//   -DBROKEN_RELAXED_PUBLISH  scenario 1: the pointer is published relaxed:
//                             a race or "result_whole".
//   -DBROKEN_CHECK_THEN_RUN   scenario 1: enter_gate loads open and then
//                             stores running: "decoded_once".
//   -DBROKEN_ONE_GATE         scenario 2: one gate for every group (the one
//                             mutex, as before): "no_cross_wait".
//   -DBROKEN_CHECK_THEN_KEEP  scenario 3: keep tests the pointer and then
//                             writes: "kept_once".
//
// Run (GenMC 0.20), under RC11 (the default) and under IMM:
//   genmc --disable-estimation -- -DSCENARIO=1 proofs/genmc/gui_forms_font_once.c
//   genmc --disable-estimation --imm -- -DSCENARIO=1 proofs/genmc/gui_forms_font_once.c
// A passing run reports "No errors were detected"; a broken one reports
// "Assertion violation: <the assertion>" or a non-atomic race.

#include <assert.h>
#include <genmc.h>
#include <pthread.h>
#include <stdatomic.h>

#ifndef SCENARIO
#define SCENARIO 1
#endif

#define FACES 3
#define GROUPS 2

#define OPEN 0
#define RUNNING 1
#define DONE 2

#define UNCLAIMED 0
#define CLAIMED 1
#define KEPT 2

#define RESULT(face) (100 + (face))

// group_of[face] in scenarios 1 and 2; in scenario 3 face 0 is in both.
static const int group_of[FACES] = {0, 0, 1};

static _Atomic int gate[GROUPS];
static _Atomic int claim[FACES];
static _Atomic int published[FACES];
static int result[FACES];
static _Atomic int decodes[GROUPS];
static _Atomic int keeps[FACES];
static _Atomic int cross_waits;

// The gate of `group` (BROKEN_ONE_GATE: the one lock).
static _Atomic int* gate_of(int group) {
#ifdef BROKEN_ONE_GATE
    (void)group;
    return &gate[0];
#else
    return &gate[group];
#endif
}

// enter_gate. In scenario 2 a wait is recorded and the request gives up.
static int enter_gate(_Atomic int* state) {
#ifdef BROKEN_CHECK_THEN_RUN
    int seen = atomic_load_explicit(state, memory_order_acquire);
    if (seen == DONE) return 0;
    if (seen == OPEN) {
        atomic_store_explicit(state, RUNNING, memory_order_relaxed);
        return 1;
    }
#if SCENARIO == 2
    atomic_fetch_add_explicit(&cross_waits, 1, memory_order_relaxed);
    return -1;
#endif
    __VERIFIER_assume(atomic_load_explicit(state, memory_order_acquire) == DONE);
    return 0;
#else
    int seen = atomic_load_explicit(state, memory_order_acquire);
    if (seen == DONE) return 0;
    if (seen == OPEN &&
        atomic_compare_exchange_strong_explicit(state, &seen, RUNNING, memory_order_acquire, memory_order_acquire)) {
        return 1;
    }
    if (seen == DONE) return 0;
#if SCENARIO == 2
    atomic_fetch_add_explicit(&cross_waits, 1, memory_order_relaxed);
    return -1;
#endif
    // The wait, until the decoder finishes (the model's decoders never
    // throw, so the gate never opens again).
    __VERIFIER_assume(atomic_load_explicit(state, memory_order_acquire) == DONE);
    return 0;
#endif
}

static void finish_gate(_Atomic int* state) {
    atomic_store_explicit(state, DONE, memory_order_release);
}

// keep.
static void keep(int face) {
#ifdef BROKEN_CHECK_THEN_KEEP
    if (atomic_load_explicit(&published[face], memory_order_acquire) != 0) return;
    atomic_fetch_add_explicit(&keeps[face], 1, memory_order_relaxed);
    result[face] = RESULT(face);
    atomic_store_explicit(&published[face], 1, memory_order_release);
#else
    int seen = UNCLAIMED;
    if (atomic_compare_exchange_strong_explicit(&claim[face], &seen, CLAIMED, memory_order_acquire,
                                                memory_order_acquire)) {
        atomic_fetch_add_explicit(&keeps[face], 1, memory_order_relaxed);
        result[face] = RESULT(face);
#ifdef BROKEN_RELAXED_PUBLISH
        atomic_store_explicit(&published[face], 1, memory_order_relaxed);
#else
        atomic_store_explicit(&published[face], 1, memory_order_release);
#endif
        atomic_store_explicit(&claim[face], KEPT, memory_order_release);
        return;
    }
    // The loser's wait while the keeper writes.
    __VERIFIER_assume(atomic_load_explicit(&claim[face], memory_order_acquire) == KEPT);
#endif
}

// decode_group: the faces of `group` kept unless their pointer is set.
static void decode_group(int group) {
    atomic_fetch_add_explicit(&decodes[group], 1, memory_order_relaxed);
    for (int face = 0; face < FACES; ++face) {
        int in_group = group_of[face] == group;
#if SCENARIO == 3
        in_group = in_group || face == 0;
#endif
        if (!in_group) continue;
        if (atomic_load_explicit(&published[face], memory_order_acquire) != 0) continue;
        keep(face);
    }
}

// decode_group_once.
static void decode_group_once(int group) {
    _Atomic int* state = gate_of(group);
    if (enter_gate(state) != 1) return;
    decode_group(group);
    finish_gate(state);
}

// result_of: the face's result, or 0 when scenario 2's request gave up.
static int result_of(int face, int group) {
    if (atomic_load_explicit(&published[face], memory_order_acquire) != 0) return result[face];
    decode_group_once(group);
    if (atomic_load_explicit(&published[face], memory_order_acquire) == 0) return 0;
    return result[face];
}

static int answers[3];

static void* request_face_0(void* argument) {
    (void)argument;
    answers[0] = result_of(0, 0);
    return 0;
}
static void* request_face_1(void* argument) {
    (void)argument;
    answers[1] = result_of(1, 0);
    return 0;
}
static void* request_face_0_again(void* argument) {
    (void)argument;
    answers[2] = result_of(0, 0);
    return 0;
}
static void* request_face_2(void* argument) {
    (void)argument;
    answers[2] = result_of(2, 1);
    return 0;
}
static void* request_face_0_by_group_1(void* argument) {
    (void)argument;
    answers[1] = result_of(0, 1);
    return 0;
}

int main(void) {
#if SCENARIO == 1
    pthread_t threads[3];
    pthread_create(&threads[0], 0, request_face_0, 0);
    pthread_create(&threads[1], 0, request_face_1, 0);
    pthread_create(&threads[2], 0, request_face_0_again, 0);
    for (int t = 0; t < 3; ++t) pthread_join(threads[t], 0);
    int decoded_once = atomic_load_explicit(&decodes[0], memory_order_relaxed) == 1;
    assert(decoded_once);
    int result_whole = answers[0] == RESULT(0) && answers[1] == RESULT(1) && answers[2] == RESULT(0);
    assert(result_whole);
#elif SCENARIO == 2
    // Group 0's decode is running (main holds its gate, and finishes it
    // only after the request is done).
    atomic_store_explicit(&gate[0], RUNNING, memory_order_relaxed);
    pthread_t thread;
    pthread_create(&thread, 0, request_face_2, 0);
    pthread_join(thread, 0);
    int no_cross_wait = atomic_load_explicit(&cross_waits, memory_order_relaxed) == 0;
    assert(no_cross_wait);
    int result_whole = answers[2] == RESULT(2);
    assert(result_whole);
    finish_gate(&gate[0]);
#elif SCENARIO == 3
    pthread_t threads[2];
    pthread_create(&threads[0], 0, request_face_0, 0);
    pthread_create(&threads[1], 0, request_face_0_by_group_1, 0);
    for (int t = 0; t < 2; ++t) pthread_join(threads[t], 0);
    int kept_once = atomic_load_explicit(&keeps[0], memory_order_relaxed) == 1;
    assert(kept_once);
    int result_whole = answers[0] == RESULT(0) && answers[1] == RESULT(0);
    assert(result_whole);
#else
#error "SCENARIO must be 1, 2 or 3"
#endif
    return 0;
}
