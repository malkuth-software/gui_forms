// Explore STXlib I/O sections 5.2 and 5.3 for a typed sequence.
// Single-threaded. Fixed-size batches isolate the data movement. A
// lane is one batch. There is no host I/O or thread contention to time.
#include "core/collections/array.hpp"
#include <stxlib/buffer.hpp>
#include <stxlib/memory.hpp>
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
using Word = std::uint32_t;
using Read = std::span<const Word>;
using Write = std::span<Word>;
using Clock = std::chrono::steady_clock;
void check(bool value) {
    if (!value) { std::abort(); }
}
struct Slab final {
    stxlib::Buffer<Word> owner{};
    explicit Slab(std::size_t count) {
        stxlib::OperationResult<stxlib::Buffer<Word>> block = stxlib::Buffer<Word>::allocate_zeroed(count);
        check(!block.failed());
        owner = std::move(block).take_value();
    }
    Word* start() { return owner.mutable_view().data(); }
};
struct Pool final {
    using value_type = Word;
    template <typename>
    struct rebind { using other = Pool; };
    Word* allocate(std::size_t count) {
        check(count <= SIZE_MAX / sizeof(Word));
        void* const block = stxlib::memory::allocate(count * sizeof(Word), alignof(Word));
        check(block != nullptr);
        return static_cast<Word*>(block);
    }
    void deallocate(Word* block, std::size_t) { stxlib::memory::release(block); }
    bool operator==(const Pool&) const noexcept { return true; }
};
struct Shift final {
    std::vector<Word, Pool> values{};
    std::size_t moved{};
    explicit Shift(std::size_t count) { values.reserve(count); }
    Write claim(std::size_t count) {
        const std::size_t prior = values.size();
        values.resize(prior + count);
        return Write(values.data() + prior, count);
    }
    void publish() {}
    Read grant(std::size_t count) { return Read(values.data(), count); }
    void retire(std::size_t count) {
        values.erase(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(count));
        moved += values.size();
    }
    std::size_t capacity() const { return values.capacity(); }
};

// At most one read grant and one write reservation. The caller relinquishes
// each span on retire or publish. No element can move under a live grant.
struct Window final {
    Slab slab;
    std::size_t head{};
    std::size_t tail{};
    std::size_t pending{};
    std::size_t lent{};
    std::size_t moved{};
    explicit Window(std::size_t n) : slab(n) {}
    std::size_t capacity() const { return slab.owner.count(); }
    Write claim(std::size_t count) {
        if (!count || pending || count > capacity() - (tail - head)) { return {}; }
        if (count > capacity() - tail) {
            if (lent) { return {}; }
            const std::size_t keep = tail - head;
            std::memmove(slab.start(), slab.start() + head, keep * sizeof(Word));
            moved += keep;
            head = 0;
            tail = keep;
        }
        pending = count;
        return Write(slab.start() + tail, count);
    }
    void publish() {
        check(pending != 0);
        tail += pending;
        pending = 0;
    }
    Read grant(std::size_t count) {
        if (!count || lent || count > tail - head) { return {}; }
        lent = count;
        return Read(slab.start() + head, count);
    }
    void retire(std::size_t count) {
        check(count != 0 && count == lent);
        head += count;
        lent = 0;
    }
};

// Single producer and single consumer, in order, fixed-size runs.
// There can only be one pending write and one outstanding read.
struct Ring final {
    Slab slab;
    std::size_t head{};
    std::size_t tail{};
    std::size_t used{};
    bool writing{};
    bool lent{};
    static constexpr std::size_t moved = 0;
    explicit Ring(std::size_t n) : slab(n) { check(n && n % 16 == 0); }
    std::size_t capacity() const { return slab.owner.count(); }
    Write claim(std::size_t count) {
        if (writing || used == 16 || count != capacity() / 16) { return {}; }
        writing = true;
        return Write(slab.start() + tail * count, count);
    }
    void publish() {
        check(writing);
        writing = false;
        tail = (tail + 1) % 16;
        ++used;
    }
    Read grant(std::size_t count) {
        if (lent || !used || count != capacity() / 16) { return {}; }
        lent = true;
        return Read(slab.start() + head * count, count);
    }
    void retire(std::size_t count) {
        check(lent && count == capacity() / 16);
        lent = false;
        head = (head + 1) % 16;
        --used;
    }
};

