#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/surface_material/material_fill_layer/material_fill_layer.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gui_forms {

// A CSS gradient as a theme wrote it (T3 P6b, CSS_COVERAGE section 1): its
// geometry and stop positions may depend on the part's box, as CSS's do,
// and are resolved into a MaterialFillLayer for one box at a time. A
// gradient whose layer is the same for every box
// (authored_gradient_fixed) is resolved once when the theme compiles; the
// others are resolved when the material is assembled for a part.

// A length along one axis of the part's box: `fraction` of the box's
// extent on that axis plus `units` logical units, as CSS's
// <length-percentage> (a percentage, a length, or the calc() of both).
struct GUI_FORMS_API BoxLength final {
    double fraction{};
    double units{};

    friend constexpr bool operator==(BoxLength left, BoxLength right) noexcept {
        return left.fraction == right.fraction && left.units == right.units;
    }
};

// A linear gradient's `to <corner>`, whose angle depends on the box's
// proportions; `none` for an angle or a side.
enum class GradientCorner : std::uint8_t { none, top_left, top_right, bottom_right, bottom_left };

// A radial gradient's size: CSS's <radial-extent> keywords, or `lengths`,
// the radii as written.
enum class RadialExtent : std::uint8_t { lengths, closest_side, farthest_side, closest_corner, farthest_corner };

// How a gradient mixes its colours between two stops: CSS Color 4's
// <color-interpolation-method>, written first in the gradient's
// configuration (`linear-gradient(to bottom in srgb, ...)`):
// - linear_light (`in srgb-linear`, the default): premultiplied in linear
//   light, as every GUI.Forms gradient mixes (linear_light.hpp);
// - srgb (`in srgb`): premultiplied on the sRGB-encoded values, as CSS
//   mixes by default. The engine draws every gradient in linear light, so
//   such a gradient is resolved into stops that do (resolve_authored_gradient):
//   between each pair of written stops, the fewest stops, cut on the sRGB
//   ramp, whose linear-light ramp stays within one level of it. It is done
//   when the layer is resolved, never per frame.
enum class GradientInterpolation : std::uint8_t { linear_light, srgb };

// The most a resolved sRGB-mixed ramp's linear-light ramp strays from it,
// on any premultiplied channel, in 8-bit levels, where the stop budget
// allows (resolve_authored_gradient).
inline constexpr double srgb_ramp_tolerance = 1.0;

// One colour stop. `position`, when `positioned`, is along the gradient:
// - linear: a fraction of the gradient line plus logical units along it;
// - radial: a fraction of the gradient ray (the horizontal radius) plus
//   logical units along it;
// - conic: a fraction of a turn (`units` is 0).
// A stop without a position is placed as CSS places it.
struct GUI_FORMS_API AuthoredGradientStop final {
    Color colour{};
    bool positioned{};
    BoxLength position{};

    friend constexpr bool operator==(const AuthoredGradientStop& left, const AuthoredGradientStop& right) noexcept {
        return left.colour == right.colour && left.positioned == right.positioned && left.position == right.position;
    }
};

// The most stops one gradient may have: resolving adds at most two, the
// colours at the ends of a clipped or rotated stop list.
inline constexpr std::size_t maximum_authored_gradient_stops = maximum_gradient_stops - 2U;

// A gradient as written:
// - `kind`: linear_gradient, radial_gradient or conic_gradient;
// - `repeating`: CSS's repeating- form;
// - `reflecting`: with `repeating`, the theme language's reflecting- form
//   (owner, 2026-11-16; not CSS): the periods alternate direction, each
//   the one before it mirrored (spread `reflect`), so the colours meet
//   without a seam;
// - `angle_degrees`: a linear gradient's CSS angle (0 up, 90 right),
//   unless `corner` names one, or a conic gradient's `from`;
// - `centre_x`, `centre_y`: a radial or conic gradient's centre, across
//   and down the box;
// - `circle`, `extent`, `radius_x`, `radius_y`: a radial gradient's shape
//   and size; with `lengths`, an ellipse's radii, each along its own axis,
//   or a circle's radius, radius_x's units;
// - `focused`, `focus_x`, `focus_y`: a radial gradient's focus (theme
//   language `focus <position>` after its centre), where position 0
//   lies; only a radial gradient has one, repeating or not (a repeating
//   one's periods are counted from it);
// - `interpolation`: how the colours mix between stops;
// - `stops`: at least one, at most maximum_authored_gradient_stops.
struct GUI_FORMS_API AuthoredGradient final {
    MaterialFillKind kind{MaterialFillKind::linear_gradient};
    bool repeating{};
    bool reflecting{};
    double angle_degrees{180.0};
    GradientCorner corner{GradientCorner::none};
    BoxLength centre_x{0.5, 0.0};
    BoxLength centre_y{0.5, 0.0};
    bool circle{};
    RadialExtent extent{RadialExtent::farthest_corner};
    BoxLength radius_x{};
    BoxLength radius_y{};
    bool focused{};
    BoxLength focus_x{0.5, 0.0};
    BoxLength focus_y{0.5, 0.0};
    GradientInterpolation interpolation{GradientInterpolation::linear_light};
    std::vector<AuthoredGradientStop> stops{};

