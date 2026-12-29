#pragma once

// Retained products (K-2): what a draw of a recorded command needs that is
// costly to make, made ahead of the draw by SkiaRaster's preparing painter
// (SkiaRaster::prepare_commands) and kept in the command's RetainedDrawCache.
//
// Ownership and lifetime: the recording owns each memo through its cache;
// a memo lives until the preparer replaces it or the command's recording is
// released. Each product is held in stx_skia's prepared form where the
// drawing kernels take one (stx_skia/draw_kernels.hpp: PreparedShader, a
// coverage mask for mask_blit), so that one product serves both the
// SkiaRaster canvas path and the frame executor (src/render/frame/).
//
// Writes: the preparer alone writes a memo, and only between draws, on the
// painting thread. Reads: a draw reads a memo through the const accessors
// below and never writes it. A memo absent, or made for another key (the
// *_matches functions), means the draw proceeds as it would without one and
// keeps nothing, so that drawing may run on several threads over const
// commands.

#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/surface_material/types/surface_material_types.hpp"
#include "gui_forms/types/painter/painter.hpp"
#include "../../text/glyph_run/glyph_run_raster.hpp"
#include "../../text/shaping/text_shape_engine.hpp"

#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkScalar.h"
#include "stx_skia/draw_kernels.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::render {

// Blurred coverage of one retained draw_box_shadow command (a rounded,
// blurred shadow under a scale and translation). Its geometry is fixed by
// the command; the product depends only on the device scale and the subpixel
// phase of the shadow's device origin, not on its position.
// Two forms:
// - `nine_patch`: Skia draws this shadow from its kept nine patch at this
//   scale and phase, and that gives the same bytes as the full mask
//   (K2_NOTES.md, item 3). `blur` holds the nine patch, prepared for the
//   draw's device map (stx_skia::kernels::blur_rrect); `mask` is null, and
//   the canvas path draws the shadow directly (draw_box_shadow), where Skia
//   takes the same nine patch.
// - otherwise `mask`, an alpha mask whose pixel (0, 0) lies at
//   floor(device origin) - margin, blitted in the shadow's colour
//   (stx_skia::kernels::mask_blit, or the canvas's shader-mask draw);
//   `blur` is unprepared.
struct ShadowMaskMemo final : public RetainedDrawMemo, public LibraryAllocated {
public:
    SkScalar scale_x{};
    SkScalar scale_y{};
    SkScalar phase_x{};
    SkScalar phase_y{};
    bool nine_patch{};
    stx_skia::kernels::PreparedBlur blur;
    std::int32_t margin{};
    sk_sp<SkImage> mask;
};

// Whether `memo` was made for a shadow whose device matrix scales by
// `matrix`'s scales and whose device origin has the phase given.
[[nodiscard]] inline bool shadow_memo_matches(const ShadowMaskMemo& memo, const SkMatrix& matrix,
                                              const SkScalar phase_x, const SkScalar phase_y) noexcept {
    const bool matches = memo.scale_x == matrix.getScaleX() && memo.scale_y == matrix.getScaleY() &&
                         memo.phase_x == phase_x && memo.phase_y == phase_y;
    return matches;
}

// The prepared form of one retained gradient fill: its stops expanded to
// linear light and the Skia shader over them, held in the kernels' prepared
// shader (its paints per edge kind). Kept with the stops, geometry and
// spread it was made from, compared by value at each draw. A radial shader is
// made at unit radius about the origin (the fill places it by the canvas), so
// its key is its stops and spread alone; a linear one's also holds its two
// points.
struct GradientShaderMemo final : public RetainedDrawMemo, public LibraryAllocated {
public:
    bool radial{};
    std::array<GradientStop, maximum_gradient_stops> stops{};
    std::size_t stop_count{};
    Point start{};
    Point end{};
    GradientSpreadMode spread{GradientSpreadMode::pad};
    stx_skia::kernels::PreparedShader shader;
};

