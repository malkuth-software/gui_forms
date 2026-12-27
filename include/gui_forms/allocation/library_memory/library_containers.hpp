#pragma once

// The internal containers, strings and owners of GUI.Forms' own code, with
// STXlib's allocator in their type (owner, 2026-12-15: "anything internal
// is on our allocator- how else do we ensure it is safe?").
//
// Why in the type: a program that links GUI.Forms statically is one module
// with one libc++ and one global operator new, the program's, and GUI.Forms
// replaces nothing global. A std::vector<T> inside GUI.Forms would take the
// program's operator new. LibraryVector<T> names LibraryAllocator
// (library_memory.hpp), so its blocks come from STXlib's allocator in every
// link form (static, add_subdirectory, the installed package, the browser
// target), with no opt-in: the allocator travels with the type, and the
// instantiation is a type of its own, so no linker folding can pair our
// allocation with the program's delete.
//
// What stays std: every type at GUI.Forms' public surface (public fields,
// parameters and returns). Those values are the program's: its operator new
// makes them and its delete frees them. Internal storage converts at the
// edge with to_public and to_library. A comparison between a LibraryString
// and a std::string does not compile (the standard compares strings of one
// allocator type): compare their std::string_view.
//
// The aliases keep the standard containers' semantics, std::bad_alloc on
// exhaustion included (LibraryAllocator, GUI.Forms' declared edge). Code
// that should see exhaustion as a result uses stxlib::Vector, Buffer or
// Utf8String instead; an exact or fixed-size array is a stxlib::Buffer.
//
// Owners: a class that is made with new or std::make_unique derives from
// LibraryAllocated (library_memory.hpp), so every new- and delete-
// expression of it, std::default_delete's included, is ours. Any other
// object (a scalar, a std type, a class we do not own) is made with
// make_library_unique and held in a LibraryUnique. Shared objects are
// detail::make_library_shared's.
//
// String streams are in library_streams.hpp, apart, so that a file that
// needs only containers does not read <sstream>.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <new>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace gui_forms {

template <typename Value>
using LibraryVector = std::vector<Value, LibraryAllocator<Value>>;

using LibraryString = std::basic_string<char, std::char_traits<char>, LibraryAllocator<char>>;
using LibraryU16String = std::basic_string<char16_t, std::char_traits<char16_t>, LibraryAllocator<char16_t>>;
using LibraryU32String = std::basic_string<char32_t, std::char_traits<char32_t>, LibraryAllocator<char32_t>>;
using LibraryWString = std::basic_string<wchar_t, std::char_traits<wchar_t>, LibraryAllocator<wchar_t>>;

template <typename Key, typename Mapped, typename Compare = std::less<Key>>
using LibraryMap = std::map<Key, Mapped, Compare, LibraryAllocator<std::pair<const Key, Mapped>>>;

template <typename Key, typename Mapped, typename Compare = std::less<Key>>
using LibraryMultimap = std::multimap<Key, Mapped, Compare, LibraryAllocator<std::pair<const Key, Mapped>>>;

template <typename Key, typename Compare = std::less<Key>>
using LibrarySet = std::set<Key, Compare, LibraryAllocator<Key>>;

template <typename Key, typename Compare = std::less<Key>>
using LibraryMultiset = std::multiset<Key, Compare, LibraryAllocator<Key>>;

template <typename Key, typename Mapped, typename Hash = std::hash<Key>, typename Equal = std::equal_to<Key>>
using LibraryUnorderedMap =
    std::unordered_map<Key, Mapped, Hash, Equal, LibraryAllocator<std::pair<const Key, Mapped>>>;

template <typename Key, typename Hash = std::hash<Key>, typename Equal = std::equal_to<Key>>
using LibraryUnorderedSet = std::unordered_set<Key, Hash, Equal, LibraryAllocator<Key>>;

template <typename Value>
using LibraryDeque = std::deque<Value, LibraryAllocator<Value>>;

template <typename Value>
using LibraryList = std::list<Value, LibraryAllocator<Value>>;

// The containers of process structures (ProcessAllocator): their storage is
// the process heap's wherever they grow.
template <typename Value>
using ProcessVector = std::vector<Value, ProcessAllocator<Value>>;
using ProcessString = std::basic_string<char, std::char_traits<char>, ProcessAllocator<char>>;
template <typename Key, typename Mapped, typename Hash = std::hash<Key>, typename Equal = std::equal_to<Key>>
using ProcessUnorderedMap =
    std::unordered_map<Key, Mapped, Hash, Equal, ProcessAllocator<std::pair<const Key, Mapped>>>;
template <typename Value>
using ProcessDeque = std::deque<Value, ProcessAllocator<Value>>;

// The deleter of LibraryUnique: destroys the object and releases its block
// to the library seam. A deleter of a base accepts a derived owner's; for a
// polymorphic type the block is found from the most-derived object, so a
// base that is not the first subobject releases the right address.
template <typename Value>
struct LibraryDeleter {
    constexpr LibraryDeleter() noexcept = default;
    template <typename Other, typename = std::enable_if_t<std::is_convertible_v<Other*, Value*>>>
    constexpr LibraryDeleter(const LibraryDeleter<Other>&) noexcept {}

