#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#endif

// Only the isolated kernel probes select a fixed form without a linked
// STXlib (including the x86 probe against an ARM-only package).
#if !defined(GUI_FORMS_SEQUENCE_STANDALONE_INTRINSICS)
#include <stxlib/simd.hpp>
#endif

namespace stxlib::detail {

template <typename T>
inline constexpr bool sequence_native_element =
    !std::is_const_v<T> && !std::is_volatile_v<T> &&
    ((std::is_integral_v<T> && std::has_unique_object_representations_v<T> &&
      (sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8)) ||
     std::is_same_v<T, float> || std::is_same_v<T, double>);

template <typename T>
constexpr void sequence_fill_portable(T* const data, const std::size_t count,
                                      const T& value) noexcept(noexcept(data[0] = value)) {
    for (std::size_t index = 0; index < count; ++index) {
        data[index] = value;
    }
}

template <typename T>
[[nodiscard]] constexpr bool sequence_equal_portable(
    const T* const left, const T* const right, const std::size_t count)
    noexcept(noexcept(static_cast<bool>(left[0] == right[0]))) {
    if constexpr (sequence_native_element<T>) {
        // An all-elements reduction permits vectorization without giving up
        // value equality for floating-point comparisons.
        bool equal = true;
        for (std::size_t index = 0; index < count; ++index) {
            equal &= left[index] == right[index];
        }
        return equal;
    } else {
        for (std::size_t index = 0; index < count; ++index) {
            if (!static_cast<bool>(left[index] == right[index])) {
                return false;
            }
        }
        return true;
    }
}

#if (defined(__aarch64__) && defined(__ARM_NEON)) || defined(__SSE2__) || defined(_M_X64) || \
    defined(__wasm_simd128__)
inline constexpr std::size_t sequence_native_bytes = 16;

#if defined(__aarch64__) && defined(__ARM_NEON)

using SequenceNative = uint8x16_t;

template <typename T>
[[nodiscard]] inline SequenceNative sequence_broadcast(const T value) noexcept {
    if constexpr (sizeof(T) == 1) {
        return vdupq_n_u8(std::bit_cast<std::uint8_t>(value));
    } else if constexpr (sizeof(T) == 2) {
        return vreinterpretq_u8_u16(vdupq_n_u16(std::bit_cast<std::uint16_t>(value)));
    } else if constexpr (sizeof(T) == 4) {
        return vreinterpretq_u8_u32(vdupq_n_u32(std::bit_cast<std::uint32_t>(value)));
    } else {
        return vreinterpretq_u8_u64(vdupq_n_u64(std::bit_cast<std::uint64_t>(value)));
    }
}

template <typename T>
[[nodiscard]] inline SequenceNative sequence_compare_lanes(
    const T* const left, const T* const right) noexcept {
    if constexpr (std::is_same_v<T, float>) {
        return vreinterpretq_u8_u32(vceqq_f32(vld1q_f32(left), vld1q_f32(right)));
    } else if constexpr (std::is_same_v<T, double>) {
        return vreinterpretq_u8_u64(vceqq_f64(vld1q_f64(left), vld1q_f64(right)));
    } else {
        // Byte equality is value equality for the selected integral types.
        SequenceNative left_bytes{};
        SequenceNative right_bytes{};
        std::memcpy(&left_bytes, left, sizeof(left_bytes));
        std::memcpy(&right_bytes, right, sizeof(right_bytes));
        return vceqq_u8(left_bytes, right_bytes);
    }
}

#elif defined(__SSE2__) || defined(_M_X64)

using SequenceNative = __m128i;

template <typename T>
[[nodiscard]] inline SequenceNative sequence_broadcast(const T value) noexcept {
    if constexpr (sizeof(T) == 1) {
        return _mm_set1_epi8(std::bit_cast<char>(value));
    } else if constexpr (sizeof(T) == 2) {
        return _mm_set1_epi16(std::bit_cast<std::int16_t>(value));
    } else if constexpr (sizeof(T) == 4) {
        return _mm_set1_epi32(std::bit_cast<std::int32_t>(value));
    } else {
        return _mm_set1_epi64x(std::bit_cast<std::int64_t>(value));
    }
}

template <typename T>
[[nodiscard]] inline SequenceNative sequence_compare_lanes(
    const T* const left, const T* const right) noexcept {
    if constexpr (std::is_same_v<T, float>) {
        return _mm_castps_si128(_mm_cmpeq_ps(_mm_loadu_ps(left), _mm_loadu_ps(right)));
    } else if constexpr (std::is_same_v<T, double>) {
        return _mm_castpd_si128(_mm_cmpeq_pd(_mm_loadu_pd(left), _mm_loadu_pd(right)));
    } else {
        SequenceNative left_bytes{};
        SequenceNative right_bytes{};
        std::memcpy(&left_bytes, left, sequence_native_bytes);
        std::memcpy(&right_bytes, right, sequence_native_bytes);
        return _mm_cmpeq_epi8(left_bytes, right_bytes);
    }
}

#else

// wasm SIMD128. Its loads and stores take any alignment.
using SequenceNative = v128_t;

template <typename T>
[[nodiscard]] inline SequenceNative sequence_broadcast(const T value) noexcept {
    if constexpr (sizeof(T) == 1) {
        return wasm_i8x16_splat(std::bit_cast<std::int8_t>(value));
    } else if constexpr (sizeof(T) == 2) {
        return wasm_i16x8_splat(std::bit_cast<std::int16_t>(value));
    } else if constexpr (sizeof(T) == 4) {
        return wasm_i32x4_splat(std::bit_cast<std::int32_t>(value));
    } else {
        return wasm_i64x2_splat(std::bit_cast<std::int64_t>(value));
    }
}

template <typename T>
[[nodiscard]] inline SequenceNative sequence_compare_lanes(
    const T* const left, const T* const right) noexcept {
    const SequenceNative left_lanes = wasm_v128_load(left);
    const SequenceNative right_lanes = wasm_v128_load(right);
    if constexpr (std::is_same_v<T, float>) {
        return wasm_f32x4_eq(left_lanes, right_lanes);
    } else if constexpr (std::is_same_v<T, double>) {
        return wasm_f64x2_eq(left_lanes, right_lanes);
    } else {
        // Byte equality is value equality for the selected integral types.
        return wasm_i8x16_eq(left_lanes, right_lanes);
    }
}

#endif

template <typename T>
inline void sequence_fill_native(T* const data, const std::size_t count,
                                 const T value) noexcept {
    constexpr std::size_t lanes = sequence_native_bytes / sizeof(T);
    const std::size_t full = count - count % lanes;
    const SequenceNative values = sequence_broadcast(value);
    // Four independent stores let the compiler pair adjacent registers.
    constexpr std::size_t batch = 4 * lanes;
    const std::size_t bulk = count - count % batch;
    for (std::size_t index = 0; index < bulk; index += batch) {
        std::memcpy(data + index, &values, sequence_native_bytes);
        std::memcpy(data + index + lanes, &values, sequence_native_bytes);
        std::memcpy(data + index + 2 * lanes, &values, sequence_native_bytes);
        std::memcpy(data + index + 3 * lanes, &values, sequence_native_bytes);
    }
    for (std::size_t index = bulk; index < full; index += lanes) {
        std::memcpy(data + index, &values, sequence_native_bytes);
    }
    sequence_fill_portable(data + full, count - full, value);
}

[[nodiscard]] inline SequenceNative sequence_and(SequenceNative left, SequenceNative right) noexcept {
#if defined(__aarch64__) && defined(__ARM_NEON)
    return vandq_u8(left, right);
#elif defined(__SSE2__) || defined(_M_X64)
    return _mm_and_si128(left, right);
#else
    return wasm_v128_and(left, right);
#endif
}

template <typename T>
[[nodiscard]] inline bool sequence_equal_native(
    const T* const left, const T* const right, const std::size_t count) noexcept {
    constexpr std::size_t lanes = sequence_native_bytes / sizeof(T);
    const std::size_t full = count - count % lanes;
    // Independent reductions break the loop-carried dependency. A batch
    // is complete before any of its four loads can run.
    constexpr std::size_t batch = 4 * lanes;
    const std::size_t bulk = count - count % batch;
#if defined(__aarch64__) && defined(__ARM_NEON)
    SequenceNative first = vdupq_n_u8(0xff);
#elif defined(__SSE2__) || defined(_M_X64)
    SequenceNative first = _mm_set1_epi32(-1);
#else
    SequenceNative first = wasm_i32x4_splat(-1);
#endif
    SequenceNative second = first;
    SequenceNative third = first;
    SequenceNative fourth = first;
    for (std::size_t index = 0; index < bulk; index += batch) {
        first = sequence_and(first, sequence_compare_lanes(left + index, right + index));
        second = sequence_and(second, sequence_compare_lanes(left + index + lanes, right + index + lanes));
        third = sequence_and(third, sequence_compare_lanes(left + index + 2 * lanes, right + index + 2 * lanes));
        fourth = sequence_and(fourth, sequence_compare_lanes(left + index + 3 * lanes, right + index + 3 * lanes));
    }
    SequenceNative matches = sequence_and(sequence_and(first, second), sequence_and(third, fourth));
    for (std::size_t index = bulk; index < full; index += lanes) {
        matches = sequence_and(matches, sequence_compare_lanes(left + index, right + index));
    }
#if defined(__aarch64__) && defined(__ARM_NEON)
    const bool interior_equal = vminvq_u8(matches) == 0xff;
#elif defined(__SSE2__) || defined(_M_X64)
    const bool interior_equal = _mm_movemask_epi8(matches) == 0xffff;
#else
    const bool interior_equal = wasm_i8x16_all_true(matches);
#endif
    const bool tail_equal = sequence_equal_portable(left + full, right + full, count - full);
    return interior_equal && tail_equal;
}

// The form sequence_fill and sequence_equal run: the hand-written 16-byte
// blocks above (the intrinsics path), or the portable loops, which Clang
// vectorizes on every target (the autovectorized path, the default). The
// choice is STXlib's (stxlib::simd::select_variant, STX_SIMD_PATH), made
// once per process; a scalar SIMD level runs the portable loops. Both
// forms store the same elements and give the same answers.
#if defined(GUI_FORMS_SEQUENCE_STANDALONE_INTRINSICS)
[[nodiscard]] constexpr bool sequence_intrinsics_selected() noexcept {
    static_assert(GUI_FORMS_SEQUENCE_STANDALONE_INTRINSICS == 0 || GUI_FORMS_SEQUENCE_STANDALONE_INTRINSICS == 1);
    return GUI_FORMS_SEQUENCE_STANDALONE_INTRINSICS == 1;
}
#else
[[nodiscard]] inline bool sequence_intrinsics_choice() noexcept {
    stxlib::simd::Offer offer{};
    offer.intrinsics128 = true;
    offer.autovectorized128 = true;
    const stxlib::simd::Variant variant = stxlib::simd::select_variant(offer);
    return variant == stxlib::simd::Variant::intrinsics128;
}

[[nodiscard]] inline bool sequence_intrinsics_selected() noexcept {
    static const bool selected = sequence_intrinsics_choice();
    return selected;
}
#endif

// Choose the reduction outside the run loop. Reject differences in the
// first four registers before streaming the payload in 2048-byte runs.
// The ranges may overlap. Subtract before advancing so the run bound
// holds even near the size limit.
template <bool Intrinsics, typename T>
[[nodiscard]] inline bool sequence_equal_block(
    const T* const left, const T* const right, const std::size_t count) noexcept {
    if constexpr (Intrinsics) {
        return sequence_equal_native(left, right, count);
    }
    return sequence_equal_portable(left, right, count);
}

template <bool Intrinsics, typename T>
[[nodiscard]] inline bool sequence_equal_runs(
    const T* const left, const T* const right, const std::size_t count) noexcept {
    constexpr std::size_t prefix = 4 * sequence_native_bytes / sizeof(T);
    constexpr std::size_t run = 2048 / sizeof(T);
    if (count <= prefix) {
        return sequence_equal_block<Intrinsics>(left, right, count);
    }
    if (!sequence_equal_block<Intrinsics>(left, right, prefix)) return false;
    std::size_t offset = prefix;
    while (count - offset >= run) {
        if (!sequence_equal_block<Intrinsics>(left + offset, right + offset, run)) return false;
        offset += run;
    }
    if (offset == count) return true;
    return sequence_equal_block<Intrinsics>(left + offset, right + offset, count - offset);
}
#endif

// Writes count live objects. The value may refer to an element of data.
// Primitive values are captured before the first store. Other types use
// their ordinary copy assignment, in order. An empty range permits null data.
template <typename T>
constexpr void sequence_fill(T* const data, const std::size_t count,
                             const T& value) noexcept(noexcept(data[0] = value)) {
    if (count == 0) {
        return;
    }
    if constexpr (sequence_native_element<T>) {
        const T captured = value;
#if defined(__aarch64__) && defined(__ARM_NEON)
        // Clang pairs stores in the ordinary float loop. On the M4 the
        // short inline path wins for one batch, while the compiler loop
        // sustains at least the same throughput for longer runs.
        if constexpr (std::is_same_v<T, float>) {
            if (count >= 64) {
                sequence_fill_portable(data, count, captured);
                return;
            }
        }
#endif
#if (defined(__aarch64__) && defined(__ARM_NEON)) || defined(__SSE2__) || defined(_M_X64) || \
    defined(__wasm_simd128__)
        if (!std::is_constant_evaluated() && count >= sequence_native_bytes / sizeof(T) &&
            sequence_intrinsics_selected()) {
            sequence_fill_native(data, count, captured);
            return;
        }
#endif
        sequence_fill_portable(data, count, captured);
    } else {
        sequence_fill_portable(data, count, value);
    }
}

// Compares two ranges of count live objects, which may overlap. Floating
// equality follows IEEE value comparison, so signed zeros compare equal and
// a NaN compares unequal even to itself. Empty ranges permit null pointers.
template <typename T>
[[nodiscard]] constexpr bool sequence_equal(
    const T* const left, const T* const right, const std::size_t count)
    noexcept(noexcept(static_cast<bool>(left[0] == right[0]))) {
#if (defined(__aarch64__) && defined(__ARM_NEON)) || defined(__SSE2__) || defined(_M_X64) || \
    defined(__wasm_simd128__)
    if constexpr (sequence_native_element<T>) {
        if (!std::is_constant_evaluated() && count >= sequence_native_bytes / sizeof(T)) {
            if (sequence_intrinsics_selected()) {
                return sequence_equal_runs<true>(left, right, count);
            }
            return sequence_equal_runs<false>(left, right, count);
        }
    }
#endif
    return sequence_equal_portable(left, right, count);
}

} // namespace stxlib::detail
