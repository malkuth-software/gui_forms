// Standalone M4 microbenchmark. Compile with -O3 and strict FP.
// Barriers retain every call without charging the kernels for volatile loads.
#include "sequence_kernels.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>

namespace {
using Clock = std::chrono::steady_clock;
alignas(64) float left[65536]{};
alignas(64) float right[65536]{};

template <bool Native, bool Compare>
double measure(std::size_t count) {
    using namespace stxlib::detail;
    const std::size_t repetitions = 16777216U / count;
    double samples[7]{};
    for (double& sample : samples) {
        const Clock::time_point start = Clock::now();
        for (std::size_t trial = 0; trial < repetitions; ++trial) {
            if constexpr (Compare) {
                const bool result = Native ? sequence_equal(left, right, count)
                                           : sequence_equal_portable(left, right, count);
                asm volatile("" : : "r"(result) : "memory");
            } else {
                if constexpr (Native) {
                    sequence_fill(left, count, 1.25F);
                } else {
                    sequence_fill_portable(left, count, 1.25F);
                }
                asm volatile("" : : "r"(left) : "memory");
            }
        }
        const std::chrono::duration<double, std::nano> elapsed = Clock::now() - start;
        sample = elapsed.count() / static_cast<double>(repetitions);
    }
    std::sort(std::begin(samples), std::end(samples));
    return samples[3];
}
} // namespace

int main() {
    std::fill_n(right, 65536, 1.25F);
    std::puts("floats  fill-dispatch  fill-portable  equal-dispatch  equal-portable  (median ns/call)");
    for (const std::size_t count : {16U, 257U, 4096U, 65536U}) {
        std::fill_n(left, count, 1.25F);
        std::printf("%6zu %12.2f %14.2f %13.2f %15.2f\n", count,
                    measure<true, false>(count), measure<false, false>(count),
                    measure<true, true>(count), measure<false, true>(count));
    }
}
