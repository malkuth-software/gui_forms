#pragma once

// A dense two-level bitset over small indices (property-capabilities study,
// option A2): the segment's pending bits per kind (gui_forms/tracker/
// segment/segment.hpp) and a collection's replaced positions
// (gui_forms/binding/collection_cell/collection_cell.hpp).
//
// Owner: the object that declares it; it holds its two vectors by value.
// Writer: its owner, on its owner's thread; the bitset itself has no lock.
// Lifetime: its owner's. Capacity grows with reserve and never shrinks.

#include "gui_forms/export/application_export.hpp"

#include <stxlib/detail/batch_list.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gui_forms::detail {

// A dense bitset over indices with a summary level (study option A2):
// summary bit w is set exactly when word w has a bit set, so walking the set
// bits and clearing them cost the set words, not the capacity. Capacity
// grows with its owner and never shrinks; every bit past the live length is
// clear.
class GUI_FORMS_API DirtyBitset final {
public:
    // Makes room for indices below `capacity`; existing bits keep.
    void reserve(std::size_t capacity);
    void set(std::uint32_t index) noexcept;
    void reset(std::uint32_t index) noexcept;
    [[nodiscard]] bool test(std::uint32_t index) const noexcept;
    [[nodiscard]] bool any() const noexcept;
    // Appends the set indices to `indices` in increasing order and clears
    // them. `indices` is the caller's storage, reused across flushes; it is
    // not emptied first. Returns how many were appended.
    std::size_t take(std::vector<std::uint32_t>& indices);
    // The same into a batch list's incoming buffer (the settle's, audit H1's
    // class). Reserves room for every set index first: throws std::bad_alloc,
    // with the bits and the list as they were, when it cannot.
    std::size_t take(stxlib::detail::BatchList<std::uint32_t>& indices);
    // How many indices are set.
    [[nodiscard]] std::size_t count() const noexcept;
    // Clears every bit; the capacity stays.
    void clear() noexcept;

private:
    // Bit b of words_[w] is index 64 * w + b.
    std::vector<std::uint64_t> words_{};
    // Bit s of summary_[v] says words_[64 * v + s] is not zero.
    std::vector<std::uint64_t> summary_{};
};

} // namespace gui_forms::detail