// Whether `memo` was made from these stops, points (linear) and spread.
[[nodiscard]] inline bool gradient_memo_matches(const GradientShaderMemo& memo, const bool radial,
                                                const Point start, const Point end,
                                                const std::span<const GradientStop> stops,
                                                const GradientSpreadMode spread) noexcept {
    if (memo.radial != radial || memo.spread != spread || memo.stop_count != stops.size() ||
        !memo.shader.prepared()) {
        return false;
    }
    if (!radial && !(memo.start == start && memo.end == end)) {
        return false;
    }
    for (std::size_t index = 0U; index < stops.size(); ++index) {
        if (!(memo.stops[index] == stops[index])) {
            return false;
        }
    }
    return true;
}

// The blurred coverage of one retained inset shadow with a rounded hole: its
// complement drawn with its blur, unclipped, into an alpha mask covering the
// device bounds of its rounded clip (rounded out, and a pixel more), under
// the draw's matrix moved by whole pixels. Drawn under the shadow's rounded
// clip (antialiased, as draw_inset_box_shadow clips) by a mask blit in its
// colour. Kept with the geometry it was made from, the device scale and the
// subpixel phase of the rectangle's device origin; pixel (0, 0) lies at
// floor(device origin).
struct InsetShadowMemo final : public RetainedDrawMemo, public LibraryAllocated {
public:
    Size size{};
    double corner_radius{};
    Point offset{};
    double blur_radius{};
    double spread{};
    SkScalar scale_x{};
    SkScalar scale_y{};
    SkScalar phase_x{};
    SkScalar phase_y{};
    sk_sp<SkImage> mask;
};

[[nodiscard]] inline bool inset_memo_matches(const InsetShadowMemo& memo, const Rect rect,
                                             const double corner_radius, const Point offset,
                                             const double blur_radius, const double spread, const SkMatrix& matrix,
                                             const SkScalar phase_x, const SkScalar phase_y) noexcept {
    const bool matches = memo.mask && memo.size == Size{rect.width, rect.height} &&
                         memo.corner_radius == corner_radius && memo.offset == offset &&
                         memo.blur_radius == blur_radius && memo.spread == spread &&
                         memo.scale_x == matrix.getScaleX() && memo.scale_y == matrix.getScaleY() &&
                         memo.phase_x == phase_x && memo.phase_y == phase_y;
    return matches;
}

// Shaping of one retained draw_text_utf8 command. Text and font are fixed by
// the command; the result also depends on which faces the engine holds.
struct ShapedTextMemo final : public RetainedDrawMemo, public LibraryAllocated {
public:
    std::weak_ptr<const bool> engine;
    std::uint64_t face_revision{};
    FontSpec font{};
    std::size_t text_bytes{};
    // The text's hash beside its length (N58), a quick refusal, and the
    // text itself, which a hit compares: two texts of one length and one
    // hash are told apart (audit 2026-12-20 Q24-005).
    std::size_t text_hash{};
    std::string text;
    text::ShapedText shaped;
    // ADR-004 coverage of the whole shaped run (no window) at one device
    // scale and phase; the glyph face's profile it was made under is in the
    // coverage (GlyphRunCoverage::profile_version). Empty when none was
    // made (a run too large to cover whole draws as it would without one).
    double coverage_scale{};
    std::int32_t coverage_phase{};
    text::GlyphRunCoverage coverage;
    // An alpha image borrowing coverage.pixels, for a draw that cannot
    // composite (Skia blends it, as draw_shaped_text's image); declared
    // after `coverage` so that it is released first. Null when coverage is
    // empty.
    sk_sp<SkImage> coverage_image;
};

// Whether `memo` holds the shaping of `text` in `font` by the engine whose
// identity is `engine`, at face revision `face_revision` (TextShapeEngine::face_revision).
[[nodiscard]] inline bool shaping_current(const ShapedTextMemo& memo, const std::shared_ptr<const bool>& engine,
                                          const std::uint64_t face_revision, const FontSpec font,
                                          const std::string_view text, const std::size_t text_hash) {
    const bool current = memo.engine.lock() == engine && memo.face_revision == face_revision && memo.font == font &&
                         memo.text_bytes == text.size() && memo.text_hash == text_hash &&
                         std::string_view(memo.text) == text;
    return current;
}

