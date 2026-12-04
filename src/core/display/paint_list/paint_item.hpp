#pragma once

// The item (drawing plan, sub-plan 1): what Production yields to
// Generation. A picture's list (paint_list.hpp) holds its items in drawing
// order, each a fixed-size record with no owning member; what an item
// draws (a colour, a raster, coverage, a shape, a range of recorded
// commands) is in the list's side table of its kind, at `payload`.
//
// Words as TERMS.md separates them:
// - solid: every pixel of the item's content has full alpha;
// - replaces: its write does not read the raster (solid, full opacity, full
//   coverage, no shaped clip);
// - covers: a pixel-aligned rectangle inside the box where it replaces
//   every pixel with no clip cutting holes.
// The writer (paint_list_writer.hpp) sets the three when it emits the item,
// from facts the emitter has; they stand as long as the item does.
//
// Coordinates: an item's box, clip and covers are in its picture's own
// device space, after the item's map (the picture is placed by the
// window's plan). Threads: a list is written on the root thread when its
// picture is described and read while it is drawn; it is never written
// while drawn.

#include "gui_forms/display/types/display_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace gui_forms::detail {

// What an item is (the plan's table of kinds).
enum class PaintItemKind : std::uint8_t {
    // Straight through: already pixels or coverage.
    fill,
    pixels,
    coverage,
    // Drawing: still to be generated.
    shape,
    gradient,
    shadow,
    glyphs,
    // Structure: the begin and end of a scope; the end names its begin.
    begin_group,
    end_group,
    begin_clip_shape,
    end_clip_shape,
    // Bridge: a range of the picture's recorded commands, drawn by today's
    // painter.
    legacy,
    // Placeholder: a live surface's box and plane, known to the window's
    // plan and never drawn through it (a chunk drawing a live surface is a
    // whole picture, its draw_live_surface drawn from the newest frame
    // where the batch reaches it). The item has no covers when written:
    // what the newest frame covers is asked at Gather
    // (Painter::live_surface_cover).
    live,
    count,
};

inline constexpr std::size_t paint_item_kind_count = static_cast<std::size_t>(PaintItemKind::count);

// A 2x3 affine map: x' = a x + c y + e, y' = b x + d y + f (usually a scale
// and a translation).
struct PaintMap final {
    double a{1.0};
    double b{};
    double c{};
    double d{1.0};
    double e{};
    double f{};

    [[nodiscard]] static constexpr PaintMap translation(double x, double y) noexcept {
        return PaintMap{1.0, 0.0, 0.0, 1.0, x, y};
    }
    [[nodiscard]] static constexpr PaintMap scale_translation(double scale, double x, double y) noexcept {
        return PaintMap{scale, 0.0, 0.0, scale, x, y};
    }
    // No rotation or skew: rectangles map to rectangles.
    [[nodiscard]] constexpr bool axis_aligned() const noexcept { return b == 0.0 && c == 0.0; }
    [[nodiscard]] bool finite() const noexcept {
        return std::isfinite(a) && std::isfinite(b) && std::isfinite(c) && std::isfinite(d) && std::isfinite(e) &&
               std::isfinite(f);
    }
    [[nodiscard]] constexpr Point apply(Point point) const noexcept {
        return Point{a * point.x + c * point.y + e, b * point.x + d * point.y + f};
    }
    // The bounding rectangle of `rect` mapped.
    [[nodiscard]] Rect bounds_of(Rect rect) const noexcept;

    friend constexpr bool operator==(const PaintMap& left, const PaintMap& right) noexcept {
        return left.a == right.a && left.b == right.b && left.c == right.c && left.d == right.d &&
               left.e == right.e && left.f == right.f;
    }
};

// No shaped clip around an item; no partner for an item outside a scope; no
// payload for an end item.
inline constexpr std::uint32_t no_paint_index = std::numeric_limits<std::uint32_t>::max();

// The item's flags (PaintItem::flags).
enum class PaintItemFlag : std::uint8_t {
    solid = 1U << 0U,
    replaces = 1U << 1U,
    has_covers = 1U << 2U,
};

struct PaintItem final {
    // Every pixel the item can read or write, after its clip (a group's box
    // includes its effect's reach); empty for an end item.
    Rect box{};
    // The rectangle clip it is drawn under.
    Rect clip{};
    // Where it replaces every pixel (PaintItemFlag::has_covers), pixel
    // aligned, inside the box.
    Rect covers{};
    PaintMap map{};
    // The index in the list's table of the item's kind; no_paint_index for
    // an end item.
    std::uint32_t payload{no_paint_index};
    // The begin_clip_shape item of the innermost shaped clip the item lies
    // under (the coverage it is drawn through), or no_paint_index.
    std::uint32_t clip_shape{no_paint_index};
    // A begin item: its end; an end item: its begin; else no_paint_index.
    std::uint32_t partner{no_paint_index};
    PaintItemKind kind{PaintItemKind::legacy};
    PaintPlane plane{PaintPlane::control};
    std::uint8_t flags{};

    [[nodiscard]] constexpr bool solid() const noexcept {
        return (flags & static_cast<std::uint8_t>(PaintItemFlag::solid)) != 0U;
    }
    [[nodiscard]] constexpr bool replaces() const noexcept {
        return (flags & static_cast<std::uint8_t>(PaintItemFlag::replaces)) != 0U;
    }
    [[nodiscard]] constexpr bool has_covers() const noexcept {
        return (flags & static_cast<std::uint8_t>(PaintItemFlag::has_covers)) != 0U;
    }
};

static_assert(std::is_trivially_copyable_v<PaintItem>, "an item owns nothing: its payload tables do");
static_assert(std::is_trivially_destructible_v<PaintItem>, "an item owns nothing: its payload tables do");

} // namespace gui_forms::detail
