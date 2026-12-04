#pragma once

#include "../chunk/display_chunk.hpp"
#include "../extent/display_extent.hpp"
#include "gui_forms/resources/image_registry/image_registry.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace gui_forms::detail {

class RecordingPainter final : public Painter {
public:
    explicit RecordingPainter(TextMetricsProvider* text_metrics = nullptr) noexcept {
        begin(text_metrics, std::nullopt);
    }
    // A recording to be replayed at `raster_scale`, the display scale its
    // window or snapshot draws at: draw_surface_material bakes a material
    // there as a part raster (material_raster.hpp). Without one it records
    // the material's layers.
    RecordingPainter(TextMetricsProvider* text_metrics, DeviceScale raster_scale) noexcept {
        begin(text_metrics, raster_scale);
    }
    void save() override;
    void restore() override;
    void translate(Point offset) override;
    void clip_rect(Rect rect) override;
    void clip_rounded_rect(Rect rect, double radius) override;
    void clip_rounded_rect_corners(Rect rect, PaintCornerRadii radii) override;
    // Recorded as given, like fill_path; the painter that replays it
    // validates the path and the rule.
    void clip_path(PaintPathView path, PolygonFillRule rule) override;
    void fill_rect(Rect rect, Color color) override;
    void fill_rounded_rect(Rect rect, double radius, Color color) override;
    void stroke_rect(Rect rect, Color color, double width) override;
    void stroke_rounded_rect(Rect rect, double radius, Color color,
                             double width) override;
    void fill_linear_gradient(Rect rect, Point start, Point end,
                              std::span<const GradientStop> stops) override;
    void fill_linear_gradient_spread(
        Rect rect, Point start, Point end,
        std::span<const GradientStop> stops,
        GradientSpreadMode spread) override;
    void fill_radial_gradient(Rect rect, Point center, Size radii,
                              std::span<const GradientStop> stops) override;
    // Throws std::invalid_argument for invalid stops or a spread outside
    // the enumeration, as fill_linear_gradient_spread does.
    void fill_radial_gradient_spread(Rect rect, Point center, Size radii,
                                     std::span<const GradientStop> stops,
                                     GradientSpreadMode spread) override;
    // Throws std::invalid_argument as fill_radial_gradient_spread does; the
    // focus and geometry are validated where it is drawn.
    void fill_focal_radial_gradient(Rect rect, Point center, Size radii, Point focus,
                                    std::span<const GradientStop> stops, GradientSpreadMode spread) override;
    void draw_box_shadow(Rect rect, double corner_radius, Point offset,
                         double blur_radius, double spread,
                         Color color) override;
    void draw_retained_box_shadow(Rect rect, double corner_radius, Point offset,
                                  double blur_radius, double spread, Color color,
                                  const std::shared_ptr<RetainedDrawCache>& cache) override;
    void draw_inset_box_shadow(Rect rect, double corner_radius, Point offset,
                               double blur_radius, double spread,
                               Color color) override;
    void draw_line(Point from, Point to, Color color, double width) override;
    // The batched marks and patterns record their spans verbatim, copied
    // once into the command's DisplayMarks; the painter that replays them
    // validates them. fill_conic_gradient throws std::invalid_argument for
    // invalid stops, as the other gradients do.
    void stroke_polyline(std::span<const Point> points, const StrokeStyle& style) override;
    void fill_polygon(std::span<const Point> points, Color color, PolygonFillRule rule) override;
    void fill_path(PaintPathView path, Color color, PolygonFillRule rule) override;
    void stroke_path(PaintPathView path, const StrokeStyle& style) override;
    void fill_band(std::span<const Point> upper, std::span<const Point> lower, Color color) override;
    void fill_rects(std::span<const Rect> rects, Color color) override;
    void fill_rects_each(std::span<const Rect> rects, std::span<const Color> colors) override;
    void stroke_segments(std::span<const PaintSegment> segments, const StrokeStyle& style) override;
    void draw_markers(std::span<const Point> centers, const MarkerStyle& style) override;
    void fill_conic_gradient(Rect rect, Point center, double start_degrees,
                             std::span<const GradientStop> stops) override;
    void fill_checker(Rect rect, const CheckerPattern& pattern) override;
    void fill_grid_pattern(Rect rect, const GridPattern& pattern) override;
    void fill_hatch(Rect rect, const HatchPattern& pattern) override;
    void fill_rounded_rect_corners(Rect rect, PaintCornerRadii radii, Color color) override;
    void stroke_rounded_rect_corners(Rect rect, PaintCornerRadii radii, Color color, double width) override;
    void draw_text_utf8(Point origin, std::string_view text,
                        FontSpec font, Color color) override;
    // Re-recording a retained command keeps its cache with the new copy.
    void draw_retained_text_utf8(Point origin, std::string_view text, FontSpec font,
                                 Color color, const std::shared_ptr<RetainedDrawCache>& cache) override;
    void draw_turned_text_utf8(Point origin, std::string_view text, FontSpec font, Color color,
                               TextOrientation orientation) override;
    // Recorded as a turned run (DisplayCommand::text_degrees); 0 records as
    // draw_text_utf8. draw_rotated_glyph_runs keeps Painter's (the line is
    // recorded as its text and shaped again on replay).
    void draw_rotated_text_utf8(Point anchor, std::string_view text, FontSpec font, Color color,
                                double degrees) override;
    [[nodiscard]] PreparedTextPaintResult draw_prepared_text(const PreparedTextLayout& layout,
        const LayoutAuthority expected, const Point baseline, const Color color) override;
    [[nodiscard]] Size measure_text_utf8(std::string_view text,
                                         FontSpec font) override;
    // Every measurement goes to the text metrics provider when there is one, so the
    // recording measures as that provider does; without one it estimates
    // and names itself.
    [[nodiscard]] std::uint64_t measurement_identity() const noexcept override {
        const std::uint64_t identity =
            state_.text_metrics != nullptr ? (*state_.text_metrics).measurement_identity() : metrics_identity();
        return identity;
    }
    [[nodiscard]] TextExtent measure_text_extent_utf8(
        std::string_view text, FontSpec font) override;
    [[nodiscard]] TextResolutionStatus fill_line_break_opportunities_utf8(
        std::string_view text, std::span<LineBreakOpportunity> opportunities) override;
    [[nodiscard]] TextResolutionStatus fill_cluster_advances_utf8(
        std::string_view text, FontSpec font, std::span<double> advances) override;
    // The workspace calls go to the provider the recording measures with;
    // draw_glyph_runs keeps Painter's (the line is recorded as its text).
    [[nodiscard]] std::unique_ptr<ShapingWorkspace> create_shaping_workspace() override;
    [[nodiscard]] TextExtent shape_in_workspace_utf8(ShapingWorkspace& workspace, std::string_view text,
                                                     FontSpec font) override;
    [[nodiscard]] ResolvedTextLayout resolve_text_layout_utf8(
        std::string_view text, FontSpec font) override;
    void draw_image(ImageId image, Rect destination, double opacity) override;
    void draw_live_surface(std::shared_ptr<LiveSurface> surface,
                           Rect destination, double opacity) override;
    void draw_part_raster(const std::shared_ptr<const PartRaster>& raster, Point origin,
                          double opacity) override;
    void draw_part_raster_scaled(const std::shared_ptr<const PartRaster>& raster, Rect destination,
                                 double opacity) override;
    // With a raster scale, records the material kernel's raster of
    // `material` (MaterialPainting::kernel) as draw_part_raster, at the box's
    // origin less the raster's outset; the k-th such raster reuses the
    // previous chunk's k-th (inherit_caches) when that one was baked from an
    // equal material over a box of the same size at the same scale. Else, or
    // where the bake is refused, records the layers.
    void draw_surface_material(Rect bounds, const SurfaceMaterial& material) override;
    // Records the baked material again as it was recorded, at any scale:
    // the replay that reads it decides.
    void draw_baked_surface_material(Rect bounds, const std::shared_ptr<const SurfaceMaterial>& material,
                                     const std::shared_ptr<const PartRaster>& raster, double outset) override;
    // The retained calls (K-2): recorded as the plain call records, the
    // caller's cache kept on the command.
    void fill_retained_linear_gradient(Rect rect, Point start, Point end, std::span<const GradientStop> stops,
                                       GradientSpreadMode spread,
                                       const std::shared_ptr<RetainedDrawCache>& cache) override;
    void fill_retained_radial_gradient(Rect rect, Point center, Size radii, std::span<const GradientStop> stops,
                                       GradientSpreadMode spread,
                                       const std::shared_ptr<RetainedDrawCache>& cache) override;
    void draw_retained_inset_box_shadow(Rect rect, double corner_radius, Point offset, double blur_radius,
                                        double spread, Color color,
                                        const std::shared_ptr<RetainedDrawCache>& cache) override;
    void draw_retained_oriented_text_utf8(Point origin, std::string_view text, FontSpec font, Color color,
                                          TextOrientation orientation, double degrees,
                                          const std::shared_ptr<RetainedDrawCache>& cache) override;
    void draw_retained_part_raster(const std::shared_ptr<const PartRaster>& raster, Point origin, double opacity,
                                   const std::shared_ptr<RetainedDrawCache>& cache) override;
    void draw_retained_part_raster_scaled(const std::shared_ptr<const PartRaster>& raster, Rect destination,
                                          double opacity, const std::shared_ptr<RetainedDrawCache>& cache) override;
    void draw_retained_baked_surface_material(Rect bounds, const std::shared_ptr<const SurfaceMaterial>& material,
                                              const std::shared_ptr<const PartRaster>& raster, double outset,
                                              const std::shared_ptr<RetainedDrawCache>& cache) override;
    // Records the group. One begun deeper than maximum_paint_group_depth is
    // refused by name: it is recorded as save() and clip_rect(bounds), drawn
    // without isolation, and counted in group_refusals(). end_group throws
    // std::logic_error without a group to end or when the saves inside the
    // group are unbalanced; finish() throws for a group left open.
    void begin_group(const PaintGroup& group) override;
    void end_group() override;
    [[nodiscard]] std::uint64_t group_refusals() const noexcept { return state_.group_refusals; }
    // Records the transform group. One that is not valid, begun deeper than
    // maximum_paint_transform_depth or inside one refused is recorded as
    // save and clip_rect of an empty rectangle (it draws nothing) and
    // counted in transform_refusals(). Inside a recorded group, origin()
    // is where the content origin lands (the map's dx and dy added).
    // end_transform throws std::logic_error without a transform group to
    // end, with a paint group still open inside it, or when the saves
    // inside are unbalanced; end_group throws likewise with a transform
    // group open inside it.
    void begin_transform(const PaintTransformGroup& group) override;
    void end_transform() override;
    [[nodiscard]] std::uint64_t transform_refusals() const noexcept { return state_.transform_refusals; }
    // Refuses, from now on, image draws (draw_image, the region draws and
    // fill_image_pattern) naming a nonzero identity `images` does not hold:
    // a stale one, whose generation a replace or patch advanced, or a
    // removed one. A refused draw records nothing and is counted in
    // stale_image_draws(); first_stale_image() is the first one refused.
    // `images` is borrowed and must outlive the recording (the window's
    // registry, for a control's paint). Without it nothing is refused.
    void refuse_stale_images(const ImageRegistry& images) noexcept { state_.images = &images; }
    [[nodiscard]] std::uint64_t stale_image_draws() const noexcept { return state_.stale_image_draws; }
    [[nodiscard]] ImageId first_stale_image() const noexcept { return state_.first_stale_image; }
    void draw_image_region(ImageId image, Rect source, Rect destination,
                           double opacity) override;
    void draw_image_region_sampled(ImageId image, Rect source,
                                   Rect destination, ImageSampling sampling,
                                   double opacity) override;
    void fill_image_pattern(ImageId image, Size source_pixel_size,
                            Rect destination, Size logical_tile_size,
                            ImagePatternWrap wrap, double opacity) override;

