#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_marks/paint_marks.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"
#include "gui_forms/types/scale_frame/scale_frame.hpp"
#include "gui_forms/typography.hpp"
#include "gui_forms/typography/shaping_workspace/shaping_workspace.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {

struct PaintGroupEffect;

class LiveSurface;
class PaintFramebuffer;
class PartRaster;
class PreparedTextLayout;
struct LayoutAuthority;
struct PreparedTextPaintResult;
struct SurfaceMaterial;

// A live-surface frame a painter drew from a control's paint
// (Painter::draw_live_surface): the surface and the generation drawn. The
// window reports it shown once the paint that drew it is presented
// (SurfaceRoot::notify_presented), as a host reports the frames it presents
// directly, so a producer's pacer hears of every frame shown, whichever way
// it reached the screen.
struct GUI_FORMS_API PaintedLiveFrame final {
    std::shared_ptr<LiveSurface> surface;
    std::uint64_t generation{};
};

// Renderer-derived data for one retained draw command, such as shaped text.
// The command's recording owns it: a Window creates it when a control
// records the command and releases it when that control's display chunk is
// rebuilt or retired. A renderer fills, validates and replaces the memo.
class GUI_FORMS_API RetainedDrawMemo {
public:
    virtual ~RetainedDrawMemo() = default;
};

struct GUI_FORMS_API RetainedDrawCache final {
    std::unique_ptr<RetainedDrawMemo> memo;
};

// How a paint group's image joins what lies beneath it, through the shared
// ADR-004 blend (detail::composite_part_raster):
// - source_over: premultiplied source-over;
// - plus (E7r): each premultiplied channel, alpha included, added to the
//   one beneath and clamped at 255. The engine's cross-fade draws a part's
//   old face at 1 - t and its new face in a plus group at t, inside one
//   isolated group, so that the two sum to one face.
// - multiply and screen (E9.6, CSS `mix-blend-mode`): CSS's separable
//   blend modes, composited as CSS composites them. With s and d the
//   premultiplied source and destination channels and αs and αd their
//   alphas, multiply gives s × (1 − αd) + d × (1 − αs) + s × d, screen
//   gives s + d − s × d, and both give alpha αs + αd − αs × αd. A theme
//   rule's `blend` property (blend_property) draws a part through one.
// - copy: the group's image replaces what lies beneath it within
//   the group's clipped bounds, transparent pixels included, as Porter-Duff
//   "source" does; a partly covered edge pixel keeps the rest of what lay
//   beneath. A window granted a non-opaque backdrop paints its backplane in
//   a copy group, so that its frame starts clear. Theme data never selects
//   it.
// - overlay, darken, lighten, color_dodge, color_burn, hard_light,
//   soft_light, difference and exclusion (capability review, owner
//   2026-11-16; CSS `mix-blend-mode`): the rest of CSS's separable blend
//   modes, composited as multiply is: each color channel
//   s × (1 − αd) + d × (1 − αs) + αs × αd × B(d / αd, s / αs), with B the
//   mode's function of the straight colors as Compositing and Blending
//   Level 1 defines it, and alpha αs + αd − αs × αd. They are appended
//   after copy so that recorded enumerators keep their values.
enum class PaintGroupComposite : std::uint8_t {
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

// The last enumerator of PaintGroupComposite, for range checks of recorded
// values.
inline constexpr PaintGroupComposite paint_group_composite_last = PaintGroupComposite::exclusion;

// A paint group (T2 plan, E7; owner, 2026-10-21: "there are other things that
// group layer may be needed for"): commands drawn as one image, then
// composited once.
// - `bounds`, in the current coordinates when the group begins, limits the
//   group. It is given up front so that a painter sizes its storage once:
//   nothing the group draws outside `bounds` (or outside the clip in force
//   at its beginning) is shown.
// - `opacity` in [0, 1] multiplies the group's whole image. Below 1 the group
//   is isolated: its commands draw into a transparent premultiplied image the
//   size of its clipped bounds, which is composited once at `opacity` by
//   `composite`, so overlapping commands never show through one another. At
//   1 (or above) the commands draw directly under clip_rect(bounds), which is
//   exactly what isolation would give for source-over. At 0 (or NaN) nothing
//   is drawn.
// - A group whose `composite` is not source-over, or that sets `isolated`,
//   is isolated at any opacity: a group holding a plus group must be, so
//   that the sum is formed before it meets what lies beneath. A painter
//   that cannot isolate (no storage) draws the group directly.
// - `effect`, when set,
//   filters and masks the group's image before it is composited
//   (PaintGroupEffect, declared in surface_material/paint_group_effect,
//   which this header does not include). A group with an effect is
//   isolated at any opacity, and its image reaches past `bounds` by the
//   effect's reach (paint_group_effect_reach): its commands are still
//   limited to `bounds`, and the blur spreads into the margin. An invalid
//   effect (valid_paint_group_effect) is ignored and counted as a group
//   refusal. Shared read-only: a recording keeps it alive.
struct GUI_FORMS_API PaintGroup final {
    Rect bounds{};
    double opacity{1.0};
    PaintGroupComposite composite{PaintGroupComposite::source_over};
    bool isolated{false};
    std::shared_ptr<const PaintGroupEffect> effect{};
};

// The deepest groups nest. A group begun
// deeper is refused by name: it draws without isolation (as clip_rect(bounds)
// under a save), and the refusal is counted.
inline constexpr std::size_t maximum_paint_group_depth = 4;

// A two-dimensional affine map (Painter::begin_transform): the point
// (x, y) goes to (xx * x + xy * y + dx, yx * x + yy * y + dy). The default
// is the identity.
struct GUI_FORMS_API PaintTransform final {
    double xx{1.0};
    double yx{0.0};
    double xy{0.0};
    double yy{1.0};
    double dx{0.0};
    double dy{0.0};

