#pragma once

#include "gui_forms/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace gui_forms {
// Declared in gui_forms/types/painter/painter.hpp.
enum class PaintGroupComposite : std::uint8_t;
} // namespace gui_forms

namespace gui_forms::detail {

// ADR-004 shared text blending. Every host composites text coverage through
// this one integer arithmetic, so the same coverage, colour, clip and
// destination give the same bytes on every platform and architecture.

// A target's pixels are premultiplied BGRA8 (blue, green, red, alpha in
// memory); the hosts are little-endian.
struct TextCompositeTarget final {
    std::span<std::uint32_t> pixels{};
    std::uint32_t width{};
    std::uint32_t height{};
    // Pixels per row, at least width.
    std::size_t stride{};
    // True for surfaces whose alpha channel is not maintained (GDI DIBs):
    // the result is written fully opaque, as before ADR-004.
    bool opaque{};
};

// A path clip's coverage mask (clip_mask.hpp), borrowed for the call: one
// entry per device pixel, 0..256 (an entry above 256 is read as 256),
// row-major with stride width, its top-left pixel at (left, top). A pixel
// outside it has coverage 0.
struct TextClipMask final {
    std::span<const std::uint16_t> coverage{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::int64_t left{};
    std::int64_t top{};
};

// Clip in device pixels. Edges at fractional positions give partial coverage
// equal to the covered area of the pixel; a rounded clip's corners give
// coverage from the pixel centre's signed distance to the arc. All coverage
// is computed in 1/256-pixel fixed point. A masked clip multiplies that
// coverage c by the mask's m at the pixel, (c * m + 128) / 256.
struct TextCompositeClip final {
    Rect rect{};
    bool rounded{};
    Rect rounded_rect{};
    double radius{};
    // The rounded clip enclosing the one above, when clips nest (D6): its
    // corners are applied too, so text in the corner of an inner rounded
    // clip stays inside the outer one. A third enclosing rounded clip is
    // kept as its bounds (rect).
    bool outer_rounded{};
    Rect outer_rounded_rect{};
    double outer_radius{};
    // A clip_path in force (TextClipMask): it must hold at least width *
    // height entries and lie within the coordinate limit, or the composite
    // is refused as invalid geometry.
    bool masked{};
    TextClipMask mask{};
};

// Grayscale coverage, 0..255, row-major with stride == width, placed with its
// top-left pixel at (left, top) in the target's device pixels.
struct TextCoverage final {
    std::span<const std::uint8_t> pixels{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::int64_t left{};
    std::int64_t top{};
};

enum class TextCompositeStatus : std::uint8_t { success, invalid_geometry };

// source_over blends colour (alpha included) over the destination. source
// (GDI+ SourceCopy) replaces the destination with the premultiplied colour,
// alpha included, in proportion to coverage x clip. The two agree for opaque
// colours.
enum class TextCompositeMode : std::uint8_t { source_over, source };

// Blends colour over the target with alpha = coverage * colour.alpha * clip,
// rounded once, and each channel rounded once:
//   out = (source * alpha + destination * (255 - alpha) + 127) / 255.
// Validates everything before writing; no allocation, no partial write on
// failure. Coverage and target must not overlap.
[[nodiscard]] TextCompositeStatus composite_text_coverage(TextCoverage coverage, TextCompositeTarget target,
                                                          TextCompositeClip clip, Color color,
                                                          TextCompositeMode mode = TextCompositeMode::source_over) noexcept;

// Clip coverage of one device pixel, 0..256. Exposed for tests.
[[nodiscard]] std::uint32_t text_clip_coverage(TextCompositeClip clip, std::int64_t x, std::int64_t y) noexcept;

// How composite_part_raster joins a weighted source pixel to the target
// pixel: premultiplied source-over; plus (each channel added, clamped at
// 255; PaintGroupComposite::plus); or multiply or screen
// (PaintGroupComposite, E9.6), in bytes, each product rounded once:
//   multiply: (s × (255 − αd) + d × (255 − αs) + s × d + 127) / 255,
//   screen:   s + d − (s × d + 127) / 255,
//   alpha:    αs + αd − (αs × αd + 127) / 255 (255 on an opaque target);
// or copy (PaintGroupComposite::copy, stage T5): the target replaced by the
// weighted source, transparent source pixels included, each channel
// (s × w + 32640) / 65280 + (d × (65280 − w) + 32640) / 65280, clamped at
// 255, so that full weight writes the source exactly (alpha 255 on an
// opaque target);
// or the other separable modes (PaintGroupComposite, capability review),
// as multiply with the mode's term T in place of s × d, all in units of
// 255 × 255 and rounded once with the rest:
//   (s × (255 − αd) + d × (255 − αs) + T + 127) / 255, clamped at 255,
// where, with a = αs and b = αd:
//   darken      T = min(s × b, d × a)
//   lighten     T = max(s × b, d × a)
//   difference  T = |s × b − d × a|
//   exclusion   T = s × b + d × a − 2 × s × d
//   hard-light  T = 2 × s × d when 2s ≤ a, else a × b − 2 × (b − d)(a − s)
//   overlay     hard-light with the test on the destination, 2d ≤ b
//   color-dodge T = 0 when d = 0, a × b when s = a, else
//               min(a × b, (d × a × a + (a − s) / 2) / (a − s))
//   color-burn  T = a × b when d = b, 0 when s = 0, else
//               a × b − min(a × b, ((b − d) × a × a + s / 2) / s)
//   soft-light  T = (a × b × B + 32768) >> 16, with B Compositing and
//               Blending's soft-light of the straight colours in 1/65536
//               (soft_light_term), its square root an integer one.
// All are integer and deterministic.
enum class PartCompositeBlend : std::uint8_t {
    source_over,
    plus,
    multiply,
    screen,
    copy,
    overlay,
    darken,
    lighten,
    color_dodge,
    color_burn,
    hard_light,
    soft_light,
    difference,
    exclusion,
};

// The soft-light function of Compositing and Blending Level 1, in integers:
// `backdrop` and `source` are straight colours in 1/65536 (0..65536); the
// result is B(backdrop, source) in 1/65536. D(x) is ((16x − 12)x + 4)x for
// x ≤ 1/4 and √x beyond, the root the floor of the exact integer root of
// x × 65536. Exposed for tests.
[[nodiscard]] std::uint32_t soft_light_term(std::uint32_t backdrop, std::uint32_t source) noexcept;

// The same blend for the theme engine's part rasters (T2 plan, "One blend";
// GIVEN A2-2 and C1-1). A part raster is premultiplied BGRA8, memory order
// blue, green, red, alpha (PartRasterView), as is a paint group's image
// (Painter::begin_group), placed with its top-left pixel
// at (left, top) in the target's device pixels, one raster pixel per device
// pixel.
struct PartRasterSource final {
    std::span<const std::uint8_t> pixels{};
    std::uint32_t width{};
    std::uint32_t height{};
    // Bytes from one row to the next, at least width * 4.
    std::size_t row_bytes{};
    std::int64_t left{};
    std::int64_t top{};
    // The device pixels the source is shown across and down, from (left,
    // top): zero for its own width and height, one raster pixel per device
    // pixel. Another size shows it scaled (Painter::draw_part_raster_scaled,
    // E7r): each device pixel's centre is mapped onto the source and sampled
    // bilinearly, in premultiplied colour with 8-bit weights, transparent
    // beyond the source's edges.
    std::uint32_t shown_width{};
    std::uint32_t shown_height{};
    // How the weighted source joins the target (PartCompositeBlend). Copy
    // writes every target pixel within the source's extent and the clip.
    PartCompositeBlend blend{PartCompositeBlend::source_over};
    // Every source pixel's alpha is 255, as its maker recorded at bake time
    // (PartRaster::opaque). Source-over at full opacity then copies the
    // unscaled interior's rows. A source not wholly opaque must leave it
    // false: its rows would be copied, not blended.
    bool opaque{};
    // Source pixels, [opaque_left, opaque_right) by [opaque_top,
    // opaque_bottom), whose alpha its maker proved 255
    // (PartRaster::opaque_interior); empty when right <= left. Unscaled
    // source-over at full opacity copies them where the clip covers them
    // whole, as it copies a wholly opaque source. Anything not proved opaque
    // must stay outside: it would be copied, not blended.
    std::uint32_t opaque_left{};
    std::uint32_t opaque_top{};
    std::uint32_t opaque_right{};
    std::uint32_t opaque_bottom{};
};

// A part opacity in [0, 1] as the byte the blend reads: floor(o * 255 + 0.5),
// the engine's one quantization rule. NaN is 0; values outside [0, 1] are
// clamped.
[[nodiscard]] std::uint8_t part_composite_opacity(double opacity) noexcept;

// Premultiplied source-over of the raster onto the target, weighted by
// opacity (0..255) times clip coverage (0..256). With w that weight and s a
// source channel (alpha included), each channel is rounded twice:
//   s' = (s * w + 32640) / 65280
//   out = s' + (destination * (255 - alpha') + 127) / 255
// where alpha' is s' of the source alpha; an opaque target is written with
// alpha 255. The plus blend writes min(255, s' + destination) instead; copy
// writes as PartCompositeBlend states, transparent source pixels included.
// A fully opaque raster at full opacity and full coverage is copied
// exactly. The result never exceeds 255 for a premultiplied source,
// and is clamped for one that is not. Validates everything before writing;
// no allocation, no partial write on failure. Source and target must not
// overlap.
[[nodiscard]] TextCompositeStatus composite_part_raster(PartRasterSource source, TextCompositeTarget target,
                                                        TextCompositeClip clip, std::uint8_t opacity) noexcept;

// (value + 127) / 255 without a division, for value in 0..65535: the
// blends' rounding of a product of two bytes (and of a sum of two such
// products that stays within 65535). Exact over that whole range, which a
// test checks value by value.
[[nodiscard]] constexpr std::uint32_t rounded_quotient_by_255(const std::uint32_t value) noexcept {
    const std::uint32_t biased = value + 128U;
    const std::uint32_t quotient = (biased + (biased >> 8U)) >> 8U;
    return quotient;
}

// The blend a paint group's composite composites through, for the hosts'
// painters. A value outside the enumeration is source-over.
[[nodiscard]] PartCompositeBlend part_composite_blend(PaintGroupComposite composite) noexcept;

} // namespace gui_forms::detail
