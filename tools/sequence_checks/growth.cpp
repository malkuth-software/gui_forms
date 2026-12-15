// Fresh object lifetimes unless explicitly recycled. The timing loop has
// no counters. A separate instrumented pass measures each append boundary.
#include "core/collections/bounded.hpp"
#include "core/collections/chunked.hpp"
#include "core/collections/vector.hpp"
#include <stxlib/memory.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using Word = std::uint32_t;
using Input = std::span<const Word>;
struct Pair final {
    const Word* first{};
    const Word* second{};
    explicit Pair(Word n) noexcept : first(pool + (n % 256)), second(pool + (n % 128)) {}
    Pair() noexcept = default;
    static inline Word pool[256]{};
};
struct Record final {
    Word key;
    Word fields[7];
    explicit Record(Word n) noexcept : key(n), fields{n, n, n, n, n, n, n} {}
    Record(Record&& other) noexcept : Record(std::exchange(other.key, 0)) {}
    ~Record() { key = 0; }
};
template <typename T>
struct Pool {
    using value_type = T;
    T* allocate(std::size_t n) {
        if (n > SIZE_MAX / sizeof(T)) { std::abort(); }
        void* const address = stxlib::detail::vocabulary_allocate(n * sizeof(T), alignof(T));
        if (!address) { std::abort(); }
        return static_cast<T*>(address);
    }
    void deallocate(T* address, std::size_t) { stxlib::detail::vocabulary_release(address); }
    bool operator==(const Pool&) const noexcept { return true; }
};
struct Map final {
    Word operator()(Word n) const noexcept { return n * 3U + 1U; }
};
template <typename Owner>
void observe(const Owner& owner) {
    asm volatile("" : : "r"(&owner) : "memory");
}
struct Cost final {
    std::size_t requests{};
    std::size_t relocated{};
    std::size_t peak{};
    std::int64_t worst{};
};

enum class Method { grow, reserve, reuse, bulk, flatten, drain };

template <typename T, typename Owner, Method M, bool Sample>
void fill(Owner& owner, Input input, Cost& cost) {
    constexpr bool contiguous = requires { owner.capacity(); };
    constexpr bool standard = requires { owner.push_back(T(0)); };
    if constexpr (M == Method::reserve) {
        if constexpr (standard) {
            owner.reserve(input.size());
        } else {
            if (owner.reserve(input.size()).failed()) { std::abort(); }
        }
        if constexpr (Sample) {
            cost.requests = 1;
            cost.peak = owner.capacity() * sizeof(T);
        }
    }
    if constexpr (M == Method::bulk) {
        if constexpr (standard) {
            owner.resize(input.size());
            std::transform(input.begin(), input.end(), owner.begin(), Map{});
            if constexpr (Sample) {
                cost.requests = 1;
                cost.peak = owner.capacity() * sizeof(T);
            }
        } else {
            if (!owner.write(input, Map{})) { std::abort(); }
        }
    } else {
        [[maybe_unused]] std::size_t seen = 0;
        for (const Word item : input) {
            std::size_t before = 0;
            if constexpr (Sample && contiguous) { before = owner.capacity(); }
            Clock::time_point start;
            if constexpr (Sample) { start = Clock::now(); }
            if constexpr (standard) {
                owner.push_back(T(Map{}(item)));
            } else if constexpr (contiguous) {
                if (owner.push(T(Map{}(item))).failed()) { std::abort(); }
            } else {
                owner.append_or_throw(T(Map{}(item)));
            }
            if constexpr (Sample) {
                const std::int64_t ns =
                    std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
                cost.worst = std::max(cost.worst, ns);
                if constexpr (contiguous) {
                    if (before != owner.capacity()) {
                        ++cost.requests;
                        cost.relocated += seen * sizeof(T);
                        cost.peak = (before + owner.capacity()) * sizeof(T);
                    }
                }
                ++seen;
            }
        }
    }
    observe(owner);
    if constexpr (M == Method::drain) {
        std::size_t sum = 0;
        while (!owner.empty()) {
            if constexpr (standard) {
                sum += owner.back().first - Pair::pool;
                owner.pop_back();
            } else {
                sum += owner.take_last().first - Pair::pool;
            }
        }
        observe(sum);
    }
    if constexpr (M == Method::flatten) {
        const stxlib::Vector<T> run = owner.flatten();
        observe(run);
        if constexpr (Sample) {
            cost.relocated = input.size_bytes();
            cost.peak = run.capacity() * sizeof(T);
        }
    }
}

