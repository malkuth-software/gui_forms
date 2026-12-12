#pragma once

#include "sequence_kernels.hpp"
#include "sequence_view.hpp"

namespace stx {

enum class Placement { local, heap };

template <typename T, std::size_t Count, Placement Where = Placement::local>
class Array;

// Fixed inline storage keeps table initializers constant expressions. The
// sole aggregate member is the entire live range. No metadata or allocation.
// A walk ends with this object. The heap specialization lives in vector.hpp.
template <typename T, std::size_t Count>
class Array<T, Count, Placement::local> final {
public:
    static_assert(Count > 0);
    using value_type = T;
    using iterator = typename std::span<T>::iterator;
    using const_iterator = typename std::span<const T>::iterator;
    T elements[Count]{};

    [[nodiscard]] static constexpr std::size_t size() noexcept { return Count; }
    [[nodiscard]] static constexpr bool empty() noexcept { return false; }
    [[nodiscard]] constexpr T* data() & noexcept { return elements; }
    [[nodiscard]] constexpr const T* data() const& noexcept { return elements; }
    const T* data() const&& = delete;

    [[nodiscard]] constexpr View<T> mutable_view() & noexcept {
        const View<T> result{std::span<T>(elements, Count)};
        return result;
    }
    [[nodiscard]] constexpr View<const T> view() const& noexcept {
        const View<const T> result{std::span<const T>(elements, Count)};
        return result;
    }
    View<const T> view() const&& = delete;

    [[nodiscard]] constexpr iterator begin() & noexcept { return mutable_view().begin(); }
    [[nodiscard]] constexpr iterator end() & noexcept { return mutable_view().end(); }
    [[nodiscard]] constexpr const_iterator begin() const& noexcept { return view().begin(); }
    [[nodiscard]] constexpr const_iterator end() const& noexcept { return view().end(); }
    const_iterator begin() const&& = delete;
    const_iterator end() const&& = delete;

    template <std::size_t Index>
    [[nodiscard]] constexpr T& at() & noexcept {
        static_assert(Index < Count);
        return elements[Index];
    }
    template <std::size_t Index>
    [[nodiscard]] constexpr const T& at() const& noexcept {
        static_assert(Index < Count);
        return elements[Index];
    }
    template <std::size_t Index>
    const T& at() const&& = delete;

    [[nodiscard]] constexpr T& front() & noexcept { return elements[0]; }
    [[nodiscard]] constexpr const T& front() const& noexcept { return elements[0]; }
    [[nodiscard]] constexpr T& back() & noexcept { return elements[Count - 1]; }
    [[nodiscard]] constexpr const T& back() const& noexcept { return elements[Count - 1]; }
    const T& front() const&& = delete;
    const T& back() const&& = delete;

    constexpr void fill(const T& value) {
        stxlib::detail::sequence_fill(elements, Count, value);
    }
    constexpr void zero() { fill(T{}); }
    [[nodiscard]] constexpr bool operator==(const Array& other) const {
        const bool equal = stxlib::detail::sequence_equal(elements, other.elements, Count);
        return equal;
    }
};

} // namespace stx
