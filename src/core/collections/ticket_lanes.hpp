#pragma once

#include "array.hpp"
#include "slot_poison.hpp"
#include <bit>
#include <cstdint>
#include <optional>
#include <type_traits>

namespace stx {

// Bounded inventory under the caller's lock. One record per lane.
// The free mask and the logical FIFO partition the lanes. Four bits
// per entry fit sixteen indices in one word, oldest at the low end.
// Arbitrary ticket removal shifts only the index bits. The records
// never move between lanes. No reference escapes a locked operation.
//
// The caller supplies unique, non-reused tickets and serializes every
// method. Moves, comparisons and destruction must not reenter. Claim
// and publish are one no-fail transition under the same lock, so there
// is no pending ticket to abandon and no second atomic synchronization.
// In an AddressSanitizer build a free lane is poisoned (slot_poison.hpp),
// so a reference kept into a record past pop or take traps.
template <typename T, std::size_t Count>
class TicketLanes final {
    static_assert(Count > 0 && Count <= 16);
    static_assert(std::is_nothrow_move_constructible_v<T> && std::is_nothrow_destructible_v<T>);
    using Slot = std::optional<T>;
    using Ticket = decltype(T::ticket);
    static_assert(std::is_nothrow_copy_constructible_v<Ticket>);
    static_assert(noexcept(std::declval<const Ticket&>() == std::declval<const Ticket&>()));
    static constexpr std::uint32_t all = (1U << Count) - 1U;
    Array<Slot, Count> slots_{};
    std::uint64_t order_{};
    std::uint32_t free_{all};

    [[nodiscard]] std::size_t size() const noexcept {
        return Count - static_cast<std::size_t>(std::popcount(free_));
    }
    [[nodiscard]] std::uint32_t lane(std::size_t position) const noexcept {
        return static_cast<std::uint32_t>((order_ >> (position * 4U)) & 15U);
    }
    [[nodiscard]] std::size_t find(const Ticket& ticket) const noexcept {
        const std::size_t count = size();
        for (std::size_t position = 0; position < count; ++position) {
            const Slot& slot = *(slots_.data() + lane(position));
            if ((*slot).ticket == ticket) {
                return position;
            }
        }
        return count;
    }
    // position < size <= 16. Shift by four before shifting by the
    // position, so erasing the last lane never shifts by 64.
    [[nodiscard]] T remove(std::size_t position) noexcept {
        const std::uint32_t index = lane(position);
        Slot& slot = *(slots_.data() + index);
        T result(std::move(*slot));
        slot.reset();
        detail::poison_slots(&slot, 1U);
        const std::uint64_t low = (std::uint64_t{1} << (4U * position)) - 1U;
        order_ = (order_ & low) | ((order_ >> 4U) & ~low);
        free_ |= 1U << index;
        return result;
    }

public:
    TicketLanes() noexcept { detail::poison_slots(slots_.data(), Count); }
    TicketLanes(const TicketLanes&) = delete;
    TicketLanes& operator=(const TicketLanes&) = delete;
    TicketLanes(TicketLanes&&) = delete;
    TicketLanes& operator=(TicketLanes&&) = delete;
    // The lanes are opened before their records are destroyed (the empty
    // optionals' destructors read the free ones).
    ~TicketLanes() { detail::unpoison_slots(slots_.data(), Count); }
    [[nodiscard]] bool empty() const noexcept { return free_ == all; }
    [[nodiscard]] bool full() const noexcept { return free_ == 0; }
    [[nodiscard]] bool contains(const Ticket& ticket) const noexcept { return find(ticket) < size(); }
    [[nodiscard]] std::optional<Ticket> oldest() const noexcept {
        if (empty()) {
            return {};
        }
        const Slot& slot = *(slots_.data() + lane(0));
        return (*slot).ticket;
    }
    [[nodiscard]] bool push(T&& value) noexcept {
        if (full()) {
            return false;
        }
        const std::uint32_t index = static_cast<std::uint32_t>(std::countr_zero(free_));
        Slot& slot = *(slots_.data() + index);
        detail::unpoison_slots(&slot, 1U);
        slot.emplace(std::move(value));
        order_ |= static_cast<std::uint64_t>(index) << (size() * 4U);
        free_ ^= 1U << index;
        return true;
    }
    [[nodiscard]] Slot pop() noexcept {
        if (empty()) {
            return {};
        }
        return remove(0);
    }
    [[nodiscard]] Slot take(const Ticket& ticket) noexcept {
        const std::size_t position = find(ticket);
        if (position == size()) {
            return {};
        }
        return remove(position);
    }
};

} // namespace stx
