#pragma once

#include "gui_forms/export/application_export.hpp"

namespace gui_forms::detail {

// Item pieces' reference switch (structure refactor stage C, 2.9): on, a
// PartItemScope makes its row an item piece of the specification, which a
// scroll can keep; off, every scope is transparent and rows are specified
// as stage B specified them. On unless GUI_FORMS_NO_ITEM_PIECES is set when
// the library's statics are made. The reference test runs each converted
// list both ways. Set it before any surface paints. Below the areas that
// read it (control, surface_root), so that neither names the other for it.
GUI_FORMS_API void set_item_pieces(bool pieces) noexcept;
[[nodiscard]] GUI_FORMS_API bool item_pieces() noexcept;

} // namespace gui_forms::detail
