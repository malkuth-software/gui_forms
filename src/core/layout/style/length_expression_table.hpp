#pragma once

#include "gui_forms/layout/style/layout_style.hpp"
#include "gui_forms/allocation/library_memory/library_containers.hpp"

#include <cstddef>
#include <cstdint>

// Bounded-length expressions (layout study, stage B; owner ruling R-118).
//
// Owned: the layout style reader builds the expressions of one read in a
// LengthExpressionBuilder, started from those of the style it reads over,
// and gives the style the finished LengthExpressions; a refused read's
// builder is dropped with everything it made. Each holder of the values
// keeps the set, and a write replaces it whole, so a value written again
// and again with a changing number leaves nothing behind. A layout pass
// only looks an owned expression up, through FontRelativeBasis.
//
// Shared: the process's table, for a value handed out of its holder
// (share_length). Entries are appended in chunks that never move and never
// change, so a lookup takes no lock: the chunk pointer is published with
// release order after its entry is written, and a handle reaches another
// thread only through the synchronisation that carries the value it is in.
// Equal expressions (bit-equal nodes) share one entry; the table holds at
// most length_expression_capacity distinct expressions, refuses one past
// it, and never gives one back.
namespace gui_forms::detail {

inline constexpr std::size_t length_expression_capacity = 65'536U;

// The shared handle of an entry equal to `expression`, appended if none
// is; none when the table is full or the allocator refuses (the table is
// unchanged).
[[nodiscard]] LengthExpressionHandle intern_length_expression(const LengthExpression& expression) noexcept;

// The expression a shared `handle` names; null for none, an owned handle,
// or a handle this table never gave.
[[nodiscard]] const LengthExpression* length_expression(LengthExpressionHandle handle) noexcept;

// How many distinct expressions the table holds.
[[nodiscard]] std::size_t interned_length_expressions() noexcept;

// A LengthExpressions' storage: its expressions, owned handle position p at
// entries[p - 1], and each one's check (LengthExpressionHandle::check) at
// checks[p - 1]. Never changed once a LengthExpressions holds it.
struct LengthExpressionBlock final {
    LibraryVector<LengthExpression> entries{};
    LibraryVector<std::uint32_t> checks{};
};

// The expressions of one read (the layout style reader's).
class LengthExpressionBuilder final {
public:
    // Starts again from `base`'s expressions at their positions, so the
    // values of the style read over keep their handles. Throws
    // std::bad_alloc.
    void start(const LengthExpressions& base);
    // The owned handle of an expression bit-equal to `expression`, appended
    // if none is; none past maximum_owned_length_expressions or when the
    // allocator refuses (the builder is unchanged).
    [[nodiscard]] LengthExpressionHandle add(const LengthExpression& expression) noexcept;
    // The expression an owned `handle` names, of this builder; for a shared
    // handle, the process table's.
    [[nodiscard]] const LengthExpression* find(LengthExpressionHandle handle) const noexcept;
    // The set the read made: base's own storage when nothing was added.
    // Throws std::bad_alloc.
    [[nodiscard]] LengthExpressions finish();

private:
    LengthExpressions base_{};
    LibraryVector<LengthExpression> entries_{};
    LibraryVector<std::uint32_t> checks_{};
    // Each entry's position, by its bits' hash.
    LibraryMultimap<std::uint64_t, std::uint32_t> positions_{};
    bool added_{};
};

} // namespace gui_forms::detail
