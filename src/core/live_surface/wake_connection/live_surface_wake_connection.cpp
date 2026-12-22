#include "gui_forms/live_surface/wake_connection/live_surface_wake_connection.hpp"

#include "../state/live_surface_state.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <cstdint>
#include <stxlib/threads.hpp>
#include <utility>

namespace gui_forms {
LiveSurfaceWakeConnection::LiveSurfaceWakeConnection(
    std::weak_ptr<detail::LiveSurfaceState> state,
    std::shared_ptr<detail::LiveSurfaceWake> wake) noexcept
    : state_(std::move(state)), wake_(std::move(wake)) {}

LiveSurfaceWakeConnection::~LiveSurfaceWakeConnection() { disconnect(); }

LiveSurfaceWakeConnection::LiveSurfaceWakeConnection(
    LiveSurfaceWakeConnection&& other) noexcept
    : state_(std::move(other.state_)), wake_(std::move(other.wake_)) {}

LiveSurfaceWakeConnection& LiveSurfaceWakeConnection::operator=(
    LiveSurfaceWakeConnection&& other) noexcept {
    if (this != &other) {
        disconnect();
        state_ = std::move(other.state_);
        wake_ = std::move(other.wake_);
    }
    return *this;
}

bool LiveSurfaceWakeConnection::connected() const noexcept {
    return wake_ && (*wake_).connected.load(std::memory_order_acquire);
}

void LiveSurfaceWakeConnection::disconnect() noexcept {
    if (!wake_) {
        return;
    }
    (*wake_).connected.store(false, std::memory_order_release);
    if (const std::shared_ptr<gui_forms::detail::LiveSurfaceState> state = state_.lock()) {
        // The new lists stay with the surface: the process heap's, though a
        // ManagedThread disconnects as its run ends (LiveSurface::create).
        const detail::ProcessMemoryScope process_scope{};
        const stxlib::ScopedLock lock((*state).mutex);
        // A new list for each, made without throwing (LiveSurfaceWakeList::
        // remove). The wake is already out (connected is false, and readers
        // skip it), so a list that cannot be made for want of memory only
        // keeps a dead entry until the next connect or disconnect leaves it
        // out.
        (*state).wakes.remove((*wake_).sequence);
        (*state).presented_wakes.remove((*wake_).sequence);
    }
    state_.reset();
    wake_.reset();
}

} // namespace gui_forms
