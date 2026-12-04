#include "paint_list_recording.hpp"

#include "paint_list_writer.hpp"

#include <cmath>
#include <cstdint>

// The recorder's half of the paint list (paint_list_recording.hpp).

namespace gui_forms::detail {
namespace {

// `rect` (logical) in the picture's device space.
[[nodiscard]] Rect device_rect(const Rect rect, const double scale) noexcept {
    const Rect scaled{rect.x * scale, rect.y * scale, rect.width * scale, rect.height * scale};
    return scaled;
}

} // namespace

void write_recorded_paint_list(const DisplayCommandList& commands, const bool folded, const PaintPlane plane,
                               const std::optional<Rect> extent, const double device_scale, Painter& measurer,
                               PaintList& list) {
    static_cast<void>(measurer);
    PaintListWriter writer(list, plane);
    if (commands.empty()) {
        static_cast<void>(writer.finish());
        return;
    }
    const double scale = std::isfinite(device_scale) && device_scale > 0.0 ? device_scale : 1.0;
    const Rect box = extent ? Rect::intersection(device_rect(*extent, scale), whole_paint_plane) : whole_paint_plane;
    LegacyPayload legacy{};
    legacy.first = 0U;
    legacy.end = static_cast<std::uint32_t>(commands.size());
    // The state at the first command: the folded form carries it; the
    // unfolded form starts from none (its state calls are in the range).
    if (folded) {
        const DisplayCommand& first = commands.front();
        legacy.state_offset = first.state_offset;
        legacy.state_clipped = first.state_clipped;
        legacy.state_clip = first.state_clipped ? first.state_clip : Rect{};
    }
    static_cast<void>(writer.emit_legacy(PaintPlacement{}, box, legacy));
    static_cast<void>(writer.finish());
}

} // namespace gui_forms::detail
