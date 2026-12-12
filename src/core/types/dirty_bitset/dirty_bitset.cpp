// A dense two-level bitset over small indices.

#include "gui_forms/types/dirty_bitset/dirty_bitset.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <new>

namespace gui_forms::detail {
namespace {

constexpr std::size_t word_bits = 64U;

// The words needed for `count` bits.
[[nodiscard]] std::size_t words_for(std::size_t count) noexcept {
    const std::size_t words = (count + word_bits - 1U) / word_bits;
    return words;
}

} // namespace

void DirtyBitset::reserve(std::size_t capacity) {
    const std::size_t words = words_for(capacity);
    if (words <= words_.size()) {
        return;
    }
    words_.resize(words, 0U);
    summary_.resize(words_for(words), 0U);
}

void DirtyBitset::set(std::uint32_t index) noexcept {
    const std::size_t word = index / word_bits;
    words_[word] |= std::uint64_t{1} << (index % word_bits);
    summary_[word / word_bits] |= std::uint64_t{1} << (word % word_bits);
}

void DirtyBitset::reset(std::uint32_t index) noexcept {
    const std::size_t word = index / word_bits;
    words_[word] &= ~(std::uint64_t{1} << (index % word_bits));
    if (words_[word] == 0U) {
        summary_[word / word_bits] &= ~(std::uint64_t{1} << (word % word_bits));
    }
}

bool DirtyBitset::test(std::uint32_t index) const noexcept {
    const std::size_t word = index / word_bits;
    if (word >= words_.size()) {
        return false;
    }
    const bool set_bit = (words_[word] >> (index % word_bits) & 1U) != 0U;
    return set_bit;
}

bool DirtyBitset::any() const noexcept {
    for (const std::uint64_t summary : summary_) {
        if (summary != 0U) {
            return true;
        }
    }
    return false;
}

std::size_t DirtyBitset::take(std::vector<std::uint32_t>& indices) {
    std::size_t appended = 0U;
    for (std::size_t group = 0U; group < summary_.size(); ++group) {
        std::uint64_t summary = summary_[group];
        while (summary != 0U) {
            const std::size_t word = group * word_bits + static_cast<std::size_t>(std::countr_zero(summary));
            summary &= summary - 1U;
            std::uint64_t bits = words_[word];
            while (bits != 0U) {
                const std::size_t bit = static_cast<std::size_t>(std::countr_zero(bits));
                bits &= bits - 1U;
                indices.push_back(static_cast<std::uint32_t>(word * word_bits + bit));
                ++appended;
            }
            words_[word] = 0U;
        }
        summary_[group] = 0U;
    }
    return appended;
}

std::size_t DirtyBitset::count() const noexcept {
    std::size_t total = 0U;
    for (std::size_t group = 0U; group < summary_.size(); ++group) {
        std::uint64_t summary = summary_[group];
        while (summary != 0U) {
            const std::size_t word = group * word_bits + static_cast<std::size_t>(std::countr_zero(summary));
            summary &= summary - 1U;
            total += static_cast<std::size_t>(std::popcount(words_[word]));
        }
    }
    return total;
}

std::size_t DirtyBitset::take(stxlib::detail::BatchList<std::uint32_t>& indices) {
    // Room for all first, so that the pushes cannot be refused and no bit
    // is cleared without its index listed.
    const std::size_t set_indices = count();
    if (set_indices == 0U) {
        return 0U;
    }
    if (indices.reserve_incoming(indices.pending_count() + set_indices).failed()) {
        throw std::bad_alloc();
    }
    std::size_t appended = 0U;
    for (std::size_t group = 0U; group < summary_.size(); ++group) {
        std::uint64_t summary = summary_[group];
        while (summary != 0U) {
            const std::size_t word = group * word_bits + static_cast<std::size_t>(std::countr_zero(summary));
            summary &= summary - 1U;
            std::uint64_t bits = words_[word];
            while (bits != 0U) {
                const std::size_t bit = static_cast<std::size_t>(std::countr_zero(bits));
                bits &= bits - 1U;
                // Within the reservation: never refused.
                static_cast<void>(indices.push_copy(static_cast<std::uint32_t>(word * word_bits + bit)));
                ++appended;
            }
            words_[word] = 0U;
        }
        summary_[group] = 0U;
    }
    return appended;
}

void DirtyBitset::clear() noexcept {
    for (std::size_t group = 0U; group < summary_.size(); ++group) {
        std::uint64_t summary = summary_[group];
        while (summary != 0U) {
            const std::size_t word = group * word_bits + static_cast<std::size_t>(std::countr_zero(summary));
            summary &= summary - 1U;
            words_[word] = 0U;
        }
        summary_[group] = 0U;
    }
}

} // namespace gui_forms::detail
