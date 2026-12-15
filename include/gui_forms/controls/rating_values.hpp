#pragma once

#include <cstdint>

namespace gui_forms {

// What a Rating's items are drawn as.
enum class RatingGlyph : std::uint8_t {
    star,  // five-pointed stars (PartMark::star)
    pip,   // round pips (PartMark::radio_dot)
};

} // namespace gui_forms
