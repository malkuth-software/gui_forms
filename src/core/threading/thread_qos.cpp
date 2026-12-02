// raise_thread_to_user_interactive where the host has no per-thread class
// (Linux, the web): nothing (src/core/threading/thread_qos.hpp). macOS and
// Windows define it in src/surface/<platform>/services/thread_qos_*.cpp.

#include "thread_qos.hpp"

namespace gui_forms::detail {

void raise_thread_to_user_interactive() noexcept {}

} // namespace gui_forms::detail
