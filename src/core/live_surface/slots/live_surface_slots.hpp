#pragma once

// The ownership of a LiveSurface's buffers (inventory pacing, the coordinator's
// design note LIVE_INVENTORY_PACING_2026-12-01): each buffer is always in
// exactly one state,
//
//   free -> writing -> granted -> presenting -> free
//
// held by one side at a time. The producer owns a slot from reserve to grant
// (or abandon); the presenter from take to retire. A granted slot the
// presenter never took is retired by the presenter's next tick (inventory
// pacing) or by the next grant (display pacing, or no presenter). Every slot
// carries the generation of the frame it holds, so a late retirement of an
// older frame cannot free a newer one, and a producer knows how old a buffer
// it reserves is (buffer age).
//
// The machine is declared once in live_surface_slots.ic.toml; its
// cross-thread hand-off is modelled in proofs/genmc/gui_forms_live_surface_slots.c
// (tools/ic/model_checks.toml). Every member runs under the surface's mutex
// (detail::LiveSurfaceState::mutex); nothing here synchronises.

#include "gui_forms/live_surface/types/live_surface_types.hpp"

#include "../../failure/fail_fast.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace gui_forms::detail {

// One buffer's owner, as live_surface_slots.ic.toml names the states.
enum class LiveSlotState : std::uint8_t {
    // Nobody's: the producer may reserve it (when no reader leases it).
    free,
    // The producer's, between reserve and grant or abandon.
    writing,
    // Published and waiting for the presenter's next tick.
    granted,
    // Taken by the presenter: on the screen, or about to be.
    presenting,
};

// What an event did to a slot.
enum class LiveSlotStep : std::uint8_t {
    // The slot changed state.
    moved,
    // The event means nothing here: a retirement of a frame the slot no
    // longer holds (late, or already retired).
    ignored,
    // The event cannot happen in this state in a correct surface: a defect
    // of the surface's own bookkeeping (LiveSurfaceSlots fails fast on it).
    violation,
};

// One buffer's ownership (the IC declaration live_surface_slots.ic.toml).
// ic: gui_forms::detail::LiveSurfaceSlot: generated from src/core/live_surface/slots/live_surface_slots.ic.toml by
// ic: tools/ic_declarations.py; edit the declaration, not these lines. States: free (initial), writing, granted,
// ic: presenting. Observed by state(): free LiveSlotState::free, writing LiveSlotState::writing, granted
// ic: LiveSlotState::granted, presenting LiveSlotState::presenting. Thread: any, unless a call says otherwise.
class LiveSurfaceSlot final {
public:
    [[nodiscard]] LiveSlotState state() const noexcept { return state_; }
    // The generation of the frame the buffer holds: set by grant, kept
    // while the slot is free again and while the producer writes it (the
    // buffer still holds those pixels outside what it rewrites), and 0 for
    // a buffer that holds no frame of this configuration or that an
    // abandoned write left partly rewritten.
    [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }

