#include "growth_tests.hpp"
#include "core/collections/buffer.hpp"
#include "core/collections/shaped_array.hpp"

#include <cassert>
#include <limits>

namespace {

struct Counter final {
    std::size_t visits{};
    std::size_t sum{};
    constexpr void operator()(std::size_t index, const int& value) {
        assert(index == visits);
        ++visits;
        sum += static_cast<std::size_t>(value);
    }
};

struct Pairs final {
    std::size_t count{};
    constexpr void operator()(const int& previous, const int& current) {
        assert(current == previous + 1);
        ++count;
    }
};

struct Blocks final {
    std::size_t count{};
    std::size_t total{};
    constexpr void operator()(stx::View<const int> block) {
        ++count;
        total += block.size();
    }
};

template <typename Row>
struct RowCount final {
    std::size_t count{};
    constexpr void operator()(Row row) {
        assert(row.size() == 5);
        for (const int value : row) {
            assert(value == 17);
        }
        ++count;
    }
};

template <stx::Placement Where>
constexpr bool shaped() {
    using Table = stx::ShapedArray<int, Where, 2, 3, 5>;
    static_assert(Table::Layout::stride == 15 && Table::Layout::template size<1>() == 3);
    Table table{};
    table.fill(17);
    RowCount<typename Table::Read> rows{};
    table.rows(rows);
    return rows.count == 6 && table.size() == 30;
}

struct Match final {
    int wanted{};
    constexpr bool operator()(int value) const noexcept { return value == wanted; }
};

constexpr bool walks() {
    constexpr stx::Array<int, 7> values{1, 2, 3, 4, 5, 6, 7};
    for (std::size_t length = 0; length <= values.size(); ++length) {
        stx::View<const int> cursor = values.view();
        const std::optional<stx::View<const int>> prefix = cursor.take(length);
        assert(prefix && (*prefix).size() == length && cursor.size() + length == values.size());
        assert(!cursor.take(SIZE_MAX) && cursor.size() == values.size() - length);
        Counter items{};
        Pairs pairs{};
        Blocks blocks{};
        (*prefix).enumerate(items);
        (*prefix).neighbours(pairs);
        (*prefix).blocks<3>(blocks);
        assert(items.visits == length && items.sum == length * (length + 1) / 2);
        assert(pairs.count == (length == 0 ? 0 : length - 1));
        assert(blocks.total == length && blocks.count == (length + 2) / 3);
        for (std::size_t cut = 0; cut <= values.size() + 1; ++cut) {
            const std::optional<std::pair<stx::View<const int>, stx::View<const int>>> split =
                (*prefix).split_at(cut);
            assert(split.has_value() == (cut <= length));
            if (split) {
                assert((*split).first.size() == cut && (*split).second.size() == length - cut);
            }
        }
    }
    const Match last{7};
    const Match absent{0};
    assert((*values.view().rest_after(last)).empty() && !values.view().rest_after(absent));
    return true;
}
// Ill-formed access is part of the contract, including a temporary
// owner bound to a const reader and a temporary cursor losing its stamp.
template <typename Owner>
concept Indexable = requires(Owner& value, std::size_t index) { value[index]; };

template <typename Owner>
concept TemporaryReader = requires(Owner&& value) { std::move(value).view(); };

template <typename Walk>
concept TemporarySpan = requires(Walk&& value) { std::move(value).unchecked_span(); };

static_assert(!Indexable<stx::Array<int, 3>> && !Indexable<stx::Vector<int>>);
static_assert(!Indexable<stx::Buffer<double>> && !Indexable<stx::View<int>>);
static_assert(!TemporaryReader<const stx::Array<int, 3>>);
static_assert(!TemporaryReader<stx::Array<int, 3, stx::Placement::heap>>);
static_assert(!TemporaryReader<stx::Buffer<int>> && !TemporaryReader<stx::Vector<int>>);
static_assert(!TemporarySpan<stx::View<int>> && !TemporarySpan<stx::Vector<int>::Read>);
static_assert(walks());
static_assert(shaped<stx::Placement::local>());
static_assert(sizeof(stx::Array<int, 7>) == sizeof(int) * 7);
static_assert(!std::is_copy_constructible_v<stx::Vector<int>>);

template <typename Owner>
bool refuses_overflow() {
    try {
        const Owner invalid = Owner::rectangle(SIZE_MAX, 2);
        static_cast<void>(invalid);
    } catch (const std::bad_array_new_length&) {
        return true;
    }
    return false;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2) {
        // Invoked only by the checked build test driver. Neither use may
        // reach the return. The driver checks the specific diagnostic.
        std::optional<stx::Vector<int>::Read> retained{};
        {
            stx::Vector<int> source(1);
            assert(source.reserve(8).succeeded());
            retained = source.view();
            if (argv[1][0] == 'e') {
                assert(source.push(7).succeeded());
                return static_cast<int>((*retained).size());
            }
        }
        return static_cast<int>((*retained).size());
    }
    growth_tests();
    stx::Buffer<double> plane = stx::Buffer<double>::rectangle(3, 5);
    assert(plane.size() == 15 && *plane.view().peek() == 0.0);
    plane.fill(3.0);
    stx::Buffer<double> moved_plane(std::move(plane));
    assert(plane.empty() && *moved_plane.view().peek() == 3.0);
    assert(walks());
    assert(shaped<stx::Placement::heap>());
    assert(refuses_overflow<stx::Vector<int>>());
    assert(refuses_overflow<stx::Buffer<double>>());
    stx::Vector<int> bulk{};
    const stx::Array<int, 3> seed{1, 2, 3};
    assert(bulk.append(seed).succeeded());
    assert(bulk.contains(2) && !bulk.contains(4));
    const stx::Vector<int>::Position old = *bulk.first();
    assert(bulk.append({}).succeeded() && bulk.get(old));
    const stx::Vector<int>::Read retained = bulk.view();
    assert(bulk.append(retained.unchecked_span()).succeeded());
    assert(bulk.size() == 6 && !bulk.get(old));
    bulk.append_or_throw(7);
    assert(bulk.contains(7));
    const stx::Vector<int>::Position before_pop = *bulk.first();
    assert(bulk.take_last() == 7 && !bulk.get(before_pop));
    assert(bulk.size() == 6 && bulk.take_last() == 3);
    stx::Vector<std::unique_ptr<int>> stack{};
    stack.append_or_throw(std::make_unique<int>(19));
    const std::unique_ptr<int> popped = stack.take_last();
    assert(*popped == 19 && stack.empty());
    stx::Vector<int> values{};
    assert(!values.first());
    assert(values.reserve(16).succeeded());
    assert(values.push(4).succeeded());
    assert(values.push(5).succeeded());
    stx::Array<int, 2> input{4, 5};
    const gui_forms::detail::BorrowLender lender{};
    const gui_forms::BorrowedSpan<int> source = gui_forms::detail::lend_view(input.data(), input.size(), lender);
    const stx::Vector<int> snapshot = stx::Vector<int>::snapshot(source);
    input.zero();
    const stx::Vector<int>::Position first = *values.first();
    const stx::Vector<int>::Position last = *values.next(first);
    assert(!values.prev(first) && !values.next(last) && *values.get(*values.prev(last)) == 4);
    assert(values.reserve(SIZE_MAX).failed() && *values.get(last) == 5);
    stx::Vector<int> other{};
    assert(!other.get(first));
    assert(values.push_copy(*values.get(first)).succeeded());
    assert(!values.get(first));
    const stx::Vector<int>::Position moved = *values.first();
    other = std::move(values);
    assert(!values.get(moved) && !other.get(moved) && values.empty());
    other.fill(9);
    assert(*other.view().peek() == 9);
    other.clear();
    assert(other.empty() && other.capacity() >= 16);
    assert(snapshot.size() == 2 && *snapshot.view().peek() == 4);
    other.release();
    assert(other.capacity() == 0);
    stx::Array<int, 7, stx::Placement::heap> heap{};
    assert(heap.size() == 7 && *heap.view().peek() == 0);
    heap.fill(13);
    assert(*heap.view().peek() == 13);
    return 0;
}
