// The host's start at Application::create (host_start.hpp).

#include "host_start.hpp"

#include <atomic>

namespace gui_forms::detail {
namespace {

using HostFunction = void (*)() noexcept;

// Trivially destructible: atomic function pointers.
std::atomic<HostFunction>& installed_connect() noexcept {
    static std::atomic<HostFunction> value{nullptr};
    return value;
}

std::atomic<HostFunction>& installed_release() noexcept {
    static std::atomic<HostFunction> value{nullptr};
    return value;
}

} // namespace

void install_host_start(const HostStart start) noexcept {
    installed_release().store(start.release, std::memory_order_release);
    installed_connect().store(start.connect, std::memory_order_release);
}

bool connect_host() noexcept {
    const HostFunction connect = installed_connect().load(std::memory_order_acquire);
    if (connect == nullptr) {
        return false;
    }
    (*connect)();
    return true;
}

void release_host() noexcept {
    const HostFunction release = installed_release().load(std::memory_order_acquire);
    if (release != nullptr) {
        (*release)();
    }
}

} // namespace gui_forms::detail
