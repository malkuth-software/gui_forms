#pragma once

// The scope that places a thread's allocations in the process heap
// (docs/user/managed-threads.md, "Process scope"). It belongs to threading,
// as ProcessStatic does; the allocator above
// (gui_forms/allocation/library_memory/library_memory.hpp) includes it.

#include "gui_forms/export/application_export.hpp"

#include <array>

namespace gui_forms::detail {

// While one is open on a ManagedThread, every allocation of that thread
// (the library's, the standard library's, a program's) is the process
// heap's; nothing on any other thread. Opens and closes on one thread;
// nests. The scope of a whole construction: make_process_shared, a
// ProcessStatic's build, a process lock's held span.
class GUI_FORMS_API ProcessMemoryScope final {
public:
    ProcessMemoryScope() noexcept;
    ~ProcessMemoryScope();
    ProcessMemoryScope(const ProcessMemoryScope&) = delete;
    ProcessMemoryScope& operator=(const ProcessMemoryScope&) = delete;
    ProcessMemoryScope(ProcessMemoryScope&&) = delete;
    ProcessMemoryScope& operator=(ProcessMemoryScope&&) = delete;

private:
    // STXlib's scope (stxlib::ProcessHeapScope), built in place.
    alignas(8) std::array<unsigned char, 8> storage_{};
};

} // namespace gui_forms::detail
