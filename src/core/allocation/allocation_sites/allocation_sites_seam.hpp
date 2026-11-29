#pragma once

// The library seam's calls into the post-start-up measurement
// (allocation_sites.cpp; STXC G2). library_memory.cpp calls them only when
// allocation_sites_measured is true; they are defined, empty, in every other
// build, so the seam compiles one way.

#include <cstddef>

#if defined(GUI_FORMS_ALLOCATION_SITES) && GUI_FORMS_ALLOCATION_SITES
#define GUI_FORMS_ALLOCATION_SITES_ON 1
#else
#define GUI_FORMS_ALLOCATION_SITES_ON 0
#endif

namespace gui_forms::detail {

inline constexpr bool allocation_sites_measured = GUI_FORMS_ALLOCATION_SITES_ON != 0;

// A library block of `size` bytes was just granted (not one from the
// teardown reserve).
void note_allocation(const void* block, std::size_t size) noexcept;

// A library block is about to be released to STXlib's allocator.
void note_release(const void* block) noexcept;

} // namespace gui_forms::detail
