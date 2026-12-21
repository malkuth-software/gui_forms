#ifndef GUI_FORMS_CORE_THREADING_LIBRARY_THREAD_KEY_HPP
#define GUI_FORMS_CORE_THREADING_LIBRARY_THREAD_KEY_HPP

// The library's key to a GUI.Forms thread (content_execution.hpp): only
// code that sees this definition can name ContentExecution::
// gui_forms_thread, and only GUI.Forms' sources include it, so content a
// program writes runs on a ManagedThread. A ManagedThread is chosen here
// as well when content is someone else's (the C ABI's callbacks).

#include "gui_forms/content/execution/content_execution.hpp"

namespace gui_forms::detail {

class LibraryThreadKey final {
public:
    constexpr LibraryThreadKey() noexcept = default;
};

// GUI.Forms' own content runs on a GUI.Forms thread.
[[nodiscard]] inline ContentExecution library_thread() noexcept {
    const LibraryThreadKey key;
    const ContentExecution result = ContentExecution::gui_forms_thread(key);
    return result;
}

} // namespace gui_forms::detail

#endif
