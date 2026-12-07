// Weak-memory model check of a LiveSurface's buffer hand-off under inventory
// and display pacing (obligation
// gui_forms::detail::LiveSurfaceSlot.handoff_weak_memory,
// src/core/live_surface/slots/live_surface_slots.ic.toml; the coordinator's
// design note LIVE_INVENTORY_PACING_2026-12-01).
//
// The protocol, from the code (keep the two in step):
//   reserve (LiveSurface::try_acquire_write, LiveSurfaceSlots::reserve):
//     under the surface's mutex, the lowest slot that is free and that no
//     frame lease holds (leased_slots: a shared_ptr use count above the
//     surface's own, read relaxed as use_count() reads it); free -> writing;
//     then, after the mutex, an acquire fence, so the presenter's reads
//     under a lease released with the count's acq_rel decrement happen
//     before the producer's writes. None found: WOULD_BLOCK (an empty
//     lease); the producer drops that frame (the code's loop waits for a
//     presented wake and tries again; this model has no wait, and no
//     assume, as STXlib's models have none).
//   write: the pixels, plainly, outside the mutex.
//   grant (LiveSurfaceWriteLease::publish, LiveSurfaceSlots::grant): under
//     the mutex, writing -> granted with the next generation, which becomes
//     the latest; the previous latest is retired at once under display
//     pacing or before any presenter took a frame (latest wins), and kept
//     for the presenter's tick under inventory pacing.
//   tick (LiveSurface::acquire_for_presentation, LiveSurfaceSlots::
//     take_latest): under the mutex, the latest granted -> presenting; every
//     other granted or presenting slot retired; the frame lease taken (a
//     shared_ptr copy: a relaxed increment). After the mutex the presenter
//     reads the pixels, then drops the lease (acq_rel decrement).
//   report (LiveSurface::notify_presented, LiveSurfaceSlots::
//     retire_presented): under the mutex, every presenting slot other than
//     the latest whose generation is at most the one reported is retired,
//     and every granted slot other than the latest whose generation is below
//     it (a frame shown through its control's paint was read, not taken).
// The pixels are plain ints, as the buffer's bytes are: a write under a
// read is a race GenMC reports, and a read of a frame's pixels that are not
// its own trips the assertion pixels_are_the_frames.
//
// Scenarios (-DSCENARIO=n), three buffers, a producer trying four frames
// against a presenter of three ticks, each tick followed by its report:
//   1  inventory pacing;
//   2  inventory pacing, the presenter's reports one frame late (it reports
//      the frame it showed at the tick before: a late retirement);
//   3  display pacing (the grant retires the previous latest, so a slot can
//      be free while the presenter's lease still reads it).
// After the joins: the latest frame is still granted or presenting (never
// retired while it is the newest), at most one slot is being written, and
// every slot's generation is at most the newest published.
// The checker is shown to see:
//   -DBROKEN_RETIRE_LATEST  a report retires every presenting slot, the
//                           latest included and whatever its generation
//                           (scenario 2: the producer rewrites the frame
//                           the next tick reads: a race or
//                           "pixels_are_the_frames");
//   -DBROKEN_IGNORE_LEASE   reserve ignores frame leases (scenario 3: the
//                           producer writes a slot the presenter still
//                           reads: a race);
//   -DBROKEN_NO_FENCE       no acquire fence after the reservation (scenario
//                           3: the presenter's read and the producer's write
//                           are unordered: a race).

#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>

#ifndef SCENARIO
#define SCENARIO 1
#endif

#define SLOTS 3
#define NONE SLOTS
#define FRAMES 4
#define TICKS 3

enum { FREE, WRITING, GRANTED, PRESENTING };

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER; // LiveSurfaceState::mutex
static int state[SLOTS];                                // LiveSurfaceSlot::state_
static int generation[SLOTS];                           // LiveSurfaceSlot::generation_
static int latest = NONE;                               // LiveSurfaceSlots::latest_
static int writing = NONE;                              // LiveSurfaceSlots::writing_
static int published;                                   // LiveSurfaceState::generation
static int presenter_seen;                              // LiveSurfaceState::presenter != nullptr
static atomic_int leases[SLOTS];                        // frame leases: use_count() - 1
static int pixels[SLOTS];                               // the buffer's bytes

static int display_pacing(void) { return SCENARIO == 3; }