    // The producer takes a free buffer.
    // ic: Admitted in free; then writing. In writing, granted, presenting: returns LiveSlotStep::violation, unchanged.
    // ic: Returns LiveSlotStep.
    [[nodiscard]] LiveSlotStep reserve() noexcept {
        if (state_ != LiveSlotState::free) {
            return LiveSlotStep::violation;
        }
        state_ = LiveSlotState::writing;
        return LiveSlotStep::moved;
    }
    // The producer gives the buffer back unpublished; what it wrote is not
    // a frame, so the buffer holds none.
    // ic: Admitted in writing; then free. In free, granted, presenting: returns LiveSlotStep::violation, unchanged.
    // ic: Returns LiveSlotStep.
    [[nodiscard]] LiveSlotStep abandon() noexcept {
        if (state_ != LiveSlotState::writing) {
            return LiveSlotStep::violation;
        }
        state_ = LiveSlotState::free;
        generation_ = 0U;
        return LiveSlotStep::moved;
    }
    // The producer publishes the buffer as frame `generation`.
    // ic: Admitted in writing; then granted. In free, granted, presenting: returns LiveSlotStep::violation, unchanged.
    // ic: Returns LiveSlotStep.
    [[nodiscard]] LiveSlotStep grant(const std::uint64_t generation) noexcept {
        if (state_ != LiveSlotState::writing) {
            return LiveSlotStep::violation;
        }
        state_ = LiveSlotState::granted;
        generation_ = generation;
        return LiveSlotStep::moved;
    }
    // The presenter's tick takes the newest grant.
    // ic: Admitted in granted; then presenting. In free, writing, presenting: returns LiveSlotStep::violation,
    // ic: unchanged. Returns LiveSlotStep.
    [[nodiscard]] LiveSlotStep take() noexcept {
        if (state_ != LiveSlotState::granted) {
            return LiveSlotStep::violation;
        }
        state_ = LiveSlotState::presenting;
        return LiveSlotStep::moved;
    }
    // Frees a granted or presenting buffer that still holds frame
    // `generation`. Anything else (a free buffer, one the producer is
    // writing again, one that holds another frame) is a late retirement
    // and is ignored.
    // ic: Admitted in granted, presenting; then free. In free, writing: returns LiveSlotStep::ignored, unchanged.
    // ic: Returns LiveSlotStep.
    [[nodiscard]] LiveSlotStep retire(const std::uint64_t generation) noexcept {
        const bool held = state_ == LiveSlotState::granted || state_ == LiveSlotState::presenting;
        if (!held || generation != generation_) {
            return LiveSlotStep::ignored;
        }
        state_ = LiveSlotState::free;
        return LiveSlotStep::moved;
    }

private:
    LiveSlotState state_{LiveSlotState::free};
    std::uint64_t generation_{};
};

// What a presenter's tick did (LiveSurfaceSlots::take_latest).
struct LiveSlotTake final {
    // Granted frames retired without being taken (skipped).
    std::uint32_t skipped{};
    // Slots retired in all, skipped ones included: buffers given back.
    std::uint32_t retired{};
};

// One LiveSurface's slots: capacity maximum_live_surface_buffer_count, live
// length count(). Free slots are a bitmask, so the producer's reserve is a
// count-trailing-zeros, not a scan.
class LiveSurfaceSlots final {
public:
    // No slot, as an index.
    static constexpr std::size_t none = maximum_live_surface_buffer_count;

    // `count` free slots holding no frame (a new configuration).
    // Precondition: 0 < count <= maximum_live_surface_buffer_count.
    void reset(const std::size_t count) noexcept {
        if (count == 0U || count > maximum_live_surface_buffer_count) {
            detail::fail_fast("live_surface.slots", "a slot count outside the surface's bounds");
        }
        slots_ = {};
        count_ = count;
        free_mask_ = (std::uint32_t{1} << count) - 1U;
        latest_ = none;
        writing_ = none;
    }

    [[nodiscard]] std::size_t count() const noexcept { return count_; }
    [[nodiscard]] const LiveSurfaceSlot& slot(const std::size_t index) const noexcept { return slots_[index]; }
    // The newest frame (granted or presenting), or none before the first.
    [[nodiscard]] std::size_t latest() const noexcept { return latest_; }
    // The slot the producer writes, or none.
    [[nodiscard]] std::size_t writing() const noexcept { return writing_; }
    [[nodiscard]] std::uint32_t free_mask() const noexcept { return free_mask_; }
    [[nodiscard]] std::uint32_t granted_count() const noexcept {
        std::uint32_t granted = 0U;
        for (std::size_t index = 0U; index < count_; ++index) {
            if (slots_[index].state() == LiveSlotState::granted) {
                ++granted;
            }
        }
        return granted;
    }

    // The producer: reserves the lowest free slot not in `leased` (slots a
    // reader's frame lease still reads) and returns it, or none when every
    // free slot is leased or none is free (WOULD_BLOCK). One writer at a
    // time: none while a slot is being written.
    [[nodiscard]] std::size_t reserve(const std::uint32_t leased) noexcept {
        if (writing_ != none) {
            return none;
        }
        const std::uint32_t candidates = free_mask_ & ~leased;
        if (candidates == 0U) {
            return none;
        }
        const std::size_t index = static_cast<std::size_t>(std::countr_zero(candidates));
        checked(slots_[index].reserve());
        free_mask_ &= ~bit(index);
        writing_ = index;
        return index;
    }

