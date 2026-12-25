#pragma once

#include "gui_forms/detail/lifetime_attributes.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/presentation/presentation_types.hpp"

#include <stxlib/optional.hpp>
#include <stxlib/vector.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// Public, renderer-neutral names for the retained display operations exposed
// by visual inspection. These names describe GUI.Forms vocabulary; they never
// expose a Skia, AppKit, Win32, or other backend object.
enum class VisualPaintOperation : std::uint8_t {
    save,
    restore,
    translate,
    clip_rect,
    clip_rounded_rect,
    fill_rect,
    fill_rounded_rect,
    stroke_rect,
    stroke_rounded_rect,
    fill_linear_gradient,
    fill_linear_gradient_spread,
    fill_radial_gradient,
    draw_box_shadow,
    draw_inset_box_shadow,
    draw_line,
    draw_text,
    draw_image,
    draw_image_region,
    draw_image_region_sampled,
    fill_image_pattern,
    draw_live_surface,
    draw_part_raster,
    // A paint group: `rect` its bounds, `scalar` its opacity.
    begin_group,
    end_group,
    draw_prepared_text,
    // Batched marks and patterns (Painter::stroke_polyline and after).
    // `element_count` gives the batch's length; the elements themselves are
    // not copied into the snapshot.
    stroke_polyline,
    fill_polygon,
    fill_band,
    fill_rects,
    stroke_segments,
    draw_markers,
    fill_conic_gradient,
    fill_checker,
    fill_grid_pattern,
    fill_rounded_rect_corners,
    stroke_rounded_rect_corners,
    // Curved paths: `element_count` gives the path's point slots.
    fill_path,
    stroke_path,
    // A path clip: `rect` the path's bounds, `element_count` its point
    // slots.
    clip_path,
    // A radial gradient with its spread in `gradient_spread`.
    fill_radial_gradient_spread,
    // A hatch over `rect`.
    fill_hatch,
    // A focal radial gradient: the focus in `scalar` and
    // `secondary_scalar`.
    fill_focal_radial_gradient,
    // A transform group: `rect` its bounds in content coordinates.
    begin_transform,
    end_transform,
    // An image region in perspective (Painter::draw_image_projected):
    // `rect` the four corners' bounds, `first` and `second` the source
    // region's origin and size, `scalar` the opacity, `element_count` 4.
    draw_image_projected,
};

