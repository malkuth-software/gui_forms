#pragma once

#include "sequence_kernels.hpp"
#include "sequence_view.hpp"

#include <cstdint>

namespace stx {

enum class Placement { local, heap };

// An index below Count, by type (the canary-free design, notes integrity
// GUI_FORMS_CANARY_FREE.md): only the forms below mint one, and each keeps
// the value below Count, so an Array<T, Count> indexed by it never needs a
// bound check or a guard at the write.
// - constant<I>(): a compile-time index (static_assert I < Count);
// - wrapped(v): v modulo Count, for hash buckets and rings;
// - indices<Count>(): every index in order, for a walk over the extent;
// - an Index<Smaller> widens to Index<Count> when Smaller <= Count.
template <std::size_t Count>
class Index final {
    static_assert(Count > 0);

public:
    constexpr Index() noexcept = default;
    template <std::size_t Smaller>
        requires(Smaller <= Count)
    constexpr Index(const Index<Smaller> narrower) noexcept : value_(narrower.value()) {}

    template <std::size_t Value>
    [[nodiscard]] static constexpr Index constant() noexcept {
        static_assert(Value < Count);
        Index result{};
        result.value_ = Value;
        return result;
    }
    [[nodiscard]] static constexpr Index wrapped(const std::size_t value) noexcept {
        Index result{};
        result.value_ = value % Count;
        return result;
    }
    [[nodiscard]] static constexpr Index last() noexcept { return constant<Count - 1U>(); }

    [[nodiscard]] constexpr std::size_t value() const noexcept { return value_; }
    // The next index modulo Count (the last one's is the first).
    [[nodiscard]] constexpr Index following() const noexcept { return wrapped(value_ + 1U); }

    [[nodiscard]] friend constexpr bool operator==(const Index left, const Index right) noexcept {
        return left.value_ == right.value_;
    }

private:
    template <std::size_t>
    friend class IndexRange;

    std::size_t value_{0};
};

// Every Index<Count>, first to last.
template <std::size_t Count>
class IndexRange final {
public:
    class Iterator final {
    public:
        constexpr explicit Iterator(const std::size_t position) noexcept : position_(position) {}
        // Dereferenced only before end(): position_ < Count.
        [[nodiscard]] constexpr Index<Count> operator*() const noexcept {
            Index<Count> result{};
            result.value_ = position_;
            return result;
        }
        constexpr Iterator& operator++() noexcept {
            position_ = position_ + 1U;
            return *this;
        }
        [[nodiscard]] friend constexpr bool operator==(const Iterator left, const Iterator right) noexcept {
            return left.position_ == right.position_;
        }

    private:
        std::size_t position_;
    };

    [[nodiscard]] constexpr Iterator begin() const noexcept { return Iterator(0U); }
    [[nodiscard]] constexpr Iterator end() const noexcept { return Iterator(Count); }
};

template <std::size_t Count>
[[nodiscard]] constexpr IndexRange<Count> indices() noexcept {
    return IndexRange<Count>{};
}

template <typename T, std::size_t Count, Placement Where = Placement::local>
struct Array;

// Fixed inline storage keeps table initializers constant expressions. The
// sole member is the entire live range. No metadata or allocation. A walk
// ends with this object. The heap specialization lives in vector.hpp.
//
// The storage is private (the canary-free design, fix 5): a run-time index
// is an Index<Count>, so no computed store passes the end. The constructors
// keep the aggregate spellings constant: `{a, b, c}` (the elements, at most
// Count, the rest value-initialised) and `{{a, b, c}}` (a whole array).
template <typename T, std::size_t Count>
struct Array<T, Count, Placement::local> final {
    static_assert(Count > 0);
    using value_type = T;
    using iterator = typename std::span<T>::iterator;
    using const_iterator = typename std::span<const T>::iterator;

    constexpr Array() = default;
    template <typename... Values>
        requires(sizeof...(Values) >= 1U && sizeof...(Values) <= Count && (std::is_convertible_v<Values, T> && ...))
    constexpr Array(Values&&... values) : elements{static_cast<T>(std::forward<Values>(values))...} {}
    constexpr Array(const T (&values)[Count]) : Array(values, std::make_index_sequence<Count>{}) {}

    [[nodiscard]] static constexpr std::size_t size() noexcept { return Count; }
    [[nodiscard]] static constexpr bool empty() noexcept { return false; }
    [[nodiscard]] constexpr T* data() & noexcept { return elements; }
    [[nodiscard]] constexpr const T* data() const& noexcept { return elements; }
    const T* data() const&& = delete;

