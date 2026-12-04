#pragma once

// Comparing items and payloads (drawing plan, sub-plans 9 and 11).
//
// A picture whose items are written straight to its list (an internal
// emitter's part raster, a kept product) has no recorded command behind
// them, so whether it draws the same as the picture it replaces
// (DisplayChunk::draws_same_as, which decides what collect damages) must
// compare its list as well as its commands. The keeper (paint_keeper.hpp)
// finds a product kept for the same payload with the same functions.
//
// Equality is exact (an exact compare: a near miss is a difference). A
// pixels payload's raster compares by content digest
// (PartRaster::content_digest), as recorded part rasters do; a kept coverage
// mask by identity, then by bytes. Reads only; root thread.

#include "paint_list.hpp"

namespace gui_forms::detail {

[[nodiscard]] bool same_paint_geometry(const PaintGeometry& left, const PaintGeometry& right) noexcept;
[[nodiscard]] bool same_shape_payload(const ShapePayload& left, const ShapePayload& right) noexcept;
[[nodiscard]] bool same_gradient_payload(const GradientPayload& left, const GradientPayload& right) noexcept;
[[nodiscard]] bool same_shadow_payload(const ShadowPayload& left, const ShadowPayload& right) noexcept;
// A shadow's coverage depends on everything but its colour (the colour is
// applied when the coverage is blended).
[[nodiscard]] bool same_shadow_coverage(const ShadowPayload& left, const ShadowPayload& right) noexcept;
// A shape's coverage depends on everything but its colours.
[[nodiscard]] bool same_shape_coverage(const ShapePayload& left, const ShapePayload& right) noexcept;
[[nodiscard]] bool same_coverage_mask(const CoverageMask& left, const CoverageMask& right) noexcept;

// Whether the two lists hold the same items (kind, box, clip, covers, map,
// plane, flags, scope links) with the same payloads, in the same order.
[[nodiscard]] bool same_paint_lists(const PaintList& left, const PaintList& right) noexcept;

} // namespace gui_forms::detail
