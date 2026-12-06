// Weak-memory model check of a live surface's wake list (obligation
// gui_forms.detail.livesurfacewakelist.reclaim_weak_memory,
// src/core/live_surface/state/live_surface_wake_list.ic.toml; owner,
// 2026-12-05: an atomic snapshot pointer in place of the copy under the
// mutex, old lists reclaimed safely).
//
// The protocol, from the code (live_surface_wake_list.hpp; keep the two in
// step):
//   read (ReadWindow, for_each): r = epoch (seq_cst); readers[r & 1] += 1
//     (seq_cst); the epoch read again (seq_cst): if it moved, the count is
//     given back (release) and the read starts again; else the list pointer
//     is loaded (seq_cst), the list read, and the count given back
//     (release).
//   write (replace, free_quiet; writers are serialized by the surface's
//     mutex, here one writer thread): the new list's contents written, the
//     pointer exchanged (seq_cst), the old list retired; epoch + 1
//     (seq_cst); both counts read (seq_cst); each retired list notes the
//     counts read at 0, and one that has seen both is freed.
//   end (~LiveSurfaceWakeList, after the joins): everything left is freed.
//
// A list's contents are plain (non-atomic) memory, and freeing writes them:
// a read of a freed list, or a free racing a read, shows as GenMC's
// non-atomic race; a read of a list not yet published shows as the race
// with its writing, or as the assertion "live_list".
//
// How a reader is off an old list before it is freed: the reader's
// increment of its count, and its load of the pointer after it, are seq_cst;
// so are the writer's exchange of the pointer and its reads of the counts
// after it. Of the reader's load and the writer's exchange, one comes first
// in the single order seq_cst accesses take. If the load is first (the
// reader holds the old list), the reader's increment came before the
// writer's count reads too, so they see its count above 0 until its
// release decrement, which comes after its last read of the list; a count
// read at 0 then reads from that decrement or later, and the release makes
// the reader's reads happen before the free. If the exchange is first, the
// reader loads the new list (or a later one) and never sees the old. The
// writer frees only when both counts read 0 after the exchange, so a
// reader of either parity is covered (store buffering: with acquire and
// release alone both sides may miss the other, BROKEN_ACQUIRE).
//
// Scenarios (-DSCENARIO=n):
//   1  a publish racing a read: one write, one reader. The reader reads
//      the old list or the new one, whole.
//   2  a retire racing a read: one reader racing two writes. The reader
//      may load the list a write installs before that write's flip, and so
//      hold, at the earlier parity, a list the next write retires.
//   3  two readers racing two writes.
// The checker is shown to see:
//   -DBROKEN_RELAXED_PUBLISH  scenario 1: the new list is exchanged in
//                             relaxed: its contents race the reader's read.
//   -DBROKEN_ONE_PARITY       scenario 2: a retired list is freed once the
//                             count of the epoch it was retired at reads 0
//                             (the first version of the list).
//   -DBROKEN_ACQUIRE          scenario 2: the reader's increment and loads
//                             are acquire, the writer's exchange, flip and
//                             count reads release and acquire.
//   -DBROKEN_EARLY_LEAVE      scenario 2: the reader gives its count back
//                             before it reads the list.
//   -DBROKEN_NO_COUNT         scenario 3: a retired list is freed at the
//                             next write without reading the counts.
//
// Run (GenMC 0.20), under RC11 (the default) and under IMM:
//   genmc --disable-estimation -- -DSCENARIO=1 proofs/genmc/gui_forms_wake_list.c
//   genmc --disable-estimation --imm -- -DSCENARIO=1 proofs/genmc/gui_forms_wake_list.c
// A passing run reports "No errors were detected"; a broken one reports a
// non-atomic race or "Assertion violation: live_list".

#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>

#ifndef SCENARIO
#define SCENARIO 1
#endif

// Lists 0 (the first), 1 and 2 (the two writes').
#define LISTS 3
#define WRITES 2
// More attempts than there are epoch flips.
#define ATTEMPTS 4
#define FREED (-1)
#define CONTENT(list) (10 * ((list) + 1))

#ifdef BROKEN_ACQUIRE
#define READ_ORDER memory_order_acquire
#define WRITE_ORDER memory_order_release
#define RMW_ORDER memory_order_acq_rel
#else
#define READ_ORDER memory_order_seq_cst
#define WRITE_ORDER memory_order_seq_cst
#define RMW_ORDER memory_order_seq_cst
#endif
#ifdef BROKEN_RELAXED_PUBLISH
#define PUBLISH_ORDER memory_order_relaxed
#else
#define PUBLISH_ORDER RMW_ORDER
#endif

