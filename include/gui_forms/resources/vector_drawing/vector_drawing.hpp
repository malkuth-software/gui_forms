#pragma once

// VectorDrawing: an SVG file read once into a flat drawing (stx's stx_svg,
// work/stx-svg/DESIGN.md) and played three ways (DESIGN_OUTPUT_FIRST.md,
// "three emitters"):
// - bake/rasterize: pixels at a size, premultiplied BGRA, for an image
//   resource, an import (Plan Paint) or a cached part raster;
// - role_coverage: one coverage mask per color role (each slot the file
//   leaves open), so a theme recolours an icon at present time without
//   baking it again;
// - paint: the drawing's paths, paints, clips, groups and masks through a
//   Painter, under its transform (masks and overlapping clips as groups'
//   vector masks, PaintGroupMask).
//
// Slots are the colors the file leaves open: `currentColor` and each CSS
// variable a paint names, `var(--accent, #3366cc)` being the role "accent"
// with that fallback (Q2(b)). VectorColours fills them; an unfilled slot
// takes the file's fallback.
//
// Reading is bounded (stx_svg's limits; `icon` reads take the far smaller
// icon limits) and refuses by name; content the reader does not draw (unsupported text,
// images, patterns, markers, filters, and masks it cannot hold) is skipped
// and counted (skipped_summary). No stx_svg type is public.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/engine_types/engine_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

class Painter;
class PartRaster;
class VectorDrawing;

namespace detail {
struct VectorDrawingState;
struct VectorDrawingAccess;
} // namespace detail

// One role's color.
struct GUI_FORMS_API VectorSlotColour final {
    std::string name{};
    Color color{};
};

// The colors a drawing is played in: `current_color` for currentColor,
// `slots` by role name; a role neither names takes the file's fallback.
struct GUI_FORMS_API VectorColours final {
    Color current_color{0U, 0U, 0U, 255U};
    std::vector<VectorSlotColour> slots{};
};

// What VectorDrawing::paint did besides the painter's own drawing: the
// groups it baked with the raster emitter because the painter would not
// draw them as given (a mask or overlapping clip it cannot isolate or say,
// a group past maximum_paint_group_depth), and the groups it could do
// neither for (a painter that composites no rasters, or a group too large
// to bake: drawn as the painter draws them, which may differ). A metric:
// a nonzero `unexpressed` names a picture that may be wrong.
struct GUI_FORMS_API VectorPaintReport final {
    std::size_t raster_fallbacks{};
    std::size_t unexpressed{};
};

// What a read gave: the drawing, or null and the refusal's name
// ("not_svg", "draws_exceeded", "xml at 3:14", ...).
struct GUI_FORMS_API VectorReadResult final {
    std::shared_ptr<const VectorDrawing> drawing{};
    std::string error{};
};

// One role's coverage (role_coverage): 0 to 255 per pixel, row by row.
struct GUI_FORMS_API VectorRoleCoverage final {
    std::string role{};
    std::vector<std::uint8_t> coverage{};
};

// The largest raster side a drawing bakes to.
inline constexpr std::uint32_t maximum_vector_raster_side = 8192U;

class GUI_FORMS_API VectorDrawing final {
public:
    // Reads an SVG file. Never throws for the file's content: a refusal is
    // the result's error.
    [[nodiscard]] static VectorReadResult read(std::span<const std::byte> svg, bool icon = false);

    // Select an id without the leading #, or leave it empty for all.
    // A supplied single font overrides family selection for this read
    // only. Otherwise use the active host's bundled faces, or the
    // embedded pack when no host has opened its fonts.
    [[nodiscard]] static VectorReadResult read_item(std::span<const std::byte> svg, std::string_view element,
                                                    std::span<const std::byte> font = {}, bool icon = false);

    VectorDrawing(const VectorDrawing&) = delete;
    VectorDrawing& operator=(const VectorDrawing&) = delete;
    // Shared as std::shared_ptr<const VectorDrawing>: never copied or moved.
    VectorDrawing(VectorDrawing&&) = delete;
    VectorDrawing& operator=(VectorDrawing&&) = delete;
    ~VectorDrawing() = default;

