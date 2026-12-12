// Same input and optimizer barriers on both paths. Owners are fresh for
// lifecycle measurements, already live for walks, equality and fill.
#include "core/collections/buffer.hpp"
#include "core/collections/shaped_array.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
using Word = std::uint32_t;
using Span = std::span<const Word>;
using Walk = stx::View<const Word>;
using Clock = std::chrono::steady_clock;

struct Pairs final {
    Word sum{};
    void operator()(Word a, Word b) { sum += a ^ b; }
};
struct Enumerate final {
    Word sum{};
    void operator()(std::size_t i, Word value) { sum += static_cast<Word>(i) ^ value; }
};
struct Blocks final {
    Word sum{};
    void operator()(Walk run) { sum += *run.peek(); }
};

enum class Case { rows, vector_equal, init, buffer, heap, grow, reserve, reuse, bulk, snapshot, array_fill, array_equal,
                  array_walk, vector_fill, vector_walk, sum, index, pairs, blocks, take, update };

template <std::size_t N>
struct Data final {
    // Give both paths the same alignment even when the previous array
    // ends partway through a cache line (the 257-element tail case).
    alignas(64) std::array<Word, N> standard{};
    alignas(64) stx::Array<Word, N> local{};
    alignas(64) stx::Array<Word, N> mirror{};
    std::vector<Word> vector = std::vector<Word>(N);
    stx::Vector<Word> owned{N};
    std::vector<Word> standard_peer = std::vector<Word>(N);
    stx::Vector<Word> owned_peer{N};
    alignas(64) stx::ShapedArray<Word, stx::Placement::local, N / 16, 16> table{};
    alignas(64) std::array<Word, N> input{};

    void reset() {
        Word seed = 19;
        for (Word& value : input) {
            seed = seed * 1664525U + 1013904223U;
            value = seed;
        }
        standard = input;
        std::copy(input.begin(), input.end(), standard_peer.begin());
        std::copy(input.begin(), input.end(), owned_peer.mutable_view().begin());
        std::copy_n(input.begin(), table.size(), table.mutable_view().begin());
        std::copy(input.begin(), input.end(), mirror.begin());
        std::copy(input.begin(), input.end(), local.begin());
        std::copy(input.begin(), input.end(), vector.begin());
        std::copy(input.begin(), input.end(), owned.mutable_view().begin());
    }
};

template <typename T>
Word observe(const T* address, std::size_t count) {
    asm volatile("" : : "r"(address), "r"(count) : "memory");
    return address[count - 1];
}

