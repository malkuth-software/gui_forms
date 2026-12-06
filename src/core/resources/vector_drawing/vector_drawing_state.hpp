#pragma once

// The state behind a VectorDrawing (private to GUI.Forms Core): the stx_svg
// drawing in the block it owns, and each of its paths once more as
// GUI.Forms' PaintPath verbs and points (doubles), converted once per
// drawing so that every emitter borrows the same geometry. Shared
// read-only by every copy of the drawing's handle.

#include "gui_forms/resources/vector_drawing/vector_drawing.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"

#include "stx_svg/drawing.hpp"
#include "stx_svg/reader.hpp"

#include <memory>
#include <span>
#include <vector>

namespace gui_forms::detail {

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
};

struct VectorDrawingAccess final {
    // A drawing over `owned` (succeeded), its paths converted.
    [[nodiscard]] static std::shared_ptr<const VectorDrawing> make(stx_svg::OwnedDrawing owned);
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

// A slot's or a solid paint's colour under `colours` (straight).
[[nodiscard]] Color vector_slot_colour(const stx_svg::Drawing& drawing, std::uint32_t slot,
                                       const VectorColours& colours) noexcept;

} // namespace gui_forms::detail
