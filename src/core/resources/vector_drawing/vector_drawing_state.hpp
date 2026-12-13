#pragma once

// The state behind a VectorDrawing (private to GUI.Forms Core): the stx_svg
// drawing in the block it owns, and each of its paths once more as
// GUI.Forms' PaintPath verbs and points (doubles), converted once per
// drawing so that every emitter borrows the same geometry. Shared
// read-only by every copy of the drawing's handle.

#include "gui_forms/types/engine_types/engine_types.hpp"
#include "gui_forms/resources/vector_drawing/vector_drawing.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"

#include "stx_svg/drawing.hpp"
#include "stx_svg/reader.hpp"

#include <cstddef>
#include <memory>
#include <stxlib/threads.hpp>
#include <stxlib/vector.hpp>
#include <span>
#include <vector>

namespace gui_forms::detail {

// A group the painter emitter baked with the raster emitter (a painter that
// would not draw it as given), kept while the same draws, bounds, extent,
// scale and colours return.
struct VectorFallbackRaster final {
    std::size_t first{};
    std::size_t last{};
    Rect bounds{};
    DeviceExtent extent{};
    double scale{};
    VectorColours colours{};
    std::shared_ptr<const PartRaster> raster{};
};

// The most fallback rasters a drawing keeps; the oldest goes first.
inline constexpr std::size_t maximum_vector_fallback_rasters = 16U;

struct VectorDrawingState final {
    stx_svg::OwnedDrawing owned{};
    // Every path's verbs and points; path i is its stx_svg Path's runs.
    std::vector<PaintPathVerb> verbs{};
    std::vector<Point> points{};
    // Every gradient stop's offset, in the drawing's stop order, so that a
    // gradient's offsets and its prepared samples are both spans of state
    // the drawing owns (PreparedGradientRamp).
    std::vector<float> stop_offsets{};

    [[nodiscard]] const stx_svg::Drawing& drawing() const noexcept { return owned.drawing(); }
    [[nodiscard]] PaintPathView path(std::uint32_t index) const noexcept;
    // Gradient `index`'s stop offsets (empty for an index out of range).
    [[nodiscard]] std::span<const float> gradient_offsets(std::uint32_t index) const noexcept;

    // The fallback rasters (VectorFallbackRaster), shared by every paint of
    // the drawing on any thread: kept state behind a lock, not part of the
    // drawing's value.
    mutable stxlib::Mutex fallback_lock{};
    mutable std::vector<VectorFallbackRaster> fallbacks{};
    // Local path bounds, prepared only if a transform or gradient needs
    // them. Clip intersections and stroke expansion stay in the player.
    stxlib::Vector<Rect> bounds{};
    bool text_present{};
};

struct VectorDrawingAccess final {
    // A drawing over `owned` (succeeded), its paths converted.
    [[nodiscard]] static std::shared_ptr<const VectorDrawing> make(stx_svg::OwnedDrawing owned, bool text_present = false);
    [[nodiscard]] static const VectorDrawingState& state(const VectorDrawing& drawing) noexcept {
        return *drawing.state_;
    }
};

// The map from the drawing's user space into `destination` (frame_map
// placed at its origin), as six doubles x' = a x + c y + e, y' = b x + d y
// + f.
struct VectorMap final {
    double a{1.0};
    double b{0.0};
    double c{0.0};
    double d{1.0};
    double e{0.0};
    double f{0.0};
};

[[nodiscard]] VectorMap vector_map_of(const stx_svg::Map& map) noexcept;
[[nodiscard]] VectorMap vector_multiply(const VectorMap& second, const VectorMap& first) noexcept;
[[nodiscard]] Point vector_apply(const VectorMap& map, Point point) noexcept;
[[nodiscard]] double vector_area_scale(const VectorMap& map) noexcept;
[[nodiscard]] VectorMap vector_frame_map(const stx_svg::Frame& frame, Rect destination) noexcept;

// The draws [first, last] of `state`'s drawing (a group from its
// begin_group to its end_group, or one draw) baked by the raster emitter:
// user space through `frame` onto `extent` device pixels made at `scale`,
// the host's units (non-scaling strokes) through `host`. Null for an
// extent the raster emitter refuses.
[[nodiscard]] std::shared_ptr<const PartRaster> vector_bake_draws(const VectorDrawingState& state, std::size_t first,
                                                                  std::size_t last, const VectorMap& frame,
                                                                  const VectorMap& host, DeviceExtent extent,
                                                                  DeviceScale scale, const VectorColours& colours);

// A slot's or a solid paint's colour under `colours` (straight).
[[nodiscard]] Color vector_slot_colour(const stx_svg::Drawing& drawing, std::uint32_t slot,
                                       const VectorColours& colours) noexcept;

} // namespace gui_forms::detail
