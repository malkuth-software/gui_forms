#pragma once

// Output records of the C ABI (major 1): the caller sets struct_size to the
// size it was compiled with, at least the record's 1.0 size; the library
// writes the fields it knows after struct_size and leaves struct_size, and
// any later bytes of a larger record, as they were.

#include "gui_forms/c/gf_abi.h"

#include "../failure/abi_failure.hpp"

#include <stxlib/casts.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gui_forms::abi1 {

// An output record the caller sized for at least the 1.0 fields.
template <typename Record>
gf_status check_record(const Record* record, SlotIdentity slot) {
    if (record == nullptr || (*record).struct_size < sizeof(Record)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "the output record is null or smaller than its 1.0 size");
    }
    return GF_STATUS_OK;
}

// Writes the 1.0 fields after struct_size; a larger caller record keeps its
// later bytes, which this library does not know.
template <typename Record>
void write_record(const Record& complete, Record* record) noexcept {
    const std::size_t skipped = sizeof(std::uint32_t);
    unsigned char* destination = reinterpret_cast<unsigned char*>(record);
    const unsigned char* source = reinterpret_cast<const unsigned char*>(&complete);
    std::memcpy(destination + skipped, source + skipped, sizeof(Record) - skipped);
}

// -- caller arrays of size-prefixed records ----------------------------------

// The stride of a caller's array as check_array accepted it: the first
// element's struct_size, at least the record's 1.0 size, a multiple of 8
// and of alignof(Record). element_at takes only this, so no element is
// formed from a stride the edge has not checked (STXC B4, smell S5): a
// caller's stride that would misalign a record is refused there with
// GF_STATUS_INVALID_ARGUMENT, not trusted.
class ArrayStride final {
public:
    [[nodiscard]] std::uint32_t bytes() const noexcept {
        return bytes_;
    }

private:
    std::uint32_t bytes_{0U};

    template <typename Record>
    friend gf_status check_array(const Record* first, std::uint64_t count, std::uint32_t minimum, SlotIdentity slot,
                                 ArrayStride& stride);
};

// Not `detail`: inside gui_forms::abi1 that name would hide gui_forms::detail
// from every `detail::` the ABI sources write.
namespace records_detail {

// The element at `index` of an array whose stride the caller of this
// function has already checked (check_array, before it accepts it).
template <typename Record>
const Record& element_at_checked(const Record* first, std::uint32_t stride, std::uint64_t index) noexcept {
    const unsigned char* base = reinterpret_cast<const unsigned char*>(first);
    const std::uint64_t offset = static_cast<std::uint64_t>(stride) * index;
    const Record* element = reinterpret_cast<const Record*>(base + offset);
    return *element;
}

} // namespace records_detail

// Element index of a caller's array whose stride is its first element's
// struct_size (the caller's sizeof, so a record that grows in a later minor
// is still stepped correctly). The stride is a u32 and every caller bounds
// the count (at most 4096 collection items, 8 rule actions or conditions,
// 17 packages, GF_DATA_GRID_MAXIMUM_ROWS_PER_CALL rows,
// GF_PROPERTY_MAXIMUM_ELEMENTS_PER_CALL elements), so the offset cannot
// overflow.
template <typename Record>
const Record& element_at(const Record* first, const ArrayStride stride, std::uint64_t index) noexcept {
    const Record& result = records_detail::element_at_checked(first, stride.bytes(), index);
    return result;
}

template <typename Record>
Record& mutable_element_at(Record* first, const ArrayStride stride, std::uint64_t index) noexcept {
    unsigned char* base = reinterpret_cast<unsigned char*>(first);
    const std::uint64_t offset = static_cast<std::uint64_t>(stride.bytes()) * index;
    Record* element = reinterpret_cast<Record*>(base + offset);
    return *element;
}

// Checks a caller's array of count records, validated whole before any is
// read: first may be null only for none, and every element repeats the
// first one's struct_size, at least minimum, a multiple of 8 and of the
// record's alignment (so every element is aligned, the array being so).
// stride receives it; element_at takes nothing else.
template <typename Record>
gf_status check_array(const Record* first, std::uint64_t count, std::uint32_t minimum, SlotIdentity slot,
                      ArrayStride& stride) {
    if (count == 0U) {
        stride.bytes_ = minimum;
        return GF_STATUS_OK;
    }
    if (first == nullptr) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "an array with elements needs its first element");
    }
    if (stxlib::address_value(first) % alignof(Record) != 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "an array's first element is aligned for its record");
    }
    const std::uint32_t declared = (*first).struct_size;
    if (declared < minimum || declared % 8U != 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot,
                    "an array's stride is its first element's struct_size, at least the record's size");
    }
    if (declared % alignof(Record) != 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot,
                    "an array's stride is a multiple of its record's alignment");
    }
    for (std::uint64_t index = 1U; index < count; ++index) {
        if (records_detail::element_at_checked(first, declared, index).struct_size != declared) {
            return fail(GF_STATUS_INVALID_ARGUMENT, slot, "every element of an array repeats its struct_size");
        }
    }
    stride.bytes_ = declared;
    return GF_STATUS_OK;
}

} // namespace gui_forms::abi1
