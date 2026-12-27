#ifndef GUI_FORMS_CORE_CONTENT_EXECUTION_LIBRARY_THREAD_KEY_HPP
#define GUI_FORMS_CORE_CONTENT_EXECUTION_LIBRARY_THREAD_KEY_HPP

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

// The library's one key object: its address is what a library content
// names through its private library_thread_key (SubSurfaceContent,
// ContentProgram). Content a program writes cannot reach that address (the
// hook is private, the library's contents are final), so a GUI.Forms-thread
// ContentExecution it takes from a library content and returns from its own
// execution() is not honored: the mandate is checked where the thread is
// chosen, not where the value is made. Defined once in the library
// (content_execution.cpp), so every image that links GUI.Forms names the
// same address.
[[nodiscard]] GUI_FORMS_API const LibraryThreadKey& library_key() noexcept;

// The thread a starter runs content on: a GUI.Forms thread only when the
// content's execution() asks for one and the content itself names the
// library's key; a ManagedThread otherwise.
[[nodiscard]] inline ContentThread chosen_thread(const ContentExecution& execution,
                                                 const LibraryThreadKey* const named) noexcept {
    const bool library = execution.thread() == ContentThread::gui_forms_thread && named == &library_key();
    const ContentThread result = library ? ContentThread::gui_forms_thread : ContentThread::managed_thread;
    return result;
}

} // namespace gui_forms::detail

#endif
