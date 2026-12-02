// raise_thread_to_user_interactive on macOS (src/core/threading/thread_qos.hpp).

#include "../../../core/threading/thread_qos.hpp"

#include <pthread.h>
#include <pthread/qos.h>

namespace gui_forms::detail {

void raise_thread_to_user_interactive() noexcept {
    // Zero is the class's default relative priority; a refusal (EPERM for a
    // thread that is not the caller's, which this never is) changes nothing.
    static_cast<void>(pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0));
}

} // namespace gui_forms::detail
