// ProcessMemoryScope (include/gui_forms/threading/process_memory_scope.hpp),
// over STXlib's scope. Compiled into gui_forms_memory, which every GUI.Forms
// library that allocates links.

#include "gui_forms/threading/process_memory_scope.hpp"

#include <new>
#include <stxlib/casts.hpp>
#include <stxlib/managed_thread.hpp>

namespace gui_forms::detail {

static_assert(sizeof(stxlib::ProcessHeapScope) <= 8U && alignof(stxlib::ProcessHeapScope) <= 8U,
              "ProcessMemoryScope's storage holds STXlib's scope");

ProcessMemoryScope::ProcessMemoryScope() noexcept {
    static_cast<void>(::new (static_cast<void*>(storage_.data())) stxlib::ProcessHeapScope());
}

ProcessMemoryScope::~ProcessMemoryScope() {
    stxlib::ProcessHeapScope& held = *stxlib::storage_as<stxlib::ProcessHeapScope, 8U>(storage_.data());
    held.~ProcessHeapScope();
}

} // namespace gui_forms::detail
