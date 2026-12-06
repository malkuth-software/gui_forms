#pragma once

// Internal: a shared object of GUI.Forms' held as stxlib::Shared, for an
// owner that never leaves the library (a private member, a posted
// call). Failure is as make_library_shared's: std::bad_alloc when
// STXlib's allocator refuses the block. Value's constructor must not
// throw (stxlib::Shared::make).

#include <stxlib/result.hpp>
#include <stxlib/shared.hpp>

#include <new>
#include <utility>

namespace gui_forms::detail {

template <typename Value, typename... Arguments>
[[nodiscard]] stxlib::Shared<Value> make_stxlib_shared(Arguments&&... arguments) {
    stxlib::OperationResult<stxlib::Shared<Value>> made = stxlib::Shared<Value>::make(std::forward<Arguments>(arguments)...);
    if (!made.succeeded()) throw std::bad_alloc();
    return std::move(made).take_value();
}

} // namespace gui_forms::detail
