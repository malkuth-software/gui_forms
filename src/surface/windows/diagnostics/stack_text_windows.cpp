// The calling thread's stack on Windows: not captured yet (symbol lookup
// needs DbgHelp), so the text says so.

#include "../../../core/diagnostics/stack_text/stack_text.hpp"

#include <string>

namespace gui_forms::detail {

std::string current_stack_text() {
    std::string text = "  (no stack on this platform)\n";
    return text;
}

} // namespace gui_forms::detail
