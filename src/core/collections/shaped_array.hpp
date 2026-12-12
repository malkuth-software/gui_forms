#pragma once

#include "vector.hpp"
#include <limits>

namespace stx {

// Row-major shape. A stride counts elements, including the whole trailing
// shape. Check every product before forming it, including the byte count.
// Empty axes do not describe a fixed table. Use an empty View for no rows.
template <std::size_t First, std::size_t... Rest>
class Shape final {
public:
    static_assert(First != 0);
    static constexpr std::size_t rank = 1 + sizeof...(Rest);
    static constexpr std::size_t extent = First;
    static constexpr std::size_t stride = Shape<Rest...>::count;
    static_assert(First <= std::numeric_limits<std::size_t>::max() / stride);
    static constexpr std::size_t count = First * stride;

    template <std::size_t Axis>
    [[nodiscard]] static consteval std::size_t size() noexcept {
        static_assert(Axis < rank);
        if constexpr (Axis == 0) {
            return First;
        } else {
            return Shape<Rest...>::template size<Axis - 1>();
        }
    }
};

template <std::size_t Last>
class Shape<Last> final {
public:
    static_assert(Last != 0);
    static constexpr std::size_t rank = 1;
    static constexpr std::size_t extent = Last;
    static constexpr std::size_t stride = 1;
    static constexpr std::size_t count = Last;
    template <std::size_t Axis>
    [[nodiscard]] static consteval std::size_t size() noexcept {
        static_assert(Axis == 0);
        return Last;
    }
};

// The owner stays flat for a linear pass. Each call to rows receives one
// complete innermost row. The caller may also walk slabs with blocks<stride>.
// Only one allocation is needed for any rank in heap placement.
template <typename T, Placement Where, std::size_t First, std::size_t... Rest>
class ShapedArray final {
public:
    using Layout = Shape<First, Rest...>;
    static_assert(Layout::count <= std::numeric_limits<std::size_t>::max() / sizeof(T));
    static constexpr std::size_t columns = Layout::template size<Layout::rank - 1>();
    using Read = std::conditional_t<Where == Placement::local, View<const T>, typename Vector<T>::Read>;
    using Write = std::conditional_t<Where == Placement::local, View<T>, typename Vector<T>::Write>;

    [[nodiscard]] constexpr std::size_t size() const noexcept { return storage_.size(); }
    [[nodiscard]] constexpr Read view() const& { return storage_.view(); }
    Read view() const&& = delete;
    [[nodiscard]] constexpr Write mutable_view() & { return storage_.mutable_view(); }
    template <typename Target>
    constexpr void rows(Target& visit) const& {
        view().template blocks<columns>(visit);
    }
    template <typename Target>
    void rows(Target&) const&& = delete;
    template <typename Target>
    constexpr void mutable_rows(Target& visit) & {
        mutable_view().template blocks<columns>(visit);
    }
    constexpr void fill(const T& value) { storage_.fill(value); }
    constexpr void zero() { storage_.zero(); }

private:
    Array<T, Layout::count, Where> storage_{};
};

} // namespace stx
