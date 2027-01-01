#include "gui_forms/types/item_pieces/item_pieces.hpp"
#include "gui_forms/detail/environment.hpp"

#include <atomic>
#include <cstdlib>

namespace gui_forms {

namespace {

// Whether GUI_FORMS_DIAGNOSTICS did not name no-item-pieces when the
// statics were made.
bool item_pieces_from_environment() noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    return true;
#else
    const bool off = gui_forms::detail::diagnostic_on(gui_forms::detail::Diagnostic::no_item_pieces);
    return !off;
#endif
}

std::atomic<bool> item_pieces_flag{item_pieces_from_environment()};

} // namespace

void detail::set_item_pieces(const bool pieces) noexcept {
    item_pieces_flag.store(pieces, std::memory_order_relaxed);
}

bool detail::item_pieces() noexcept {
    const bool pieces = item_pieces_flag.load(std::memory_order_relaxed);
    return pieces;
}

} // namespace gui_forms
