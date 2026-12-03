#pragma once

#include "gui_forms/binding/type_tag/type_tag.hpp"
#include "gui_forms/layout/content_alignment/content_alignment.hpp"

namespace gui_forms {

// The property type tags of a button's content placement
// (gui_forms/layout/content_alignment/content_alignment.hpp).
namespace types {

inline constexpr TypeTag<ContentAlignment> content_alignment{};
inline constexpr TypeTag<TextImageRelation> text_image_relation{};

} // namespace types

} // namespace gui_forms
