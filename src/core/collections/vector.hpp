#pragma once

#include "array.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include <stxlib/vector.hpp>

namespace stx {

// STXlib owns all element storage, including relocation, alias-safe append,
// capacity arithmetic and refusal. Positions are for retained identities,
// never the currency of a tight walk. An outstanding position keeps only
// its generation token alive, never the storage. The first position after
// an edit allocates one token through LibraryAllocator. Pointer reuse is
// impossible while any position of that generation survives.
template <typename T>
class Vector final {
    struct Generation final {};
    using Token = std::shared_ptr<const Generation>;
    stxlib::Vector<T> storage_{};
    GUI_FORMS_NO_UNIQUE_ADDRESS gui_forms::detail::BorrowLender lender_{};
    Token generation_{};

    void invalidate() noexcept {
        lender_.invalidate();
        // Most builders never mint a position. Keep shared ownership
        // bookkeeping off that path, including stores to an empty token.
        if (generation_) {
            generation_.reset();
        }
    }

public:
    using Read = View<const T, gui_forms::BorrowedSpan<T>>;
    using Write = View<T, gui_forms::BorrowedMutableSpan<T>>;

    class Position final {
        friend class Vector;
        Token generation_;
        std::size_t index_;
        Position(const Token& generation, std::size_t index) noexcept
            : generation_(generation), index_(index) {}
    };

    Vector() = default;
    // At a throwing GUI.Forms boundary, construct all live elements before
    // publishing the owner. For recoverable refusal use resize instead.
    explicit Vector(std::size_t count) {
        resize_or_throw(count);
    }
    void reserve_or_throw(std::size_t count) {
        if (count > SIZE_MAX / sizeof(T)) {
            throw std::bad_array_new_length();
        }
        if (reserve(count).failed()) {
            throw std::bad_alloc();
        }
    }
    // Growth can refuse without moving from an rvalue argument. For a
    // throwing copy, stage the value before changing the destination.
    void append_or_throw(T&& value) {
        if (push(std::move(value)).failed()) {
            throw std::bad_alloc();
        }
    }
    void append_or_throw(const T& value) {
        if constexpr (std::is_nothrow_copy_constructible_v<T>) {
            if (push_copy(value).failed()) {
                throw std::bad_alloc();
            }
        } else {
            T copy(value);
            append_or_throw(std::move(copy));
        }
    }

    // A single growth decision and a single generation change. STXlib
    // copies an aliased source before releasing the original allocation.
    [[nodiscard]] stxlib::OperationStatus append(std::span<const T> values) {
        const stxlib::View<T> elements(values.data(), values.size());
        const stxlib::OperationStatus result = storage_.append_copies(elements);
        if (result.succeeded() && !values.empty()) {
            invalidate();
        }
        return result;
    }

    template <typename Value>
    [[nodiscard]] bool contains(const Value& wanted) const {
        for (const T& element : view()) {
            if (element == wanted) {
                return true;
            }
        }
        return false;
    }
    void resize_or_throw(std::size_t count) {
        if (count > SIZE_MAX / sizeof(T)) {
            throw std::bad_array_new_length();
        }
        const stxlib::OperationStatus status = resize(count);
        if (status.failed()) {
            throw std::bad_alloc();
        }
    }
    [[nodiscard]] static Vector rectangle(std::size_t rows, std::size_t columns) {
        if (columns != 0 && rows > SIZE_MAX / columns) {
            throw std::bad_array_new_length();
        }
        Vector result(rows * columns);
        return result;
    }
    // Take one owning snapshot before a callback may edit its source.
    // Copy construction must be nonthrowing. The source loan ends before
    // the first callback and a refused allocation publishes no partial copy.
    [[nodiscard]] static Vector snapshot(gui_forms::BorrowedSpan<T> source) {
        Vector result{};
        const stxlib::View<T> elements(source.data(), source.size());
        const stxlib::OperationStatus copied = result.storage_.append_copies(elements);
        if (copied.failed()) {
            throw std::bad_alloc();
        }
        return result;
    }
    Vector(const Vector&) = delete;
    Vector& operator=(const Vector&) = delete;
    Vector(Vector&& other) noexcept {
        other.invalidate();
        storage_ = std::move(other.storage_);
    }
    Vector& operator=(Vector&& other) noexcept {
        if (this != &other) {
            invalidate();
            other.invalidate();
            storage_ = std::move(other.storage_);
        }
        return *this;
    }
    ~Vector() = default;

    [[nodiscard]] std::size_t size() const noexcept { return storage_.count(); }
    [[nodiscard]] std::size_t capacity() const noexcept { return storage_.capacity(); }
    [[nodiscard]] bool empty() const noexcept { return storage_.empty(); }
    [[nodiscard]] Read view() const& {
        const Read result(gui_forms::detail::lend_view(storage_.view().data(), size(), lender_));
        return result;
    }
    Read view() const&& = delete;
    [[nodiscard]] Write mutable_view() & {
        const Write result(gui_forms::detail::lend_mutable_view(storage_.mutable_view().data(), size(), lender_));
        return result;
    }

