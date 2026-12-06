// Weak-memory model check of a PublishedValue's publication to readers on
// other threads (obligation
// gui_forms.detail.publishedvalue.publication_weak_memory,
// include/gui_forms/detail/published_value.ic.toml; the window-threads
// study, ~/Developer/work/window-threads/STUDY.md section 2).
//
// The protocol, from the code (keep the two in step):
//   publish (PublishedValue::publish): the writer builds the new value's
//     payload first (plain memory, as an image index's pages or a key map
//     are); then, under the cell's mutex, stores the value pointer and the
//     next generation, and stores the generation to the atomic hint with
//     release, still under the mutex.
//   take (PublishedValue::take): under the mutex, the value pointer and
//     the generation stored with it.
//   refresh (PublishedReader::refresh): an acquire load of the hint; when
//     the reader holds a value and the hint equals the generation it holds,
//     nothing; otherwise a take, recording the generation the take returned.
//   The reader then reads the payload of the value it holds, plainly.
// A value is never freed in the model: shared ownership keeps a held value
// alive in the code, and that is not what this model checks.
//
// Asserted, for every execution:
//   - a payload read is the payload its writer built (payload_is_built);
//   - after a refresh, the generation held is at least the hint loaded
//     (never_older_than_seen);
//   - the generation held is the one stored with the value held
//     (generation_matches_value);
//   - after the joins, one more refresh holds the last value
//     (last_value_reached).
// Plain payload writes under plain reads that are not ordered are races
// GenMC reports.
//
// Scenarios (-DSCENARIO=n):
//   1  one writer publishing twice; two readers refreshing twice each;
//   2  two writers publishing once each; one reader refreshing twice.
// The checker is shown to see:
//   -DBROKEN_HINT_FIRST     the writer stores the hint before the value,
//                           outside the mutex, and the reader records the
//                           hint it loaded (scenario 1: a reader holds an
//                           older value under a newer generation, which
//                           its later refreshes would keep:
//                           generation_matches_value);
//   -DBROKEN_UNLOCKED_READ  the reader reads the value pointer without the
//                           mutex (scenario 1: a race on the pointer);
//   -DBROKEN_LATE_PAYLOAD   the writer writes the payload after publishing
//                           (scenario 1: a race on the payload).

#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>

#ifndef SCENARIO
#define SCENARIO 1
#endif

#define VALUES 3

// The values a writer may publish: value 0 is the cell's initial one.
// payload[v] is the value's content; generation_of[v] the generation it
// was published with (set by publish, read only through take).
static int payload[VALUES];

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER; // PublishedValue::mutex_
static int value = 0;                                     // PublishedValue::value_ (an index into payload)
static int stored_generation = 0;                          // PublishedValue::stored_generation_
// The generation each value was published with (the model's record, not a
// member of the code: written and read under the mutex).
static int generation_of[VALUES];
static atomic_int hint;                                    // PublishedValue::generation_

static void publish(int v, int content) {
#ifndef BROKEN_LATE_PAYLOAD
    payload[v] = content;
#endif
#ifdef BROKEN_HINT_FIRST
    atomic_store_explicit(&hint, atomic_load_explicit(&hint, memory_order_relaxed) + 1, memory_order_release);
#endif
    pthread_mutex_lock(&mutex);
    value = v;
    stored_generation = stored_generation + 1;
    generation_of[v] = stored_generation;
#ifndef BROKEN_HINT_FIRST
    atomic_store_explicit(&hint, stored_generation, memory_order_release);
#endif
    pthread_mutex_unlock(&mutex);
#ifdef BROKEN_LATE_PAYLOAD
    payload[v] = content;
#endif
}

struct reader {
    int held;        // PublishedReader::held_.value (-1: none)
    int generation;  // PublishedReader::held_.generation
};

static void refresh(struct reader* r) {
    const int seen = atomic_load_explicit(&hint, memory_order_acquire);
    if ((*r).held >= 0 && seen == (*r).generation) return;
    int published_with = 0;
#ifdef BROKEN_UNLOCKED_READ
    (*r).held = value;
    (*r).generation = stored_generation;
    published_with = generation_of[(*r).held];
#else
    pthread_mutex_lock(&mutex);
    (*r).held = value;
    (*r).generation = stored_generation;
    published_with = generation_of[(*r).held];
    pthread_mutex_unlock(&mutex);
#endif
#ifdef BROKEN_HINT_FIRST
    (*r).generation = seen;
#endif
    assert((*r).generation >= seen);             // never_older_than_seen
    assert((*r).generation == published_with);   // generation_matches_value
}

static int expected_payload(int v) { return 10 + v; }

static void read_payload(const struct reader* r) {
    assert(payload[(*r).held] == expected_payload((*r).held)); // payload_is_built
}

static void* writer_one(void* unused) {
    (void)unused;
    publish(1, expected_payload(1));
#if SCENARIO == 1
    publish(2, expected_payload(2));
#endif
    return 0;
}

static void* writer_two(void* unused) {
    (void)unused;
    publish(2, expected_payload(2));
    return 0;
}

static void* reader_thread(void* unused) {
    (void)unused;
    struct reader r = {-1, 0};
    refresh(&r);
    read_payload(&r);
    refresh(&r);
    read_payload(&r);
    return 0;
}

int main(void) {
    payload[0] = expected_payload(0);
    generation_of[0] = 0;
    atomic_init(&hint, 0);
    pthread_t threads[3];
#if SCENARIO == 1
    pthread_create(&threads[0], 0, writer_one, 0);
    pthread_create(&threads[1], 0, reader_thread, 0);
    pthread_create(&threads[2], 0, reader_thread, 0);
    pthread_join(threads[0], 0);
    pthread_join(threads[1], 0);
    pthread_join(threads[2], 0);
    const int last_generation = 2;
#else
    pthread_create(&threads[0], 0, writer_one, 0);
    pthread_create(&threads[1], 0, writer_two, 0);
    pthread_create(&threads[2], 0, reader_thread, 0);
    pthread_join(threads[0], 0);
    pthread_join(threads[1], 0);
    pthread_join(threads[2], 0);
    const int last_generation = 2;
#endif
    // A reader holding the cell's first value, after every publication: one
    // refresh reaches the last value.
    struct reader late = {0, 0};
    refresh(&late);
    assert(late.generation == last_generation); // last_value_reached
    pthread_mutex_lock(&mutex);
    const int last_value = value;
    pthread_mutex_unlock(&mutex);
    assert(late.held == last_value); // last_value_reached
    read_payload(&late);
    return 0;
}
