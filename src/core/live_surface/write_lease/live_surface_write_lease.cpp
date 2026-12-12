#include "gui_forms/live_surface/write_lease/live_surface_write_lease.hpp"

#include "../buffer/live_surface_buffer.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <stxlib/threads.hpp>
#include <utility>
#include <vector>

namespace gui_forms {

LiveSurfaceWriteLease::LiveSurfaceWriteLease(
    std::shared_ptr<detail::LiveSurfaceState> state,
    std::shared_ptr<detail::LiveSurfaceBuffer> buffer, std::size_t slot,
    std::uint64_t epoch, std::uint64_t held_generation, std::uint64_t latest_generation) noexcept
    : state_(std::move(state)), buffer_(std::move(buffer)), slot_(slot),
      epoch_(epoch), held_generation_(held_generation), latest_generation_(latest_generation) {}

LiveSurfaceWriteLease::~LiveSurfaceWriteLease() { abandon(); }

LiveSurfaceWriteLease::LiveSurfaceWriteLease(
    LiveSurfaceWriteLease&& other) noexcept
    : state_(std::move(other.state_)), buffer_(std::move(other.buffer_)),
      slot_(other.slot_), epoch_(other.epoch_), held_generation_(other.held_generation_),
      latest_generation_(other.latest_generation_) {}

LiveSurfaceWriteLease& LiveSurfaceWriteLease::operator=(
    LiveSurfaceWriteLease&& other) noexcept {
    if (this != &other) {
        abandon();
        state_ = std::move(other.state_);
        buffer_ = std::move(other.buffer_);
        slot_ = other.slot_;
        epoch_ = other.epoch_;
        held_generation_ = other.held_generation_;
        latest_generation_ = other.latest_generation_;
    }
    return *this;
}

std::uint32_t LiveSurfaceWriteLease::width() const noexcept {
    return buffer_ ? (*buffer_).description.width : 0U;
}

std::uint32_t LiveSurfaceWriteLease::height() const noexcept {
    return buffer_ ? (*buffer_).description.height : 0U;
}

std::uint64_t LiveSurfaceWriteLease::row_bytes() const noexcept {
    return buffer_ ? (*buffer_).row_bytes : 0U;
}

BorrowedMutableSpan<std::byte> LiveSurfaceWriteLease::pixels() noexcept {
    if (!buffer_) {
        return BorrowedMutableSpan<std::byte>();
    }
    std::vector<std::byte>& bytes = (*buffer_).pixels;
    BorrowedMutableSpan<std::byte> view = detail::lend_mutable_view(bytes.data(), bytes.size(), (*buffer_).lender);
    return view;
}

std::uint64_t LiveSurfaceWriteLease::publish(Rect damage, const std::uint64_t content_tag) {
    if (!state_ || !buffer_) {
        return 0U;
    }
    std::uint64_t published{};
    {
        const stxlib::ScopedLock lock((*state_).mutex);
        if ((*state_).epoch != epoch_ || (*state_).slots.writing() != slot_ ||
            slot_ >= (*state_).buffers.size() ||
            (*state_).buffers[slot_].get() != buffer_.get()) {
            (*buffer_).lender.invalidate();
            state_.reset();
            buffer_.reset();
            return 0U;
        }
        const Rect bounds = detail::full_live_surface_damage((*buffer_).description);
        if (damage.empty()) {
            damage = bounds;
        }
        damage = Rect::intersection(damage, bounds);
        // Granted as the latest frame. Under display pacing, or with no
        // presenter yet, the previous latest is retired now (latest wins, as
        // before inventory pacing); under inventory pacing it stays for the
        // presenter's next tick or report, which bounds the producer to the
        // buffers. The region holds its damage either way.
        const std::uint64_t next = (*state_).generation + 1U;
        const bool retire_previous =
            (*state_).description.pacing == LivePacing::display || (*state_).presenter == nullptr;
        (*state_).skipped_frames += (*state_).slots.grant(next, retire_previous);
        (*state_).carried.reset();
        (*state_).content_tag = content_tag;
        (*state_).damage = damage.empty() ? bounds : damage;
        (*state_).presentation_region = Rect::united(
            (*state_).presentation_region, (*state_).damage);
        (*state_).window_region = Rect::united((*state_).window_region, (*state_).damage);
        ++(*state_).generation;
        ++(*state_).publishes;
        published = (*state_).generation;
        // The lease ends: its write views end with it.
        (*buffer_).lender.invalidate();
    }
    const std::shared_ptr<detail::LiveSurfaceState> state = std::move(state_);
    state_.reset();
    buffer_.reset();
    // A wake is housekeeping, no-throw by construction (LiveSurface): one
    // that throws is a defect, reported and stopped at the gate. The list
    // is read without the lock (LiveSurfaceWakeList); the state is still
    // held by the surface, whose writer this lease no longer is.
    (*state).wakes.for_each(detail::CallLiveWake{});
    return published;
}

void LiveSurfaceWriteLease::abandon() noexcept {
    if (buffer_) {
        (*buffer_).lender.invalidate();
    }
    if (state_) {
        const stxlib::ScopedLock lock((*state_).mutex);
        if ((*state_).epoch == epoch_ && (*state_).slots.writing() == slot_) {
            (*state_).slots.abandon();
        }
    }
    state_.reset();
    buffer_.reset();
}

} // namespace gui_forms