// One lane per ticket. Tickets may complete out of order. The consumer
// sees only the oldest ticket, and its lane is returned only on retire.
struct Lanes final {
    struct Ticket final {
        std::size_t serial{};
        Word* address{};
        unsigned bit{};
        bool ready{};
    };
    Slab slab;
    stx::Array<Ticket, 16> tickets{};
    unsigned free_mask{65535U};
    std::size_t issued{};
    std::size_t next{};
    bool lent{};
    static constexpr std::size_t moved = 0;
    explicit Lanes(std::size_t n) : slab(n) { check(n && n % 16 == 0); }
    std::size_t capacity() const { return slab.owner.count(); }
    Write claim(std::size_t count) {
        if (!free_mask || count != capacity() / 16 || issued == SIZE_MAX) { return {}; }
        const unsigned index = std::countr_zero(free_mask);
        const unsigned bit = 1U << index;
        free_mask ^= bit;
        Word* const pointer = slab.start() + count * index;
        *(tickets.data() + issued % 16) = Ticket{issued, pointer, bit, false};
        ++issued;
        return Write(pointer, count);
    }
    bool commit(std::size_t serial) {
        if (serial < next || serial >= issued) { return false; }
        Ticket& ticket = *(tickets.data() + serial % 16);
        if (ticket.serial != serial || ticket.ready) { return false; }
        ticket.ready = true;
        return true;
    }
    void publish() { check(issued && commit(issued - 1)); }
    Read grant(std::size_t count) {
        const Ticket& ticket = *(tickets.data() + next % 16);
        if (lent || next == issued || !ticket.ready || count != capacity() / 16) { return {}; }
        lent = true;
        return Read(ticket.address, count);
    }
    void retire(std::size_t count) {
        check(lent && count == capacity() / 16);
        const Ticket& ticket = *(tickets.data() + next % 16);
        free_mask |= ticket.bit;
        ++next;
        lent = false;
    }
};

// Uncontended cost of the I/O gate and ticket operations. One fixed
// generation, always accepting, one lane per message. The harness keeps
// the pending ticket in this single producer. No wake or close protocol.
struct AtomicLanes final {
    Slab slab;
    std::atomic<std::uint64_t> gate{65535};
    std::atomic<std::uint64_t> issued{1};
    std::atomic<std::uint64_t> ring[16]{};
    std::uint64_t pending{};
    std::uint64_t next{1};
    std::uint64_t held{};
    static constexpr std::size_t moved = 0;
    explicit AtomicLanes(std::size_t n) : slab(n) { check(n && n % 16 == 0); }
    std::size_t capacity() const { return slab.owner.count(); }
    Write claim(std::size_t count) {
        if (pending || count != capacity() / 16) { return {}; }
        std::uint64_t mask = gate.load(std::memory_order_acquire);
        while (mask) {
            const unsigned index = std::countr_zero(mask);
            const std::uint64_t bit = 1ULL << index;
            if (gate.compare_exchange_weak(mask, mask ^ bit, std::memory_order_acq_rel)) {
                const std::uint64_t serial = issued.fetch_add(1, std::memory_order_acq_rel);
                check(serial < (1ULL << 48));
                pending = (serial << 16) | bit;
                return Write(slab.start() + count * index, count);
            }
        }
        return {};
    }
    void publish() {
        check(pending != 0);
        (*(ring + ((pending >> 16) % 16))).store(pending, std::memory_order_release);
        pending = 0;
    }
    Read grant(std::size_t count) {
        if (held || count != capacity() / 16) { return {}; }
        const std::uint64_t entry = (*(ring + next % 16)).load(std::memory_order_acquire);
        if ((entry >> 16) != next) { return {}; }
        held = entry & 65535U;
        return Read(slab.start() + count * std::countr_zero(held), count);
    }
    void retire(std::size_t count) {
        check(held && count == capacity() / 16);
        gate.fetch_or(held, std::memory_order_release);
        held = 0;
        ++next;
    }
};

