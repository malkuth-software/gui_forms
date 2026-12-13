#pragma once
#include "core/collections/bounded.hpp"
#include "core/collections/chunked.hpp"
#include <stxlib/detail/batch_list.hpp>
#include <stxlib/detail/batch_queue.hpp>
#include <cassert>

namespace {
struct Probe final {
    static inline int live{};
    static inline int moves{};
    int value;
    explicit Probe(int input) noexcept : value(input) { ++live; }
    Probe(Probe&& source) noexcept : value(std::exchange(source.value, -1)) { ++live; ++moves; }
    ~Probe() { --live; }
};

struct Twice final {
    int operator()(int value) const { return value * 2; }
};
struct Interrupt final {
    stx::Bounded<int, 4>& owner;
    int operator()(int value) const {
        assert(!owner.try_append(5));
        if (value == 2) {
            throw std::runtime_error("interrupt");
        }
        return value;
    }
};
void growth_tests() {
    using namespace stxlib::detail;
    stx::Bounded<int, 4> bounded{};
    bounded.append_or_throw(7);
    const int values[]{1, 2, 3};
    const std::span<const int> input(values);
    const stx::Bounded<int, 4>::Read loan = bounded.view();
    try {
        static_cast<void>(bounded.write(input, Interrupt{bounded}));
        assert(false);
    } catch (const std::runtime_error&) {
        assert(loan.size() == 1 && bounded.last() == 7);
    }
    assert(bounded.write(input, Twice{}));
    assert(!bounded.try_append(8) && !bounded.write(input, Twice{}));
    assert(bounded.take_last() == 6 && bounded.take_last() == 4 && bounded.take_last() == 2);
    bounded.replace_last(11);
    assert(bounded.take_last() == 11 && bounded.empty());
    stx::Bounded<int> zero(0);
    assert(!zero.try_append(3) && zero.view().empty());
    arm_vocabulary_refusals(0);
    try {
        stx::Bounded<int> refused(64);
        assert(false);
    } catch (const std::bad_alloc&) {
        disarm_vocabulary_refusals();
    }
    const std::size_t grants = vocabulary_allocations_granted();
    const std::size_t frees = vocabulary_blocks_released();
    {
        stx::Chunked<Probe, 64, 1> work{};
        work.append_or_throw(Probe(0));
        Probe kept(1);
        arm_vocabulary_refusals(0);
        assert(!work.try_append(std::move(kept)) && kept.value == 1 && work.size() == 1);
        disarm_vocabulary_refusals();
        for (int index = 1; index < 1000; ++index) {
            work.append_or_throw(Probe(index));
        }
        assert(Probe::live == 1001 && Probe::moves == 1000);
        for (int index = 999; index >= 0; --index) {
            assert(work.take_last().value == index);
        }
        arm_vocabulary_refusals(0);
        for (int index = 0; index < 1000; ++index) {
            work.append_or_throw(Probe(index));
        }
        const int before = Probe::moves;
        work.clear();
        assert(Probe::moves == before);
        assert(Probe::live == 1);
        disarm_vocabulary_refusals();
    }
    assert(!Probe::live && vocabulary_allocations_granted() - grants == vocabulary_blocks_released() - frees);
    stx::Chunked<int, 64, 2> stream{};
    for (int index = 0; index < 127; ++index) {
        stream.append_or_throw(int(index));
    }
    for (int length = 127; length >= 0; --length) {
        const stxlib::Vector<int> run = stream.flatten();
        int seen = 0;
        for (const int value : run) {
            assert(value == seen++);
        }
        assert(seen == length);
        if (length) {
            assert(stream.take_last() == length - 1);
        }
    }
    stxlib::detail::BatchList<int> list{};
    assert(list.reserve(8).succeeded());
    arm_vocabulary_refusals(0);
    assert(list.push(1).succeeded() && list.push(2).succeeded());
    assert(*list.front() == 1);
    list.pop_front();
    assert(list.push(3).succeeded() && *list.front() == 2);
    list.pop_front();
    assert(*list.front() == 3);
    list.pop_front();
    assert(list.empty());
    struct Node final { Node* batch_next{}; };
    BatchQueue<Node> queue{};
    Node first{};
    Node second{};
    assert(queue.push(first) == BatchPush::first && queue.push(second) == BatchPush::behind);
    BatchQueue<Node>::Batch batch = queue.take();
    assert(batch.next() == &first && first.batch_next == nullptr);
    assert(queue.push(first) == BatchPush::first);
    assert(batch.next() == &second && batch.exhausted());
    BatchQueue<Node>::Batch closed = queue.close();
    assert(closed.next() == &first && closed.exhausted());
    assert(queue.push(second) == BatchPush::closed);
    disarm_vocabulary_refusals();
}
} // namespace