    // The producer gives its slot back unpublished.
    void abandon() noexcept {
        if (writing_ == none) {
            return;
        }
        checked(slots_[writing_].abandon());
        free_mask_ |= bit(writing_);
        writing_ = none;
    }

    // The producer publishes its slot as frame `generation`, which becomes
    // the latest. With `retire_previous` (display pacing, or no presenter
    // yet: latest wins) the previous latest frame is retired now, whether
    // the presenter never took it (skipped, counted in the result: 0 or 1)
    // or took it before (a reader's lease, not its state, then keeps its
    // pixels while they are read). Under inventory pacing with a presenter
    // it stays granted or presenting for the presenter's tick or report,
    // which bounds the producer to the buffers.
    [[nodiscard]] std::uint32_t grant(const std::uint64_t generation, const bool retire_previous) noexcept {
        if (writing_ == none) {
            detail::fail_fast("live_surface.slots", "a grant with no slot being written");
        }
        const std::size_t previous = latest_;
        checked(slots_[writing_].grant(generation));
        latest_ = writing_;
        writing_ = none;
        if (!retire_previous || previous == none) {
            return 0U;
        }
        const LiveSlotState state = slots_[previous].state();
        if (state != LiveSlotState::granted && state != LiveSlotState::presenting) {
            return 0U;
        }
        retire_slot(previous);
        const std::uint32_t skipped = state == LiveSlotState::granted ? 1U : 0U;
        return skipped;
    }

    // The presenter's tick: takes the latest frame when it is granted, and
    // retires every other granted slot (frames skipped: their damage is
    // already in the presenter's region) and every other presenting slot
    // (frames the presenter has moved past).
    [[nodiscard]] LiveSlotTake take_latest() noexcept {
        LiveSlotTake take;
        if (latest_ == none) {
            return take;
        }
        if (slots_[latest_].state() == LiveSlotState::granted) {
            checked(slots_[latest_].take());
        }
        for (std::size_t index = 0U; index < count_; ++index) {
            if (index == latest_) {
                continue;
            }
            const LiveSlotState state = slots_[index].state();
            if (state != LiveSlotState::granted && state != LiveSlotState::presenting) {
                continue;
            }
            if (state == LiveSlotState::granted) {
                ++take.skipped;
            }
            retire_slot(index);
            ++take.retired;
        }
        return take;
    }

    // The presenter's report that it showed frame `shown`: retires every
    // presenting slot other than the latest that holds frame `shown` or an
    // older one, and every granted slot holding an older frame (skipped: a
    // frame shown through its control's paint is read, not taken, so its
    // predecessors were never taken either; without this they stayed
    // granted and refused the producer its buffers). Returns the granted
    // slots retired. The latest frame is never retired: it is what a
    // presenter or reader acquires until a newer one is granted.
    [[nodiscard]] std::uint32_t retire_presented(const std::uint64_t shown) noexcept {
        std::uint32_t skipped = 0U;
        for (std::size_t index = 0U; index < count_; ++index) {
            if (index == latest_) {
                continue;
            }
            const LiveSurfaceSlot& held = slots_[index];
            const LiveSlotState state = held.state();
            const bool presented = state == LiveSlotState::presenting && held.generation() <= shown;
            const bool passed = state == LiveSlotState::granted && held.generation() < shown;
            if (!presented && !passed) {
                continue;
            }
            if (passed) {
                ++skipped;
            }
            retire_slot(index);
        }
        return skipped;
    }

private:
    [[nodiscard]] static std::uint32_t bit(const std::size_t index) noexcept {
        return std::uint32_t{1} << index;
    }
    static void checked(const LiveSlotStep step) noexcept {
        if (step == LiveSlotStep::violation) {
            detail::fail_fast("live_surface.slots", "a buffer event its state does not admit");
        }
    }
    void retire_slot(const std::size_t index) noexcept {
        const LiveSlotStep step = slots_[index].retire(slots_[index].generation());
        if (step != LiveSlotStep::moved) {
            detail::fail_fast("live_surface.slots", "a held buffer refused retirement");
        }
        free_mask_ |= bit(index);
    }

    std::array<LiveSurfaceSlot, maximum_live_surface_buffer_count> slots_{};
    std::size_t count_{};
    std::uint32_t free_mask_{};
    std::size_t latest_{none};
    std::size_t writing_{none};
};

} // namespace gui_forms::detail