void tests() {
    Window window(8);
    check(window.claim(9).empty());
    Write initial = window.claim(8);
    std::fill(initial.begin(), initial.end(), 7U);
    check(window.grant(1).empty() && window.claim(1).empty());
    window.publish();
    check(window.grant(4).size() == 4);
    window.retire(4);
    const Read held = window.grant(2);
    check(window.claim(3).empty() && held.front() == 7 && window.moved == 0);
    window.retire(2);
    check(window.claim(6).size() == 6 && window.moved == 2);
    check(window.grant(2).front() == 7);
    window.retire(2);
    Lanes queue(32);
    for (Word index = 0; index < 16; ++index) {
        Write run = queue.claim(2);
        run.front() = index;
    }
    check(queue.claim(2).empty());
    for (Word index = 15; index > 0; --index) {
        check(queue.commit(index) && queue.grant(2).empty());
    }
    check(queue.commit(0) && !queue.commit(0));
    for (Word index = 0; index < 16; ++index) {
        check(queue.grant(2).front() == index && queue.grant(2).empty());
        queue.retire(2);
        check(!queue.commit(index));
    }
}

template <typename Queue>
void measure(const char* policy, std::size_t batch, std::size_t slack) {
    constexpr std::size_t passes = 4096;
    constexpr std::size_t live = 15;
    stx::Array<double, 11> samples{};
    std::size_t moved = 0;
    std::size_t capacity = 0;
    for (double& ns : samples) {
        Queue queue((live + slack) * batch);
        for (Word i = 0; i < live; ++i) {
            Write run = queue.claim(batch);
            check(run.size() == batch);
            std::fill(run.begin(), run.end(), i);
            queue.publish();
        }
        const Clock::time_point start = Clock::now();
        for (Word i = 0; i < passes; ++i) {
            const Read view = queue.grant(batch);
            check(view.size() == batch && view.front() == i && view.back() == i);
            asm volatile("" : : "r"(view.data()), "r"(view.size()) : "memory");
            queue.retire(batch);
            Write run = queue.claim(batch);
            check(run.size() == batch);
            std::fill(run.begin(), run.end(), i + static_cast<Word>(live));
            asm volatile("" : : "r"(run.data()) : "memory");
            queue.publish();
        }
        ns = std::chrono::duration<double, std::nano>(Clock::now() - start).count() / passes;
        moved = queue.moved;
        capacity = queue.capacity();
        for (Word i = passes; i < passes + live; ++i) {
            for (const Word value : queue.grant(batch)) { check(value == i); }
            queue.retire(batch);
        }
    }
    std::sort(samples.begin(), samples.end());
    std::printf("%s,%zu,%zu,%zu,%.2f,%zu,%u\n", policy, batch, slack, capacity * sizeof(Word),
                *(samples.data() + 5), moved * sizeof(Word), unsigned(stxlib::memory::backend()));
}
} // namespace

int main() {
    tests();
    std::puts("policy,batch_words,slack_batches,allocated_bytes,ns_per_turn,relocated_bytes,backend");
    for (const std::size_t batch : {16U, 256U, 2048U}) {
        measure<Shift>("vector", batch, 0);
        measure<Window>("window", batch, 0);
        measure<Window>("window", batch, 1);
        measure<Window>("window", batch, 4);
        measure<Window>("window", batch, 15);
        measure<Ring>("ring", batch, 1);
        measure<Lanes>("lanes", batch, 1);
        measure<AtomicLanes>("atomic", batch, 1);
    }
}
