// raise_thread_to_user_interactive on Windows (src/core/threading/thread_qos.hpp).

#include "../../../core/threading/thread_qos.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace gui_forms::detail {

void raise_thread_to_user_interactive() noexcept {
    static_cast<void>(SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL));
#if defined(THREAD_POWER_THROTTLING_CURRENT_VERSION)
    // Control the execution-speed policy and turn it off: the thread opts
    // out of EcoQoS (Windows 11 runs throttled threads on efficiency cores).
    THREAD_POWER_THROTTLING_STATE throttling{};
    throttling.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
    throttling.ControlMask = THREAD_POWER_THROTTLING_EXECUTION_SPEED;
    throttling.StateMask = 0U;
    static_cast<void>(SetThreadInformation(GetCurrentThread(), ThreadPowerThrottling, &throttling,
                                           static_cast<DWORD>(sizeof(throttling))));
#endif
}

} // namespace gui_forms::detail