    friend bool operator==(const AuthoredGradient& left, const AuthoredGradient& right) noexcept {
        return left.kind == right.kind && left.repeating == right.repeating && left.reflecting == right.reflecting &&
               left.angle_degrees == right.angle_degrees && left.corner == right.corner &&
               left.centre_x == right.centre_x && left.centre_y == right.centre_y && left.circle == right.circle &&
               left.extent == right.extent && left.radius_x == right.radius_x && left.radius_y == right.radius_y &&
               left.focused == right.focused && left.focus_x == right.focus_x && left.focus_y == right.focus_y &&
               left.interpolation == right.interpolation && left.stops == right.stops;
    }
};

// The most stops a reflecting radial gradient may have: when its periods
// do not begin at its centre, it is resolved as a repeating gradient of
// twice the period, the stops and their mirror image, begun part way in
// (two stops more), which must fit maximum_gradient_stops.
inline constexpr std::size_t maximum_reflecting_radial_stops = (maximum_gradient_stops - 2U) / 2U;

// Whether `gradient` is one a layer can draw: a gradient kind; one to
// maximum_authored_gradient_stops stops; finite numbers; radii not
// negative; a circle's radius a length, without a fraction; a conic stop
// without units; `reflecting` only with `repeating`, and a reflecting
// radial gradient at most maximum_reflecting_radial_stops stops.
[[nodiscard]] GUI_FORMS_API bool valid_authored_gradient(const AuthoredGradient& gradient) noexcept;

// Whether a valid `gradient` resolves to the same layer for every box: no
// corner and no units anywhere, no circle (whose radius is the same in
// both directions, so a different fraction of each), and, for a repeating
// linear gradient, stops that run from 0 to 1 once placed. Such a layer
// is in normalized coordinates or a CSS angle.
[[nodiscard]] GUI_FORMS_API bool authored_gradient_fixed(const AuthoredGradient& gradient) noexcept;

// Writes a valid `gradient`, for a part's box `box` in logical units, into
// `layer`, which is reset first: its kind, geometry, spread and stops, the
// other fields at MaterialFillLayer's defaults. A fixed gradient
// (authored_gradient_fixed) ignores `box`. The layer:
// - places the stops as CSS does: a first stop without a position at 0, a
//   last one at 1, a stop before an earlier one at the earlier one, the
//   others evenly between their neighbours;
// - for a gradient that does not repeat, keeps the stops within the drawn
//   range and adds the colours at its ends, interpolated as the engine
//   interpolates (straight colour, rounded to 8 bits: at most half a step
//   from the exact colour);
// - for a repeating one, scales its geometry to the span from the first
//   stop to the last; a radial one's stops are rotated to begin at its
//   centre (or focus). A reflecting one draws spread `reflect`, except a
//   radial one whose periods do not begin at its centre: that one draws
//   twice the period, the stops then their mirror image, rotated so, with
//   spread `repeat`. A span of 0 draws CSS's average colour, a solid;
// - for an sRGB-mixed gradient (GradientInterpolation::srgb), first adds
//   stops between the placed ones so that every span's linear-light ramp
//   is within srgb_ramp_tolerance of its sRGB ramp: along each span, each
//   added stop as far from the one before as the tolerance allows, its
//   colour the sRGB mix there, rounded to bytes; the stops in all stay
//   within maximum_authored_gradient_stops (maximum_reflecting_radial_stops
//   for a reflecting radial gradient), past which the later spans stay as
//   they are. Hard stops are not split. The colours a clipped end adds are then
//   mixed in linear light between stops that already follow the sRGB ramp;
// - separates coincident stops (CSS's hard stops) by 2^-20 of the
//   gradient, which the layer's validity requires: under a tenth of a
//   device pixel on a gradient shorter than 100,000 device pixels;
// - is a solid for a single stop;
// - keeps a focus (resolved as the centre is) only where it lies strictly
//   inside the resolved ellipse for this box; elsewhere the gradient is
//   drawn about its centre.
GUI_FORMS_API void resolve_authored_gradient(const AuthoredGradient& gradient, Size box, MaterialFillLayer& layer);

} // namespace gui_forms