[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* visual_paint_operation_name(
    VisualPaintOperation operation) noexcept;
[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* paint_plane_name(PaintPlane plane) noexcept;
[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* font_role_name(FontRole role) noexcept;
[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* dock_style_name(DockStyle dock) noexcept;
[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* visual_status_name(
    ControlVisualStatus status) noexcept;

// One immutable, backend-neutral record from the last committed display chunk.
// Text is redacted by default at capture time; byte length and the resolved
// FontSpec remain available for visual diagnosis without copying application
// content into ordinary diagnostic payloads.
struct GUI_FORMS_API VisualPaintOperationSnapshot final {
    std::size_t command_index{};
    VisualPaintOperation operation{VisualPaintOperation::save};
    Point first{};
    Point second{};
    Rect rect{};
    Color color{};
    FontSpec font{};
    std::optional<ResolvedTextLayout> resolved_text;
    ImageId image{};
    double scalar{};
    double secondary_scalar{};
    double tertiary_scalar{};
    std::vector<GradientStop> gradient_stops;
    GradientSpreadMode gradient_spread{GradientSpreadMode::pad};
    ImagePatternWrap image_pattern_wrap{ImagePatternWrap::tile};
    ImageSampling image_sampling{ImageSampling::linear};
    std::size_t text_byte_count{};
    std::string text;
    // The reading direction of a draw_text operation.
    TextOrientation text_orientation{TextOrientation::horizontal};
    // A rotated run's turn in degrees (Painter::draw_rotated_text_utf8), or 0.
    double text_degrees{};
    // A batched mark's length: its points, rectangles, segments or markers
    // (a band counts its upper points); 0 for every other operation, whose
    // JSON leaves the field out.
    std::size_t element_count{};
    // A begin_group's effect (PaintGroup::effect), shared with the
    // recording; null otherwise, and the JSON leaves the field out.
    std::shared_ptr<const PaintGroupEffect> group_effect{};
};

struct GUI_FORMS_API VisualControlStateSnapshot final {
    bool visible{};
    bool layout_collapsed{};
    bool effectively_visible{};
    bool enabled{};
    bool effectively_enabled{};
    bool focusable{};
    bool focused{};
    bool focus_cue_visible{};
    bool hovered{};
    bool pressed{};
    bool pointer_captured{};
    bool hit_test_transparent{};
    bool window_active{};
    bool initializing{};
    ControlVisualStatus visual_status{ControlVisualStatus::normal};
};

struct GUI_FORMS_API VisualControlLayoutSnapshot final {
    Rect requested_bounds{};
    Rect arranged_bounds{};
    Rect absolute_bounds{};
    Rect client_rectangle{};
    Rect display_rectangle{};
    Rect child_viewport{};
    Rect visual_bounds{};
    Rect effective_clip{};
    Insets visual_outsets{};
    Insets margin{};
    Insets padding{};
    Size minimum_size{};
    Size maximum_size{};
    DockStyle dock{DockStyle::none};
    AnchorStyles anchor{AnchorStyles::none};
    bool auto_size{};
    bool clipped_by_ancestor{};
    bool fully_clipped{};
    std::size_t ancestor_clip_count{};
    LayoutTransactionState transaction{};
    // The visible-area guarantee's layout reasons (stage VA, section 10;
    // what MCP's inspect reads, MCP study 18.1): the scale the control is
    // seen at (its window frame's), the frame the window applies to its
    // children while it carries out a contain or cover, and the overflows
    // it owns now, as SurfaceRoot::overflow_records lists them. The JSON
    // writes them as "viewport" only when one differs from the default.
    double effective_scale{1.0};
    ScaleFrame content_frame{};
    stxlib::Vector<OverflowRecord> overflows{};
};

struct GUI_FORMS_API VisualControlInspection final {
    RuntimeId runtime_id{};
    std::string stable_id;
    stxlib::Optional<RuntimeId> parent_runtime_id;
    std::string parent_stable_id;
    std::size_t depth{};
    bool overlay_tree{};
    VisualControlLayoutSnapshot layout;
    VisualControlStateSnapshot state;
    Dirty dirty{Dirty::none};
    Dirty subtree_dirty{Dirty::none};
    PaintPlane paint_plane{PaintPlane::control};
    std::string theme_id;
    bool theme_override{};
    std::optional<SurfaceMaterial> authored_material;
    stxlib::Optional<DisplayChunkInfo> display_chunk;
    bool display_chunk_current{};
    std::size_t total_display_operations{};
    bool display_operations_truncated{};
    std::vector<VisualPaintOperationSnapshot> display_operations;
};

struct GUI_FORMS_API VisualInspectionOptions final {
    static constexpr std::size_t maximum_allowed_controls = 1'000'000U;
    static constexpr std::size_t maximum_allowed_operations_per_control = 16'384U;
    std::size_t maximum_controls{16'384U};
    std::size_t maximum_operations_per_control{512U};
    bool include_display_operations{true};
    bool include_text{false};
    bool include_resolved_text{true};
};

struct GUI_FORMS_API VisualInspectionSnapshot final {
    std::uint64_t content_revision{};
    std::uint64_t display_generation{};
    Size client_size{};
    double device_scale{1.0};
    double text_scale{1.0};
    bool high_contrast{};
    bool reduced_motion{};
    bool sound_enabled{true};
    // PresentationSettings::assistive_technology_active: the host says an
    // assistive technology reads the window.
    bool assistive_technology_active{};
    std::string theme_id;
    bool window_active{};
    bool window_occluded{};
    PaintLeaseSnapshot paint_lease;
    std::array<std::vector<Rect>, paint_plane_count> pending_damage;
    std::size_t total_controls{};
    bool controls_truncated{};
    std::vector<VisualControlInspection> controls;

    [[nodiscard]] const VisualControlInspection* find(
        std::string_view stable_id) const noexcept;
    [[nodiscard]] std::string to_json() const;
};

} // namespace gui_forms