    [[nodiscard]] std::optional<Position> first() & {
        if (empty()) {
            return std::nullopt;
        }
        if (!generation_) {
            generation_ = gui_forms::detail::make_library_shared<Generation>();
        }
        const Position result(generation_, 0);
        return result;
    }
    // The last element's position, minted here as first() mints the first:
    // a walk from the end needs no index the caller computes.
    [[nodiscard]] std::optional<Position> last() & {
        if (empty()) {
            return std::nullopt;
        }
        if (!generation_) {
            generation_ = gui_forms::detail::make_library_shared<Generation>();
        }
        const Position result(generation_, size() - 1U);
        return result;
    }
    [[nodiscard]] const T* get(const Position& position) const& noexcept {
        if (!generation_ || position.generation_ != generation_ || position.index_ >= size()) {
            return nullptr;
        }
        return std::addressof(storage_[position.index_]);
    }
    const T* get(const Position&) const&& = delete;
    [[nodiscard]] std::optional<Position> next(const Position& position) const noexcept {
        if (!get(position) || position.index_ + 1 == size()) {
            return std::nullopt;
        }
        const Position result(generation_, position.index_ + 1);
        return result;
    }
    [[nodiscard]] std::optional<Position> prev(const Position& position) const noexcept {
        if (!get(position) || position.index_ == 0) {
            return std::nullopt;
        }
        const Position result(generation_, position.index_ - 1);
        return result;
    }

    // A refused operation preserves the old generation and every borrow.
    // Element constructors and destructors must not re-enter this owner.
    [[nodiscard]] stxlib::OperationStatus reserve(std::size_t count) {
        const std::size_t prior = capacity();
        const stxlib::OperationStatus status = storage_.reserve(count);
        if (capacity() != prior) {
            invalidate();
        }
        return status;
    }
    [[nodiscard]] stxlib::OperationStatus resize(std::size_t count) {
        const std::size_t prior = size();
        const stxlib::OperationStatus status = storage_.resize(count);
        if (size() != prior) {
            invalidate();
        }
        return status;
    }
    [[nodiscard]] stxlib::OperationStatus push(T&& value) {
        const stxlib::OperationStatus status = storage_.push(std::move(value));
        if (status.succeeded()) {
            invalidate();
        }
        return status;
    }
    [[nodiscard]] stxlib::OperationStatus push_copy(const T& value) {
        const stxlib::OperationStatus status = storage_.push_copy(value);
        if (status.succeeded()) {
            invalidate();
        }
        return status;
    }
    // Call only after testing !empty(). STXlib enforces that precondition
    // before touching the last element. Invalidate retained positions and
    // checked loans before moving the value and ending its old lifetime.
    [[nodiscard]] T take_last() noexcept {
        static_assert(std::is_nothrow_move_constructible_v<T>);
        invalidate();
        return storage_.take_last();
    }
    void clear() noexcept {
        invalidate();
        storage_.clear();
    }
    void release() noexcept {
        invalidate();
        storage_.release();
    }
    void note_reordered() noexcept { invalidate(); }
    void fill(const T& value) {
        stxlib::detail::sequence_fill(storage_.mutable_view().data(), size(), value);
    }
    void zero() { fill(T{}); }
    [[nodiscard]] bool operator==(const Vector& other) const {
        const bool equal = size() == other.size() &&
            stxlib::detail::sequence_equal(storage_.view().data(), other.storage_.view().data(), size());
        return equal;
    }
};

// One contiguous allocation. A moved-from heap array has no live elements.
// Its original extent remains a type property. Construction follows the
// GUI.Forms throwing allocation boundary, while Vector reports refusal.
template <typename T, std::size_t Count>
struct Array<T, Count, Placement::heap> final {
    static_assert(Count <= SIZE_MAX / sizeof(T));

private:
    Vector<T> storage_{};

public:
    static constexpr std::size_t extent = Count;
    Array() {
        const stxlib::OperationStatus status = storage_.resize(Count);
        if (status.failed()) {
            throw std::bad_alloc();
        }
    }
    [[nodiscard]] std::size_t size() const noexcept { return storage_.size(); }
    [[nodiscard]] bool empty() const noexcept { return storage_.empty(); }
    [[nodiscard]] typename Vector<T>::Read view() const& { return storage_.view(); }
    typename Vector<T>::Read view() const&& = delete;
    [[nodiscard]] typename Vector<T>::Write mutable_view() & { return storage_.mutable_view(); }
    void fill(const T& value) { storage_.fill(value); }
    void zero() { storage_.zero(); }
    [[nodiscard]] bool operator==(const Array& other) const { return storage_ == other.storage_; }
};

} // namespace stx