    // The intrinsic size in logical units (width and height, or the
    // viewBox's size).
    [[nodiscard]] Size intrinsic_size() const noexcept;
    // The roles the file leaves open, in first-use order ("currentColor"
    // among them when it paints with it).
    [[nodiscard]] std::vector<std::string> slot_names() const;
    // Whether anything was skipped, and what ("text x2, image x1").
    [[nodiscard]] bool skipped_content() const noexcept;
    [[nodiscard]] std::string skipped_summary() const;
    // Text can be outlined or skipped. Images and unsupported filter
    // effects count as skipped. Masks are drawn (the raster emitters exactly, the painter
    // through a group's vector mask, PaintGroupMask); a mask the drawing
    // cannot hold (stx_svg's Skipped::mask: one used inside its own
    // content, or content in bounding-box units on a group) draws unmasked
    // and counts as a filter here, as an effect the file asked for and
    // does not get.
    [[nodiscard]] bool has_text() const noexcept;
    [[nodiscard]] bool has_images() const noexcept;
    [[nodiscard]] bool has_filters() const noexcept;
    [[nodiscard]] std::size_t draw_count() const noexcept;

    // Emitter 3: the drawing fitted to `width` x `height` pixels by its
    // viewBox and preserveAspectRatio, into `pixels` (premultiplied BGRA,
    // rows of width * 4 bytes, at least width * height * 4 bytes; cleared
    // first). False, writing nothing, for a side of 0 or above
    // maximum_vector_raster_side or short storage.
    [[nodiscard]] bool rasterize(std::uint32_t width, std::uint32_t height, const VectorColours& colours,
                                 std::span<std::byte> pixels) const;
    // The same into a part raster for Painter::draw_part_raster; null for
    // an extent out of range.
    [[nodiscard]] std::shared_ptr<const PartRaster> bake(DeviceExtent extent, DeviceScale scale,
                                                         const VectorColours& colours) const;

    // Emitter 1: one mask per role (role_coverage()[i].role is a slot
    // name), each the coverage of what that role paints alone, and the
    // fixed-colour rest baked in `fixed` (premultiplied BGRA, may be left
    // empty when everything is a role). Meant for icons, whose roles do not
    // overlap; where they do, the masks lose the order between them.
    [[nodiscard]] std::vector<VectorRoleCoverage> role_coverage(std::uint32_t width, std::uint32_t height,
                                                                std::vector<std::byte>& fixed) const;

    // Emitter 2: the drawing through `painter`, fitted to `destination` by
    // its viewBox and preserveAspectRatio: paths with fill_path and
    // stroke_path, gradients with the gradient fills under clip_path, clips
    // with clip_path, opacity groups with begin_group. Skews and
    // non-uniform scales are applied to the points; a stroke's width
    // follows the map's area scale. Masks and overlapping clips go as
    // groups' vector masks; a group the painter would not draw as given
    // is baked by the raster emitter and drawn as a part raster
    // (VectorPaintReport).
    VectorPaintReport paint(Painter& painter, Rect destination, const VectorColours& colours) const;

private:
    friend struct detail::VectorDrawingAccess;
    explicit VectorDrawing(std::shared_ptr<const detail::VectorDrawingState> state) noexcept;

    std::shared_ptr<const detail::VectorDrawingState> state_{};
};

// A pack of named drawings (stx_svg's pack, DESIGN_OUTPUT_FIRST.md Q1 and
// Q7): drawings read from SVG once at build time (stx_svg_pack) and opened
// here with no SVG parse. The pack borrows its bytes, which must outlive it
// (a program's embedded array). Its drawings are copied out on request.
class GUI_FORMS_API VectorPack final {
public:
    // Validates `bytes` (every entry and drawing); null when they are not a
    // pack.
    [[nodiscard]] static std::shared_ptr<const VectorPack> open(std::span<const std::byte> bytes);

    VectorPack(const VectorPack&) = delete;
    VectorPack& operator=(const VectorPack&) = delete;
    // Shared as std::shared_ptr<const VectorPack>: never copied or moved.
    VectorPack(VectorPack&&) = delete;
    VectorPack& operator=(VectorPack&&) = delete;
    ~VectorPack() = default;

    [[nodiscard]] std::size_t size() const noexcept;
    // The name at `index` (sorted bytewise); empty past size().
    [[nodiscard]] std::string_view name(std::size_t index) const noexcept;
    // The drawing named `name`, or null.
    [[nodiscard]] std::shared_ptr<const VectorDrawing> drawing(std::string_view name) const;

private:
    struct State;
    explicit VectorPack(std::shared_ptr<const State> state) noexcept;

    std::shared_ptr<const State> state_{};
};

} // namespace gui_forms