// Whether kept run coverage made at `kept_scale` and `kept_phase` serves a
// draw at `device_scale` and `phase_x`: it holds the whole run (one cut to a
// window may lack glyphs this draw shows) and was made under the glyph
// face's current profile (face_profile_version).
[[nodiscard]] inline bool run_coverage_fits(const text::GlyphRunCoverage& kept, const double kept_scale,
                                            const std::int32_t kept_phase, const double device_scale,
                                            const std::int32_t phase_x) noexcept {
    const bool fits = kept_scale == device_scale && kept_phase == phase_x && !kept.pixels.empty() &&
                      kept.outside_glyphs == 0U && kept.profile_version == text::face_profile_version;
    return fits;
}

// What a turned or rotated run's coverage depends on besides its shaping:
// the rasterizer call the draw makes (rasterize_turned with `degrees` and
// `scale`, or rasterize_transformed with the linear map), and the device
// origin's fraction in 64ths of a pixel (both calls place the run there and
// return coverage relative to the origin's whole pixel, so the coverage does
// not depend on the whole part).
struct OrientedRunKey final {
    bool turned_call{};
    double degrees{};
    double scale{};
    double xx{};
    double xy{};
    double yx{};
    double yy{};
    std::int64_t offset_x{};
    std::int64_t offset_y{};
};

[[nodiscard]] inline bool same_oriented_run(const OrientedRunKey& left, const OrientedRunKey& right) noexcept {
    const bool same = left.turned_call == right.turned_call && left.degrees == right.degrees &&
                      left.scale == right.scale && left.xx == right.xx && left.xy == right.xy &&
                      left.yx == right.yx && left.yy == right.yy && left.offset_x == right.offset_x &&
                      left.offset_y == right.offset_y;
    return same;
}

// Shaping and coverage of one retained turned (a quarter, TextOrientation)
// or rotated (any angle) run. The coverage is the whole run's (no window),
// for the key it was made for, relative to the device origin's whole pixel;
// the image borrows it for the draws Skia blends (a turned run always, a
// rotated one where the canvas cannot be composited).
struct OrientedTextMemo final : public RetainedDrawMemo, public LibraryAllocated {
public:
    std::weak_ptr<const bool> engine;
    std::uint64_t face_revision{};
    FontSpec font{};
    std::size_t text_bytes{};
    std::size_t text_hash{};
    // The text itself, compared on a hash hit (as ShapedTextMemo's).
    std::string text;
    TextOrientation orientation{TextOrientation::horizontal};
    double degrees{};
    text::ShapedText shaped;
    // The run's coverage and the key it was made for, once made.
    struct KeptCoverage final {
        OrientedRunKey key{};
        text::GlyphRunCoverage coverage;
    };
    std::optional<KeptCoverage> kept;
    // Declared after `kept`, whose coverage it borrows, so it is released first.
    sk_sp<SkImage> coverage_image;
};

// The coverage `memo` keeps for the run at `key`, or null when it keeps
// none or one made for another key.
[[nodiscard]] inline const text::GlyphRunCoverage* kept_coverage(const OrientedTextMemo& memo,
                                                                 const OrientedRunKey& key) noexcept {
    if (!memo.kept.has_value() || !same_oriented_run((*memo.kept).key, key)) {
        return nullptr;
    }
    return &(*memo.kept).coverage;
}

// Whether `memo` holds the shaping of this run (text, font, turn) by the
// engine whose identity is `engine`, at face revision `face_revision` (TextShapeEngine::face_revision).
[[nodiscard]] inline bool oriented_shaping_current(const OrientedTextMemo& memo,
                                                   const std::shared_ptr<const bool>& engine,
                                                   const std::uint64_t face_revision, const FontSpec font,
                                                   const std::string_view text, const std::size_t text_hash,
                                                   const TextOrientation orientation, const double degrees) {
    const bool current = memo.engine.lock() == engine && memo.face_revision == face_revision && memo.font == font &&
                         memo.text_bytes == text.size() && memo.text_hash == text_hash &&
                         std::string_view(memo.text) == text && memo.orientation == orientation && memo.degrees == degrees;
    return current;
}