// live_surface_slots.hpp, LiveSurfaceSlots::retire_slot.
static void retire_slot(int index) { state[index] = FREE; }

// LiveSurface::try_acquire_write: the reservation, under the mutex.
static int reserve(void) {
    if (writing != NONE) return NONE;
    for (int index = 0; index < SLOTS; ++index) {
        if (state[index] != FREE) continue;
#ifndef BROKEN_IGNORE_LEASE
        // leased_slots: use_count() reads relaxed.
        if (atomic_load_explicit(&leases[index], memory_order_relaxed) != 0) continue;
#endif
        state[index] = WRITING;
        writing = index;
        return index;
    }
    return NONE;
}

// LiveSurfaceWriteLease::publish, LiveSurfaceSlots::grant: under the mutex.
static void grant(void) {
    const int previous = latest;
    const int next = published + 1;
    generation[writing] = next;
    state[writing] = GRANTED;
    latest = writing;
    writing = NONE;
    published = next;
    const int retire_previous = display_pacing() || !presenter_seen;
    if (!retire_previous || previous == NONE) return;
    if (state[previous] == GRANTED || state[previous] == PRESENTING) retire_slot(previous);
}

static void* producer(void* unused) {
    (void)unused;
    for (int attempt = 0; attempt < FRAMES; ++attempt) {
        pthread_mutex_lock(&mutex);
        const int slot = reserve();
        const int frame = published + 1;
        pthread_mutex_unlock(&mutex);
        // WOULD_BLOCK: this frame is dropped.
        if (slot == NONE) continue;
#ifndef BROKEN_NO_FENCE
        atomic_thread_fence(memory_order_acquire);
#endif
        pixels[slot] = frame;
        pthread_mutex_lock(&mutex);
        grant();
        pthread_mutex_unlock(&mutex);
    }
    return 0;
}

// LiveSurfaceSlots::retire_presented: under the mutex.
static void retire_presented(int shown) {
    for (int index = 0; index < SLOTS; ++index) {
#ifndef BROKEN_RETIRE_LATEST
        if (index == latest) continue;
        const int presented = state[index] == PRESENTING && generation[index] <= shown;
        const int passed = state[index] == GRANTED && generation[index] < shown;
        if (!presented && !passed) continue;
#else
        (void)shown;
        if (state[index] != PRESENTING) continue;
#endif
        retire_slot(index);
    }
}

static void* presenter(void* unused) {
    (void)unused;
    int reported = 0;
    for (int tick = 0; tick < TICKS; ++tick) {
        // LiveSurface::acquire_for_presentation and take_latest.
        pthread_mutex_lock(&mutex);
        presenter_seen = 1;
        if (latest == NONE) {
            pthread_mutex_unlock(&mutex);
            continue;
        }
        if (state[latest] == GRANTED) state[latest] = PRESENTING;
        for (int index = 0; index < SLOTS; ++index) {
            if (index == latest) continue;
            if (state[index] == GRANTED || state[index] == PRESENTING) retire_slot(index);
        }
        const int slot = latest;
        const int frame = generation[slot];
        atomic_fetch_add_explicit(&leases[slot], 1, memory_order_relaxed);
        pthread_mutex_unlock(&mutex);
        // The presenter composes the frame outside the mutex.
        const int pixels_are_the_frames = pixels[slot] == frame;
        assert(pixels_are_the_frames);
        atomic_fetch_sub_explicit(&leases[slot], 1, memory_order_acq_rel);
        // LiveSurface::notify_presented.
        pthread_mutex_lock(&mutex);
        retire_presented(SCENARIO == 2 ? reported : frame);
        pthread_mutex_unlock(&mutex);
        reported = frame;
    }
    return 0;
}

int main(void) {
    pthread_t producing;
    pthread_t presenting;
    pthread_create(&producing, 0, producer, 0);
    pthread_create(&presenting, 0, presenter, 0);
    pthread_join(producing, 0);
    pthread_join(presenting, 0);
    if (published != 0) {
        const int latest_held = state[latest] == GRANTED || state[latest] == PRESENTING;
        assert(latest_held);
    }
    assert(writing == NONE);
    for (int index = 0; index < SLOTS; ++index) {
        assert(generation[index] <= published);
        assert(state[index] != WRITING);
    }
    return 0;
}
