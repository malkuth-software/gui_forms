#include "gui_forms/live_surface/surface/live_surface.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "../buffer/live_surface_buffer.hpp"
#include "../../failure/fail_fast.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <stxlib/threads.hpp>
#include <utility>
#include <vector>

namespace gui_forms {

LiveSurfacePixelFormat native_live_surface_pixel_format() noexcept {
    return LiveSurfacePixelFormat::bgra32_premultiplied_srgb;
}

bool valid_live_pacing_policy(const LivePacingPolicy policy) noexcept {
    const bool pacing = policy.pacing == LivePacing::inventory || policy.pacing == LivePacing::display;
    const bool in_flight = policy.frames_in_flight >= 1U && policy.frames_in_flight <= maximum_live_frames_in_flight;
    return pacing && in_flight;
}

std::size_t live_surface_buffers_for(const LivePacingPolicy policy) noexcept {
    if (policy.pacing == LivePacing::display) {
        return default_live_surface_buffer_count;
    }
    const std::size_t buffers = static_cast<std::size_t>(policy.frames_in_flight) + 1U;
    return buffers;
}

namespace {

// The slots a reader's frame lease (acquire_latest, acquire_for_presentation)
// still reads, under the surface's mutex: a frame lease holds its buffer, so
// a buffer shared beyond the surface's own reference is leased. A lease
// released meanwhile on another thread only lowers the count, so a slot
// seen leased here at worst waits one more acquire.
std::uint32_t leased_slots(const detail::LiveSurfaceState& state) noexcept {
    std::uint32_t leased = 0U;
    for (std::size_t slot = 0U; slot < state.buffers.size(); ++slot) {
        if (state.buffers[slot].use_count() != 1) {
            leased |= std::uint32_t{1} << slot;
        }
    }
    return leased;
}

} // namespace

LiveSurface::LiveSurface(
    std::shared_ptr<detail::LiveSurfaceState> state) noexcept
    : state_(std::move(state)) {}

LiveSurface::~LiveSurface() = default;

std::shared_ptr<LiveSurface> LiveSurface::create(
    LiveSurfaceDescription description) {
    if (!detail::valid_live_surface_description(description)) {
        return {};
    }
    // A surface is shared between a producer, which may be a ManagedThread,
    // and its presenters: its state, buffers and wake lists are the process
    // heap's, whoever makes them (docs/user/managed-threads.md, "What leaves
    // a run is the process heap's"), here and in every call below that
    // replaces one.
    const detail::ProcessMemoryScope process_scope{};
    std::shared_ptr<gui_forms::detail::LiveSurfaceState> state = gui_forms::detail::make_library_shared<detail::LiveSurfaceState>();
    (*state).description = description;
    (*state).presentation_region = detail::full_live_surface_damage(description);
    (*state).window_region = (*state).presentation_region;
    (*state).buffers.resize(description.buffer_count);
    (*state).slots.reset(description.buffer_count);
    for (std::shared_ptr<gui_forms::detail::LiveSurfaceBuffer>& buffer : (*state).buffers) {
        buffer = detail::make_live_surface_buffer(description);
        if (!buffer) {
            return {};
        }
    }
    return std::shared_ptr<LiveSurface>(new LiveSurface(std::move(state)));
}

namespace {

// Whether two descriptions configure the same surface: every field equal.
bool same_description(const LiveSurfaceDescription& left, const LiveSurfaceDescription& right) noexcept {
    const bool same = left.width == right.width && left.height == right.height &&
                      left.pixel_format == right.pixel_format && left.buffer_count == right.buffer_count &&
                      left.opaque == right.opaque && left.origin == right.origin && left.pacing == right.pacing;
    return same;
}

} // namespace

bool LiveSurface::reconfigure(LiveSurfaceDescription description) {
    if (!state_ || !detail::valid_live_surface_description(description)) {
        return false;
    }
    // The description the surface already has: nothing to replace. The
    // buffers, their frames, the generation and the epoch stay as they are,
    // and no wake is called.
    {
        const stxlib::ScopedLock lock((*state_).mutex);
        if (same_description((*state_).description, description)) {
            return true;
        }
    }
    const detail::ProcessMemoryScope process_scope{};
    std::vector<std::shared_ptr<detail::LiveSurfaceBuffer>> replacement(
        description.buffer_count);
    for (std::shared_ptr<gui_forms::detail::LiveSurfaceBuffer>& buffer : replacement) {
        buffer = detail::make_live_surface_buffer(description);
        if (!buffer) {
            return false;
        }
    }
    {
        const stxlib::ScopedLock lock((*state_).mutex);
        if ((*state_).slots.writing() != detail::LiveSurfaceSlots::none) {
            return false;
        }
        const std::size_t latest = (*state_).slots.latest();
        if (latest != detail::LiveSurfaceSlots::none) {
            (*state_).carried = (*state_).buffers[latest];
            (*state_).carried_epoch = (*state_).epoch;
            (*state_).carried_generation = (*state_).generation;
            (*state_).carried_content_tag = (*state_).content_tag;
        }
        (*state_).description = description;
        (*state_).buffers = std::move(replacement);
        // New buffers hold no frame: generations, and with them every
        // buffer age, start again.
        (*state_).slots.reset(description.buffer_count);
        (*state_).generation = 0U;
        (*state_).damage = {};
        (*state_).presentation_region = detail::full_live_surface_damage(description);
        (*state_).window_region = (*state_).presentation_region;
        ++(*state_).epoch;
    }
    // Wakes are host and core housekeeping (a posted message, a re-armed
    // drain): no-throw by construction, so one that throws is a defect,
    // reported and stopped at the gate. The list is read without the lock
    // (LiveSurfaceWakeList).
    // Held here: a wake may end this surface, and with it state_.
    const std::shared_ptr<detail::LiveSurfaceState> held = state_;
    (*held).wakes.for_each(detail::CallLiveWake{});
    return true;
}

LiveSurfaceWriteLease LiveSurface::try_acquire_write(
    bool preserve_published_contents) noexcept {
    if (!state_) {
        return {};
    }
    // The slot is reserved under the lock and the published pixels copied
    // after it (audit E1), so a reader's snapshot never waits behind a
    // whole-frame copy. Both buffers stay alive through the references held
    // here; the reserved slot is written by this writer alone, and the
    // latest one is only read until the next publication, which needs this
    // lease. A reconfigure meanwhile changes the epoch, so a lease filled
    // from the old frame cannot publish.
    std::shared_ptr<detail::LiveSurfaceBuffer> target{};
    std::shared_ptr<detail::LiveSurfaceBuffer> source{};
    std::size_t reserved = 0U;
    std::uint64_t epoch = 0U;
    std::uint64_t held = 0U;
    std::uint64_t latest_generation = 0U;
    {
        const stxlib::ScopedLock lock((*state_).mutex);
        detail::LiveSurfaceState& state = *state_;
        // WOULD_BLOCK: a slot being written, or none free that no reader
        // leases (under inventory pacing, also every frame granted and not
        // yet taken by the presenter).
        reserved = state.slots.reserve(leased_slots(state));
        if (reserved == detail::LiveSurfaceSlots::none) {
            ++state.dropped_acquires;
            return {};
        }
        target = state.buffers[reserved];
        // The buffer is written again: views of the frames it was end.
        (*target).lender.invalidate();
        epoch = state.epoch;
        held = state.slots.slot(reserved).generation();
        latest_generation = state.generation;
        const std::size_t latest = state.slots.latest();
        if (preserve_published_contents && latest != detail::LiveSurfaceSlots::none && latest != reserved) {
            source = state.buffers[latest];
        }
    }
    // A reader's frame lease released its buffer with the count's acq_rel
    // decrement, which leased_slots read relaxed (use_count()): this fence
    // makes the reader's last reads of the buffer happen before the writes
    // this lease makes (proofs/genmc/gui_forms_live_surface_slots.c,
    // BROKEN_NO_FENCE shows the race without it).
    std::atomic_thread_fence(std::memory_order_acquire);
    if (source) {
        // Every buffer of one configuration has the same size (reconfigure
        // replaces them together), so the copy fits in place and allocates
        // nothing (STXC A5, class (a)).
        if ((*target).pixels.size() != (*source).pixels.size()) {
            detail::fail_fast("live_surface.acquire_write", "buffers of one configuration differ in size");
        }
        std::copy((*source).pixels.begin(), (*source).pixels.end(), (*target).pixels.begin());
        held = latest_generation;
    }
    return {state_, std::move(target), reserved, epoch, held, latest_generation};
}

LiveSurfaceFrame LiveSurface::acquire_latest() const noexcept {
    if (!state_) {
        return {};
    }
    const stxlib::ScopedLock lock((*state_).mutex);
    const std::size_t latest = (*state_).slots.latest();
    if (latest == detail::LiveSurfaceSlots::none) {
        if (!(*state_).carried) {
            return {};
        }
        ++(*state_).read_acquires;
        return {(*state_).carried, (*state_).carried_epoch, (*state_).carried_generation,
                detail::full_live_surface_damage((*(*state_).carried).description),
                (*state_).carried_content_tag};
    }
    // A reader's lease changes no slot's owner; it only keeps its buffer
    // from being reserved while it lives.
    ++(*state_).read_acquires;
    (*state_).last_read_generation = (*state_).generation;
    return {(*state_).buffers[latest], (*state_).epoch,
            (*state_).generation, (*state_).damage, (*state_).content_tag};
}

LiveSurfaceFrame LiveSurface::acquire_for_presentation(const void* const presenter) noexcept {
    if (!state_) {
        return {};
    }
    LiveSurfaceFrame frame;
    bool retired = false;
    {
        const stxlib::ScopedLock lock((*state_).mutex);
        detail::LiveSurfaceState& state = *state_;
        const std::size_t latest = state.slots.latest();
        if (latest == detail::LiveSurfaceSlots::none) {
            if (!state.carried) {
                return {};
            }
            // The carried frame is presented whole; the new epoch's region
            // stays pending for its first real frame.
            ++state.read_acquires;
            state.presenter = presenter;
            return {state.carried, state.carried_epoch, state.carried_generation,
                    detail::full_live_surface_damage((*state.carried).description), state.carried_content_tag};
        }
        // The tick takes the newest grant and retires the older ones (their
        // damage is already in the region) and the frames it presented
        // before.
        const detail::LiveSlotTake take = state.slots.take_latest();
        state.skipped_frames += take.skipped;
        ++state.read_acquires;
        state.last_read_generation = state.generation;
        Rect region = state.presentation_region;
        if (presenter != state.presenter) {
            // Another presenter took the region since this one last drew.
            region = detail::full_live_surface_damage(state.description);
            state.presenter = presenter;
        }
        state.presentation_region = {};
        frame = LiveSurfaceFrame(state.buffers[latest], state.epoch, state.generation, region, state.content_tag);
        // A buffer given back wakes a producer refused for want of one
        // (inventory pacing), as a report would; the wakes run outside the
        // lock, from the list's snapshot (LiveSurfaceWakeList).
        if (take.retired != 0U) {
            ++state.wake_sequence;
            retired = true;
        }
    }
    if (!retired) {
        return frame;
    }
    (*state_).presented.notify_all();
    // As in notify_presented: application code behind the fail-fast gate
    // (STXC A5, class (b)).
    // Held here: a wake may end this surface, and with it state_.
    const std::shared_ptr<detail::LiveSurfaceState> held = state_;
    (*held).presented_wakes.for_each(detail::CallPresentedWake{});
    return frame;
}

Rect LiveSurface::pending_presentation_damage(const void* const presenter) const noexcept {
    if (!state_) {
        return {};
    }
    const stxlib::ScopedLock lock((*state_).mutex);
    const detail::LiveSurfaceState& state = *state_;
    if (state.slots.latest() == detail::LiveSurfaceSlots::none) {
        if (!state.carried) {
            return {};
        }
        return detail::full_live_surface_damage((*state.carried).description);
    }
    if (presenter != state.presenter) {
        return detail::full_live_surface_damage(state.description);
    }
    return state.presentation_region;
}

Rect LiveSurface::take_window_damage() noexcept {
    if (!state_) {
        return {};
    }
    const stxlib::ScopedLock lock((*state_).mutex);
    const Rect region = (*state_).window_region;
    (*state_).window_region = {};
    return region;
}

void LiveSurface::decline_presentation(const void* const presenter, const LiveSurfaceFrame& frame) noexcept {
    if (!state_ || !frame) {
        return;
    }
    const stxlib::ScopedLock lock((*state_).mutex);
    detail::LiveSurfaceState& state = *state_;
    // A carried frame took nothing (its epoch is the previous one).
    if (presenter != state.presenter || frame.epoch() != state.epoch) {
        return;
    }
    state.presentation_region = Rect::united(state.presentation_region, frame.damage());
}

void LiveSurface::release_presenter() noexcept {
    if (!state_) {
        return;
    }
    const stxlib::ScopedLock lock((*state_).mutex);
    (*state_).presenter = nullptr;
}

namespace {

// The tag of the frame acquire_latest() would return: the published one, or
// the carried one between reconfigure and the new epoch's first frame.
std::uint64_t snapshot_content_tag(const detail::LiveSurfaceState& state) noexcept {
    if (state.slots.latest() != detail::LiveSurfaceSlots::none) {
        return state.content_tag;
    }
    if (state.carried) {
        return state.carried_content_tag;
    }
    return 0U;
}

} // namespace

LiveSurfaceSnapshot LiveSurface::snapshot() const noexcept {
    if (!state_) {
        return {};
    }
    const stxlib::ScopedLock lock((*state_).mutex);
    const detail::LiveSurfaceState& state = *state_;
    const bool has_frame = state.slots.latest() != detail::LiveSurfaceSlots::none;
    LiveSurfaceSnapshot result;
    result.description = state.description;
    result.epoch = state.epoch;
    result.published_generation = state.generation;
    result.publishes = state.publishes;
    result.dropped_acquires = state.dropped_acquires;
    result.read_acquires = state.read_acquires;
    result.last_read_generation = state.last_read_generation;
    result.write_active = state.slots.writing() != detail::LiveSurfaceSlots::none;
    result.has_frame = has_frame;
    result.carries_previous_frame = !has_frame && state.carried != nullptr;
    result.content_tag = snapshot_content_tag(state);
    result.skipped_frames = state.skipped_frames;
    result.granted_frames = state.slots.granted_count();
    result.free_buffers = static_cast<std::uint32_t>(std::popcount(state.slots.free_mask() & ~leased_slots(state)));
    return result;
}

LiveSurfaceWakeConnection LiveSurface::connect_presentation_wake(
    std::function<void()> wake) {
    if (!state_ || !wake) {
        return {};
    }
    const detail::ProcessMemoryScope process_scope{};
    std::shared_ptr<gui_forms::detail::LiveSurfaceWake> connection = gui_forms::detail::make_library_shared<detail::LiveSurfaceWake>();
    (*connection).callback = std::move(wake);
    {
        const stxlib::ScopedLock lock((*state_).mutex);
        (*connection).sequence = (*state_).next_wake_sequence++;
        if ((*state_).next_wake_sequence == 0U) {
            (*state_).next_wake_sequence = 1U;
        }
        (*state_).wakes.add(connection);
    }
    return {state_, std::move(connection)};
}

void LiveSurface::notify_presented(const std::uint64_t generation, const LiveDisplayTiming timing) noexcept {
    if (!state_) {
        return;
    }
    {
        const stxlib::ScopedLock lock((*state_).mutex);
        LivePresentationRecord& record = (*state_).presentation_record;
        // One present, one report: the same generation reported again for
        // the same refresh (the host presented it directly and the window's
        // paint drew it too) is the report already counted.
        const bool repeated = record.presents > 0U && generation == record.presented_generation &&
                              timing.source != LiveTimingSource::none && record.timing.source != LiveTimingSource::none &&
                              timing.last_vblank == record.timing.last_vblank;
        if (repeated) {
            return;
        }
        // Generations only grow: a late report of an older frame keeps the
        // newer one, but still counts as a tick.
        if (generation > record.presented_generation) {
            record.presented_generation = generation;
        }
        // The frames the presenter showed before this one go back to the
        // producer (the latest stays: it is what the next tick acquires).
        (*state_).skipped_frames += (*state_).slots.retire_presented(generation);
        record.timing = timing;
        ++record.presents;
        ++(*state_).wake_sequence;
    }
    (*state_).presented.notify_all();
    // The wakes run outside the lock, from the list's snapshot, which no
    // copy allocates (LiveSurfaceWakeList). A presented wake is application
    // code (connect_presented_wake takes any callable), called from this
    // noexcept path: behind the fail-fast gate, so its exception is reported
    // and ends the process (STXC A5, class (b)) instead of escaping noexcept.
    // Held here: a wake may end this surface, and with it state_.
    const std::shared_ptr<detail::LiveSurfaceState> held = state_;
    (*held).presented_wakes.for_each(detail::CallPresentedWake{});
}

LivePresentationRecord LiveSurface::presentation_record() const noexcept {
    if (!state_) {
        return {};
    }
    const stxlib::ScopedLock lock((*state_).mutex);
    return (*state_).presentation_record;
}

LiveSurfaceWakeConnection LiveSurface::connect_presented_wake(std::function<void()> wake) {
    if (!state_ || !wake) {
        return {};
    }
    const detail::ProcessMemoryScope process_scope{};
    std::shared_ptr<gui_forms::detail::LiveSurfaceWake> connection = gui_forms::detail::make_library_shared<detail::LiveSurfaceWake>();
    (*connection).callback = std::move(wake);
    {
        const stxlib::ScopedLock lock((*state_).mutex);
        (*connection).sequence = (*state_).next_wake_sequence++;
        if ((*state_).next_wake_sequence == 0U) {
            (*state_).next_wake_sequence = 1U;
        }
        (*state_).presented_wakes.add(connection);
    }
    return {state_, std::move(connection)};
}

} // namespace gui_forms