    [[nodiscard]] std::shared_ptr<const DisplayChunk> finish(
        std::uint64_t generation, PaintPlane plane, Rect logical_bounds);

    // Leaves the recorder as a fresh one made with `text_metrics` and
    // `raster_scale` would be (no commands, no inherited chunk, no saves,
    // clips, groups, covers or counts, no refused-image registry, materials
    // baked), keeping the capacity of its own storage (the three engines,
    // E-3: the describe engine owns one recorder for specifying and one for
    // presenting, reused for every control). The command list it holds is
    // cleared, not released: a lent list must be released first.
    void reset(TextMetricsProvider* text_metrics, DeviceScale raster_scale) noexcept;

    // Where the current coordinate origin lies in the recording control's
    // own coordinates: the sum of the translations in force (T2 E6, so that
    // the engine knows where a part it draws lands).
    [[nodiscard]] Point origin() const noexcept { return state_.origin; }

    // The folded state in force (K-1, DisplayCommand::state_offset and
    // state_clip): what the next command recorded will carry. A
    // specification's entry keeps it, so that its part is presented under
    // the state it was specified in.
    struct FoldedState final {
        Point offset{};
        Rect clip{};
        bool clipped{};
    };
    [[nodiscard]] FoldedState folded_state() const noexcept { return state_.fold; }
    // The state chain in force (K-1b, DisplayStateLink): what the next
    // command recorded will name, in this recording's chain table.
    [[nodiscard]] std::uint32_t state_chain() const noexcept { return state_.chain; }
    // Which form this recording writes (K-1b, DisplayChunk::folded): folded
    // unless a root with a live surface records (SurfaceRoot::
    // chunks_folded); set before the first command. A recording begins
    // folded.
    void set_folding(bool folded) noexcept { state_.folded = folded; }
    [[nodiscard]] bool folding() const noexcept { return state_.folded; }
    // An item piece's commands are folded relative to the state in force
    // where the piece opens (its entry keeps that state), so that a piece
    // kept at a new origin moves its own translations and clips, not the
    // ones around it: begin_relative_state starts such a stretch (the
    // folded state begins as none), end_relative_state ends it. Stretches
    // do not nest (item pieces do not).
    void begin_relative_state() noexcept;
    void end_relative_state() noexcept;

