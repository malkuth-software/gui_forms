#include "gui_forms/content/execution/content_execution.hpp"

#include "library_thread_key.hpp"

namespace gui_forms {

ContentExecution ContentExecution::managed_thread(const ContentBudget budget) noexcept {
    const ContentExecution result(ContentThread::managed_thread, budget);
    return result;
}

namespace detail {

namespace {
constexpr LibraryThreadKey the_library_key{};
} // namespace

const LibraryThreadKey& library_key() noexcept { return the_library_key; }

} // namespace detail

ContentExecution ContentExecution::gui_forms_thread(const detail::LibraryThreadKey& key) noexcept {
    static_cast<void>(key);
    const ContentExecution result(ContentThread::gui_forms_thread, ContentBudget{});
    return result;
}

} // namespace gui_forms
