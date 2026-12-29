#pragma once

#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/resources.hpp"
#include "gui_forms/live_surface/frame/live_surface_frame.hpp"
#include "gui_forms/types/extent/extent.hpp"
#if defined(GUI_FORMS_PREPARED_TEXT)
#include "gui_forms/prepared_text.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/presentation/presentation_types.hpp"
#endif

#include "../../../core/resources/fonts/bundled_font_set.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace gui_forms::render {

// Ends stx_skia for the process (SkGraphics::Shutdown): frees its caches and
// singletons. Application::shutdown calls it once, after every SkiaRaster and
// every image or font registered through one is destroyed. Any later stx_skia
// use stops the program, unless restart_skia_library came between.
void shutdown_skia_library();

// Begins stx_skia again, directly after shutdown_skia_library
// (SkGraphics::Restart; at any other time it stops the program). For a guest
// module alone, which its host may use again without unloading it
// (src/host/guest/guest_module.cpp); Application::shutdown never calls it.
void restart_skia_library();

// What stx_skia's resource cache holds now (decoded images, mipmaps, blur
// masks; SkGraphics) and the most it may hold. In a fixed-region build the
// limit is a sixteenth of the block (SkiaRaster's constructor sets it):
// Skia's own default, 32 MiB, is half of a 64 MiB block.
struct SkiaCacheBytes final {
    std::size_t used{};
    std::size_t limit{};
};
[[nodiscard]] SkiaCacheBytes skia_cache_bytes() noexcept;

// Empties stx_skia's resource cache (SkGraphics::PurgeResourceCache): what
// the window manager's pressure hook gives back besides its own caches.
void purge_skia_caches() noexcept;

class SkiaRaster final : public Painter {
public:
    SkiaRaster();
    std::unique_ptr<PaintFramebuffer> create_framebuffer(Size logical_size, double scale) override;
    ~SkiaRaster() override;
    SkiaRaster(const SkiaRaster&) = delete;
    SkiaRaster& operator=(const SkiaRaster&) = delete;

    // Sizes the surface for `logical_size` at `scale`; true when it was
    // replaced. At an unchanged scale the replacement keeps the previous
    // surface's pixels in their top-left overlap and is clear elsewhere; at
    // a new scale it is clear (carried_on_resize says which).
    bool resize(Size logical_size, double scale);
    // Sizes the surface to `extent`'s device pixels exactly, at its scale;
    // the logical size is theirs over the scale (RasterExtent). A host that
    // holds its client area as device pixels (the X server's or Win32's
    // word) sizes the raster through this entry, so no logical size is
    // ceiled back to one more device pixel. Same result and same carrying
    // as resize(Size, double); false for an empty extent.
    bool resize(const detail::RasterExtent& extent);
    // Whether the current surface kept its predecessor's pixels when resize
    // replaced it: a host then repaints only what the resize exposed.
    [[nodiscard]] bool carried_on_resize() const noexcept;
    void begin_frame(const DamageRegion& damage);
    // Makes every pixel of the frame begun transparent, within its damage
    // clip: a raster reused for unrelated pictures (the Splash baker's) starts
    // each one clear, where an ordinary frame keeps what it does not repaint.
    void clear_transparent();
    void end_frame();
    // Intersects the current clip with damage's rectangles, rounded outward
    // to device pixels, so drawing touches those rectangles and not the span
    // between them. Bracket with save() and restore().
    void clip_damage(const DamageRegion& damage);
    // Applies a scroll copy (ScrollCopy) to the frame begun: moves the pixels
    // inside `clip` by `offset`, both logical and whole device pixels; pixels
    // that would come from outside the clip are left as they were. Call after
    // begin_frame or begin_prepared_frame and before painting the frame's
    // damage. False, changing nothing, when no frame surface is addressable
    // or the copy is not device-aligned; the caller then repaints the clip.
    [[nodiscard]] bool scroll_copy(Rect clip, Point offset);
#if defined(GUI_FORMS_PREPARED_TEXT)
    // Guarded host transaction. begin expands damage when a full repaint is
    // required; caller paints that updated region. Null receipts and exceptions
    // must abort. end_frame only restores canvas state, never publishes pixels.
    [[nodiscard]] PreparedTextStatus begin_prepared_frame(const Size logical_size,
        const double scale, DamageRegion& damage);
    // As begin_prepared_frame(Size, double), at `extent`'s device pixels
    // exactly (resize(const RasterExtent&)'s word): a host holding its
    // client area in device pixels (Win32, the X server) begins through it.
    [[nodiscard]] PreparedTextStatus begin_prepared_frame(const detail::RasterExtent& extent, DamageRegion& damage);
    [[nodiscard]] PreparedTextStatus commit_prepared_frame(const PaintReceipt receipt);
    void abort_prepared_frame() noexcept;
    [[nodiscard]] PaintReceipt prepared_front_receipt() const noexcept;
    [[nodiscard]] double prepared_front_scale() const noexcept;
    [[nodiscard]] bool prepared_front_matches(const Size logical_size, const double scale) const noexcept;
    [[nodiscard]] bool prepared_front_matches(const detail::RasterExtent& extent) const noexcept;
    [[nodiscard]] PreparedTextPaintResult draw_prepared_text(const PreparedTextLayout& layout,
        const LayoutAuthority expected, const Point baseline, const Color color) override;
#endif