    // Records that the commands so far leave `rect` opaque, whatever lay
    // beneath: an opaque solid fill of it was just drawn. The chunk keeps
    // it (DisplayChunk::opaque_cover) only if the fill was drawn untranslated
    // and unclipped, outside any save and group, and no later group replaces
    // pixels (PaintGroupComposite::copy); anything else drawn after it
    // composites over it and leaves it opaque. Of two marks the larger is
    // kept.
    void mark_opaque_cover(Rect rect) noexcept;

    // Automatic covers (owner, 2026-12-01: do not paint what is covered).
    // When on, the opaque fills drawn at the recording's top level (no
    // save, clip, translation or group open; fill_rect, fill_rects and the
    // straight parts of fill_rounded_rect and fill_rounded_rect_corners,
    // whose bounds and corner are whole device pixels, at alpha 255) count
    // toward a cover: at finish, if one of them holds the
    // whole of the chunk's bounds, or the first
    // maximum_automatic_cover_fills of them tile it (every point of the
    // bounds inside one of them, and where two meet without one holding
    // both, the seam on a whole device pixel of the recording's scale), the
    // chunk is opaque over its bounds, as if mark_opaque_cover had been
    // called. Anything uncertain gives no cover: a tiling of more fills
    // than that, a translucent colour, a fill inside any scope, or a copy or
    // effect group, which may make what lies beneath show (begin_group).
    // Off by default: a control's recording is the one that turns it on
    // (SurfaceRoot, unless the theme declares the control clear).
    static constexpr std::size_t maximum_automatic_cover_fills = 16U;
    void set_automatic_cover(bool automatic) noexcept { state_.automatic_cover = automatic; }

