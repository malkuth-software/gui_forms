#pragma once

// An ErrorProvider's reach into the BindingSource it reads errors from
// (restructure plan section 3.1, core to controls item (d)).
//
// Holder: ErrorProvider (src/controls/guidance/error_provider/), for the
// source its data_source names.
//
// Rights: bound_window, the window the source is bound to, which the
// provider compares with its own before it accepts the source. Nothing else
// of BindingSource's private parts.
//
// Stale use: the caller holds the source (a shared pointer) for the call.
// The function is static, inline, one call and keeps nothing.

#include "gui_forms/binding/binding_source/binding_source.hpp"

namespace gui_forms::detail {

class BindingSourceAccess final {
public:
    BindingSourceAccess() = delete;

    [[nodiscard]] static Window* bound_window(const BindingSource& source) noexcept { return source.bound_window(); }
};

} // namespace gui_forms::detail