    [[nodiscard]] bool register_typeface(FontRole role,
                                         std::uint16_t weight,
                                         bool italic,
                                         std::span<const std::byte> encoded);
    [[nodiscard]] bool register_fallback_typeface(
        std::uint16_t weight, bool italic,
        std::span<const std::byte> encoded);
    // Registers the bundled faces in gui_forms::detail::bundled_face_uses() order from `set`, borrowing its
    // sealed bytes (no copy), and keeps the set for as long as this raster lives. A fallback
    // with a coverage table is read from the set only when text first needs it. Returns false
    // if a required face is unavailable; optional faces that fail are left out, and faces
    // registered before a failure stay registered.
    [[nodiscard]] bool register_bundled_fonts(std::shared_ptr<gui_forms::detail::BundledFontSet> set);
    // Fonts an application supplies by path. Reads the whole file into a private copy shared
    // with the text shaper; false when the path is null, the file cannot be read, is empty or
    // is larger than 64 MiB.
    [[nodiscard]] bool register_typeface_file(
        FontRole role, std::uint16_t weight, bool italic, const char* path);
    [[nodiscard]] bool register_fallback_typeface_file(
        std::uint16_t weight, bool italic, const char* path);
    [[nodiscard]] bool synchronize_images(const ImageRegistry& registry);
    // Image patch runs synchronized by copying only their rectangle (D4).
    [[nodiscard]] std::uint64_t image_patches_applied() const noexcept;
    [[nodiscard]] const void* pixels() const noexcept;
    [[nodiscard]] std::size_t row_bytes() const noexcept;
    [[nodiscard]] std::uint32_t pixel_width() const noexcept;
    [[nodiscard]] std::uint32_t pixel_height() const noexcept;
    [[nodiscard]] std::size_t byte_size() const noexcept;
    // Encodes the presented (front) raster as a straight-alpha PNG.
    // Returns an empty vector when no front surface exists or encoding fails.
    // Private adapter seam for host frame capture; no Skia type escapes.
    [[nodiscard]] std::vector<std::byte> encode_png() const;