    [[nodiscard]] constexpr T& operator[](const Index<Count> index) & noexcept { return elements[index.value()]; }
    [[nodiscard]] constexpr const T& operator[](const Index<Count> index) const& noexcept {
        return elements[index.value()];
    }
    const T& operator[](Index<Count> index) const&& = delete;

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

    template <std::size_t Position>
    [[nodiscard]] constexpr T& at() & noexcept {
        static_assert(Position < Count);
        return elements[Position];
    }
    template <std::size_t Position>
    [[nodiscard]] constexpr const T& at() const& noexcept {
        static_assert(Position < Count);
        return elements[Position];
    }
    template <std::size_t Position>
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

private:
    template <std::size_t... Positions>
    constexpr Array(const T (&values)[Count], std::index_sequence<Positions...>) : elements{values[Positions]...} {}

    T elements[Count]{};
};

// An array with one element per enumerator of E (enumerators 0 to Count - 1,
// Count the enum's number of enumerators, stated once where the enum is
// declared as `count`), indexed by E: the key is the index, so the extent
// and the keys cannot disagree.
template <typename E, typename T, std::size_t Count = static_cast<std::size_t>(E::count)>
class EnumArray final {
    static_assert(std::is_enum_v<E>);

public:
    constexpr EnumArray() = default;

    [[nodiscard]] static constexpr std::size_t size() noexcept { return Count; }
    [[nodiscard]] constexpr T& operator[](const E key) & noexcept { return storage_[index_of(key)]; }
    [[nodiscard]] constexpr const T& operator[](const E key) const& noexcept { return storage_[index_of(key)]; }
    const T& operator[](E key) const&& = delete;

    [[nodiscard]] constexpr View<T> mutable_view() & noexcept { return storage_.mutable_view(); }
    [[nodiscard]] constexpr View<const T> view() const& noexcept { return storage_.view(); }
    View<const T> view() const&& = delete;
    [[nodiscard]] constexpr typename Array<T, Count>::iterator begin() & noexcept { return storage_.begin(); }
    [[nodiscard]] constexpr typename Array<T, Count>::iterator end() & noexcept { return storage_.end(); }
    [[nodiscard]] constexpr typename Array<T, Count>::const_iterator begin() const& noexcept { return storage_.begin(); }
    [[nodiscard]] constexpr typename Array<T, Count>::const_iterator end() const& noexcept { return storage_.end(); }
    constexpr void fill(const T& value) { storage_.fill(value); }
    [[nodiscard]] constexpr bool operator==(const EnumArray& other) const { return storage_ == other.storage_; }

private:
    // An enumerator of E is below Count; the wrap holds a value cast into
    // E from outside its enumerators inside the array as well.
    [[nodiscard]] static constexpr Index<Count> index_of(const E key) noexcept {
        return Index<Count>::wrapped(static_cast<std::size_t>(key));
    }

    Array<T, Count> storage_{};
};

// Compile-time checks of the class: every spelling picks the constructor it
// reads as, and every minted index is below its extent.
namespace array_checks {

constexpr Array<std::int32_t, 3> listed{4, 5};
static_assert(listed.at<0>() == 4 && listed.at<1>() == 5 && listed.at<2>() == 0);
constexpr Array<std::int32_t, 3> whole{{7, 8, 9}};
static_assert(whole.at<0>() == 7 && whole.at<2>() == 9);
constexpr Array<std::int32_t, 1> single{{6}};
static_assert(single.at<0>() == 6);
static_assert(Array<std::int32_t, 2>{} == Array<std::int32_t, 2>{0, 0});

[[nodiscard]] constexpr bool indices_stay_inside() noexcept {
    std::size_t walked = 0U;
    for (const Index<5> index : indices<5>()) {
        if (index.value() != walked) return false;
        walked = walked + 1U;
    }
    for (std::size_t value = 0U; value < 40U; ++value) {
        if (Index<5>::wrapped(value).value() >= 5U) return false;
        if (Index<5>::wrapped(value).following().value() != (value + 1U) % 5U) return false;
    }
    const Index<8> widened = Index<3>::last();
    return walked == 5U && widened.value() == 2U && Index<5>::last().value() == 4U;
}
static_assert(indices_stay_inside());

enum class Corner : std::uint8_t { top, bottom, count };
[[nodiscard]] constexpr bool enum_keys() noexcept {
    EnumArray<Corner, std::int32_t> values{};
    values[Corner::bottom] = 3;
    return values.size() == 2U && values[Corner::top] == 0 && values[Corner::bottom] == 3;
}
static_assert(enum_keys());

} // namespace array_checks

} // namespace stx