    // Lets this recording keep the renderer caches of `previous`, the chunk
    // it replaces: the k-th horizontal text command recorded takes the cache
    // of the previous chunk's k-th horizontal text command when both draw
    // the same text in the same font, and the k-th box shadow takes the
    // previous k-th box shadow's cache when every parameter matches (and
    // the k-th material raster the previous k-th's raster, as
    // draw_surface_material says). A
    // control repainted every frame (an animation) then shapes and
    // rasterizes its unchanged text, and blurs its unchanged shadows, once
    // rather than every frame. Called before the first command; the
    // recording holds `previous` until it is destroyed. The two chunks share
    // a cache only on the window's UI thread, and the old chunk is retired
    // when this one replaces it.
    void inherit_caches(std::shared_ptr<const DisplayChunk> previous);

    // The specifying mode (structure refactor stage B, 2.3), used for a
    // control's specification run: the surface root lends the control's
    // retained command list for the run (adopt_commands) and takes it back
    // after (release_commands), so its capacity is reused; the commands
    // recorded so far (command_count) place each part entry the root stores
    // instead of painting. With deferred materials, draw_surface_material
    // records the call (the material as authored and its box, with no
    // raster) instead of baking it, so that the presenting recording bakes
    // it, or takes the previous chunk's raster by ordinal, when the run is
    // replayed as calls (replay_specified_command); deferred_materials()
    // counts those.
    void adopt_commands(DisplayCommandList& storage, DisplayStateLinks& links) noexcept;
    void release_commands(DisplayCommandList& storage, DisplayStateLinks& links) noexcept;
    [[nodiscard]] std::size_t command_count() const noexcept { return commands_.size(); }
    // Takes back a list release_commands gave out, its commands kept, while
    // this recording holds none (structure refactor stage C, 2.9: an item
    // piece's scope lends the recording the piece's own list and gives the
    // control's back after it); `storage` is left empty.
    void resume_commands(DisplayCommandList& storage, DisplayStateLinks& links) noexcept;
    // Whether `rect`, in the current coordinates, lies wholly inside the
    // clips in force (stage C, 2.9: a row specified wholly visible is not
    // clip-dependent). False when a clip's extent is not known (one set
    // inside a transform group).
    [[nodiscard]] bool inside_clips(Rect rect) const noexcept;
    void set_deferring_materials(bool deferring) noexcept { state_.deferring_materials = deferring; }
    [[nodiscard]] std::size_t deferred_materials() const noexcept { return state_.deferred_materials; }
    // Throws what finish would for a prepared text that failed to draw,
    // for a specification run whose recording is not finished.
    void require_prepared_text() const;

private:
    // The cache the command `recorded` may take from the previous chunk
    // (inherit_caches): the one of the previous command at `ordinal` in
    // `previous_indices` when it matches, else null. Advances `ordinal`.
    // Whether a draw of `image` is refused (refuse_stale_images), counting
    // it when it is.
    [[nodiscard]] bool refuses_image(ImageId image) noexcept;
    // `image`'s revision in the recorder's registry (DisplayCommand::
    // image_revision), or zero with none or for an image it does not hold.
    [[nodiscard]] std::uint64_t image_revision_of(ImageId image) const noexcept;
    [[nodiscard]] std::shared_ptr<RetainedDrawCache> inherited_cache(
        const DisplayCommand& recorded, const std::vector<std::size_t>& previous_indices,
        std::size_t& ordinal) const;
    // Gives `command` its cache (K-2): `caller`'s when it has one, else the
    // previous chunk's command's at the ordinal (inherited_cache), else a
    // new one; the ordinal counts the command either way.
    void give_cache(DisplayCommand& command, const std::vector<std::size_t>& previous_indices, std::size_t& ordinal,
                    const std::shared_ptr<RetainedDrawCache>& caller) const;

