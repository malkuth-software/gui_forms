#pragma once

// An object built once for the process, in static storage, and never
// destroyed (rule 1: process termination releases none of our state;
// tools/check_exit_statics.py). It replaces the leaked singleton
// `static T* const x = new T(...)`: the object lives in the static's own
// storage, not on the heap, so there is no allocation to leak and no raw
// `new` (STXC E3, tools/check_stxc_smells.py raw_new).
//
// Declare it as a function-local static; the language builds it once, on
// the first call, and every other thread waits for that first build (C++11
// [stmt.dcl]), so no lock of our own is needed. If the build throws, the
// static is not built and the next call tries again.
//
//     const Store& store() {
//         static const HeldStore held{make_store, StoreSeed{}};
//         return held.get();
//     }
//
// It is built either by T's default constructor or by a function returning
// T, called with the arguments that follow it. The function's result is
// built in place (guaranteed copy elision): T needs no copy or move
// constructor, and nothing is built twice.
//
// Both constructors are noexcept exactly when building T is, so a
// noexcept accessor holds one only when nothing in the build throws: the
// exception call-graph gate (G-EXC-1) sees a throwing build as an
// exception leaving the accessor. Nothing is allocated for the holder
// itself, so the old form's std::bad_alloc on first use is gone too.
//
// ProcessStatic is the one helper for this; check_globals.py accepts a
// static whose type is a ProcessStatic (kind `held`): the holder is built
// once, by the language's thread-safe local-static initialization, and
// never changes or is destroyed after, so there is no initialization race
// and no static-destruction order hazard. The held object's own state is
// its type's to keep safe (its locks, GUARDED_BY members and the thread
// rules), as it was for the `T* const` pointer this replaces.
//
// ProcessStatic itself is trivially destructible (its storage is bytes and
// a pointer), so leaving the static at exit runs no code; T's destructor is
// never called. A file declaring one names its alias in a
// `static_assert(std::is_trivially_destructible_v<Alias>)`, which is how
// tools/check_exit_statics.py reads a static as never destroying anything.
//
// The object outlives any run, so it is built inside a ProcessMemoryScope
// (process_memory_scope.hpp): built first on a ManagedThread, it takes nothing
// from that run's arena. What it gains later is its own type's to place:
// a mutable table grows under a process lock or in Process containers
// (docs/user/managed-threads.md, "Process scope").

#include "gui_forms/threading/process_memory_scope.hpp"

#include <array>
#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

namespace gui_forms::detail {

template <typename T>
class ProcessStatic final {
public:
    // T, value-initialized.
    ProcessStatic() noexcept(std::is_nothrow_default_constructible_v<T>) : object_(build(storage_)) {}

    // make(arguments...), built in place.
    template <typename Make, typename... Arguments>
    explicit ProcessStatic(Make&& make, Arguments&&... arguments) noexcept(
        noexcept(std::forward<Make>(make)(std::forward<Arguments>(arguments)...)))
        : object_(build_from(storage_, std::forward<Make>(make), std::forward<Arguments>(arguments)...)) {
        static_assert(std::is_same_v<std::remove_cv_t<std::invoke_result_t<Make, Arguments...>>, std::remove_cv_t<T>>,
                      "the build returns the held type itself, so it is built in place");
    }

    ProcessStatic(const ProcessStatic&) = delete;
    ProcessStatic& operator=(const ProcessStatic&) = delete;
    ProcessStatic(ProcessStatic&&) = delete;
    ProcessStatic& operator=(ProcessStatic&&) = delete;

    // The object; valid for the rest of the process.
    [[nodiscard]] T& get() const noexcept { return *object_; }

private:
    using Storage = std::array<std::byte, sizeof(T)>;

    // The scope covers the whole construction: what T's build takes is the process's, not a run's.
    [[nodiscard]] static T* build(Storage& storage) noexcept(std::is_nothrow_default_constructible_v<T>) {
        const ProcessMemoryScope scope{};
        return ::new (static_cast<void*>(storage.data())) T();
    }

    // The scope covers the whole construction, make's call included.
    template <typename Make, typename... Arguments>
    [[nodiscard]] static T* build_from(Storage& storage, Make&& make, Arguments&&... arguments) noexcept(
        noexcept(std::forward<Make>(make)(std::forward<Arguments>(arguments)...))) {
        const ProcessMemoryScope scope{};
        return ::new (static_cast<void*>(storage.data())) T(std::forward<Make>(make)(std::forward<Arguments>(arguments)...));
    }

    alignas(T) Storage storage_{};
    T* const object_;
};

// An object with no exit work may live directly in its holder. In
// particular a constinit atomic state machine must not gain a first-call
// guard around its initialization. The object still owns its synchronization.
template <typename T>
    requires (std::is_trivially_destructible_v<T> && !std::is_const_v<T>)
class ProcessStatic<T> final {
public:
    constexpr ProcessStatic() noexcept(std::is_nothrow_default_constructible_v<T>) = default;

    template <typename Make, typename... Arguments>
    explicit ProcessStatic(Make&& make, Arguments&&... arguments) noexcept(
        noexcept(std::forward<Make>(make)(std::forward<Arguments>(arguments)...)))
        : object_(std::forward<Make>(make)(std::forward<Arguments>(arguments)...)) {
        static_assert(std::is_same_v<std::remove_cv_t<std::invoke_result_t<Make, Arguments...>>, T>);
    }

    ProcessStatic(const ProcessStatic&) = delete;
    ProcessStatic& operator=(const ProcessStatic&) = delete;
    ProcessStatic(ProcessStatic&&) = delete;
    ProcessStatic& operator=(ProcessStatic&&) = delete;
    // Trivial for a trivially destructible T: the static runs no code at exit.
    ~ProcessStatic() = default;
    [[nodiscard]] T& get() const noexcept { return object_; }

private:
    mutable T object_{};
};

} // namespace gui_forms::detail