template <Case C, bool Custom, std::size_t N>
Word execute(Data<N>& d) {
    if constexpr (C == Case::init || C == Case::buffer || C == Case::heap) {
        if constexpr (Custom) {
            if constexpr (C == Case::heap) {
                const stx::Array<Word, N, stx::Placement::heap> a{};
                return observe(a.view().peek(), a.size());
            } else {
                using Owner = std::conditional_t<C == Case::buffer, stx::Buffer<Word>, stx::Vector<Word>>;
                const Owner a(N);
                return observe(a.view().peek(), a.size());
            }
        } else if constexpr (C == Case::heap) {
            const std::unique_ptr<std::array<Word, N>> a = std::make_unique<std::array<Word, N>>();
            return observe((*a).data(), N);
        } else {
            const std::vector<Word> a(N);
            return observe(a.data(), a.size());
        }
    } else if constexpr (C == Case::grow || C == Case::reserve || C == Case::reuse) {
        if constexpr (Custom) {
            stx::Vector<Word> fresh;
            stx::Vector<Word>& a = C == Case::reuse ? d.owned : fresh;
            if constexpr (C == Case::reuse) { a.clear(); }
            if constexpr (C == Case::reserve) {
                if (a.reserve(N).failed()) { std::abort(); }
            }
            for (const Word& value : d.input) {
                if (a.push_copy(value).failed()) { std::abort(); }
            }
            return observe(a.view().peek(), a.size());
        } else {
            std::vector<Word> fresh;
            std::vector<Word>& a = C == Case::reuse ? d.vector : fresh;
            if constexpr (C == Case::reuse) { a.clear(); }
            if constexpr (C == Case::reserve) { a.reserve(N); }
            for (const Word& value : d.input) { a.push_back(value); }
            return observe(a.data(), a.size());
        }
    } else if constexpr (C == Case::vector_equal) {
        if constexpr (Custom) { return d.owned == d.owned_peer; }
        else { return d.vector == d.standard_peer; }
    } else if constexpr (C == Case::rows) {
        Blocks visitor{};
        if constexpr (Custom) { d.table.rows(visitor); }
        else {
            const Span flat(d.standard.data(), d.table.size());
            for (std::size_t i = 0; i < flat.size(); i += 16) {
                visitor.sum += flat.subspan(i, 16).front();
            }
        }
        return visitor.sum;
    } else if constexpr (C == Case::bulk) {
        if constexpr (Custom) {
            d.owned.clear();
            if (d.owned.append(d.input).failed()) { std::abort(); }
            return observe(d.owned.view().peek(), d.owned.size());
        } else {
            d.vector.clear();
            d.vector.insert(d.vector.end(), d.input.begin(), d.input.end());
            return observe(d.vector.data(), d.vector.size());
        }
    } else if constexpr (C == Case::snapshot) {
        if constexpr (Custom) {
            const stx::Vector<Word> copy = stx::Vector<Word>::snapshot(Span(d.input));
            return observe(copy.view().peek(), copy.size());
        } else {
            const std::vector<Word> copy(d.input.begin(), d.input.end());
            return observe(copy.data(), copy.size());
        }
    } else if constexpr (C == Case::array_fill || C == Case::vector_fill) {
        const Word value = d.input.front();
        if constexpr (C == Case::array_fill && Custom) {
            d.local.fill(value);
            return observe(d.local.data(), N);
        } else if constexpr (C == Case::array_fill) {
            d.standard.fill(value);
            return observe(d.standard.data(), N);
        } else if constexpr (Custom) {
            d.owned.fill(value);
            return observe(d.owned.view().peek(), N);
        } else {
            std::fill(d.vector.begin(), d.vector.end(), value);
            return observe(d.vector.data(), N);
        }
    } else if constexpr (C == Case::array_equal) {
        if constexpr (Custom) { return d.local == d.mirror; }
        else { return d.standard == d.input; }
    } else if constexpr (C == Case::array_walk || C == Case::vector_walk) {
        Word sum = 0;
        if constexpr (C == Case::array_walk && Custom) {
            for (Word value : d.local.view()) { sum += value; }
        } else if constexpr (C == Case::array_walk) {
            for (Word value : d.standard) { sum += value; }
        } else if constexpr (Custom) {
            for (Word value : d.owned.view()) { sum += value; }
        } else {
            for (Word value : d.vector) { sum += value; }
        }
        return sum;
    } else {
        // Use the same memory for read-only comparisons. Force the length
        // through a runtime boundary so the span cannot be constant-folded.
        std::size_t n = N;
        asm volatile("" : "+r"(n));
        const Span input(d.input.data(), n);
        Walk walk(input);
        Word sum = 0;
        if constexpr (C == Case::sum) {
            if constexpr (Custom) {
                for (Word value : walk) { sum += value; }
            } else {
                for (Word value : input) { sum += value; }
            }
        } else if constexpr (C == Case::index) {
            Enumerate visitor{};
            if constexpr (Custom) { walk.enumerate(visitor); }
            else {
                for (std::size_t i = 0; i < n; ++i) { visitor(i, input[i]); }
            }
            sum = visitor.sum;
        } else if constexpr (C == Case::pairs) {
            Pairs visitor{};
            if constexpr (Custom) { walk.neighbours(visitor); }
            else {
                for (std::size_t i = 1; i < n; ++i) { visitor(input[i - 1], input[i]); }
            }
            sum = visitor.sum;
        } else if constexpr (C == Case::blocks) {
            if constexpr (Custom) {
                Blocks visitor{};
                walk.blocks<16>(visitor);
                sum = visitor.sum;
            } else {
                for (std::size_t i = 0; i < n; i += 16) { sum += input[i]; }
            }
        } else if constexpr (C == Case::take) {
            if constexpr (Custom) {
                while (!walk.empty()) {
                    const std::optional<Walk> block = walk.take(std::min(walk.size(), std::size_t{7}));
                    sum += *(*block).peek();
                }
            } else {
                Span rest = input;
                while (!rest.empty()) {
                    sum += rest.front();
                    rest = rest.subspan(std::min(rest.size(), std::size_t{7}));
                }
            }
        } else {
            if constexpr (Custom) {
                stx::View<Word> target{std::span<Word>(d.local.data(), n)};
                for (Word& value : target) { value += 3U; }
                sum = observe(d.local.data(), n);
            } else {
                std::span<Word> target(d.standard.data(), n);
                for (Word& value : target) { value += 3U; }
                sum = observe(d.standard.data(), n);
            }
        }
        return sum;
    }
}