    [[nodiscard]] bool operator==(const PaintTransform& other) const noexcept {
        return xx == other.xx && yx == other.yx && xy == other.xy && yy == other.yy && dx == other.dx &&
               dy == other.dy;
    }
};

// The smallest |xx * yy - xy * yx| a transform group accepts: a map that
// flattens the plane, or nearly, has no usable inverse to clip by.
inline constexpr double minimum_paint_transform_determinant = 1.0e-6;
// The deepest transform groups nest. One begun deeper draws nothing, as
// does every group begun inside a group that draws nothing.
inline constexpr std::size_t maximum_paint_transform_depth = 8U;

// Whether `transform` is finite and its determinant at least
// minimum_paint_transform_determinant in size.
[[nodiscard]] GUI_FORMS_API bool valid_paint_transform(const PaintTransform& transform) noexcept;
// Whether `transform` only moves the plane (xx = yy = 1, xy = yx = 0).
[[nodiscard]] GUI_FORMS_API bool paint_transform_is_translation(const PaintTransform& transform) noexcept;
// Where `transform` takes `point`.
[[nodiscard]] GUI_FORMS_API Point transform_paint_point(const PaintTransform& transform, Point point) noexcept;
// The rectangle bounding `rect` mapped by `transform` (its four corners):
// the area a control damages for a transform group of bounds `rect`. An
// empty or non-finite rectangle, or a transform that is not valid, gives
// an empty rectangle.
[[nodiscard]] GUI_FORMS_API Rect transformed_paint_bounds(const PaintTransform& transform, Rect rect) noexcept;

// Four corners of a picture seen in perspective (Painter::draw_image_projected),
// in the painter's coordinates: where the source region's top-left,
// top-right, bottom-right and bottom-left corners land. A CSS 3D transform
// with perspective (rotateX, rotateY, translateZ) takes a flat box to such
// a quadrilateral, and the projective map between the region and these
// corners is the one that transform applies to the box's points.
struct GUI_FORMS_API PaintQuad final {
    Point top_left{};
    Point top_right{};
    Point bottom_right{};
    Point bottom_left{};