    void operator()(Value* const value) const noexcept {
        static_assert(sizeof(Value) > 0, "LibraryDeleter of an incomplete type");
        void* block = static_cast<void*>(const_cast<std::remove_cv_t<Value>*>(value));
        if constexpr (std::is_polymorphic_v<Value>) {
            block = dynamic_cast<void*>(const_cast<std::remove_cv_t<Value>*>(value));
        }
        (*value).~Value();
        detail::library_release(block);
    }
};

template <typename Value>
using LibraryUnique = std::unique_ptr<Value, LibraryDeleter<Value>>;

namespace detail {

// Releases a block unless the construction it was taken for succeeded.
class GUI_FORMS_API LibraryBlockGuard final {
public:
    explicit LibraryBlockGuard(void* const block) noexcept : block_(block) {}
    LibraryBlockGuard(const LibraryBlockGuard&) = delete;
    LibraryBlockGuard& operator=(const LibraryBlockGuard&) = delete;
    LibraryBlockGuard(LibraryBlockGuard&&) = delete;
    LibraryBlockGuard& operator=(LibraryBlockGuard&&) = delete;
    ~LibraryBlockGuard() { library_release(block_); }

    void keep() noexcept { block_ = nullptr; }

private:
    void* block_;
};

// One object of `Value` on STXlib's allocator, owned by a LibraryUnique.
// std::bad_alloc when refused; a constructor that throws releases the
// block. Arrays are stxlib::Buffer's, not this.
template <typename Value, typename... Arguments>
[[nodiscard]] LibraryUnique<Value> make_library_unique(Arguments&&... arguments) {
    static_assert(!std::is_array_v<Value>, "an array is a stxlib::Buffer");
    void* const block = library_allocate_or_throw(sizeof(Value), alignof(Value));
    LibraryBlockGuard guard(block);
    Value* const value = ::new (block) Value(std::forward<Arguments>(arguments)...);
    guard.keep();
    LibraryUnique<Value> owner(value);
    return owner;
}

} // namespace detail

// The public std::string of internal text, made with the program's
// allocator: the value crosses the membrane.
[[nodiscard]] inline std::string to_public(const LibraryString& text) {
    std::string copy(text.data(), text.size());
    return copy;
}

[[nodiscard]] inline std::string to_public(const std::string_view text) {
    std::string copy(text.data(), text.size());
    return copy;
}

// Internal text from any text, a public std::string included.
[[nodiscard]] inline LibraryString to_library(const std::string_view text) {
    LibraryString copy(text.data(), text.size());
    return copy;
}

// The public std::vector of internal values (copies).
template <typename Value>
[[nodiscard]] std::vector<Value> to_public(const LibraryVector<Value>& values) {
    std::vector<Value> copy(values.begin(), values.end());
    return copy;
}

// The public std::vector of the values a public getter lends (copies).
template <typename Value>
[[nodiscard]] std::vector<Value> to_public(const std::span<const Value> values) {
    std::vector<Value> copy(values.begin(), values.end());
    return copy;
}

// Internal values from a public std::vector (copies).
template <typename Value>
[[nodiscard]] LibraryVector<Value> to_library(const std::vector<Value>& values) {
    LibraryVector<Value> copy(values.begin(), values.end());
    return copy;
}

// Internal values from a public std::vector the caller gave up: each value
// moves, only the vector's buffer is made again on STXlib's allocator.
template <typename Value>
[[nodiscard]] LibraryVector<Value> to_library(std::vector<Value>&& values) {
    LibraryVector<Value> moved(std::make_move_iterator(values.begin()), std::make_move_iterator(values.end()));
    return moved;
}

// Internal values from the values a public getter lends (copies).
template <typename Value>
[[nodiscard]] LibraryVector<Value> to_library(const std::span<const Value> values) {
    LibraryVector<Value> copy(values.begin(), values.end());
    return copy;
}

namespace detail {

// std::to_string's text on STXlib's allocator: an integer in decimal, a
// floating value as "%f" formats it (the text std::to_string specifies). A
// float or a double: GUI.Forms holds no wider floating type.
template <typename Number>
[[nodiscard]] LibraryString library_to_string(const Number number) {
    static_assert(std::is_arithmetic_v<Number> && !std::is_same_v<Number, bool>,
                  "library_to_string takes a number");
    static_assert(std::is_integral_v<Number> || sizeof(Number) <= sizeof(double),
                  "library_to_string takes a float or a double");
    if constexpr (std::is_integral_v<Number>) {
        std::array<char, 48> digits{};
        char* const first = digits.data();
        const std::to_chars_result written = std::to_chars(first, first + digits.size(), number);
        LibraryString text(first, static_cast<std::size_t>(written.ptr - first));
        return text;
    } else {
        const double wide = static_cast<double>(number);
        // Nowhere to report a failed format: a negative count yields empty text.
        const std::int32_t wanted = std::snprintf(nullptr, 0, "%f", wide);
        LibraryString text{};
        if (wanted > 0) {
            text.resize(static_cast<std::size_t>(wanted));
            static_cast<void>(std::snprintf(text.data(), text.size() + 1, "%f", wide));
        }
        return text;
    }
}

} // namespace detail

} // namespace gui_forms
