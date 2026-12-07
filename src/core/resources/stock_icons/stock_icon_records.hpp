#pragma once
// The embedded stock icon pack (stock_icon_data.inc, generated at build time
// by tools/stock_icon_generator/ from the Heroicons v2.2.0 SVG files in
// assets/icons/heroicons/): one stx_svg pack (stx_svg/pack.hpp) whose
// drawings are named "<grid>/<style>/<name>" ("24/outline/academic-cap"),
// as gui_forms::detail::stock_icon_data::pack and pack_size, and the set's
// index as constant tables: `names`, every icon name sorted bytewise, and
// `variants`, each drawing's VariantRecord sorted by name, style and grid.
// The build puts it in <build>/generated/stock_icons/, which gui_forms_core
// has on its private include path. Included by stock_icons.cpp only.

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace gui_forms::detail::stock_icon_data {

// One drawing of the pack: its name's index in `names`, its style (0
// outline, 1 solid: StockIconStyle's values), its grid (16, 20 or 24) and
// its index in the pack.
struct VariantRecord final {
    std::uint16_t name{0U};
    std::uint8_t style{0U};
    std::uint8_t grid{0U};
    std::uint16_t entry{0U};
};

} // namespace gui_forms::detail::stock_icon_data

#include "stock_icon_data.inc"
