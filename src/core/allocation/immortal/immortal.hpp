#pragma once

#include <array>
#include <cstddef>
#include <new>
#include <type_traits>

// A process-lifetime object in static storage: constructed in place on first
// use and never destroyed (rule 1: process termination releases none of our
// state; tools/check_exit_statics.py). It replaces the
// `static T* const x = new T{}` form where the accessor is noexcept: that form
// allocates on first use, so std::bad_alloc could leave a noexcept function
// (G-EXC-1). Here nothing is allocated, the value's constructor must not
// throw (static_assert), and the holder is trivially destructible, so no
// static destructor is registered.
//
// Use as a function-local static, which C++ initialises once, with
// concurrent first callers waiting ([stmt.dcl]):
//
//     Table& table() noexcept {
//         static detail::Immortal<Table> table{};
//         return table.get();
//     }
//
// Private to the library.

namespace gui_forms::detail {

template <typename Value>
class Immortal final {
public:
    // The value, default-constructed.
    Immortal() noexcept : value_(::new (static_cast<void*>(storage_.data())) Value()) {
        static_assert(std::is_nothrow_default_constructible_v<Value>,
                      "Immortal: the value's construction may throw");
    }

    // The value `make` returns (a noexcept function, such as a table's
    // builder), moved or copied into place.
    template <typename Make>
    explicit Immortal(const Make make) noexcept
        : value_(::new (static_cast<void*>(storage_.data())) Value(make())) {
        static_assert(std::is_nothrow_invocable_v<Make> &&
                          std::is_nothrow_constructible_v<Value, std::invoke_result_t<Make>>,
                      "Immortal: making the value may throw");
    }
    Immortal(const Immortal&) = delete;
    Immortal& operator=(const Immortal&) = delete;

    [[nodiscard]] Value& get() noexcept { return *value_; }

private:
    alignas(Value) std::array<std::byte, sizeof(Value)> storage_{};
    Value* value_;
};

} // namespace gui_forms::detail
