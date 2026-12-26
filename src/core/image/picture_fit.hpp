#pragma once
// A picture decoded once to the device size of the box it is drawn in
// (SurfaceRoot::load_png_async's fitted form; owner, 2026-12-26: "decode to
// device size"). The decode and the resample run together on the shared
// pool, so the picture arrives at the size it is drawn at and every paint
// is a one-to-one copy, never a scale.
//
// The resample is stxlib::conv's canon transfer (the CONV field averaged
// over each target pixel's footprint), the same one the renderer uses for a
// draw below 1x (owner, 2026-11-11, audit P11: neither mipmaps nor Skia's
// area filter). It reduces and enlarges alike.
#include "gui_forms/resources/types/image_resource_types.hpp"
#include "picture_decode_queue.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gui_forms::detail {

// What a fitted decode makes: `width` x `height` pixels from the source
// rectangle `crop` (the whole source but for cover, which cuts the sides
// that fall outside the box evenly).
struct PictureFitPlan final {
    std::uint32_t width{};
    std::uint32_t height{};
    std::uint32_t crop_x{};
    std::uint32_t crop_y{};
    std::uint32_t crop_width{};
    std::uint32_t crop_height{};
};

// The plan for a `source_width` x `source_height` picture into `target`;
// all zero for an empty source or box. Any thread.
[[nodiscard]] PictureFitPlan plan_picture_fit(std::uint32_t source_width, std::uint32_t source_height,
                                              const PictureFitTarget& target) noexcept;

// Whether `target` is a box a fitted decode takes: each side 1 to
// stxlib::conv::max_side and within `limits`.
[[nodiscard]] bool usable_fit_target(const PictureFitTarget& target, const ImageRegistryLimits& limits) noexcept;

// decode_picture's fitted form: the file validated against `limits`,
// decoded, and resampled to plan_picture_fit's size for `target`.
// `target` must be usable (usable_fit_target); otherwise the error is
// dimension_limit_exceeded. The source's straight-alpha decode and the
// field are made here and released on return: at most about three times
// the source's decoded bytes are held at once. Any thread.
[[nodiscard]] DecodedPicture decode_fitted_picture(std::span<const std::byte> encoded,
                                                   const ImageRegistryLimits& limits,
                                                   const PictureFitTarget& target) noexcept;

} // namespace gui_forms::detail
