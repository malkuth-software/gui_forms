#pragma once

#include "gui_forms/layout/style/layout_style.hpp"

#include <cstddef>

// The interned bounded-length expressions (layout study, stage B): what a
// LengthExpressionHandle names. One table serves the process, because a
// LengthPercentage is a plain value that leaves the style it was read into
// (a panel's gap property, an item layout, a copy kept by its caller), so
// its expression cannot belong to any one style.
//
// The layout style reader interns an expression when it reads a value: a
// form's or theme's style resolving, a style or property being written.
// Nothing in a layout pass interns, allocates or locks; resolve_length only
// looks an expression up. Entries are appended in chunks that never move
// and never change, so a lookup takes no lock: the chunk pointer is
// published with release order after its entry is written, and a handle
// reaches another thread only through the synchronisation that carries the
// value it is in. Equal expressions (bit-equal nodes) share one entry, so
// writing the same style again adds nothing; the table holds at most
// length_expression_capacity distinct expressions, and the reader refuses
// one past it (E403), as it refuses one longer than
// maximum_length_expression_nodes.
namespace gui_forms::detail {

inline constexpr std::size_t length_expression_capacity = 65'536U;

// The handle of an entry equal to `expression`, appended if none is; none
// when the table is full or the allocator refuses (the table is unchanged).
[[nodiscard]] LengthExpressionHandle intern_length_expression(const LengthExpression& expression) noexcept;

// The expression `handle` names; null for none or a handle this table never
// gave.
[[nodiscard]] const LengthExpression* length_expression(LengthExpressionHandle handle) noexcept;

// How many distinct expressions the table holds.
[[nodiscard]] std::size_t interned_length_expressions() noexcept;

} // namespace gui_forms::detail
