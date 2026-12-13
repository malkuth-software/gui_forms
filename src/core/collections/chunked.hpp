#pragma once

#include "slot_poison.hpp"

#include <stxlib/detail/vocabulary_allocation.hpp>
#include <stxlib/vector.hpp>

#include <stxlib/require.hpp>
#include <memory>
#include <type_traits>
#include <utility>

namespace stx {

// LIFO work and append-only collection. Only the tail may be partial.
// Empty successors remain attached for the next high-water walk. No
// iterator or reference survives a mutation because none is handed out.
template <typename T, std::size_t Bytes = 4096, std::size_t Inline = 8>
class Chunked final {
    static_assert(Inline > 0 && std::is_nothrow_move_constructible_v<T> && std::is_nothrow_destructible_v<T>);
    static constexpr bool flat = std::is_trivially_copyable_v<T> && std::is_nothrow_default_constructible_v<T>
                              && std::is_nothrow_move_assignable_v<T>;
    // Occupancy already lives in the cursor. No per-slot flag or
    // padding is necessary. Only occupied cells have an active value.
    union Cell {
        T value;
        Cell() noexcept {}
        Cell(const Cell&) = delete;
        Cell& operator=(const Cell&) = delete;
        Cell(Cell&&) = delete;
        Cell& operator=(Cell&&) = delete;
        ~Cell() {}
    };
    using Slot = std::conditional_t<flat, T, Cell>;
    static constexpr std::size_t header = (2 * sizeof(void*) + alignof(Slot) - 1) / alignof(Slot) * alignof(Slot);
    static_assert(Bytes >= header + sizeof(Slot));
    static constexpr std::size_t lanes = (Bytes - header) / sizeof(Slot);

    struct Block final {
        Block* previous;
        Block* next{};
        Slot values[lanes]{};
        explicit Block(Block* prior) noexcept : previous(prior) {}
    };
    static_assert(sizeof(Block) <= Bytes);

    Slot local_[Inline]{};
    Block* first_{};
    Block* tail_{};
    std::size_t count_{};
    std::size_t used_{};

    [[nodiscard]] Slot* start() noexcept { return tail_ ? (*tail_).values : local_; }

    // Acquire before touching the argument. On refusal even an rvalue
    // still belongs to the caller. Only the links consume header space.
    [[nodiscard]] bool advance() noexcept {
        Block*& link = tail_ ? (*tail_).next : first_;
        if (link == nullptr) {
            void* const raw = stxlib::detail::vocabulary_allocate(sizeof(Block), alignof(Block));
            if (raw == nullptr) {
                return false;
            }
            link = std::construct_at(static_cast<Block*>(raw), tail_);
            detail::poison_slots((*link).values, lanes);
        }
        tail_ = link;
        used_ = 0;
        return true;
    }

public:
    static constexpr std::size_t block_bytes = sizeof(Block);
    static constexpr std::size_t block_capacity = lanes;
    // In an AddressSanitizer build every slot that holds no live element is
    // poisoned (slot_poison.hpp): a reference kept past take_last or clear
    // traps.
    Chunked() noexcept { detail::poison_slots(local_, Inline); }
    Chunked(const Chunked&) = delete;
    Chunked& operator=(const Chunked&) = delete;
    Chunked(Chunked&&) = delete;
    Chunked& operator=(Chunked&&) = delete;
    ~Chunked() {
        clear();
        detail::unpoison_slots(local_, Inline);
        while (first_) {
            Block* const current = first_;
            first_ = (*current).next;
            detail::unpoison_slots((*current).values, lanes);
            std::destroy_at(current);
            stxlib::detail::vocabulary_release(current);
        }
    }
    [[nodiscard]] std::size_t size() const noexcept { return count_; }
    [[nodiscard]] bool empty() const noexcept { return count_ == 0; }

    [[nodiscard]] bool try_append(T&& item) noexcept {
        if (count_ == SIZE_MAX || (used_ == (tail_ ? lanes : Inline) && !advance())) {
            return false;
        }
        Slot& slot = *(start() + used_);
        detail::unpoison_slots(&slot, 1U);
        if constexpr (flat) {
            slot = std::move(item);
        } else {
            std::construct_at(std::addressof(slot.value), std::move(item));
        }
        ++used_;
        ++count_;
        return true;
    }
    void append_or_throw(T&& item) {
        if (!try_append(std::move(item))) {
            throw std::bad_alloc();
        }
    }
    [[nodiscard]] T take_last() noexcept {
        STXLIB_REQUIRE(!empty(), "Chunked::take_last requires a live element");
        --used_;
        --count_;
        Slot& slot = *(start() + used_);
        if (used_ == 0U && tail_ != nullptr) {
            tail_ = (*tail_).previous;
            used_ = tail_ ? lanes : Inline;
        }
        if constexpr (flat) {
            T result(std::move(slot));
            detail::poison_slots(&slot, 1U);
            return result;
        } else {
            T result(std::move(slot.value));
            std::destroy_at(std::addressof(slot.value));
            detail::poison_slots(&slot, 1U);
            return result;
        }
    }
    void clear() noexcept {
        if constexpr (!flat) {
            // Destroy the occupied prefix of each live block in reverse.
            // Recycled successors have no objects to destroy.
            while (true) {
                Slot* const first = start();
                while (used_ != 0) {
                    --used_;
                    std::destroy_at(std::addressof((*(first + used_)).value));
                }
                if (tail_ == nullptr) {
                    break;
                }
                tail_ = (*tail_).previous;
                used_ = tail_ ? lanes : Inline;
            }
        }
        tail_ = nullptr;
        count_ = 0;
        used_ = 0;
        detail::poison_slots(local_, Inline);
        for (Block* block = first_; block != nullptr; block = (*block).next) {
            detail::poison_slots((*block).values, lanes);
        }
    }

    // Allocate once when the consumer actually needs a contiguous run.
    // Copy only live slots, in insertion order, ignoring recycled blocks.
    [[nodiscard]] stxlib::Vector<T> flatten() const requires (flat && std::is_nothrow_copy_constructible_v<T>) {
        stxlib::Vector<T> result{};
        if (result.reserve(count_).failed()) {
            throw std::bad_alloc();
        }
        const std::size_t local_count = tail_ ? Inline : used_;
        if (result.append_copies(stxlib::View<T>(local_, local_count)).failed()) {
            throw std::bad_alloc();
        }
        for (const Block* block = first_; result.count() < count_; block = (*block).next) {
            const std::size_t length = block == tail_ ? used_ : lanes;
            if (result.append_copies(stxlib::View<T>((*block).values, length)).failed()) {
                throw std::bad_alloc();
            }
        }
        return result;
    }
};

} // namespace stx
