#pragma once

// Dead slots poisoned (roadmap item 12; the 2026-12-10 sanitizer audit's
// use-after-release class). In an AddressSanitizer build an owner whose
// storage outlives its elements (Bounded, Chunked, TicketLanes) marks every
// slot that holds no live element unaddressable, so a read or write through
// a pointer, reference or view kept past take_last, clear or a release
// reports at once, on the thread that made it, as use-after-poison. The
// owner opens a slot before it constructs into it and opens all its storage
// before the storage goes back (a stack frame, the allocator). Nothing in
// other builds.
//
// Poisoning is by eight-byte granule: a slot that shares its first granule
// with a live neighbour stays partly addressable. That loses a report,
// never makes a false one.

#include <cstddef>

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define GUI_FORMS_SLOT_POISONING 1
#endif
#endif
#if !defined(GUI_FORMS_SLOT_POISONING) && defined(__SANITIZE_ADDRESS__)
#define GUI_FORMS_SLOT_POISONING 1
#endif
#ifndef GUI_FORMS_SLOT_POISONING
#define GUI_FORMS_SLOT_POISONING 0
#endif

#if GUI_FORMS_SLOT_POISONING
#include <sanitizer/asan_interface.h>
#endif

namespace stx::detail {

inline constexpr bool slot_poisoning = GUI_FORMS_SLOT_POISONING != 0;

// Marks `count` slots from `first` unaddressable.
template <typename T>
void poison_slots(const T* const first, const std::size_t count) noexcept {
#if GUI_FORMS_SLOT_POISONING
    if (first != nullptr && count != 0U) {
        __asan_poison_memory_region(first, count * sizeof(T));
    }
#else
    static_cast<void>(first);
    static_cast<void>(count);
#endif
}

// Marks `count` slots from `first` addressable again.
template <typename T>
void unpoison_slots(const T* const first, const std::size_t count) noexcept {
#if GUI_FORMS_SLOT_POISONING
    if (first != nullptr && count != 0U) {
        __asan_unpoison_memory_region(first, count * sizeof(T));
    }
#else
    static_cast<void>(first);
    static_cast<void>(count);
#endif
}

// Whether the byte at `address` is poisoned (false in other builds): for
// the tests that hold the owners to the rule.
[[nodiscard]] inline bool slot_poisoned(const void* const address) noexcept {
#if GUI_FORMS_SLOT_POISONING
    return __asan_address_is_poisoned(address) != 0;
#else
    static_cast<void>(address);
    return false;
#endif
}

} // namespace stx::detail
