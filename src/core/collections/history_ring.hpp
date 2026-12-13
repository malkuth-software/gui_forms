#pragma once

#include "array.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include <stxlib/vector.hpp>
#include <algorithm>
#include <new>

namespace stx {

// Append-only history. On overflow retire Drop oldest records together.
// One allocation on first use. Once full the backing vector remains
// structurally fixed, with empty records in the retired positions.
// A reader sees at most two contiguous runs in chronological order.
// All access is on one thread or under the caller's lock.
template <typename T, std::size_t Limit, std::size_t Drop = 1>
class HistoryRing final {
    static_assert(Drop > 0 && Drop <= Limit);
    static_assert(Limit <= SIZE_MAX / sizeof(T));
    static_assert(std::is_nothrow_default_constructible_v<T>);
    static_assert(std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T>);
    stxlib::Vector<T> storage_{};
    GUI_FORMS_NO_UNIQUE_ADDRESS gui_forms::detail::BorrowLender lender_{};
    std::size_t head_{};
    std::size_t used_{};

    // Subtract the distance to the end before wrapping, avoiding an
    // overflowing head + offset. Offsets range from zero through Limit.
    [[nodiscard]] std::size_t physical(std::size_t offset) const noexcept {
        const std::size_t room = Limit - head_;
        return offset < room ? head_ + offset : offset - room;
    }

public:
    using Read = View<const T, gui_forms::BorrowedSpan<T>>;
    HistoryRing() = default;
    HistoryRing(const HistoryRing&) = delete;
    HistoryRing& operator=(const HistoryRing&) = delete;
    HistoryRing(HistoryRing&&) = delete;
    HistoryRing& operator=(HistoryRing&&) = delete;
    ~HistoryRing() = default;

    // Stage a potentially throwing copy at the caller. No failure can
    // follow eviction. Neither a surviving record nor its payload moves.
    void append_or_throw(T value) {
        if (storage_.count() < Limit) {
            if (storage_.empty() && storage_.reserve(Limit).failed()) {
                throw std::bad_alloc();
            }
            if (storage_.push(std::move(value)).failed()) {
                throw std::bad_alloc();
            }
            lender_.invalidate();
            ++used_;
            return;
        }
        lender_.invalidate();
        if (used_ == Limit) {
            // The incoming value replaces the first retired slot.
            for (std::size_t offset = 1; offset < Drop; ++offset) {
                *(storage_.begin() + physical(offset)) = T{};
            }
            head_ = physical(Drop);
            used_ -= Drop;
        }
        *(storage_.begin() + physical(used_)) = std::move(value);
        ++used_;
    }

    [[nodiscard]] Array<Read, 2> runs() const& {
        const std::size_t first = std::min(used_, Limit - head_);
        const T* const base = storage_.begin();
        const T* const start = head_ != 0U ? base + head_ : base;
        const Read older(gui_forms::detail::lend_view(start, first, lender_));
        const Read newer(gui_forms::detail::lend_view(base, used_ - first, lender_));
        return {older, newer};
    }
    Array<Read, 2> runs() const&& = delete;
};

} // namespace stx
