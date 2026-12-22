#include "abi_calling_thread.hpp"

#if defined(_WIN32)
#if !defined(WIN32_LEAN_AND_MEAN)
#define WIN32_LEAN_AND_MEAN
#endif
#if !defined(NOMINMAX)
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>

#include <cstring>
#endif

namespace gui_forms::abi1 {

std::uint64_t calling_thread_number() noexcept {
#if defined(_WIN32)
    const std::uint64_t number = static_cast<std::uint64_t>(::GetCurrentThreadId());
    return number;
#else
    // pthread_t is a pointer or an unsigned integer, by host.
    const pthread_t self = ::pthread_self();
    std::uint64_t number = 0U;
    static_assert(sizeof(self) <= sizeof(number), "a pthread_t fits a thread number");
    std::memcpy(&number, &self, sizeof(self));
    return number;
#endif
}

} // namespace gui_forms::abi1