// A list's contents (plain memory) and whether the end has freed it.
static int content[LISTS];
static int freed[LISTS];

static _Atomic int current;
static _Atomic int epoch;
static _Atomic int readers[2];

// The writer's own (under the surface's mutex in the code).
static int retired[LISTS];
static int retired_count;
static int retired_at[LISTS];
static int quiet_counts[LISTS];

static void free_list(int list) {
    content[list] = FREED;
    freed[list] = 1;
}

// ReadWindow and for_each: returns what the reader read.
static int read_list(void) {
    int parity = 0;
    int registered = 0;
    for (int attempt = 0; attempt < ATTEMPTS && !registered; ++attempt) {
        int seen = atomic_load_explicit(&epoch, READ_ORDER);
        parity = seen & 1;
        atomic_fetch_add_explicit(&readers[parity], 1, RMW_ORDER);
        if (atomic_load_explicit(&epoch, READ_ORDER) == seen) {
            registered = 1;
        } else {
            atomic_fetch_sub_explicit(&readers[parity], 1, memory_order_release);
        }
    }
    assert(registered);
    int list = atomic_load_explicit(&current, READ_ORDER);
#ifdef BROKEN_EARLY_LEAVE
    atomic_fetch_sub_explicit(&readers[parity], 1, memory_order_release);
    int read = content[list];
#else
    int read = content[list];
    atomic_fetch_sub_explicit(&readers[parity], 1, memory_order_release);
#endif
    int live_list = read == CONTENT(list);
    assert(live_list);
    return read;
}

// free_quiet.
static void free_quiet(void) {
    int quiet = 0;
#ifndef BROKEN_NO_COUNT
    if (atomic_load_explicit(&readers[0], READ_ORDER) == 0) quiet |= 1;
    if (atomic_load_explicit(&readers[1], READ_ORDER) == 0) quiet |= 2;
#endif
    int kept = 0;
    for (int index = 0; index < retired_count; ++index) {
        int list = retired[index];
#if defined(BROKEN_ONE_PARITY)
        int free_now = (quiet & (1 << (retired_at[list] & 1))) != 0;
#elif defined(BROKEN_NO_COUNT)
        int free_now = 1;
#else
        quiet_counts[list] |= quiet;
        int free_now = quiet_counts[list] == 3;
#endif
        if (free_now) {
            free_list(list);
        } else {
            retired[kept] = list;
            ++kept;
        }
    }
    retired_count = kept;
}

// add or remove, then replace.
static void write_list(int list) {
    content[list] = CONTENT(list);
    int old = atomic_exchange_explicit(&current, list, PUBLISH_ORDER);
    int now = atomic_load_explicit(&epoch, memory_order_relaxed);
    retired[retired_count] = old;
    ++retired_count;
    retired_at[old] = now;
    atomic_store_explicit(&epoch, now + 1, WRITE_ORDER);
    free_quiet();
}

// ~LiveSurfaceWakeList, after every reader has joined.
static void end_list(void) {
    for (int index = 0; index < retired_count; ++index) free_list(retired[index]);
    retired_count = 0;
    free_list(atomic_load_explicit(&current, memory_order_relaxed));
}

static void* writer(void* argument) {
    int writes = (int)(long)argument;
    for (int write = 1; write <= writes; ++write) write_list(write);
    return 0;
}

static void* reader(void* argument) {
    (void)argument;
    (void)read_list();
    return 0;
}

int main(void) {
    content[0] = CONTENT(0);
    atomic_init(&current, 0);
#if SCENARIO == 1 || SCENARIO == 2
    pthread_t threads[2];
    pthread_create(&threads[0], 0, writer, (void*)(long)(SCENARIO == 1 ? 1 : WRITES));
    pthread_create(&threads[1], 0, reader, 0);
    for (int t = 0; t < 2; ++t) pthread_join(threads[t], 0);
#elif SCENARIO == 3
    pthread_t threads[3];
    pthread_create(&threads[0], 0, writer, (void*)(long)WRITES);
    pthread_create(&threads[1], 0, reader, 0);
    pthread_create(&threads[2], 0, reader, 0);
    for (int t = 0; t < 3; ++t) pthread_join(threads[t], 0);
#else
#error "SCENARIO must be 1, 2 or 3"
#endif
    end_list();
    int all_freed = 1;
    int lists = SCENARIO == 1 ? 2 : LISTS;
    for (int list = 0; list < lists; ++list) all_freed = all_freed && freed[list] == 1;
    assert(all_freed);
    return 0;
}
