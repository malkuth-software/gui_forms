#pragma once

#include "array.hpp"
#include "slot_poison.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include <stxlib/vector.hpp>

#include <stdexcept>

namespace stx {

// Scratch for value records. Inline when the extent is static, otherwise
// acquire one STXlib allocation before the walk. A pop ends membership,
// so resource-owning elements require a different lifetime policy. In an
// AddressSanitizer build the slots past the published prefix are poisoned
// (slot_poison.hpp): a pointer kept past take_last or clear traps.
template <typename T, std::size_t Limit = std::dynamic_extent>
class Bounded final {
    static_assert(std::is_trivially_copyable_v<T> && std::is_nothrow_default_constructible_v<T>);
    static_assert(std::is_nothrow_copy_assignable_v<T> && std::is_nothrow_copy_constructible_v<T>);
    static constexpr bool dynamic = Limit == std::dynamic_extent;
    using Storage = std::conditional_t<dynamic, stxlib::Vector<T>, Array<T, Limit>>;
    Storage slots_{};
    std::size_t used_{};
    GUI_FORMS_NO_UNIQUE_ADDRESS gui_forms::detail::BorrowLender lender_{};
    bool writing_{};

    [[nodiscard]] T* start() noexcept { return slots_.begin() == slots_.end() ? nullptr : &*slots_.begin(); }
    // Poisons the slots past the published prefix.
    void seal() noexcept { detail::poison_slots(start() + used_, limit() - used_); }
    void idle() const {
        if (writing_) {
            throw std::logic_error("bounded writer already active");
        }
    }

public:
    using Read = View<const T, gui_forms::BorrowedSpan<T>>;
    Bounded() requires (!dynamic) { seal(); }
    explicit Bounded(std::size_t count) requires dynamic {
        if (count > SIZE_MAX / sizeof(T)) {
            throw std::bad_array_new_length();
        }
        if (slots_.resize(count).failed()) {
            throw std::bad_alloc();
        }
        seal();
    }
    Bounded(const Bounded&) = delete;
    Bounded& operator=(const Bounded&) = delete;
    Bounded(Bounded&&) = delete;
    Bounded& operator=(Bounded&&) = delete;
    // The storage goes back (the frame, or the allocator) addressable.
    ~Bounded() { detail::unpoison_slots(start(), limit()); }

    [[nodiscard]] std::size_t limit() const noexcept {
        if constexpr (dynamic) {
            return slots_.count();
        } else {
            return Limit;
        }
    }
    [[nodiscard]] std::size_t storage_capacity() const noexcept requires dynamic { return slots_.capacity(); }
    [[nodiscard]] std::size_t size() const noexcept { return used_; }
    [[nodiscard]] bool empty() const noexcept { return used_ == 0; }
    [[nodiscard]] Read view() const& {
        idle();
        const T* const first = empty() ? nullptr : &*slots_.begin();
        const Read result(gui_forms::detail::lend_view(first, used_, lender_));
        return result;
    }
    Read view() const&& = delete;

    [[nodiscard]] bool try_append(const T& value) noexcept {
        if (writing_ || used_ == limit()) {
            return false;
        }
        lender_.invalidate();
        detail::unpoison_slots(start() + used_, 1U);
        *(start() + used_) = value;
        ++used_;
        return true;
    }
    void append_or_throw(const T& value) {
        if (!try_append(value)) {
            throw std::length_error("bounded append refused");
        }
    }
    [[nodiscard]] T last() const& {
        idle();
        if (empty()) {
            throw std::out_of_range("empty stack");
        }
        return *(&*slots_.begin() + (used_ - 1U));
    }
    void replace_last(const T& value) {
        idle();
        if (empty()) {
            throw std::out_of_range("empty stack");
        }
        lender_.invalidate();
        *(start() + (used_ - 1U)) = value;
    }
    T take_last() {
        const T result = last();
        lender_.invalidate();
        --used_;
        detail::poison_slots(start() + used_, 1U);
        return result;
    }
    void clear() {
        idle();
        lender_.invalidate();
        used_ = 0;
        seal();
    }

    // Exclusive bulk writer. The producer gets one input and returns one
    // value. No writable pointer escapes. The destination starts beyond
    // the published prefix, even for self append. A throwing producer
    // leaves the prefix and all its loans intact.
    template <typename Input, typename Map>
    [[nodiscard]] bool write(std::span<const Input> source, const Map& map) {
        if (writing_ || source.size() > limit() - used_) {
            return false;
        }
        if (source.empty()) {
            return true;
        }
        writing_ = true;
        // Ends the write: the writer is idle again and the slots past the
        // prefix (all it opened when the producer threw) are poisoned.
        struct Reset final {
            Bounded& owner;
            explicit Reset(Bounded& bounded) noexcept : owner(bounded) {}
            Reset(const Reset&) = delete;
            Reset& operator=(const Reset&) = delete;
            Reset(Reset&&) = delete;
            Reset& operator=(Reset&&) = delete;
            ~Reset() {
                owner.writing_ = false;
                owner.seal();
            }
        };
        const Reset reset{*this};
        detail::unpoison_slots(start() + used_, source.size());
        T* output = start() + used_;
        for (const Input& item : source) {
            *output = map(item);
            ++output;
        }
        lender_.invalidate();
        used_ += source.size();
        return true;
    }
};

} // namespace stx