// A part raster drawn as an image through a map the raster's direct
// composite cannot follow (a turning or scaling transform group: the
// control frame scale), as SkiaRaster's draw_part_image draws it: the image
// over the raster's pixels, or, where the map minifies it, the copy
// area-resampled to `extent` (`reduced`). Kept with the raster (held, so no
// other raster takes its address while the memo lives), the destination,
// the opacity and the target extent. `image` borrows the raster's pixels or
// owns the copy; `prepared` holds the same image for the executor's
// image_rect (stx_skia::kernels::PreparedImage), source its whole bounds,
// destination `destination`, linear sampling at `opacity`.
struct PartImageMemo final : public RetainedDrawMemo, public LibraryAllocated {
public:
    std::shared_ptr<const PartRaster> raster;
    Rect destination{};
    double opacity{};
    bool reduced{};
    DeviceExtent extent{};
    sk_sp<SkImage> image;
    stx_skia::kernels::PreparedImage prepared;
};

[[nodiscard]] inline bool part_image_memo_matches(const PartImageMemo& memo, const PartRaster& raster,
                                                  const Rect destination, const double opacity, const bool reduced,
                                                  const DeviceExtent extent) noexcept {
    const bool same_extent = !reduced || (memo.extent.width == extent.width && memo.extent.height == extent.height);
    const bool matches = memo.image && memo.raster.get() == &raster && memo.destination == destination &&
                         memo.opacity == opacity && memo.reduced == reduced && same_extent;
    return matches;
}

// The bake of a material a recording kept as a call (a draw_part_raster
// command with its material and no raster: window recordings keep
// materials so), made at the canvas's scale as draw_surface_material bakes
// it on every call: the material kernel's raster of the material as painted
// over `box`, grown by `outset`. Kept with the material (held, compared by
// identity at the draw), the box and the device scale. `raster` is null
// where the kernel refused the bake (the draw then paints the layers).
struct MaterialBakeMemo final : public RetainedDrawMemo, public LibraryAllocated {
public:
    std::shared_ptr<const SurfaceMaterial> material;
    Size box{};
    double scale{};
    double outset{};
    std::shared_ptr<const PartRaster> raster;
};

[[nodiscard]] inline bool material_bake_memo_matches(const MaterialBakeMemo& memo, const SurfaceMaterial& material,
                                                     const Size box, const double scale) noexcept {
    const bool matches = memo.material.get() == &material && memo.box == box && memo.scale == scale;
    return matches;
}

// The const accessors: the memo of each kind a cache holds, or null when it
// holds none or one of another kind. They read only; the pointer lives as
// long as the cache's memo is not replaced (by the preparer, between draws).
[[nodiscard]] inline const ShadowMaskMemo* shadow_mask_memo(const RetainedDrawCache& cache) noexcept {
    const ShadowMaskMemo* const memo = dynamic_cast<const ShadowMaskMemo*>(cache.memo.get());
    return memo;
}
[[nodiscard]] inline const GradientShaderMemo* gradient_shader_memo(const RetainedDrawCache& cache) noexcept {
    const GradientShaderMemo* const memo = dynamic_cast<const GradientShaderMemo*>(cache.memo.get());
    return memo;
}
[[nodiscard]] inline const InsetShadowMemo* inset_shadow_memo(const RetainedDrawCache& cache) noexcept {
    const InsetShadowMemo* const memo = dynamic_cast<const InsetShadowMemo*>(cache.memo.get());
    return memo;
}
[[nodiscard]] inline const ShapedTextMemo* shaped_text_memo(const RetainedDrawCache& cache) noexcept {
    const ShapedTextMemo* const memo = dynamic_cast<const ShapedTextMemo*>(cache.memo.get());
    return memo;
}
[[nodiscard]] inline const PartImageMemo* part_image_memo(const RetainedDrawCache& cache) noexcept {
    const PartImageMemo* const memo = dynamic_cast<const PartImageMemo*>(cache.memo.get());
    return memo;
}
[[nodiscard]] inline const MaterialBakeMemo* material_bake_memo(const RetainedDrawCache& cache) noexcept {
    const MaterialBakeMemo* const memo = dynamic_cast<const MaterialBakeMemo*>(cache.memo.get());
    return memo;
}
[[nodiscard]] inline const OrientedTextMemo* oriented_text_memo(const RetainedDrawCache& cache) noexcept {
    const OrientedTextMemo* const memo = dynamic_cast<const OrientedTextMemo*>(cache.memo.get());
    return memo;
}

} // namespace gui_forms::render