    void save() override;
    void restore() override;
    void translate(Point offset) override;
    void clip_rect(Rect rect) override;
    void clip_rounded_rect(Rect rect, double radius) override;
    void clip_rounded_rect_corners(Rect rect, PaintCornerRadii radii) override;
    // An antialiased Skia path clip for Skia's own draws, and for the
    // raster's own composites (text coverage, part rasters, isolated paint
    // groups) a coverage mask in device pixels (clip_mask.hpp, 1/256-pixel
    // fixed point) that the shared integer blend multiplies into its clip.
    // Nested path clips multiply their masks. Where no mask can describe the
    // clip (a perspective matrix, a turning transform group, a path too long
    // to flatten or beyond the mask's coordinate range) the composites give
    // way to Skia draws that follow the path: text draws its coverage mask
    // through Skia, a part raster draws as a Skia image (source-over at its
    // opacity), and under such a path clip a paint group that would isolate
    // draws directly, counted as a refusal (group_refusals).
    void clip_path(PaintPathView path, PolygonFillRule rule) override;
    // A paint list's kept clip coverage, where the canvas maps the picture's
    // device pixels to its own at the picture's scale (placed on the nearest
    // whole pixel, as a part raster is): the composites follow it as
    // their mask, and Skia's draws through it as a clip shader (its 8-bit
    // copy, wrapped once per coverage and kept while the list holds it), so
    // nothing is rasterised again. Elsewhere, or inside another path clip,
    // as clip_path.
    void clip_path_with_coverage(PaintPathView path, PolygonFillRule rule,
                                 const std::shared_ptr<const detail::ClipShapeCoverage>& coverage,
                                 double picture_scale) override;
    void fill_rect(Rect rect, Color color) override;
    void fill_rounded_rect(Rect rect, double radius, Color color) override;
    void stroke_rect(Rect rect, Color color, double width) override;
    void stroke_rounded_rect(Rect rect, double radius, Color color,
                             double width) override;
    void fill_linear_gradient(
        Rect rect, Point start, Point end,
        std::span<const GradientStop> stops) override;
    void fill_linear_gradient_spread(
        Rect rect, Point start, Point end,
        std::span<const GradientStop> stops,
        GradientSpreadMode spread) override;
    void fill_radial_gradient(
        Rect rect, Point center, Size radii,
        std::span<const GradientStop> stops) override;
    void fill_radial_gradient_spread(
        Rect rect, Point center, Size radii,
        std::span<const GradientStop> stops,
        GradientSpreadMode spread) override;
    // The kept shader where the cache holds one made for these stops,
    // geometry and spread (prepare_commands); else as the calls above.
    void fill_retained_linear_gradient(Rect rect, Point start, Point end, std::span<const GradientStop> stops,
                                       GradientSpreadMode spread,
                                       const std::shared_ptr<RetainedDrawCache>& cache) override;
    void fill_retained_radial_gradient(Rect rect, Point center, Size radii, std::span<const GradientStop> stops,
                                       GradientSpreadMode spread,
                                       const std::shared_ptr<RetainedDrawCache>& cache) override;
    void draw_box_shadow(Rect rect, double corner_radius, Point offset,
                         double blur_radius, double spread,
                         Color color) override;
    // Blurs a retained shadow's coverage once per device scale and subpixel
    // phase, then composites that mask with the shadow color.
    void draw_retained_box_shadow(Rect rect, double corner_radius, Point offset,
                                  double blur_radius, double spread, Color color,
                                  const std::shared_ptr<RetainedDrawCache>& cache) override;
    void draw_inset_box_shadow(Rect rect, double corner_radius, Point offset,
                               double blur_radius, double spread,
                               Color color) override;
    // A rounded hole's blurred complement kept per device scale and
    // subpixel phase (prepare_commands), drawn under the same rounded clip;
    // else as draw_inset_box_shadow.
    void draw_retained_inset_box_shadow(Rect rect, double corner_radius, Point offset, double blur_radius,
                                        double spread, Color color,
                                        const std::shared_ptr<RetainedDrawCache>& cache) override;
    void draw_line(Point from, Point to, Color color, double width) override;
    // The batched marks draw as one Skia path per call (markers: one path,
    // built once, placed at each centre), antialiased; strokes take the
    // style's joins, caps and dashes. fill_rects, fill_rects_each,
    // fill_checker and fill_grid_pattern keep the base implementations,
    // which draw through fill_rect and so snap every edge to device pixels.
    void stroke_polyline(std::span<const Point> points, const StrokeStyle& style) override;
    void fill_polygon(std::span<const Point> points, Color color, PolygonFillRule rule) override;
    // Curved paths as one Skia path each: the verbs drawn exactly (quads,
    // cubics and elliptical arcs, no flattening here), antialiased; a sweep
    // of a full turn is drawn as two half turns.
    void fill_path(PaintPathView path, Color color, PolygonFillRule rule) override;
    void stroke_path(PaintPathView path, const StrokeStyle& style) override;
    void fill_band(std::span<const Point> upper, std::span<const Point> lower, Color color) override;
    void stroke_segments(std::span<const PaintSegment> segments, const StrokeStyle& style) override;
    void draw_markers(std::span<const Point> centers, const MarkerStyle& style) override;
    // A sweep shader from the start angle through one full turn, over the
    // snapped rectangle.
    void fill_conic_gradient(Rect rect, Point center, double start_degrees,
                             std::span<const GradientStop> stops) override;
    // One hatch cell as an 8 x 8 tile (hatch_square_marked), repeated by a
    // nearest-sampled shader scaled to the cell and anchored at the
    // pattern's anchor, over the snapped rectangle.
    void fill_hatch(Rect rect, const HatchPattern& pattern) override;
    // A two-point conical shader from the focus (radius 0) to the unit
    // circle, drawn in the ellipse's own coordinates (the centre at the
    // origin, the radii scaled to 1) under a clip to the rectangle.
    void fill_focal_radial_gradient(Rect rect, Point center, Size radii, Point focus,
                                    std::span<const GradientStop> stops, GradientSpreadMode spread) override;
    // A focal fill with a focal circle (SVG 2's fr) as the two-point
    // conical shader from that circle; every other fill as the base's.
    void fill_prepared_gradient(const PreparedGradientFill& fill) override;
    // As fill_rounded_rect and stroke_rounded_rect, with each corner's
    // radius; a corner of radius 0 stays square on both sides of a stroke.
    void fill_rounded_rect_corners(Rect rect, PaintCornerRadii radii, Color color) override;
    void stroke_rounded_rect_corners(Rect rect, PaintCornerRadii radii, Color color, double width) override;
    void draw_text_utf8(Point origin,
                        std::string_view text,
                        FontSpec font,
                        Color color) override;
    // Shapes a retained command once and keeps the result in its cache until
    // this raster's registered faces change.
    void draw_retained_text_utf8(Point origin, std::string_view text, FontSpec font,
                                 Color color, const std::shared_ptr<RetainedDrawCache>& cache) override;
    // Turns the canvas a quarter about `origin` and draws the run through
    // the engine's general (unhinted) placement. No coverage is retained.
    void draw_turned_text_utf8(Point origin, std::string_view text, FontSpec font, Color color,
                               TextOrientation orientation) override;
    // Turned and rotated runs drawn from the coverage kept in the cache for
    // the draw's map and phase (prepare_commands); else as the calls they
    // replay.
    void draw_retained_oriented_text_utf8(Point origin, std::string_view text, FontSpec font_spec, Color color,
                                          TextOrientation orientation, double degrees,
                                          const std::shared_ptr<RetainedDrawCache>& cache) override;
    [[nodiscard]] Size measure_text_utf8(std::string_view text,
                                         FontSpec font) override;
    // Changes whenever the faces text is measured with change (a lazy face
    // opened, such as a fallback face fetched on demand): a control keeping
    // measurements keyed on it measures again.
    [[nodiscard]] std::uint64_t measurement_identity() const noexcept override;
    [[nodiscard]] ResolvedTextLayout resolve_text_layout_utf8(
        std::string_view text, FontSpec font) override;
    // Read from the kept layout (N56), with no copy of it.
    [[nodiscard]] TextExtent measure_text_extent_utf8(
        std::string_view text, FontSpec font_spec) override;
    [[nodiscard]] TextResolutionStatus fill_line_break_opportunities_utf8(
        std::string_view text, std::span<LineBreakOpportunity> opportunities) override;
    // From one shaping by the engine, not kept: a paragraph's shaping would
    // only crowd the lines' kept shapings out.
    [[nodiscard]] TextResolutionStatus fill_cluster_advances_utf8(
        std::string_view text, FontSpec font_spec, std::span<double> advances) override;
    // The engine's reusable workspace (no bounded registration needed), and
    // its shaping: shape_text's shaping, with resolve's extent, allocating
    // nothing once the workspace is reserved and the faces the text needs
    // are open. A workspace of another raster's engine is refused.
    [[nodiscard]] std::unique_ptr<ShapingWorkspace> create_shaping_workspace() override;
    [[nodiscard]] TextExtent shape_in_workspace_utf8(ShapingWorkspace& workspace, std::string_view text,
                                                     FontSpec font_spec) override;
    // Draws runs this raster's engine shaped in its current face table
    // through the same rasterization and compositing as draw_text_utf8
    // (the same pixels for the same glyphs); anything else as its text.
    void draw_glyph_runs(Point origin, const GlyphRunsView& view, FontSpec font_spec, Color color) override;
    // Rasterizes the shaped run under the turn and the canvas's linear part
    // (the engine's general, unhinted placement) and composites its coverage
    // with the shared rule, as draw_text_utf8 composites; where the canvas
    // pixels cannot be addressed, Skia blends the coverage as a mask. 0
    // draws as draw_text_utf8. No coverage is retained.
    void draw_rotated_text_utf8(Point anchor, std::string_view text, FontSpec font_spec, Color color,
                                double degrees) override;
    // Runs this raster's engine shaped, turned as draw_rotated_text_utf8
    // turns a run; anything else as its text.
    void draw_rotated_glyph_runs(Point anchor, const GlyphRunsView& view, FontSpec font_spec, Color color,
                                 double degrees) override;
    void draw_image(ImageId image, Rect destination, double opacity) override;
    void draw_live_surface(const std::shared_ptr<LiveSurface> surface,
                           const Rect destination, const double opacity) override;
    void take_painted_live_frames(std::vector<PaintedLiveFrame>& drawn) override;
    // The device pixels whose centres lie inside `destination`, when the
    // newest frame covers them (Painter::live_surface_cover): promised
    // opaque premultiplied BGRA, so solid; at opacity one under a scale and
    // translation, so draw_live_surface_frame replaces each of them from
    // the frame (a copy, or a source-mode draw without antialiasing); no
    // rounded, mask or path clip in force. A frame published between this
    // answer and the draw is drawn the same way unless the producer stated
    // it not promised opaque meanwhile; its publication repaints the
    // surface's area.
    [[nodiscard]] Rect live_surface_cover(const std::shared_ptr<LiveSurface>& surface, Rect destination,
                                          double opacity) override;
    // From the decode (ResourcePixelResult::every_pixel_opaque) and the
    // image's alpha type; an image not synchronized is unknown.
    [[nodiscard]] ImageDrawOpacity image_draw_opacity(ImageId image) const noexcept override;
    // Composites the raster into the canvas pixels with the shared blend
    // (detail::composite_part_raster) under the recorded clips, as text is
    // composited. Draws nothing when the canvas is not a plain scale and
    // translation at the raster's own scale, or its pixels cannot be
    // addressed.
    void draw_part_raster(const std::shared_ptr<const PartRaster>& raster, Point origin,
                          double opacity) override;
    // As draw_part_raster, stretched over `destination` (E7r scale motion).
    void draw_part_raster_scaled(const std::shared_ptr<const PartRaster>& raster, Rect destination,
                                 double opacity) override;
    // Where the composites give way (draw_part_image), the image kept in
    // the cache for this raster, destination, opacity and map
    // (prepare_commands); else as the calls above.
    void draw_retained_part_raster(const std::shared_ptr<const PartRaster>& raster, Point origin, double opacity,
                                   const std::shared_ptr<RetainedDrawCache>& cache) override;
    void draw_retained_part_raster_scaled(const std::shared_ptr<const PartRaster>& raster, Rect destination,
                                          double opacity, const std::shared_ptr<RetainedDrawCache>& cache) override;
    // The material kernel's raster of `material` (material_raster.hpp),
    // baked at the canvas's scale for this draw and composited as a part
    // raster; the layers where the canvas is rotated or skewed, its two
    // scales differ, the composites give way (a transform group that turns
    // or scales, a path clip no mask describes: the bake could not be
    // composited), or the kernel does not bake the material.
    void draw_surface_material(Rect bounds, const SurfaceMaterial& material) override;
    // The recorded raster where it was made at the canvas's scale, else as
    // draw_surface_material.
    void draw_baked_surface_material(Rect bounds, const std::shared_ptr<const SurfaceMaterial>& material,
                                     const std::shared_ptr<const PartRaster>& raster, double outset) override;
    // As draw_baked_surface_material, with the bake draw_surface_material
    // would make kept in the cache for the canvas's scale
    // (prepare_commands).
    void draw_retained_baked_surface_material(Rect bounds, const std::shared_ptr<const SurfaceMaterial>& material,
                                              const std::shared_ptr<const PartRaster>& raster, double outset,
                                              const std::shared_ptr<RetainedDrawCache>& cache) override;
    // Internal host seam: keep the coverage promise and sampled pixels in the
    // same read lease through rasterization, even during producer reconfigure.
    [[nodiscard]] bool draw_live_surface_frame(const LiveSurfaceFrame& frame,
                                               const Rect destination, const double opacity);
    void draw_image_region(ImageId image, Rect source, Rect destination,
                           double opacity) override;
    void draw_image_region_sampled(ImageId image, Rect source,
                                   Rect destination, ImageSampling sampling,
                                   double opacity) override;
    // Through the projective matrix that takes the region's corners to the
    // quad's (SkMatrix::setPolyToPoly), linear sampling, antialiased edges.
    void draw_image_projected(ImageId image, Rect source, const PaintQuad& corners, double opacity) override;
    void fill_image_pattern(ImageId image, Size source_pixel_size,
                            Rect destination, Size logical_tile_size,
                            ImagePatternWrap wrap, double opacity) override;
    // Paint groups (Painter::begin_group). An isolated group draws into its
    // level's scratch surface (premultiplied BGRA, grown to the largest
    // clipped bounds met and reused), then composites it once into the
    // parent canvas through the shared blend at the group's opacity, under
    // the clip in force when it began, as part rasters are composited.
    void begin_group(const PaintGroup& group) override;
    void end_group() override;
    // Isolated with its effect within maximum_paint_group_depth over a
    // canvas whose clips are recorded, neither path clipped nor turned;
    // rasters at the surface's scale.
    [[nodiscard]] PaintGroupSupport group_support() const override;
    // Paint groups drawn without isolation although they asked for it:
    // begun deeper than maximum_paint_group_depth, over a parent whose clips
    // or pixels are unknown, or whose isolation surface could not be
    // allocated. Each draws its content directly, clipped to its bounds,
    // without its opacity or composite.
    [[nodiscard]] std::uint64_t group_refusals() const noexcept;
    // The bytes the paint groups' isolation surfaces hold between frames:
    // each is sized to its group's device rectangle within the damage, and
    // end_frame lets go of one that no group of this frame needed, or that
    // is more than twice the largest that did.
    [[nodiscard]] std::uint64_t group_surface_bytes() const noexcept;
    // Path clips rasterised since the raster was made: each mask clip_path
    // makes (once per path, shared by the composites and Skia's draws), and
    // each path Skia's clip follows itself. A paint list's kept coverage
    // (clip_path_with_coverage) rasterises nothing.
    [[nodiscard]] std::uint64_t clip_rasterizations() const noexcept;
    // Transform groups (Painter::begin_transform). A translation is drawn as
    // translate(); any other valid map is concatenated onto the canvas
    // matrix under a save, and while it is in force the raster's direct
    // composites (text coverage, part rasters, isolated paint groups) give
    // way to Skia draws through the map: text through the transformed glyph
    // rasterizer, part rasters as images, first area-resampled down to the
    // map's minimum scale where the draw would minify them (rotation tier
    // 1, counted in transformed_resamples), and a paint group that asks for
    // isolation isolated in device pixels through the map, its image
    // composited by Skia under the map's clip and the group's bounds.
    void begin_transform(const PaintTransformGroup& group) override;
    void end_transform() override;
    // Transform groups refused: not valid, begun deeper than
    // maximum_paint_transform_depth or inside a refused one. Each drew
    // nothing.
    [[nodiscard]] std::uint64_t transform_refusals() const noexcept;
    // Part rasters area-resampled (stxlib::conv, canon) to the map's
    // minimum scale before a draw through a non-translating map.
    [[nodiscard]] std::uint64_t transformed_resamples() const noexcept;
    // Makes the products the chunk's retained commands keep (K-2: shaped
    // text and its coverage, shadow masks, and the rest each retained call
    // names) for the scale and phase the item places them at: the item is
    // replayed, as draw_frame's default replays it, into a painter that
    // draws nothing and fills each command's memo. Draws only read memos.
    // True for a chunk item prepared (false for a group item, a null chunk
    // or a scale that is not positive and finite).
    bool prepare_commands(const FrameBatchItem& item, double device_scale) override;
    // Generate (drawing plan, sub-plan 10): a batch holding paint items is
    // drawn with the kernels where they draw an item as placed, level by
    // level and the large levels on a thread pool, straight onto the frame
    // surface's pixels; the rest (group effects, kinds the
    // kernels do not draw) by Painter::draw_frame's default, in batch order
    // (render/frame/frame_generate). A batch with none, or drawn while a
    // group or transform is open or into a surface that cannot be
    // addressed, is drawn by the default whole.
    std::uint64_t draw_frame(const FrameBatch& batch) override;
    // That preparing painter, begun for a frame at `device_scale` with no
    // translation: the calls made on it fill their caches for drawing on
    // this raster under the same calls. Valid until the next call to this
    // or prepare_commands, and while the raster lives.
    [[nodiscard]] Painter& retained_preparer(double device_scale);
    // Retained draws that found their command's product absent or made for
    // another scale or phase, and drew as they would without it.
    [[nodiscard]] std::uint64_t retained_memo_misses() const noexcept;

private:
    // fill_focal_radial_gradient and the prepared focal fill, with its
    // focal circle.
    void fill_focal_circle(const PreparedGradientFill& fill);
    [[nodiscard]] bool apply_image_patch(const ImageResourceView& resource);
    // synchronize_images: the registry's encoded images among `ids` and
    // the named bundled images not held yet, decoded together on the frame
    // generator's workers before the walk.
    void decode_ahead(const ImageRegistry& registry, const std::vector<ImageId>& ids,
                      const std::vector<ImageId>& bundled);
    bool replace_surface(std::int32_t width, std::int32_t height, Size logical_size, double scale);
#if defined(GUI_FORMS_PREPARED_TEXT)
    // The prepared frame admitted (`status`): the route selected and the
    // frame begun at `logical_size` and `scale`.
    [[nodiscard]] PreparedTextStatus enter_prepared_frame(PreparedTextStatus status, Size logical_size, double scale,
                                                          DamageRegion& damage);
#endif
    friend struct SkiaLiveSurfaceTestAccess;
    friend struct SkiaCanvasTestAccess;
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool fail_next_live_image_{};
    // Tests only: fill_image_pattern always samples directly, so the kept
    // device tile can be compared with it; and the covers
    // live_surface_cover has promised.
    bool direct_patterns_{};
    std::uint64_t covers_promised_{};
    // The frames draw_live_surface drew since take_painted_live_frames.
    std::vector<PaintedLiveFrame> painted_live_frames_{};
    // stroke_path's trimmed sub-path (StrokeStyle::trim), cleared and
    // refilled by each trimmed stroke on the painting thread.
    PaintPath trimmed_stroke_{};
};

} // namespace gui_forms::render