    // Notes an opaque fill of `rect` in `color` toward the automatic cover.
    void note_opaque_fill(Rect rect, Color color);
    // Notes the straight cross of a rounded fill of `rect` whose largest
    // corner is `corner`, when it is whole device pixels (note_opaque_fill).
    void note_rounded_cross(Rect rect, double corner, Color color);
    // The automatic cover of `bounds` the noted fills give, and whether it
    // has seams (DisplayChunk::opaque_cover_seamed).
    [[nodiscard]] bool automatic_cover_holds(Rect bounds, bool& seamed) const;
    // Each open paint or transform group's kind, the save depth at its
    // beginning and the origin before it, innermost last; `group_depth`
    // and `transform_depth` count the recorded (not refused) ones.
    enum class OpenScope : std::uint8_t { group, refused_group, transform, refused_transform };
    struct OpenGroup final {
        OpenScope kind{OpenScope::group};
        std::uint64_t save_depth{};
        Point origin{};
        // The begin's index in the command list (recorded scopes).
        std::size_t begin{};
    };
    // A shaped clip's scope open: the save depth it was issued at (the
    // restore leaving that depth ends it) and its begin's index.
    struct ShapedScope final {
        std::uint64_t save_depth{};
        std::size_t begin{};
    };
    // The clips in force as one rectangle in the recording control's
    // coordinates (inside_clips): whether any is set, whether one is of an
    // unknown extent, and the state each open save keeps.
    struct ClipState final {
        Rect bounds{};
        bool set{};
        bool unknown{};
    };
    // Narrows the clip state by `rect`, in the current coordinates.
    void note_clip(Rect rect) noexcept;
    // Writes the folded state in force into every command recorded since
    // the last state change (K-1): called before each change and at the
    // end, so that each command carries the state it was recorded in.
    void stamp_pending() noexcept;
    // Whether the folded clip in force cannot cut `command` (its reach,
    // placed, lies inside it); false where the reach is not known or the
    // command is a scope's begin or end or a live surface.
    [[nodiscard]] bool clip_cannot_cut(const DisplayCommand& command) noexcept;
    // Opens a scope's begin just recorded (the last command), counting it
    // against maximum_folded_scope_depth.
    void open_recorded_scope();
    // Appends a link of the state chain (a translate, or a clip_rect when
    // `is_clip`) extending the chain in force, its derived values the
    // folded state just updated; returns its index.
    [[nodiscard]] std::uint32_t append_link(bool is_clip, Point offset, Rect rect);
    // Records the end of every shaped clip opened at the save depth in
    // force after command `after` (a restore, a group's or a transform's
    // end, finish), innermost first, each named by its begin.
    void close_shaped_clips(std::size_t after);
    // The end command `operation` recorded for the scope begun at `begin`.
    void record_scope_end(DisplayOperation operation, std::size_t begin);

