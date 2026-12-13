#pragma once

#include "sequence_kernels.hpp"
#include "sequence_view.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include <stxlib/buffer.hpp>
#include <new>

namespace stx {

// A raster or workspace whose length becomes fixed at construction.
// Buffer requests exactly the live bytes. Vector's geometric growth would
// nearly double the storage of a plane just above a power of two.
// Restrict byte-zero initialisation to the numeric storage used here.
template <typename T>
class Buffer final {
    static_assert(std::is_arithmetic_v<T> || std::is_same_v<T, std::byte>);
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T>);
    stxlib::Buffer<T> storage_{};
    GUI_FORMS_NO_UNIQUE_ADDRESS gui_forms::detail::BorrowLender lender_{};

public:
    using Read = View<const T, gui_forms::BorrowedSpan<T>>;
    using Write = View<T, gui_forms::BorrowedMutableSpan<T>>;

    explicit Buffer(std::size_t count) {
        if (count > SIZE_MAX / sizeof(T)) {
            throw std::bad_array_new_length();
        }
        stxlib::OperationResult<stxlib::Buffer<T>> block = stxlib::Buffer<T>::allocate_zeroed(count);
        if (block.failed()) {
            throw std::bad_alloc();
        }
        storage_ = std::move(block).take_value();
    }
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    Buffer(Buffer&&) noexcept = default;
    Buffer& operator=(Buffer&&) noexcept = default;
    ~Buffer() = default;

    [[nodiscard]] static Buffer rectangle(std::size_t rows, std::size_t columns) {
        if (columns != 0 && rows > SIZE_MAX / columns) {
            throw std::bad_array_new_length();
        }
        Buffer result(rows * columns);
        return result;
    }
    [[nodiscard]] std::size_t size() const noexcept { return storage_.count(); }
    [[nodiscard]] bool empty() const noexcept { return size() == 0; }
    [[nodiscard]] Read view() const& {
        const Read result(gui_forms::detail::lend_view(storage_.view().data(), size(), lender_));
        return result;
    }
    Read view() const&& = delete;
    [[nodiscard]] Write mutable_view() & {
        const Write result(gui_forms::detail::lend_mutable_view(storage_.mutable_view().data(), size(), lender_));
        return result;
    }
    void fill(const T& value) {
        stxlib::detail::sequence_fill(storage_.mutable_view().data(), size(), value);
    }
    void zero() { fill(T{}); }
};

} // namespace stx