template <Case C, bool Custom, std::size_t N>
double sample(Data<N>& d, std::size_t reps) {
    const Clock::time_point start = Clock::now();
    for (std::size_t i = 0; i < reps; ++i) {
        asm volatile("" ::: "memory");
        const Word observed = execute<C, Custom>(d);
        asm volatile("" : : "r"(observed) : "memory");
    }
    const std::chrono::duration<double, std::nano> elapsed = Clock::now() - start;
    return elapsed.count() / static_cast<double>(reps);
}

template <Case C, std::size_t N>
void compare(Data<N>& d, const char* label, std::size_t mismatch = N) {
    d.reset();
    if (mismatch < N) {
        d.standard[mismatch] ^= 1U;
        d.local.data()[mismatch] ^= 1U;
    }
    const Word expected = execute<C, false>(d);
    const Word actual = execute<C, true>(d);
    if (expected != actual || !std::equal(d.standard.begin(), d.standard.end(), d.local.begin()) ||
        !std::equal(d.vector.begin(), d.vector.end(), d.owned.view().begin(), d.owned.view().end())) {
        std::abort();
    }
    // Target at least 200 microseconds for the faster side, including early exits.
    const double fastest = std::min(sample<C, false>(d, 32), sample<C, true>(d, 32));
    const std::size_t reps = static_cast<std::size_t>(std::clamp(200000.0 / std::max(0.25, fastest), 8.0, 800000.0));
    double standard[11]{};
    double custom[11]{};
    for (std::size_t i = 0; i < 11; ++i) {
        if (i % 2 == 0) {
            standard[i] = sample<C, false>(d, reps);
            custom[i] = sample<C, true>(d, reps);
        } else {
            custom[i] = sample<C, true>(d, reps);
            standard[i] = sample<C, false>(d, reps);
        }
    }
    std::sort(std::begin(standard), std::end(standard));
    std::sort(std::begin(custom), std::end(custom));
    std::printf("%s,%zu,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.4f\n", label, N,
                standard[5], custom[5], standard[2], standard[8], custom[2], custom[8], custom[5] / standard[5]);
}

template <std::size_t N>
void suite() {
    Data<N> data{};
    compare<Case::init>(data, "vector_zero_construct_destroy");
    compare<Case::buffer>(data, "buffer_vs_vector_zero_construct_destroy");
    compare<Case::heap>(data, "heap_array_vs_unique_array");
    compare<Case::grow>(data, "vector_push");
    compare<Case::reserve>(data, "vector_reserve_push");
    compare<Case::reuse>(data, "vector_clear_push");
    compare<Case::bulk>(data, "vector_clear_append_range");
    compare<Case::snapshot>(data, "vector_snapshot");
    compare<Case::array_fill>(data, "array_fill");
    compare<Case::array_equal>(data, "array_equal");
    compare<Case::array_equal>(data, "array_first_diff", 0);
    compare<Case::array_equal>(data, "array_second_diff", 1);
    compare<Case::array_equal>(data, "array_middle_diff", N / 2);
    compare<Case::array_equal>(data, "array_last_diff", N - 1);
    compare<Case::array_walk>(data, "array_walk");
    compare<Case::vector_fill>(data, "vector_fill");
    compare<Case::vector_equal>(data, "vector_equal");
    if constexpr (N % 16 == 0) { compare<Case::rows>(data, "shaped_rows16"); }
    compare<Case::vector_walk>(data, "vector_walk");
    compare<Case::sum>(data, "view_sum");
    compare<Case::index>(data, "view_enumerate");
    compare<Case::pairs>(data, "view_neighbours");
    compare<Case::blocks>(data, "view_blocks16");
    compare<Case::take>(data, "view_take7");
    compare<Case::update>(data, "view_update");
}
} // namespace

int main() {
    std::fprintf(stderr, "bytes std_array16=%zu array16=%zu vector_std=%zu vector=%zu buffer=%zu span=%zu view=%zu\n",
                 sizeof(std::array<Word, 16>), sizeof(stx::Array<Word, 16>), sizeof(std::vector<Word>),
                 sizeof(stx::Vector<Word>), sizeof(stx::Buffer<Word>), sizeof(Span), sizeof(Walk));
    std::puts("operation,count,std_ns,stx_ns,std_q1,std_q3,stx_q1,stx_q3,stx_over_std");
    suite<16>();
    suite<257>();
    suite<4096>();
    suite<65536>();
}