template <typename T, typename Owner, Method M = Method::grow>
void measure(const char* name, Input input) {
    constexpr bool bounded = std::is_same_v<Owner, stx::Bounded<Word>>;
    Cost cost{};
    const std::size_t initial = stxlib::detail::vocabulary_allocations_granted();
    if constexpr (bounded) {
        Owner measured(input.size());
        fill<T, Owner, M, true>(measured, input, cost);
        cost.requests = 1;
        cost.peak = measured.storage_capacity() * sizeof(T);
    } else {
        Owner measured{};
        fill<T, Owner, M, true>(measured, input, cost);
        if constexpr (requires { Owner::block_bytes; }) {
            cost.requests = stxlib::detail::vocabulary_allocations_granted() - initial;
            cost.peak += (cost.requests - (M == Method::flatten ? 1U : 0U)) * Owner::block_bytes;
        }
    }
    const std::size_t grants = stxlib::detail::vocabulary_allocations_granted() - initial;
    if (grants && grants != cost.requests) { std::abort(); }
    std::array<double, 11> samples{};
    const std::size_t repetitions = std::max<std::size_t>(4, 262144 / input.size());
    for (double& ns : samples) {
        std::optional<Owner> reused;
        if constexpr (M == Method::reuse) {
            reused.emplace();
            fill<T, Owner, M, false>(*reused, input, cost);
        }
        const Clock::time_point begin = Clock::now();
        for (std::size_t repeat = 0; repeat < repetitions; ++repeat) {
            if constexpr (M == Method::reuse) {
                (*reused).clear();
                fill<T, Owner, M, false>(*reused, input, cost);
            } else if constexpr (bounded) {
                Owner owner(input.size());
                fill<T, Owner, M, false>(owner, input, cost);
            } else {
                Owner owner{};
                fill<T, Owner, M, false>(owner, input, cost);
            }
        }
        ns = std::chrono::duration<double, std::nano>(Clock::now() - begin).count() / repetitions;
    }
    std::sort(samples.begin(), samples.end());
    std::printf("%s,%zu,%zu,%.2f,%zu,%zu,%zu,%" PRId64 ",%u\n", name, sizeof(T), input.size(), samples[5],
                cost.requests, cost.relocated, cost.peak, cost.worst, unsigned(stxlib::memory::backend()));
}
template <typename T>
void compare(Input input) {
    measure<T, std::vector<T>>("std", input);
    measure<T, std::vector<T, Pool<T>>>("std_pool", input);
    measure<T, stxlib::Vector<T>>("raw", input);
    measure<T, stx::Vector<T>>("wrapped", input);
    measure<T, std::vector<T>, Method::reserve>("std_reserved", input);
    measure<T, stxlib::Vector<T>, Method::reserve>("raw_reserved", input);
    measure<T, stx::Vector<T>, Method::reserve>("wrapped_reserved", input);
    measure<T, stx::Chunked<T, 1024>>("chunk1", input);
    measure<T, stx::Chunked<T>>("chunk4", input);
    measure<T, stx::Chunked<T, 8192>>("chunk8", input);
    measure<T, stx::Chunked<T>, Method::reuse>("recycle4", input);
    measure<T, stx::Vector<T>, Method::reuse>("reuse_vector", input);
}
} // namespace

int main() {
    std::puts("case,bytes,n,median_ns,cold_requests,cold_relocated_bytes,peak_requested_heap_bytes,cold_max_append_ns,backend");
    for (const std::size_t n : {16U, 257U, 4096U, 65536U}) {
        std::vector<Word> source(n);
        Word next = 0;
        for (Word& item : source) { item = ++next; }
        compare<Word>(source);
        compare<Record>(source);
        measure<Pair, std::vector<Pair>, Method::drain>("std_stack", source);
        measure<Pair, stx::Vector<Pair>, Method::drain>("vector_stack", source);
        measure<Pair, stx::Chunked<Pair, 1024>, Method::drain>("chunk1_stack", source);
        measure<Pair, stx::Chunked<Pair>, Method::drain>("chunk4_stack", source);
        measure<Pair, stx::Chunked<Pair, 8192>, Method::drain>("chunk8_stack", source);
        measure<Word, stx::Chunked<Word>, Method::flatten>("flatten4", source);
        measure<Word, std::vector<Word>, Method::bulk>("std_transform", source);
        measure<Word, std::vector<Word, Pool<Word>>, Method::bulk>("pool_transform", source);
        measure<Word, stx::Bounded<Word>>("bounded", source);
        measure<Word, stx::Bounded<Word>, Method::bulk>("writer", source);
    }
}