    // Everything one recording owns but its storage (E-3): value-
    // initialised whole when a recording begins (begin), so that a field
    // added here is reset with the rest and no second list is kept.
    struct State final {
        // inherit_caches: the replaced chunk, and how many horizontal text,
        // box-shadow and material commands this recording has recorded.
        std::shared_ptr<const DisplayChunk> previous{};
        std::size_t text_ordinal{};
        std::size_t shadow_ordinal{};
        std::size_t material_ordinal{};
        // K-2: the inset shadows, gradients, part images and materials kept
        // as calls recorded so far.
        std::size_t inset_ordinal{};
        std::size_t gradient_ordinal{};
        std::size_t part_image_ordinal{};
        std::size_t call_material_ordinal{};
        // The display scale draw_surface_material bakes at, or none.
        std::optional<DeviceScale> raster_scale{};
        std::uint64_t save_depth{};
        Point origin{};
        // A clip outside any save, which stays in force to the end.
        bool clipped{};
        std::optional<Rect> opaque_cover{};
        // Automatic covers (set_automatic_cover): whether they are on;
        // whether a group since may show what is beneath (none then); the
        // largest opaque fill drawn at the top level; whether there were
        // more fills than the limit.
        bool automatic_cover{};
        bool automatic_cover_refused{};
        std::optional<Rect> largest_opaque_fill{};
        bool opaque_fills_overflowed{};
        // Whether a rounded fill's cross was noted: its arcs need a
        // device-aligned placement (DisplayChunk::opaque_cover_seamed).
        bool rounded_fill_noted{};
        std::size_t group_depth{};
        std::uint64_t group_refusals{};
        std::size_t transform_depth{};
        std::size_t refused_transforms_open{};
        std::uint64_t transform_refusals{};
        // refuse_stale_images: the registry draws are checked against
        // (null: none are), the draws refused and the first one refused.
        const ImageRegistry* images{};
        std::uint64_t stale_image_draws{};
        ImageId first_stale_image{};
        ClipState clip{};
        TextMetricsProvider* text_metrics{};
        std::optional<PreparedTextStatus> prepared_failure{};
        // The specifying mode's materials kept as calls
        // (set_deferring_materials).
        bool deferring_materials{};
        std::size_t deferred_materials{};
        // The folded state in force (K-1): the translations and rectangle
        // clips since the recording began (inside a transform group or an
        // item piece, since it began), and the first command not yet
        // stamped with it; the scopes open (groups, transforms, shaped
        // clips).
        FoldedState fold{};
        // The chain in force (K-1b) and the form written.
        std::uint32_t chain{no_state_link};
        bool folded{true};
        std::size_t stamped{};
        std::size_t open_scopes{};
        // The folded state where the open relative stretch began
        // (begin_relative_state), when `relative_open`.
        FoldedState relative_saved{};
        std::uint32_t relative_chain{no_state_link};
        bool relative_open{};
        // For the chunk (DisplayChunk::state_commands, draws_live_surface,
        // draws_prepared_text): the state calls a replay issues (counted at
        // finish), and whether a live surface or a prepared text was drawn.
        std::size_t state_commands{};
        bool live_surface_drawn{};
        bool prepared_text_drawn{};
    };
    // The storage a recording fills and the next one reuses: cleared when a
    // recording begins, its capacity kept. clear() names every container
    // declared here, beside the declarations.
    struct Buffers final {
        // inherit_caches: the indices of the replaced chunk's horizontal
        // text, box-shadow and material commands in recording order.
        std::vector<std::size_t> previous_text{};
        std::vector<std::size_t> previous_shadows{};
        std::vector<std::size_t> previous_materials{};
        // K-2: the replaced chunk's inset shadows, gradients, part images
        // (part rasters without a material, scaled ones) and materials kept
        // as calls, in recording order.
        std::vector<std::size_t> previous_inset_shadows{};
        std::vector<std::size_t> previous_gradients{};
        std::vector<std::size_t> previous_part_images{};
        std::vector<std::size_t> previous_call_materials{};
        // The first top-level opaque fills, for an automatic cover's tiling.
        std::vector<Rect> opaque_fills{};
        // The extent walk's level stack (display_commands_extent).
        std::vector<DisplayExtentLevel> extent_levels{};
        std::vector<OpenGroup> open_groups{};
        // The origin and the clip state at each save in force.
        std::vector<Point> saved_origins{};
        std::vector<ClipState> saved_clips{};
        // The folded state at each save and at each open transform group.
        std::vector<FoldedState> saved_folds{};
        std::vector<FoldedState> transform_folds{};
        // The chain at each save and at each open transform group.
        std::vector<std::uint32_t> saved_chains{};
        std::vector<std::uint32_t> transform_chains{};
        // The shaped clips' scopes open, innermost last.
        std::vector<ShapedScope> shaped_scopes{};

        void clear() noexcept {
            previous_text.clear();
            previous_shadows.clear();
            previous_materials.clear();
            previous_inset_shadows.clear();
            previous_gradients.clear();
            previous_part_images.clear();
            previous_call_materials.clear();
            opaque_fills.clear();
            extent_levels.clear();
            open_groups.clear();
            saved_origins.clear();
            saved_clips.clear();
            saved_folds.clear();
            transform_folds.clear();
            saved_chains.clear();
            transform_chains.clear();
            shaped_scopes.clear();
        }
    };
    // Begins a recording: the state value-initialised with `text_metrics`
    // and `raster_scale`, the buffers and the command list cleared (the
    // constructors and reset come through here).
    void begin(TextMetricsProvider* text_metrics, std::optional<DeviceScale> raster_scale) noexcept;

    DisplayCommandList commands_;
    // The chains of the commands recorded (K-1b), handed to the chunk.
    DisplayStateLinks links_;
    State state_{};
    Buffers buffers_{};
};

} // namespace gui_forms::detail
