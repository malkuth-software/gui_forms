// The calling thread's stack through execinfo's backtrace, where the C
// library has it (glibc, macOS); otherwise a line saying there is none.

#include "../../../core/diagnostics/stack_text/stack_text.hpp"

#include <array>
#include <cstdlib>
#include <string>

#if __has_include(<execinfo.h>)
#include <execinfo.h>
#endif

namespace gui_forms::detail {

std::string current_stack_text() {
    std::string text{};
#if __has_include(<execinfo.h>)
    std::array<void*, 48U> frames{};
    const int count = backtrace(frames.data(), static_cast<int>(frames.size()));
    char** const names = backtrace_symbols(frames.data(), count);
    if (names != nullptr) {
        // Frame 0 is this function.
        for (int index = 1; index < count; ++index) {
            text += "  ";
            text += names[index];
            text += "\n";
        }
        std::free(static_cast<void*>(names));
    }
#else
    text = "  (no stack on this platform)\n";
#endif
    return text;
}

} // namespace gui_forms::detail
