#include "linux_desktop_bus.hpp"

#include "gui_forms/detail/process_static.hpp"

#include <memory>
#include <new>
#include <utility>

namespace gui_forms::host::linux_detail {
namespace {

// The loop's shape: a few streams (the two buses), lanes enough for one
// large reply (an AT-SPI cache of a big tree goes in several sends).
constexpr stxlib::u32 bus_streams = 4U;
constexpr stxlib::u32 bus_lanes = 8U;
constexpr std::size_t bus_lane_bytes = 16U * 1024U;
constexpr std::size_t bus_window_bytes = 64U * 1024U;
// Passes of one serve: what is ready now, bounded so a peer that floods the
// socket cannot hold the UI thread.
constexpr int serve_passes = 8;

// UI thread only, like the GLib main context the ATK bridge runs on.
std::unique_ptr<LinuxDesktopBus>& instance() noexcept {
    // Never destroyed (rule 1: process termination releases none of our
    // state); its content is released by the last release.
    static gui_forms::detail::ProcessStatic<std::unique_ptr<LinuxDesktopBus>> held{};
    return held.get();
}

} // namespace

LinuxDesktopBus* LinuxDesktopBus::acquire() noexcept {
    std::unique_ptr<LinuxDesktopBus>& held = instance();
    if (!held) {
        stxlib::io::LoopLimits limits{};
        limits.streams = bus_streams;
        limits.listeners = 1U;
        limits.lanes = bus_lanes;
        limits.lane_bytes = bus_lane_bytes;
        limits.receive_window_bytes = bus_window_bytes;
        stxlib::OperationResult<stxlib::io::Loop> made = stxlib::io::Loop::create(limits);
        if (made.failed()) {
            return nullptr;
        }
        std::unique_ptr<LinuxDesktopBus> created(new (std::nothrow) LinuxDesktopBus());
        if (!created) {
            return nullptr;
        }
        (*created).loop_.emplace(std::move(made).take_value());
        // The session bus; without an address (no session) it stays closed
        // and its users read nothing.
        const stxlib::OperationResult<stxlib::Utf8String> address = stxlib::dbus::session_bus_address();
        if (address.succeeded()) {
            static_cast<void>((*created).session_.open(*(*created).loop_, (*address.value()).view(),
                                                       stxlib::dbus::ConnectionRole::bus_client,
                                                       stxlib::dbus::ConnectionEvents{}, send_chunk()));
        }
        held = std::move(created);
    }
    ++(*held).users_;
    return held.get();
}

void LinuxDesktopBus::release() noexcept {
    std::unique_ptr<LinuxDesktopBus>& held = instance();
    if (!held) {
        return;
    }
    --(*held).users_;
    if ((*held).users_ > 0) {
        return;
    }
    held.reset();
}

LinuxDesktopBus* LinuxDesktopBus::current() noexcept {
    LinuxDesktopBus* const bus = instance().get();
    return bus;
}

LinuxDesktopBus::~LinuxDesktopBus() {
    accessibility_.close();
    session_.close();
    // The loop ends here, raising the ended events of the streams just
    // closed; the buses, declared before it, are still alive to ignore them.
    loop_.reset();
}

int LinuxDesktopBus::wait_descriptor() const noexcept {
    if (!loop_) {
        return -1;
    }
    const stxlib::i64 handle = (*loop_).wait_handle();
    const int descriptor = handle < 0 ? -1 : static_cast<int>(handle);
    return descriptor;
}

void LinuxDesktopBus::serve() noexcept {
    if (!loop_) {
        return;
    }
    for (int pass = 0; pass < serve_passes; ++pass) {
        const stxlib::OperationResult<stxlib::u32> served = (*loop_).serve(stxlib::io::Wait::poll);
        if (served.failed() || *served.value() == 0U) {
            return;
        }
    }
}

std::size_t LinuxDesktopBus::send_chunk() noexcept {
    const std::size_t chunk = static_cast<std::size_t>(bus_lanes) * bus_lane_bytes;
    return chunk;
}

} // namespace gui_forms::host::linux_detail