    [[nodiscard]] bool operator==(const PaintQuad& other) const noexcept {
        return top_left == other.top_left && top_right == other.top_right && bottom_right == other.bottom_right &&
               bottom_left == other.bottom_left;
    }
};

// The smallest area, in square logical units, a projected quadrilateral
// may have: one thinner than this (a picture seen edge on) draws nothing.
inline constexpr double minimum_paint_quad_area = 1.0e-3;

// Whether `quad` has finite corners, is convex, turns one way at every
// corner, and has at least minimum_paint_quad_area: the quadrilaterals a
// projective map of a rectangle reaches without passing through infinity.
[[nodiscard]] GUI_FORMS_API bool valid_paint_quad(const PaintQuad& quad) noexcept;
// The rectangle bounding `quad`'s corners; empty for a quad that is not
// valid_paint_quad.
[[nodiscard]] GUI_FORMS_API Rect paint_quad_bounds(const PaintQuad& quad) noexcept;
// The turn of `degrees` about `centre`, positive anticlockwise as seen on
// the surface, as Painter::draw_rotated_text_utf8 turns: (1, 0) about the
// origin goes to (cos, -sin). A non-finite input gives the identity.
[[nodiscard]] GUI_FORMS_API PaintTransform paint_rotation_about(Point centre, double degrees) noexcept;

// A transform group (Painter::begin_transform; owner, 2026-11-16: a scoped
// transform, never a free concatenation): `bounds`, in the group's content
// coordinates, limits what it draws; `transform` maps content coordinates
// into those in force where the group begins.
struct GUI_FORMS_API PaintTransformGroup final {
    Rect bounds{};
    PaintTransform transform{};
};

// The most cells Painter::fill_checker draws one by one.
inline constexpr std::size_t maximum_checker_cells = 65536U;
// The most marked squares the base Painter::fill_hatch fills one by one.
inline constexpr std::size_t maximum_hatch_squares = 65536U;

// Whether `focus` lies strictly inside the ellipse of `radii` (both
// positive) about `center`, as Painter::fill_focal_radial_gradient
// requires; false for radii that are not positive or a non-finite result.
[[nodiscard]] GUI_FORMS_API bool focus_inside_ellipse(Point center, Size radii, Point focus) noexcept;
// Whether the focal ellipse of focus_radius * `radii` about `focus` lies
// strictly inside the ellipse of `radii` about `center`: in the ellipse's
// unit circle, |focus| + focus_radius < 1 with focus_radius at least 0.
[[nodiscard]] GUI_FORMS_API bool focal_circle_inside_ellipse(Point center, Size radii, Point focus,
                                                             double focus_radius) noexcept;

// How draw_text_utf8_fitted shortens text that does not fit: cut it at
// the last code point that fits, or cut it so U+2026 fits after it.
enum class TextTrim : std::uint8_t { cut, ellipsis };

// One run of Painter::draw_text_runs: its baseline origin, its UTF-8 text
// (lent for the call) and its color.
struct GUI_FORMS_API TextRun final {
    Point origin{};
    std::string_view text{};
    Color color{};
};
// Where a line of text turned about its baseline start lies
// (Painter::draw_rotated_text_utf8). The run's box is its advance `width`
// along the baseline and its line box `ascent` above and `descent` below
// it; turned `degrees` anticlockwise as seen about `anchor`, the box's
// corners are anchor + s * (cos, -sin) + t * (sin, cos) for s in
// [0, width] and t in [-ascent, descent].
struct GUI_FORMS_API RotatedTextBox final {
    double width{};
    double ascent{};
    double descent{};
    double degrees{};
};
// The rectangle bounding the turned box placed at `anchor`: the area a
// control keeps inside its bounds (or its visual outsets) for the run, so
// its damage covers every pixel the run inks. Negative or non-finite
// extents, or a non-finite angle or anchor, give an empty rectangle at the
// anchor.
[[nodiscard]] GUI_FORMS_API Rect rotated_text_bounds(Point anchor, const RotatedTextBox& box) noexcept;
// The anchor that centers the turned box on `centre` (a label placed by
// its middle, such as an axis title along its edge). Non-finite input
// gives `centre`.
[[nodiscard]] GUI_FORMS_API Point rotated_text_anchor(Point centre, const RotatedTextBox& box) noexcept;

// What a painter knows of an image's alpha (Painter::image_draw_opacity, for
// the blend study, blend_study.hpp): whether every decoded pixel is opaque,
// and whether it draws the image as an opaque source (a copy, nothing beneath
// showing through) rather than blending it. A painter that does not know
// says neither.
struct GUI_FORMS_API ImageDrawOpacity final {
    bool pixels_opaque{};
    bool drawn_as_copy{};
};

namespace detail {
class DisplayChunk;
struct ClipShapeCoverage;
} // namespace detail

// What one item of a frame batch is (FrameBatchItem).
enum class FrameBatchItemKind : std::uint8_t {
    chunk,
    window_chunk,
    group_begin,
    group_end,
    paint_item,
};

// One item of a frame batch (the draw engine, D-3): fixed size, owning
// nothing. Items lie in drawing order.
// - A chunk item draws a control's display chunk: `chunk`, borrowed for
//   the call (the window holds it until draw_frame returns), placed by
//   `frame` (its origin and scale in the batch's coordinates) and drawn
//   within `clip` (the batch's coordinates), which is `local_clip` in the
//   chunk's own coordinates as the window computed it.
// - A window chunk item draws what the window draws itself (the backplane,
//   the model veil, the band): `chunk`, recorded in the batch's
//   coordinates with its own clips, replayed as it is.
// - A group's begin opens a paint group: `bounds`, `composite`, `isolated`
//   and FrameBatch::effects[`effect`] (none when `effect` is
//   no_frame_batch_effect), composited within `clip` when `clipped`.
//   `skip` is the index one past its end. Its end closes it.
// - A paint item (the window's plan, drawing plan sub-plan 2) draws item
//   `paint_index` of the chunk's paint list, placed and clipped as a chunk
//   item is; `level` is its level in the plan (items of one level do not
//   overlap). Consecutive paint items of one chunk under the
//   same frame and clip share one save and clip (a group or shaped clip
//   the list opens closes within the run).
inline constexpr std::uint32_t no_frame_batch_effect = 0xffffffffU;
struct GUI_FORMS_API FrameBatchItem final {
    FrameBatchItemKind kind{FrameBatchItemKind::chunk};
    bool clipped{};
    bool isolated{};
    PaintGroupComposite composite{PaintGroupComposite::source_over};
    std::uint32_t skip{};
    std::uint32_t effect{no_frame_batch_effect};
    std::uint32_t paint_index{0xffffffffU};
    std::uint32_t level{};
    const detail::DisplayChunk* chunk{};
    ScaleFrame frame{};
    Rect clip{};
    Rect local_clip{};
    Rect bounds{};
};

// What Generate did with a frame batch's paint items (drawing plan,
// sub-plans 10 and 12), added to by Painter::draw_frame when the batch
// lends it (FrameBatch::generated): the runs (a run is consecutive items of
// one kind in one level), legacy_items and legacy_commands (always zero
// since the legacy kind was removed; kept for the public layout), the runs
// sent to worker threads, and the items not drawn because the
// painter has no way to draw their kind (a coverage mask, a material
// raster with no raster). Then the routes the items
// took (the kernel lab's counters, and two of the three LEGACY_INVENTORY
// section 4.5 asks for; the third, a frame that took the transaction, is
// FrameDrawCounts::through_transaction): the items a raster's kernels
// drew, the items the default drew by replaying the recorded call they
// came from and the commands those replays issued, and the commands of
// window chunks the default replayed as recorded.
// A path its owner keeps alive and never changes: `path`'s spans borrow
// `owner`'s storage for as long as `owner` lives. A recording keeps the owner
// instead of copying the path (Painter::fill_shared_path), so one path
// serves every instance of it and every present (a drawing's geometry,
// DESIGN_OUTPUT_FIRST.md section 6). `owner` is null only for a path that is
// not shared, which the painter copies as it copies any path.
struct GUI_FORMS_API SharedPaintPath final {
    std::shared_ptr<const void> owner{};
    PaintPathView path{};
};

// A gradient's colors prepared by its producer (stx_svg's drawings sample
// them once when they are read): the stops' offsets and, for each span
// between two stops, ramp_steps + 1 premultiplied BGRA8 words sampled evenly
// across it (gradient_ramp_steps; one word for a single stop), in whatever
// interpolation space the producer chose. Borrowed from `owner`, which keeps
// them alive and unchanged.
inline constexpr std::uint32_t gradient_ramp_steps = 64U;
struct GUI_FORMS_API PreparedGradientRamp final {
    std::shared_ptr<const void> owner{};
    std::span<const float> offsets{};
    std::span<const std::uint32_t> samples{};
};

// Whether `ramp` is well formed: an owner, one to 64 offsets rising within
// 0 to 1, and gradient_ramp_steps + 1 samples a span (one for one offset).
[[nodiscard]] GUI_FORMS_API bool valid_prepared_gradient_ramp(const PreparedGradientRamp& ramp) noexcept;

enum class PreparedGradientKind : std::uint8_t { linear, radial, focal };

// A gradient fill with a prepared ramp (Painter::fill_prepared_gradient):
// over `rect`, linear from `start` to `end`; radial about `start` with
// `radii`; focal as fill_focal_radial_gradient, about `start` with `radii`
// from `focus`, or with `focus_radius` above 0 from the focal ellipse of
// focus_radius * `radii` about `focus` (SVG 2's fr: offset t on the ellipse
// of (focus_radius + t * (1 - focus_radius)) * `radii` centered at
// focus + t * (start - focus), the two-point conical gradient), which must
// lie strictly inside the end ellipse (focal_circle_inside_ellipse);
// `spread` beyond. `stops` are the same colors as plain stops (at most
// maximum_gradient_stops), for painters that draw from stops.
struct GUI_FORMS_API PreparedGradientFill final {
    PreparedGradientKind kind{PreparedGradientKind::linear};
    Rect rect{};
    Point start{};
    Point end{};
    Size radii{};
    Point focus{};
    double focus_radius{0.0};
    GradientSpreadMode spread{GradientSpreadMode::pad};
    std::span<const GradientStop> stops{};
    PreparedGradientRamp ramp{};
};

struct GUI_FORMS_API FrameGenerateCounts final {
    std::uint64_t runs{};
    std::uint64_t legacy_items{};
    std::uint64_t legacy_commands{};
    std::uint64_t runs_to_workers{};
    std::uint64_t dropped{};
    std::uint64_t kernel_items{};
    std::uint64_t by_call_items{};
    std::uint64_t by_call_commands{};
    std::uint64_t window_chunk_commands{};
};

// A whole frame's drawing (Painter::draw_frame): the items in drawing order,
// the group effects they name by index, the rectangles the frame paints and
// the device scale, all borrowed for the call. `stale` (one byte per item,
// zero on entry) is written by the call: 1 where a chunk item's prepared
// text was stale and drew nothing (the window then owes its control a
// description). Plain, owning nothing; the window that builds it owns every
// array and every chunk it names until the call returns.
struct GUI_FORMS_API FrameBatch final {
    std::span<const FrameBatchItem> items{};
    std::span<const std::shared_ptr<const PaintGroupEffect>> effects{};
    std::span<const Rect> rectangles{};
    double scale{1.0};
    std::span<std::uint8_t> stale{};
    // Borrowed for the call; null counts nothing.
    FrameGenerateCounts* generated{};
};

// What a painter would do with a paint group begun now, for a producer
// that draws another way where the group would not be drawn as given
// (VectorDrawing's masks and overlapping clips bake the group with their
// raster emitter instead, so no wrong picture is drawn silently):
// `effects`, whether the group would be isolated with its effect applied
// (false for a painter that cannot isolate, past maximum_paint_group_depth,
// and where the painter skips effects: under a turning map or a path
// clip); `raster_scale`, the display scale it composites part rasters at
// (draw_part_raster_scaled), 0 when it cannot. A recording answers for its
// replay as far as it knows it: its group depth and its raster scale. The
// base painter answers {false, 0}.
struct GUI_FORMS_API PaintGroupSupport final {
    bool effects{false};
    double raster_scale{0.0};
};

class GUI_FORMS_API Painter : public TextMetricsProvider {
public:
    virtual ~Painter() = default;
    // Paint groups (see PaintGroup). begin_group and end_group pair like save
    // and restore and nest like them, up to maximum_paint_group_depth: the
    // state in force at end_group (transform, clips, saves) must be the one
    // at its begin_group. Within a retained display chunk every group ends in
    // the chunk that begins it; the recorder refuses a chunk left unbalanced.
    // The recording and Skia painters isolate; each keeps one
    // reusable scratch image per nesting level, grown to the largest clipped
    // bounds it has met and released with the painter. The base
    // implementation is a minimal painter's fallback without isolation:
    // save() and clip_rect(bounds), then restore().
    virtual void begin_group(const PaintGroup& group);
    virtual void end_group();
    // What a group begun now would be drawn with (PaintGroupSupport).
    [[nodiscard]] virtual PaintGroupSupport group_support() const;
    // Transform groups (see PaintTransformGroup). Between begin_transform
    // and its end_transform, coordinates are the group's content
    // coordinates: a point p drawn there lands at transform(p) in the
    // coordinates in force at begin_transform. `bounds` limits the content
    // as clip_rect(bounds) under the map would, so everything the group
    // draws lies inside transformed_paint_bounds(transform, bounds) in the
    // enclosing coordinates: the rectangle a control damages for it. The
    // pair nests like save and restore, and inside and around paint groups
    // (each ends in the scope it began in), up to
    // maximum_paint_transform_depth; the saves inside must balance. A
    // transform that is not valid (valid_paint_transform), or a group begun
    // too deep, draws nothing until its end_transform.
    // Inside a group that does more than translate, text is shaped as
    // outside and its glyph outlines are rasterized under the map (no
    // picture of the upright run is turned); that rasterization is the seam
    // where glyphs from the STXlib face seat enter
    // (GlyphRunRasterizer::rasterize_transformed in the Skia painter). The
    // raster's own direct composites, which address device pixels (text
    // coverage, part rasters, isolated paint groups), give way to drawing
    // through the map; nothing new is blended.
    // The base implementation, a minimal painter's fallback, draws a
    // translation as save, translate and clip_rect(bounds), and any other
    // map as nothing (save and clip_rect of an empty rectangle);
    // end_transform restores. The recording and Skia painters draw every
    // valid map.
    virtual void begin_transform(const PaintTransformGroup& group);
    virtual void end_transform();
    // Native renderers preserve their fonts and drawing semantics offscreen.
    // Recording/headless painters explicitly report this facility unavailable.
    [[nodiscard]] virtual std::unique_ptr<PaintFramebuffer> create_framebuffer(
        Size logical_size, double scale);
    // Development surface: recording retains immutable storage; a compatible
    // backend stages pixels. Only the host's successful frame commit presents.
    [[nodiscard]] virtual PreparedTextPaintResult draw_prepared_text(
        const PreparedTextLayout& layout, const LayoutAuthority expected, const Point baseline, const Color color);

