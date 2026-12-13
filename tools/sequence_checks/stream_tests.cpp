#include "core/collections/stream_window.hpp"
#include "core/collections/history_ring.hpp"
#include <memory>
#include "core/collections/ticket_lanes.hpp"

#include <stxlib/detail/vocabulary_allocation.hpp>
#include <algorithm>
#include <cassert>
#include <deque>

namespace {
using Window = stx::StreamWindow<int>;
using Input = std::span<const int>;

struct Receiver final {
    Window& owner;
    Input expected;
    std::ptrdiff_t acknowledgement;
    std::ptrdiff_t send_some(Input run) noexcept {
        assert(std::equal(run.begin(), run.end(), expected.begin(), expected.end()));
        // A nested producer must not invalidate the sink's read grant.
        assert(!owner.clear() && !owner.append(run) && !owner.drain(*this));
        assert(std::equal(run.begin(), run.end(), expected.begin(), expected.end()));
        return acknowledgement;
    }
};

void window_checks() {
    using namespace stxlib::detail;
    Window queue{};
    const int words[]{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    const Input input(words);
    arm_vocabulary_refusals(0);
    assert(!queue.append(input) && queue.empty());
    disarm_vocabulary_refusals();
    assert(queue.append(input.first(8)));
    Receiver sink{queue, input.first(8), -1};
    assert(!queue.drain(sink) && queue.size() == 8);
    sink.acknowledgement = 9;
    assert(!queue.drain(sink) && queue.size() == 8);
    sink.acknowledgement = 0;
    assert(queue.drain(sink) && queue.size() == 8);
    sink.acknowledgement = 1;
    assert(queue.drain(sink) && queue.size() == 7);
    arm_vocabulary_refusals(0);
    assert(!queue.append(input.last(4)) && queue.size() == 7);
    sink.expected = input.subspan(1, 7);
    sink.acknowledgement = 3;
    assert(queue.drain(sink));
    // Four retired elements pay for compaction. No grant or allocation.
    assert(queue.append(input.last(4)));
    sink.expected = input.last(8);
    sink.acknowledgement = 8;
    assert(queue.drain(sink) && queue.empty());
    assert(queue.append(input.first(8)));
    sink.expected = input.first(8);
    sink.acknowledgement = 1;
    assert(queue.drain(sink));
    // Extra slack is refused, but the live suffix plus one still fits.
    assert(queue.append(input.subspan(8, 1)));
    sink.expected = input.subspan(1, 8);
    sink.acknowledgement = 8;
    assert(queue.drain(sink) && queue.empty() && queue.clear());
    disarm_vocabulary_refusals();
    // Compare the complete grant on every turn, including growth from
    // a nonzero head and repeated retirements across storage boundaries.
    std::deque<int> reference{};
    for (std::size_t turn = 0; turn < 4096; ++turn) {
        const Input next = input.first(1 + turn % 12);
        assert(queue.append(next));
        reference.insert(reference.end(), next.begin(), next.end());
        struct Compare final {
            const std::deque<int>& expected;
            std::size_t consume;
            std::ptrdiff_t send_some(Input run) noexcept {
                assert(std::equal(run.begin(), run.end(), expected.begin(), expected.end()));
                return static_cast<std::ptrdiff_t>(consume);
            }
        };
        const std::size_t count = std::min(reference.size(), (turn * 13) % 15);
        Compare compare{reference, count};
        assert(queue.drain(compare));
        for (std::size_t index = 0; index < count; ++index) {
            reference.pop_front();
        }
        assert(queue.size() == reference.size() && queue.empty() == reference.empty());
    }
}

struct Item final {
    static inline std::size_t live{};
    std::size_t ticket;
    explicit Item(std::size_t id) noexcept : ticket(id) { ++live; }
    Item(Item&& other) noexcept : ticket(std::exchange(other.ticket, 0)) { ++live; }
    ~Item() { --live; }
};

template <std::size_t Count>
void lanes() {
    stx::TicketLanes<Item, Count> queue{};
    std::deque<std::size_t> order{};
    std::size_t serial = 0;
    assert(!queue.pop() && !queue.take(0) && !queue.oldest());
    for (std::size_t turn = 0; turn < Count * 128; ++turn) {
        while (!queue.full()) {
            ++serial;
            assert(queue.push(Item(serial)));
            order.push_back(serial);
        }
        assert(order.size() == Count && Item::live == Count);
        Item refused(serial + 1);
        assert(!queue.push(std::move(refused)) && refused.ticket == serial + 1);
        const std::size_t position = turn % Count;
        const std::size_t id = order.at(position);
        assert(queue.oldest() == order.front() && queue.contains(id));
        const std::optional<Item> removed = queue.take(id);
        assert(removed && (*removed).ticket == id && !queue.contains(id) && !queue.take(id));
        order.erase(order.begin() + static_cast<std::ptrdiff_t>(position));
        for (const std::size_t remaining : order) {
            assert(queue.contains(remaining));
        }
        if (turn % 17 == 0) {
            while (!order.empty()) {
                const std::optional<Item> taken = queue.pop();
                assert(taken && (*taken).ticket == order.front());
                order.pop_front();
            }
            assert(queue.empty() && !queue.pop());
        }
    }
}
template <std::size_t Limit, std::size_t Drop>
void history() {
    using Entry = std::unique_ptr<std::size_t>;
    using History = stx::HistoryRing<Entry, Limit, Drop>;
    History buffer{};
    for (const typename History::Read& run : buffer.runs()) {
        assert(run.empty());
    }
    stxlib::detail::arm_vocabulary_refusals(0);
    try {
        buffer.append_or_throw(std::make_unique<std::size_t>(1));
        assert(false);
    } catch (const std::bad_alloc&) {
        stxlib::detail::disarm_vocabulary_refusals();
    }
    std::size_t first = 1;
    for (std::size_t serial = 1; serial <= Limit * 3 + 2; ++serial) {
        if (serial - first == Limit) {
            first += Drop;
        }
        buffer.append_or_throw(std::make_unique<std::size_t>(serial));
        if (serial == 1) {
            stxlib::detail::arm_vocabulary_refusals(0);
        }
        std::size_t expected = first;
        for (const typename History::Read& run : buffer.runs()) {
            for (const Entry& entry : run) {
                assert(entry && *entry == expected);
                ++expected;
            }
        }
        assert(expected == serial + 1);
    }
    stxlib::detail::disarm_vocabulary_refusals();
}

} // namespace

int main(int argc, char**) {
    if (argc > 1) {
        stx::HistoryRing<int, 2> ring{};
        ring.append_or_throw(1);
        ring.append_or_throw(2);
        const stx::Array<stx::HistoryRing<int, 2>::Read, 2> old = ring.runs();
        ring.append_or_throw(3);
        return static_cast<int>((*old.begin()).size());
    }
    history<1, 1>();
    history<7, 3>();
    history<8, 8>();
    history<400, 1>();
    history<2000, 200>();
    window_checks();
    stxlib::detail::arm_vocabulary_refusals(0);
    lanes<1>();
    lanes<4>();
    lanes<8>();
    lanes<16>();
    stxlib::detail::disarm_vocabulary_refusals();
    assert(Item::live == 0);
}
