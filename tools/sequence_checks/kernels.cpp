// Run through tools/sequence_checks/check.sh on the M4.
#include "sequence_kernels.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>

namespace {

void check(bool condition, const char* const name) {
    if (condition) {
        return;
    }
    std::fprintf(stderr, "%s\n", name);
    std::abort();
}

template <typename T>
void arithmetic() {
    using stxlib::detail::sequence_equal;
    using stxlib::detail::sequence_equal_portable;
    using stxlib::detail::sequence_fill;
    using stxlib::detail::sequence_fill_portable;
    const T seed = static_cast<T>(3);
    sequence_fill<T>(nullptr, 0, seed);
    check(sequence_equal<T>(nullptr, nullptr, 0), "empty null range");
    // Cross the prefix and two full reductions with unaligned starts.
    // The exact extent puts the end against the sanitizer red zone.
    constexpr std::size_t prefix = 64 / sizeof(T);
    constexpr std::size_t run = 2048 / sizeof(T);
    for (const std::size_t boundary : {prefix + run, prefix + run * 2}) {
        for (std::size_t count = boundary - 1; count <= boundary + 1; ++count) {
            const std::unique_ptr<T[]> left = std::make_unique<T[]>(count + 1);
            const std::unique_ptr<T[]> right = std::make_unique<T[]>(count + 1);
            check(sequence_equal(left.get() + 1, right.get() + 1, count), "equal full runs");
            for (std::size_t i = 1; i <= count; ++i) {
                right[i] = seed;
                check(!sequence_equal(left.get() + 1, right.get() + 1, count), "missed run mismatch");
                right[i] = T{};
            }
        }
    }
    for (std::size_t count = 1; count <= 130; ++count) {
        const std::unique_ptr<T[]> left_owner = std::make_unique<T[]>(count + 1);
        const std::unique_ptr<T[]> right_owner = std::make_unique<T[]>(count + 1);
        T* const left = left_owner.get() + 1;
        T* const right = right_owner.get() + 1;
        left[count / 2] = seed;
        sequence_fill(left, count, left[count / 2]);
        sequence_fill_portable(right, count, seed);
        check(left_owner[0] == T{}, "fill writes before the range");
        check(sequence_equal(left, right, count), "fill differs from portable fill");
        for (std::size_t index = 0; index < count; ++index) {
            right[index] = T{};
            check(!sequence_equal(left, right, count), "mismatch was missed");
            check(!sequence_equal_portable(left, right, count), "portable mismatch was missed");
            right[index] = seed;
        }
        check(sequence_equal(left, left - 1, count - 1) == (count == 1), "overlapping unequal ranges");
        check(sequence_equal(left + 1, left, count - 1), "overlapping equal ranges");
    }
}

template <typename Float, typename Bits>
void floating(const Bits quiet_nan_bits) {
    using stxlib::detail::sequence_equal;
    using stxlib::detail::sequence_fill;
    Float left[19]{};
    Float right[19]{};
    const Float negative_zero = static_cast<Float>(-0.0);
    sequence_fill(left, 19, negative_zero);
    const Bits negative_zero_bits = std::bit_cast<Bits>(negative_zero);
    for (std::size_t index = 0; index < 19; ++index) {
        check(std::bit_cast<Bits>(left[index]) == negative_zero_bits, "fill loses sign of zero");
    }
    check(sequence_equal(left, right, 19), "signed zeros must compare equal");
    const Float nan = std::bit_cast<Float>(quiet_nan_bits);
    sequence_fill(left, 19, nan);
    for (std::size_t index = 0; index < 19; ++index) {
        check(std::bit_cast<Bits>(left[index]) == quiet_nan_bits, "fill changes NaN payload");
    }
    check(!sequence_equal(left, left, 19), "NaN must compare unequal to itself");
    const Float subnormal = std::numeric_limits<Float>::denorm_min();
    sequence_fill(left, 19, subnormal);
    check(!sequence_equal(left, right, 19), "subnormal must compare unequal to zero");
    sequence_fill(right, 19, subnormal);
    check(sequence_equal(left, right, 19), "equal subnormals must compare equal");
}

struct Value {
    int payload;
    int* comparisons;

    [[nodiscard]] bool operator==(const Value& other) const noexcept {
        ++(*comparisons);
        return payload == other.payload;
    }
};

constexpr bool constant_evaluation() {
    int left[24]{};
    int right[24]{};
    left[10] = 5;
    stxlib::detail::sequence_fill(left, 24, left[10]);
    stxlib::detail::sequence_fill(right, 24, 5);
    return stxlib::detail::sequence_equal(left, right, 24);
}

static_assert(constant_evaluation());

} // namespace

#if defined(GUI_FORMS_SEQUENCE_STANDALONE_INTRINSICS)
int main() {
#else
int main(int argc, char* argv[]) {
    check(argc == 2, "supply the expected sequence kernel path");
    const bool scalar = std::strcmp(argv[1], "scalar") == 0;
    const bool intrinsics = std::strcmp(argv[1], "intrinsics") == 0;
    check(scalar || intrinsics || std::strcmp(argv[1], "autovectorized") == 0, "unknown sequence kernel path");
    const stxlib::simd::Level level = scalar ? stxlib::simd::Level::scalar : stxlib::simd::Level::vector128;
    check(stxlib::detail::sequence_intrinsics_selected() == intrinsics, "wrong sequence kernel selected");
    check(stxlib::simd::selected_level() == level, "wrong sequence SIMD level");
    const stxlib::simd::Path path = scalar || intrinsics ? stxlib::simd::Path::intrinsics
                                                        : stxlib::simd::Path::autovectorized;
    check(stxlib::simd::selected_path() == path, "wrong sequence SIMD path");
#endif
    arithmetic<bool>();
    arithmetic<std::uint8_t>();
    arithmetic<std::int16_t>();
    arithmetic<std::int32_t>();
    arithmetic<std::int64_t>();
    arithmetic<float>();
    arithmetic<double>();
    floating<float>(std::uint32_t{0x7fc0abcd});
    floating<double>(std::uint64_t{0x7ff800000000abcd});
    int comparisons = 0;
    const Value left[] = {{1, &comparisons}, {2, &comparisons}, {3, &comparisons}};
    const Value right[] = {{1, &comparisons}, {0, &comparisons}, {3, &comparisons}};
    check(!stxlib::detail::sequence_equal(left, right, 3), "class equality was missed");
    check(comparisons == 2, "class equality did not short-circuit");
}
