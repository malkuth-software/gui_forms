#pragma once

// Two owners the containers of library_containers.hpp do not give, over the
// same allocators and the same LibraryDeleter:
// - LibraryArray: an exact array behind one pointer. A record whose size is
//   charged to a budget (prepared text's and the bounded shaper's: sizeof
//   enters their limits and the bytes they report) holds its arrays so, with
//   the count beside it: a vector would be three words of that budget;
// - adopt_process_shared: a shared owner of what a unique owner holds.
//   std::shared_ptr's own constructor from a std::unique_ptr takes its
//   control block from the program's operator new.

#include "gui_forms/allocation/library_memory/library_containers.hpp"

#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

namespace gui_forms::detail {

// LibraryDeleter releases the whole block. It ends no element's lifetime but
// the first's, so the elements are trivially destructible (the makers below
// check it). A LibraryArray<const Value> takes over a LibraryArray<Value>.
template <typename Value>
using LibraryArray = std::unique_ptr<Value[], LibraryDeleter<Value>>;

// `count` values from `allocator`, each value-initialized, as
// std::make_unique's arrays are. std::bad_alloc when refused.
template <typename Value, typename Allocator>
[[nodiscard]] LibraryArray<Value> make_array_from(Allocator allocator, const std::size_t count) {
    static_assert(std::is_trivially_destructible_v<Value>, "a LibraryArray destroys no element");
    Value* const values = allocator.allocate(count);
    LibraryArray<Value> owner(values);
    std::uninitialized_value_construct_n(values, count);
    return owner;
}

// Run scope: an array that ends with the call or the run that makes it.
template <typename Value>
[[nodiscard]] LibraryArray<Value> make_library_array(const std::size_t count) {
    LibraryArray<Value> made = make_array_from<Value>(LibraryAllocator<Value>{}, count);
    return made;
}

// Process scope: an array another thread, or a later run, may still read.
template <typename Value>
[[nodiscard]] LibraryArray<Value> make_process_array(const std::size_t count) {
    LibraryArray<Value> made = make_array_from<Value>(ProcessAllocator<Value>{}, count);
    return made;
}

// Moves `owner`'s object under shared ownership; empty for an empty owner.
// The control block is the process heap's. std::bad_alloc when it is
// refused, with the object still `owner`'s.
template <typename Value>
[[nodiscard]] std::shared_ptr<Value> adopt_process_shared(std::unique_ptr<Value>& owner) {
    if (!owner) {
        return std::shared_ptr<Value>{};
    }
    const std::shared_ptr<std::unique_ptr<Value>> holder = make_process_shared<std::unique_ptr<Value>>();
    *holder = std::move(owner);
    std::shared_ptr<Value> shared(holder, (*holder).get());
    return shared;
}

} // namespace gui_forms::detail