    virtual void save() = 0;
    virtual void restore() = 0;
    virtual void translate(Point offset) = 0;
    virtual void clip_rect(Rect rect) = 0;
    // Rich geometry has deterministic renderer-neutral fallbacks so a minimal
    // host stays coherent.  Recording and production raster painters override
    // these operations to preserve the authored material exactly.
    virtual void clip_rounded_rect(Rect rect, double radius);
    // Narrows the clip to `rect` with each corner rounded by its own radius
    // (EP-6: an effect clipped to its part's shape). The fallback rounds
    // every corner by the largest of the four, so it never shows more
    // than the exact clip at a corner.
    virtual void clip_rounded_rect_corners(Rect rect, PaintCornerRadii radii);
    // Narrows the clip to `path`'s interior under `rule`: every contour,
    // open ones closed by a straight segment, as fill_path fills them. Any
    // fill drawn under it (a gradient, a pattern, an image, text) then shows
    // in an arbitrary shape: a radial gradient in a star is clip_path, then
    // fill_radial_gradient over the path's bounds. The clip lasts until the
    // matching restore, as clip_rect's does. An invalid path
    // (valid_paint_path) or a rule outside the enumeration clips everything
    // away until that restore, so a refused clip never shows what it was to
    // hide. The base implementation clips to paint_path_bounds(path): a
    // minimal painter shows the path's bounding box, never more.
    virtual void clip_path(PaintPathView path, PolygonFillRule rule);
    // clip_path with the clip's coverage already made: a paint list's shaped
    // clip, rasterized when the list was written (detail::ClipShapeCoverage,
    // in the device space of a picture at `picture_scale` whose origin is the
    // painter's current origin). A painter may clip by that coverage rather
    // than rasterize the path again, where its device pixels follow the
    // picture's one for one, placing it on the nearest whole device pixel as
    // a part raster is placed. The default is clip_path(path, rule).
    virtual void clip_path_with_coverage(PaintPathView path, PolygonFillRule rule,
                                         const std::shared_ptr<const detail::ClipShapeCoverage>& coverage,
                                         double picture_scale);
    virtual void fill_rect(Rect rect, Color color) = 0;
    virtual void fill_rounded_rect(Rect rect, double radius, Color color);
    virtual void stroke_rect(Rect rect, Color color, double width) = 0;
    virtual void stroke_rounded_rect(Rect rect, double radius, Color color,
                                     double width);
    virtual void fill_linear_gradient(
        Rect rect, Point start, Point end,
        std::span<const GradientStop> stops);
    virtual void fill_linear_gradient_spread(
        Rect rect, Point start, Point end,
        std::span<const GradientStop> stops, GradientSpreadMode spread);
    virtual void fill_radial_gradient(
        Rect rect, Point center, Size radii,
        std::span<const GradientStop> stops);
    // fill_radial_gradient with `spread` outside the ellipse: `pad` keeps
    // the last stop's color, `repeat` starts the stops again at each
    // further radius (concentric rings, CSS repeating-radial-gradient), and
    // `reflect` runs them back and forth so the rings join without a seam.
    // A spread outside the enumeration draws nothing. The base
    // implementation draws as fill_radial_gradient (padded), as
    // fill_linear_gradient_spread's does.
    virtual void fill_radial_gradient_spread(
        Rect rect, Point center, Size radii,
        std::span<const GradientStop> stops, GradientSpreadMode spread);
    // A radial gradient whose stops start at `focus` instead of the center
    // (SVG's fx, fy; a highlight off the middle of a sphere): offset t lies
    // on the ellipse of radii t * `radii` centered at
    // focus + t * (center - focus), so 0 is the focus itself and 1 the
    // ellipse of `radii` about `center` (the HTML two-circle gradient from
    // a point to the ellipse), with `spread` beyond. `focus` must lie strictly inside
    // the ellipse; a focus on or outside it, an empty rectangle, radii that
    // are not positive, invalid stops or an unknown spread draw nothing.
    // The base implementation draws rings, each centered on its point along
    // the focus-to-centre line, padded as fill_radial_gradient's are.
    virtual void fill_focal_radial_gradient(
        Rect rect, Point center, Size radii, Point focus,
        std::span<const GradientStop> stops, GradientSpreadMode spread);
    // Drawn before the owning surface fill.  The shape body may therefore be
    // included by a fallback without changing the final composited result.
    virtual void draw_box_shadow(Rect rect, double corner_radius, Point offset,
                                 double blur_radius, double spread,
                                 Color color);
    // Replay of a retained draw_box_shadow. A renderer may keep the blurred
    // coverage in the cache; the default draws as draw_box_shadow.
    virtual void draw_retained_box_shadow(
        Rect rect, double corner_radius, Point offset, double blur_radius,
        double spread, Color color, const std::shared_ptr<RetainedDrawCache>& cache);
    // Drawn over the owning surface fill and clipped to its interior. The
    // source is the complement of a translated, spread-adjusted inner box, so
    // the recipe relaxes with live owner geometry rather than fixed traces.
    virtual void draw_inset_box_shadow(Rect rect, double corner_radius,
                                       Point offset, double blur_radius,
                                       double spread, Color color);
    virtual void draw_line(Point from, Point to, Color color, double width) = 0;
    // Batched marks (IMGUI_IMPLOT_STUDY P7). Each draws a whole caller-owned
    // span as one command: the painter reads the span during the call only
    // and allocates nothing per element; a recording copies the span once.
    // Invalid styles, and points or rectangles that are not finite where a
    // call says so, draw nothing. The base implementations are a minimal
    // painter's fallbacks built from draw_line, fill_rect and the other
    // primitives (solid strokes, square joins, no anti-aliasing of their
    // own); the recording and Skia painters draw them exactly.
    //
    // An open polyline through `points`, joined and capped by `style`. A
    // point whose coordinate is NaN breaks the line (a gap): each run of
    // finite points between breaks is stroked on its own, and a run of one
    // point draws nothing. An infinite coordinate is refused (the call draws
    // nothing).
    virtual void stroke_polyline(std::span<const Point> points, const StrokeStyle& style);
    // A closed polygon through `points` (at least 3, all finite), filled by
    // `rule`.
    virtual void fill_polygon(std::span<const Point> points, Color color, PolygonFillRule rule);
    // A curved path filled by `rule`: every
    // contour, open ones closed by a straight segment. An invalid path
    // (valid_paint_path) draws nothing. The base implementation flattens
    // the path at paint_path_flattening_tolerance into fixed storage
    // (maximum_fallback_path_points points, maximum_fallback_path_contours
    // contours; a longer path is drawn from its start) and fills the
    // contours together by scan rows, as fill_polygon's fallback does.
    virtual void fill_path(PaintPathView path, Color color, PolygonFillRule rule);
    // A curved path stroked with `style`'s width, joins, caps and dashes;
    // closed contours join at their start instead of capping. A trim
    // (StrokeStyle::trim) strokes only the sub-path trim_paint_path keeps at
    // stroke_trim_tolerance; every implementation cuts it with that core
    // function, so all painters stroke the same sub-path (a recording keeps
    // the whole path and the trim). An invalid path or style draws nothing. The base implementation flattens as
    // fill_path's does and strokes each contour as stroke_polyline's
    // fallback does (solid, no joins of its own).
    virtual void stroke_path(PaintPathView path, const StrokeStyle& style);
    // fill_path, stroke_path and clip_path of a shared path (SharedPaintPath):
    // drawn the same; a recording keeps the owner rather than a copy of the
    // path. The base implementations call the plain calls with the path.
    virtual void fill_shared_path(const SharedPaintPath& path, Color color, PolygonFillRule rule);
    virtual void stroke_shared_path(const SharedPaintPath& path, const StrokeStyle& style);
    virtual void clip_shared_path(const SharedPaintPath& path, PolygonFillRule rule);
    // A gradient whose ramp its producer prepared (PreparedGradientFill): a
    // recording keeps the ramp, and the frame's gradient kernel reads it
    // instead of sampling the stops. A ramp that is not
    // valid_prepared_gradient_ramp is ignored and the stops drawn. The base
    // implementation draws the stops with fill_linear_gradient_spread,
    // fill_radial_gradient_spread or fill_focal_radial_gradient.
    virtual void fill_prepared_gradient(const PreparedGradientFill& fill);
    // The area between two polylines sampled at the same positions (a
    // plot's shaded band, area or stacked area): `upper` and `lower` hold
    // the same count, at least 2, all finite; the band's outline runs along
    // `upper` and back along `lower`, filled nonzero. A constant baseline
    // is a `lower` of equal points.
    virtual void fill_band(std::span<const Point> upper, std::span<const Point> lower, Color color);
    // Each rectangle filled in one color (bars, histogram bins). Empty or
    // non-finite rectangles are skipped.
    virtual void fill_rects(std::span<const Rect> rects, Color color);
    // Each rectangle filled in its own color: `colors` holds one per
    // rectangle (heatmap cells drawn as rectangles). Mismatched counts draw
    // nothing.
    virtual void fill_rects_each(std::span<const Rect> rects, std::span<const Color> colors);
    // Independent segments with `style`'s caps and dashes and no joins
    // (error bars, stems, ticks, grid lines). Segments with a non-finite end
    // are skipped.
    virtual void stroke_segments(std::span<const PaintSegment> segments, const StrokeStyle& style);
    // A marker centered on each point (scatter, line markers, decorators).
    // Points with a non-finite coordinate are skipped.
    virtual void draw_markers(std::span<const Point> centers, const MarkerStyle& style);
    // A conic (sweep) gradient over `rect` (piece C9: a hue wheel): the
    // color at a point is the stops' color at the angle about `center`,
    // measured clockwise (y down) from `start_degrees` (0 along +x), one
    // full turn from offset 0 to offset 1. Stops as valid_gradient_stops
    // says; the base implementation fills 90 wedges in the stops' colors.
    virtual void fill_conic_gradient(Rect rect, Point center, double start_degrees,
                                     std::span<const GradientStop> stops);
    // `rect` filled with a checkerboard (piece C7). A cell narrower than one
    // unit, or a rectangle holding more than maximum_checker_cells cells,
    // fills the rectangle with the average of the two colors instead.
    virtual void fill_checker(Rect rect, const CheckerPattern& pattern);
    // The grid lines of `pattern` that cross `rect`, clipped to it (piece
    // C17). Refused patterns (valid_grid_pattern) draw nothing.
    virtual void fill_grid_pattern(Rect rect, const GridPattern& pattern);
    // `rect` filled with a hatch (paint_marks.hpp HatchPattern): `back`,
    // then the marked squares in `fore`. Refused patterns
    // (valid_hatch_pattern) draw nothing. The base implementation fills
    // the squares as rectangles (every edge snapped as fill_rect's are);
    // past maximum_hatch_squares marked squares it fills the rectangle
    // with the average of the two colors, as fill_checker does.
    virtual void fill_hatch(Rect rect, const HatchPattern& pattern);
    // A rounded rectangle with each corner rounded by its own radius
    // (piece C1; joined segments round only a row's outer ends). The base
    // implementation fills under clip_rounded_rect_corners; the stroke's
    // draws stroke_rounded_rect with the largest radius.
    virtual void fill_rounded_rect_corners(Rect rect, PaintCornerRadii radii, Color color);
    virtual void stroke_rounded_rect_corners(Rect rect, PaintCornerRadii radii, Color color, double width);
    virtual void draw_text_utf8(Point origin,
                                std::string_view text,
                                FontSpec font,
                                Color color) = 0;
    // Replay of a retained draw_text_utf8. The cache lives as long as the
    // recorded command; a renderer may keep shaped text there. The default
    // draws as draw_text_utf8 and leaves the cache untouched.
    virtual void draw_retained_text_utf8(
        Point origin, std::string_view text, FontSpec font, Color color,
        const std::shared_ptr<RetainedDrawCache>& cache);
    // One line of text turned a quarter about `origin` (see TextOrientation).
    // `origin` is the start of the baseline, as for draw_text_utf8; the run
    // advances up the surface (bottom_to_top) or down it (top_to_bottom), so
    // the measured width of the text becomes its height. `horizontal` draws
    // as draw_text_utf8. The base implementation is a minimal painter's
    // fallback that draws the run horizontally from `origin`, unturned; the
    // recording and Skia painters turn it.
    virtual void draw_turned_text_utf8(Point origin, std::string_view text, FontSpec font,
                                       Color color, TextOrientation orientation);
    // One line of glyph runs a provider shaped earlier (GlyphRunsView, as a
    // paragraph layout fills them), drawn at `origin` (the start of the
    // baseline, as for draw_text_utf8) in `font`'s size and color without
    // shaping again. A painter whose own engine shaped them, in its current
    // face table (view.source), draws exactly the pixels draw_text_utf8
    // draws for view.text; for any other source, or runs whose glyph
    // indices fall outside view.glyphs, it draws view.text with
    // draw_text_utf8. That fallback is the base implementation, which the
    // recording painter keeps (a recorded line is shaped again on replay);
    // the Skia painter draws the runs.
    virtual void draw_glyph_runs(Point origin, const GlyphRunsView& view, FontSpec font, Color color);
    // Many runs in one font (the flame graph demonstrator's F3), each at its
    // origin in its color, in order. The base implementation draws each
    // with draw_text_utf8; a renderer may share the font's setup across
    // them. Each run is as draw_text_utf8 would draw it.
    virtual void draw_text_runs(FontSpec font, std::span<const TextRun> runs);
    // The longest prefix of `text`, in whole code points, whose
    // measure_text_utf8 width is at most `max_width` (the flame graph
    // demonstrator's F2): its byte count. A binary search over byte lengths,
    // so about log2(bytes) measures; 0 when nothing fits or `max_width` is
    // not a finite non-negative number.
    [[nodiscard]] std::size_t fit_text_utf8(std::string_view text, FontSpec font, double max_width);
    // `text` at `origin`, shortened to `max_width` when it does not fit:
    // `trim` cut draws the fitted prefix, ellipsis the prefix that leaves
    // room for U+2026 and then U+2026. Returns the width drawn (0 when
    // nothing was). Trailing spaces before the ellipsis are dropped. Two
    // draw_text_utf8 calls at most, no allocation.
    double draw_text_utf8_fitted(Point origin, std::string_view text, FontSpec font, Color color, double max_width,
                                 TextTrim trim);
    // One line of text turned `degrees` about `anchor` (D5 ruling of
    // 2026-11-13: text at any angle). `anchor` is the start of the
    // baseline, as for draw_text_utf8, and stays where it is; the run turns
    // about it, positive degrees anticlockwise as seen on the surface (90
    // reads up it as TextOrientation::bottom_to_top does, -90 down it). The
    // run is shaped as draw_text_utf8 shapes it, in the same face, and its
    // glyph runs are rasterized under the turn (no picture of the
    // horizontal run is turned): the Skia painter draws them as STXlib's
    // turned text, whose turn (exact at quarter turns) rotated_text_bounds
    // and rotated_text_anchor also use. Its ink lies inside rotated_text_bounds of
    // its measured extent, which is what a control keeps inside the area it
    // damages. 0 draws as draw_text_utf8, the same pixels; a non-finite
    // angle draws nothing. The base implementation, a minimal painter's
    // fallback, draws the run horizontally from `anchor`, unturned; the
    // recording and Skia painters turn it.
    virtual void draw_rotated_text_utf8(Point anchor, std::string_view text, FontSpec font, Color color,
                                        double degrees);
    // draw_glyph_runs turned as draw_rotated_text_utf8 turns text: runs this
    // painter's engine shaped in its current face table (view.source) are
    // rasterized under the turn without shaping again, the pixels
    // draw_rotated_text_utf8 draws for view.text; any other runs are drawn
    // as view.text with draw_rotated_text_utf8. That fallback is the base
    // implementation and the recording painter's (a recorded line is
    // shaped again on replay); the Skia painter draws the runs.
    virtual void draw_rotated_glyph_runs(Point anchor, const GlyphRunsView& view, FontSpec font, Color color,
                                         double degrees);
    // Text controls need the same metrics used by the painter for caret hit
    // testing, selection geometry, and horizontal viewport maintenance.  The
    // renderer owns those metrics; controls must not guess a fixed glyph width.
    [[nodiscard]] virtual Size measure_text_utf8(std::string_view text,
                                                 FontSpec font) {
        std::size_t scalars{};
        for (const unsigned char byte : text) {
            if ((byte & 0xc0U) != 0x80U) {
                ++scalars;
            }
        }
        const double tracking = scalars > 1U
            ? static_cast<double>(scalars - 1U) * font.letter_spacing : 0.0;
        return {static_cast<double>(scalars) * font.size * 0.55 + tracking,
                font.size * 1.2};
    }
    [[nodiscard]] ResolvedTextLayout resolve_text_layout_utf8(
        std::string_view text, FontSpec font) override {
        ResolvedTextLayout result = estimate_text_layout_utf8(text, font);
        result.logical_size = measure_text_utf8(text, font);
        return result;
    }
    // Draws `image` over `destination`. Below 1x on either axis the CPU
    // renderer draws a copy resampled by pixel area (stxlib::conv's canon)
    // to the device size, cached by image content and size; at or above 1x
    // it draws the image directly with a linear filter.
    void draw_image(ImageId image, Rect destination) { draw_image(image, destination, 1.0); }
    virtual void draw_image(ImageId image,
                            Rect destination,
                            double opacity) = 0;
    // A live raster is a retained renderer-neutral resource whose producer may
    // publish independently of the UI dispatcher. Display lists retain the
    // resource and terminal renderers sample only its newest complete frame.
    void draw_live_surface(std::shared_ptr<LiveSurface> surface, Rect destination) {
        draw_live_surface(std::move(surface), destination, 1.0);
    }
    virtual void draw_live_surface(std::shared_ptr<LiveSurface> surface,
                                   Rect destination,
                                   double opacity);
    // Moves the frames draw_live_surface drew since the last call into
    // `drawn` (appended); the window takes them after each paint. The
    // default draws none.
    virtual void take_painted_live_frames(std::vector<PaintedLiveFrame>& drawn);
    // The part of `destination`, in the current coordinates, that the
    // newest frame of `surface` covers if drawn now by
    // draw_live_surface(surface, destination, opacity): the frame is
    // promised opaque by its producer (so solid), the opacity is one and
    // the transform a scale and translation (so it replaces: a copy), and
    // the pixels are whole device pixels inside `destination` with no
    // rounded, mask or path clip cutting holes. The window's batch asks it
    // at Gather every frame, and hides what lies wholly beneath. Empty when
    // the painter cannot promise it (the default). Reads only, and holds no
    // frame.
    [[nodiscard]] virtual Rect live_surface_cover(const std::shared_ptr<LiveSurface>& surface, Rect destination,
                                                  double opacity);
    // What this painter knows of `image`'s alpha as it would draw it now
    // (ImageDrawOpacity); the default knows nothing. Reads only.
    [[nodiscard]] virtual ImageDrawOpacity image_draw_opacity(ImageId image) const noexcept;
    // Composites one of the theme engine's part rasters (T2 plan, E2;
    // GIVEN A2-2 and C1-1). `origin` is the raster's top-left corner in
    // logical units; the painter places the raster's first pixel on the
    // device pixel nearest to it, one raster pixel per device pixel, so the
    // part is device-aligned and never resampled. `opacity` in [0, 1] is
    // the part's opacity, one multiplier on its whole composite. The blend
    // is the shared premultiplied source-over (detail::composite_part_raster)
    // under the current clip, so every host writes the same bytes.
    //
    // A raster made for another display scale than the painter's is not
    // drawn: the engine rasterizes a part for the scale it is shown at. The
    // base implementation draws nothing; the recording and Skia
    // painters override it. A null raster draws nothing.
    void draw_part_raster(const std::shared_ptr<const PartRaster>& raster, Point origin) {
        draw_part_raster(raster, origin, 1.0);
    }
    virtual void draw_part_raster(const std::shared_ptr<const PartRaster>& raster, Point origin,
                                  double opacity);
    // Composites a part raster shown at another size (E7r): the raster is
    // stretched over `destination`, in logical units, whose corners the
    // painter places on the device pixels nearest them. Each device pixel
    // samples the raster bilinearly through the same shared blend, so every
    // host writes the same bytes. The engine shows a part this way while its
    // presentational scale moves, and bakes it sharp at its size once the
    // scale rests. Otherwise as draw_part_raster; the base implementation
    // draws nothing.
    void draw_part_raster_scaled(const std::shared_ptr<const PartRaster>& raster, Rect destination) {
        draw_part_raster_scaled(raster, destination, 1.0);
    }
    virtual void draw_part_raster_scaled(const std::shared_ptr<const PartRaster>& raster, Rect destination,
                                         double opacity);
    // Draws a valid, unfinished `material` over `bounds`
    // (paint_surface_material calls it after its checks). Painters that can
    // composite part rasters draw it as one (stage T4, owner 2026-11-07: one
    // rasterizer): the theme engine's material kernel bakes it at the
    // painter's display scale and the raster goes on the device pixels
    // nearest the box grown by its outsets, so a material looks the same
    // whether a rule selects it as a part's face or a control paints it.
    // The base implementation, a minimal painter's fallback, draws its
    // layers as fills, strokes and shadows, in the kernel's order.
    virtual void draw_surface_material(Rect bounds, const SurfaceMaterial& material);
    // The replay of a material a recording baked: `raster`, made at the
    // recording's display scale, covers `bounds` grown by `outset` logical
    // units on every side. A painter at that scale composites it as
    // draw_part_raster does; one at another scale, or one that cannot
    // composite rasters, draws the material as draw_surface_material does.
    // The base implementation calls draw_surface_material.
    // `material` is shared read-only with the recording; null draws nothing.
    virtual void draw_baked_surface_material(Rect bounds, const std::shared_ptr<const SurfaceMaterial>& material,
                                             const std::shared_ptr<const PartRaster>& raster, double outset);
    // Source-region replay is the renderer-neutral primitive behind image
    // strips, texture fills, and nine-patch materials. `source` is expressed
    // in source-image pixels. Minimal painters may preserve coherence by
    // falling back to whole-image scaling; production painters override it.
    void draw_image_region(ImageId image, Rect source, Rect destination) {
        draw_image_region(image, source, destination, 1.0);
    }
    virtual void draw_image_region(ImageId image, Rect source,
                                   Rect destination,
                                   double opacity);
    void draw_image_region_sampled(ImageId image, Rect source, Rect destination, ImageSampling sampling) {
        draw_image_region_sampled(image, source, destination, sampling, 1.0);
    }
    virtual void draw_image_region_sampled(
        ImageId image, Rect source, Rect destination, ImageSampling sampling,
        double opacity);
    // The image's `source` region (source-image pixels) drawn through the
    // projective map that takes the region's corners to `corners`: a flat
    // picture turned in depth and seen in perspective. Sampled linearly with
    // antialiased edges, at `opacity`. Draws nothing for a quad that is not
    // valid_paint_quad, a region that is empty or leaves the image, or an
    // opacity that is not positive and finite. The recording painter keeps
    // it as one command whose reach is the quad's bounds; the CPU raster
    // draws it exactly. The base implementation, a minimal painter's
    // fallback, draws the region over the quad's bounding rectangle.
    virtual void draw_image_projected(ImageId image, Rect source, const PaintQuad& corners, double opacity);
    // One retained command regardless of repetition count. Production
    // painters realize the pattern exactly; the base implementation is a
    // bounded compatibility fallback for deliberately minimal hosts. The
    // first tile's top-left corner lies at `destination`'s; `wrap` says
    // what lies beyond it (ImagePatternWrap). The base implementation
    // draws `tile` (one image when the tiles exceed its bound), `clamp`
    // as the tile and its stretched edges, and `mirror` as `tile` (it
    // cannot flip an image: every tile shows unflipped).
    void fill_image_pattern(ImageId image, Size source_pixel_size, Rect destination, Size logical_tile_size) {
        fill_image_pattern(image, source_pixel_size, destination, logical_tile_size, ImagePatternWrap::tile, 1.0);
    }
    void fill_image_pattern(ImageId image, Size source_pixel_size, Rect destination, Size logical_tile_size,
                            ImagePatternWrap wrap) {
        fill_image_pattern(image, source_pixel_size, destination, logical_tile_size, wrap, 1.0);
    }
    virtual void fill_image_pattern(ImageId image, Size source_pixel_size,
                                    Rect destination, Size logical_tile_size,
                                    ImagePatternWrap wrap,
                                    double opacity);
    // Draws a whole frame (FrameBatch), in its items' order, and returns the
    // display commands replayed. The window hands every frame to this one
    // call; nothing else of the frame reaches the painter. A painter may
    // execute the batch as it chooses, provided the pixels are those of the
    // default: each chunk item under save, translate(origin) and
    // clip_rect(local_clip), then restore (under begin_transform and
    // end_transform at a scale other than 1); each window chunk drawn from
    // its list when it has one (its commands replayed only when it has
    // none); each group's begin as save, clip_rect(clip) and begin_group
    // (begin_group alone when not clipped); each end as end_group and
    // restore (end_group alone); each run of paint items of one chunk under
    // one save, translate and clip_rect as a chunk item (each kind drawn
    // by the painter's own calls in the chunk's coordinates). Items of one
    // level of the plan may be drawn in any order among themselves.
    // The items are borrowed for the call; the chunks they name are
    // immutable until it returns.
    virtual std::uint64_t draw_frame(const FrameBatch& batch);
    // Makes, ahead of drawing, the costly products a painter keeps with a
    // chunk's retained commands (in their RetainedDrawCache): `item` is a
    // frame batch's chunk item (the chunk and the frame that places it, as
    // draw_frame will draw it) and `device_scale` the device pixels per
    // logical unit of the frame it will be drawn in, so that each product is
    // made for the scale and subpixel phase it is drawn at. The window calls
    // it when a chunk is recorded, and again before a kept chunk is drawn
    // at another placement than the one it was prepared for. Draws never
    // make or replace a product: a command whose product is absent, or made
    // for another placement, draws as it would without one and keeps
    // nothing. The chunk is read only; its commands' caches are written.
    // Returns whether this painter keeps products: a window need not
    // prepare the chunk again for the same device scale, frame scale and
    // subpixel phase of its origin. The default does nothing and returns
    // false.
    virtual bool prepare_commands(const FrameBatchItem& item, double device_scale);
    // Replays of retained gradient fills (fill_linear_gradient_spread,
    // fill_radial_gradient_spread, and the padded calls): a painter may keep
    // the gradient's prepared form (its expanded stops and shader) in the
    // command's cache, made by prepare_commands. The defaults draw as
    // fill_linear_gradient or fill_radial_gradient when `spread` is pad, and
    // as the spread calls otherwise, leaving the cache untouched.
    virtual void fill_retained_linear_gradient(Rect rect, Point start, Point end,
                                               std::span<const GradientStop> stops, GradientSpreadMode spread,
                                               const std::shared_ptr<RetainedDrawCache>& cache);
    virtual void fill_retained_radial_gradient(Rect rect, Point center, Size radii,
                                               std::span<const GradientStop> stops, GradientSpreadMode spread,
                                               const std::shared_ptr<RetainedDrawCache>& cache);
    // Replay of a retained draw_inset_box_shadow: a painter may keep the
    // shadow's blurred coverage in the cache (prepare_commands). The default
    // draws as draw_inset_box_shadow.
    virtual void draw_retained_inset_box_shadow(Rect rect, double corner_radius, Point offset, double blur_radius,
                                                double spread, Color color,
                                                const std::shared_ptr<RetainedDrawCache>& cache);
    // Replay of retained text that may be turned: `degrees` other than 0
    // draws as draw_rotated_text_utf8, else an `orientation` other than
    // horizontal as draw_turned_text_utf8, else as draw_retained_text_utf8.
    // A painter may keep the run's shaping and coverage in the cache
    // (prepare_commands). The default draws those calls, leaving the cache
    // to draw_retained_text_utf8.
    virtual void draw_retained_oriented_text_utf8(Point origin, std::string_view text, FontSpec font, Color color,
                                                  TextOrientation orientation, double degrees,
                                                  const std::shared_ptr<RetainedDrawCache>& cache);
    // Replays of retained part raster draws: a painter may keep what drawing
    // the raster through the current map takes (an image resampled to the
    // device size, under a control frame scale) in the cache
    // (prepare_commands). The defaults draw as draw_part_raster and
    // draw_part_raster_scaled.
    virtual void draw_retained_part_raster(const std::shared_ptr<const PartRaster>& raster, Point origin,
                                           double opacity, const std::shared_ptr<RetainedDrawCache>& cache);
    virtual void draw_retained_part_raster_scaled(const std::shared_ptr<const PartRaster>& raster,
                                                  Rect destination, double opacity,
                                                  const std::shared_ptr<RetainedDrawCache>& cache);
    // Replay of a retained draw_baked_surface_material: a painter that must
    // bake the material itself (no raster, or one it cannot composite) may
    // keep that bake in the cache (prepare_commands). The default draws as
    // draw_baked_surface_material.
    virtual void draw_retained_baked_surface_material(Rect bounds,
                                                      const std::shared_ptr<const SurfaceMaterial>& material,
                                                      const std::shared_ptr<const PartRaster>& raster, double outset,
                                                      const std::shared_ptr<RetainedDrawCache>& cache);
};

} // namespace gui_forms
