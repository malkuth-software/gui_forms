#include "gui_forms/engine/authored_gradient/authored_gradient.hpp"

#include "stxlib/math.hpp"
#include "gui_forms/types/painter/painter.hpp"
#include "gui_forms/types/linear_light/linear_light.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

// The resolution is part of an assembly the engine bakes, so it is computed
// without fused multiply-add, with the engine's own sine, cosine and
// arctangent (T2 plan, "Numerics"): the same inputs give the same layer on
// every host.
// Only in the reference arithmetic (GUI_FORMS_REFERENCE_ARITHMETIC, owner
// 2026-11-16): deployment builds leave contraction on (CMakeLists.txt,
// "Floating-point contraction").
#if defined(__clang__) && defined(GUI_FORMS_REFERENCE_ARITHMETIC)
#pragma clang fp contract(off)
#endif

namespace gui_forms {

namespace {

constexpr double pi = 3.14159265358979323846264338327950288;
constexpr double degrees_to_radians = pi / 180.0;
constexpr double radians_to_degrees = 180.0 / pi;
constexpr double square_root_of_two = 1.41421356237309504880168872420969808;
// 2^-20 of the gradient between coincident stops (CSS's hard stops).
constexpr double hard_stop_separation = 1.0 / 1048576.0;

double resolved_length(BoxLength length, double extent) noexcept {
    const double resolved = length.fraction * extent + length.units;
    return resolved;
}

// The colour `fraction` of the way from `from` to `to`, interpolated
// premultiplied in linear light as every gradient is
// (gui_forms/types/linear_light/linear_light.hpp).
Color mixed_colour(Color from, Color to, double fraction) noexcept {
    const Color mixed = interpolate_linear_light(from, to, linear_light_weight(fraction));
    return mixed;
}

// The colour just past `offset` along the placed stops, padded at the ends.
Color colour_after(std::span<const GradientStop> placed, double offset) noexcept {
    std::size_t next = 0U;
    while (next < placed.size() && placed[next].offset <= offset) next = next + 1U;
    if (next == 0U) return placed.front().color;
    if (next == placed.size()) return placed.back().color;
    const GradientStop& low = placed[next - 1U];
    const GradientStop& high = placed[next];
    const double fraction = (offset - low.offset) / (high.offset - low.offset);
    const Color colour = mixed_colour(low.color, high.color, fraction);
    return colour;
}

// The colour just short of `offset` along the placed stops, padded at the
// ends.
Color colour_before(std::span<const GradientStop> placed, double offset) noexcept {
    std::size_t next = placed.size();
    while (next > 0U && placed[next - 1U].offset >= offset) next = next - 1U;
    if (next == 0U) return placed.front().color;
    if (next == placed.size()) return placed.back().color;
    const GradientStop& low = placed[next - 1U];
    const GradientStop& high = placed[next];
    const double fraction = (offset - low.offset) / (high.offset - low.offset);
    const Color colour = mixed_colour(low.color, high.color, fraction);
    return colour;
}

// CSS's placement (css-images-3, "color stop fixup") into `placed`, which
// is cleared first: each stop's offset along the gradient in its own
// measure (a fraction of the line, the ray or the turn), not yet within
// [0, 1]. `line` is the gradient's length in logical units, by which a
// position's units are divided (0: units are ignored).
void place_stops(std::span<const AuthoredGradientStop> stops, double line, std::vector<GradientStop>& placed) {
    placed.clear();
    const std::size_t count = stops.size();
    double greatest = 0.0;
    for (std::size_t index = 0U; index < count; ++index) {
        const AuthoredGradientStop& stop = stops[index];
        GradientStop place{};
        place.color = stop.colour;
        if (stop.positioned) {
            const double along = line > 0.0 ? stop.position.units / line : 0.0;
            place.offset = stop.position.fraction + along;
        } else if (index == 0U) {
            place.offset = 0.0;
        } else if (index + 1U == count) {
            place.offset = 1.0;
        } else {
            // Placed below, between its fixed neighbours.
            place.offset = greatest;
        }
        if (index > 0U) place.offset = std::max(place.offset, greatest);
        greatest = place.offset;
        placed.push_back(place);
    }
    // The unpositioned stops between two fixed ones (the first, the last
    // and the positioned), evenly.
    std::size_t before = 0U;
    for (std::size_t index = 1U; index < count; ++index) {
        const bool fixed = stops[index].positioned || index + 1U == count;
        if (!fixed) continue;
        const std::size_t gap = index - before;
        const double from = placed[before].offset;
        const double to = placed[index].offset;
        for (std::size_t inner = before + 1U; inner < index; ++inner) {
            const double step = static_cast<double>(inner - before) / static_cast<double>(gap);
            placed[inner].offset = from + (to - from) * step;
        }
        before = index;
    }
}

// -- sRGB-mixed gradients (GradientInterpolation::srgb) ------------------------

// A colour premultiplied, each channel in 8-bit levels (0 to 255) as a
// double: what the sRGB ramp and its linear-light imitation are compared in.
struct PremultipliedLevels final {
    double red{};
    double green{};
    double blue{};
    double alpha{};
};

PremultipliedLevels premultiplied_levels(Color colour) noexcept {
    const double alpha = static_cast<double>(colour.alpha);
    const PremultipliedLevels levels{static_cast<double>(colour.red) * alpha / 255.0,
                                     static_cast<double>(colour.green) * alpha / 255.0,
                                     static_cast<double>(colour.blue) * alpha / 255.0, alpha};
    return levels;
}

// The colour `fraction` of the way from `from` to `to`, mixed premultiplied
// on the sRGB-encoded values (CSS's `in srgb`).
PremultipliedLevels srgb_mix(Color from, Color to, double fraction) noexcept {
    const PremultipliedLevels low = premultiplied_levels(from);
    const PremultipliedLevels high = premultiplied_levels(to);
    const double keep = 1.0 - fraction;
    const PremultipliedLevels mixed{low.red * keep + high.red * fraction, low.green * keep + high.green * fraction,
                                    low.blue * keep + high.blue * fraction, low.alpha * keep + high.alpha * fraction};
    return mixed;
}

std::uint8_t level_byte(double level) noexcept {
    const double bounded = std::clamp(level, 0.0, 255.0);
    const std::uint8_t byte = static_cast<std::uint8_t>(bounded + 0.5);
    return byte;
}

// srgb_mix as a straight colour, rounded to bytes (halves up): the colour of
// a stop added on the sRGB ramp.
Color srgb_mixed_colour(Color from, Color to, double fraction) noexcept {
    const PremultipliedLevels mixed = srgb_mix(from, to, fraction);
    if (!(mixed.alpha > 0.0)) return Color{0U, 0U, 0U, 0U};
    const double straight = 255.0 / mixed.alpha;
    const Color colour{level_byte(mixed.red * straight), level_byte(mixed.green * straight),
                       level_byte(mixed.blue * straight), level_byte(mixed.alpha)};
    return colour;
}

double level_distance(PremultipliedLevels left, PremultipliedLevels right) noexcept {
    const double distance = std::max({std::abs(left.red - right.red), std::abs(left.green - right.green),
                                      std::abs(left.blue - right.blue), std::abs(left.alpha - right.alpha)});
    return distance;
}

// Samples per piece when its error is measured: the engine's ramp between
// two stops is smooth, so its largest departure from a chord-like sRGB ramp
// lies well inside a sampling this fine.
constexpr std::size_t srgb_piece_samples = 32U;

// How far the engine's linear-light ramp from `from_colour` to `to_colour`
// strays from the sRGB ramp from `low` to `high` over the piece from
// `from` to `to` (fractions of the span), in levels.
double piece_error(Color low, Color high, double from, double to, Color from_colour, Color to_colour) noexcept {
    double worst = 0.0;
    for (std::size_t sample = 1U; sample < srgb_piece_samples; ++sample) {
        const double share = static_cast<double>(sample) / static_cast<double>(srgb_piece_samples);
        const double fraction = from + (to - from) * share;
        const PremultipliedLevels wanted = srgb_mix(low, high, fraction);
        const Color drawn = interpolate_linear_light(from_colour, to_colour, linear_light_weight(share));
        worst = std::max(worst, level_distance(wanted, premultiplied_levels(drawn)));
    }
    return worst;
}

// The smallest share of a span a piece may cover: past it the search stops
// (its error is then under a level on any gradient shorter than some
// 10,000 device pixels).
constexpr double smallest_srgb_piece = 1.0 / 4096.0;
// Halvings of the search for a piece's farthest end: to 2^-24 of the span.
constexpr std::size_t srgb_reach_steps = 24U;

// The farthest end, past `from` (colour `from_colour`), of a piece of the
// span from `low` to `high` whose linear-light ramp stays within
// srgb_ramp_tolerance of the sRGB ramp, its end colour the sRGB mix there
// rounded to bytes; 1 when the rest of the span is within it. The error
// grows with the piece, so the end is found by halving.
double farthest_reach(Color low, Color high, double from, Color from_colour) noexcept {
    if (piece_error(low, high, from, 1.0, from_colour, high) <= srgb_ramp_tolerance) return 1.0;
    double within = from;
    double beyond = 1.0;
    for (std::size_t step = 0U; step < srgb_reach_steps; ++step) {
        const double middle = (within + beyond) * 0.5;
        const Color middle_colour = srgb_mixed_colour(low, high, middle);
        if (piece_error(low, high, from, middle, from_colour, middle_colour) <= srgb_ramp_tolerance) {
            within = middle;
        } else {
            beyond = middle;
        }
    }
    const double reach = std::max(within, std::min(1.0, from + smallest_srgb_piece));
    return reach;
}

// `placed` (offsets increasing, colours as written) with stops added so that
// the engine's linear-light ramp follows the sRGB ramp between each pair
// (GradientInterpolation::srgb), at most `budget` stops in all. Along each
// span, every added stop is as far from the one before as the tolerance
// allows (the fewest stops, cut on the ramp, that keep within it). A span
// whose ends coincide (a hard stop) or share a colour is left as it is;
// once the budget is spent, the later spans are left as they are.
void follow_srgb_ramps(std::vector<GradientStop>& placed, std::size_t budget) {
    if (placed.size() < 2U || placed.size() >= budget) return;
    std::vector<GradientStop> followed{};
    followed.reserve(budget);
    std::size_t room = budget - placed.size();
    for (std::size_t span = 0U; span < placed.size(); ++span) {
        const GradientStop& low = placed[span];
        followed.push_back(low);
        if (span + 1U == placed.size()) break;
        const GradientStop& high = placed[span + 1U];
        const double extent = high.offset - low.offset;
        if (!(extent > hard_stop_separation * 4.0) || low.color == high.color) continue;
        double from = 0.0;
        Color from_colour = low.color;
        while (room > 0U) {
            const double reach = farthest_reach(low.color, high.color, from, from_colour);
            if (reach >= 1.0) break;
            from = reach;
            from_colour = srgb_mixed_colour(low.color, high.color, reach);
            followed.push_back(GradientStop{low.offset + extent * reach, from_colour});
            room = room - 1U;
        }
    }
    placed = std::move(followed);
}

// place_stops, then, for an sRGB-mixed gradient, follow_srgb_ramps within
// the stops the layer may hold.
void place_gradient_stops(const AuthoredGradient& gradient, double line, std::vector<GradientStop>& placed) {
    place_stops(gradient.stops, line, placed);
    if (gradient.interpolation != GradientInterpolation::srgb) return;
    const bool reflecting_radial = gradient.reflecting && gradient.kind == MaterialFillKind::radial_gradient;
    const std::size_t budget =
        reflecting_radial ? maximum_reflecting_radial_stops : maximum_authored_gradient_stops;
    follow_srgb_ramps(placed, budget);
}

// The first and last offsets place_stops gives stops without units (the
// even spacing between fixed stops moves neither end), without placing them:
// authored_gradient_fixed is noexcept and allocates nothing (STXC A5).
struct PlacedEnds final {
    double first{};
    double last{};
};

[[nodiscard]] PlacedEnds placed_ends(std::span<const AuthoredGradientStop> stops) noexcept {
    const std::size_t count = stops.size();
    double greatest = 0.0;
    PlacedEnds ends{};
    for (std::size_t index = 0U; index < count; ++index) {
        const AuthoredGradientStop& stop = stops[index];
        double offset = greatest;
        if (stop.positioned) {
            offset = stop.position.fraction;
        } else if (index == 0U) {
            offset = 0.0;
        } else if (index + 1U == count) {
            offset = 1.0;
        }
        if (index > 0U) offset = std::max(offset, greatest);
        greatest = offset;
        if (index == 0U) ends.first = offset;
    }
    ends.last = greatest;
    return ends;
}

// The placed stops within [0, 1], with the colours at both ends, into
// `stops`, which is cleared first.
void clipped_stops(std::span<const GradientStop> placed, std::vector<GradientStop>& stops) {
    stops.clear();
    stops.push_back(GradientStop{0.0, colour_after(placed, 0.0)});
    for (const GradientStop& stop : placed) {
        if (stop.offset > 0.0 && stop.offset < 1.0) stops.push_back(stop);
    }
    stops.push_back(GradientStop{1.0, colour_before(placed, 1.0)});
}

// The placed stops of one period, from `first` over `span`, as offsets in
// [0, 1], into `stops`, which is cleared first.
void period_stops(std::span<const GradientStop> placed, double first, double span, std::vector<GradientStop>& stops) {
    stops.clear();
    for (const GradientStop& stop : placed) {
        const double offset = (stop.offset - first) / span;
        stops.push_back(GradientStop{offset, stop.color});
    }
    // The ends exactly, whatever the division rounded.
    stops.front().offset = 0.0;
    stops.back().offset = 1.0;
}

// One period's stops (`period`, from 0 to 1) begun `phase` into the period
// instead of at its start, into `stops`, which is cleared first: the stops
// past 1 − phase come first, moved back by a period.
void rotated_stops(std::span<const GradientStop> period, double phase, std::vector<GradientStop>& stops) {
    stops.clear();
    const double seam = 1.0 - phase;
    stops.push_back(GradientStop{0.0, colour_after(period, seam)});
    for (const GradientStop& stop : period) {
        if (stop.offset > seam) stops.push_back(GradientStop{stop.offset - seam, stop.color});
    }
    for (const GradientStop& stop : period) {
        if (stop.offset < seam) stops.push_back(GradientStop{stop.offset + phase, stop.color});
    }
    stops.push_back(GradientStop{1.0, colour_before(period, seam)});
}

// One period's stops (`period`, from 0 to 1) followed by their mirror
// image, as one period of twice the length, into `stops`, which is cleared
// first: a reflecting gradient's two periods, forward and back. The stop
// at the turn is written once.
void mirrored_stops(std::span<const GradientStop> period, std::vector<GradientStop>& stops) {
    stops.clear();
    for (const GradientStop& stop : period) stops.push_back(GradientStop{stop.offset * 0.5, stop.color});
    for (std::size_t index = period.size() - 1U; index > 0U; --index) {
        const GradientStop& stop = period[index - 1U];
        stops.push_back(GradientStop{1.0 - stop.offset * 0.5, stop.color});
    }
}

// Separates coincident stops by hard_stop_separation, keeping the ends at
// exactly 0 and 1. `stops` has at least two, from 0 to 1, not decreasing.
void separate_stops(std::vector<GradientStop>& stops) noexcept {
    const std::size_t count = stops.size();
    for (std::size_t index = 1U; index < count; ++index) {
        const double least = stops[index - 1U].offset + hard_stop_separation;
        if (stops[index].offset < least) stops[index].offset = least;
    }
    if (stops.back().offset <= 1.0) {
        stops.back().offset = 1.0;
        return;
    }
    // Crowded at the end: separated backward from 1 instead.
    stops.back().offset = 1.0;
    for (std::size_t index = count - 1U; index > 0U; --index) {
        const double most = stops[index].offset - hard_stop_separation;
        if (stops[index - 1U].offset > most) stops[index - 1U].offset = most;
    }
    stops.front().offset = 0.0;
}

// One colour channel's premultiplied linear light, summed over both ends
// of every segment (at most 32 × 2 × 65535 × 255, far below 2^63).
std::uint64_t linear_light_premultiplied(std::uint8_t channel, std::uint8_t alpha) noexcept {
    const std::uint64_t linear = linear_light_of_srgb(channel).value;
    const std::uint64_t premultiplied = linear * alpha;
    return premultiplied;
}

// The straight sRGB byte of a summed premultiplied channel over the summed
// alpha (not zero), rounded to the nearest linear step.
std::uint8_t averaged_channel(std::uint64_t premultiplied, std::uint64_t alpha_sum) noexcept {
    const std::uint64_t level = (premultiplied + alpha_sum / 2U) / alpha_sum;
    const std::uint16_t bounded = static_cast<std::uint16_t>(std::min<std::uint64_t>(level, 65535U));
    const std::uint8_t encoded = srgb_of_linear_light(LinearLightLevel{bounded});
    return encoded;
}

// CSS's colour for a repeating gradient of no length: the average of the
// gradient with the same colours evenly spaced, in linear light as the
// gradient interpolates. Each segment's average is its middle, the mean of
// its two ends premultiplied in linear light, so the average is exact in
// integers. `stops` has at least two.
Color average_colour(std::span<const AuthoredGradientStop> stops) noexcept {
    const std::size_t segments = stops.size() - 1U;
    std::uint64_t red = 0U;
    std::uint64_t green = 0U;
    std::uint64_t blue = 0U;
    std::uint64_t alpha = 0U;
    for (std::size_t index = 0U; index < segments; ++index) {
        const Color low = stops[index].colour;
        const Color high = stops[index + 1U].colour;
        red = red + linear_light_premultiplied(low.red, low.alpha) + linear_light_premultiplied(high.red, high.alpha);
        green = green + linear_light_premultiplied(low.green, low.alpha) +
                linear_light_premultiplied(high.green, high.alpha);
        blue = blue + linear_light_premultiplied(low.blue, low.alpha) +
               linear_light_premultiplied(high.blue, high.alpha);
        alpha = alpha + low.alpha + high.alpha;
    }
    if (alpha == 0U) return Color{0U, 0U, 0U, 0U};
    const std::uint64_t ends = 2U * static_cast<std::uint64_t>(segments);
    const std::uint8_t mean_alpha = static_cast<std::uint8_t>((alpha + ends / 2U) / ends);
    const Color average{averaged_channel(red, alpha), averaged_channel(green, alpha), averaged_channel(blue, alpha),
                        mean_alpha};
    return average;
}

// A linear gradient's CSS angle: its own, or its corner's for `box`, whose
// 50% line joins the two neighbouring corners.
double linear_angle(const AuthoredGradient& gradient, Size box) noexcept {
    if (gradient.corner == GradientCorner::none) return gradient.angle_degrees;
    const double diagonal = stxlib::math::atan2(box.height, box.width) * radians_to_degrees;
    switch (gradient.corner) {
    case GradientCorner::top_right: return diagonal;
    case GradientCorner::bottom_right: return 180.0 - diagonal;
    case GradientCorner::bottom_left: return 180.0 + diagonal;
    case GradientCorner::top_left: return 360.0 - diagonal;
    case GradientCorner::none: break;
    // A value outside the enumeration names no corner: the written angle.
    default: break;
    }
    return gradient.angle_degrees;
}

bool has_units(BoxLength length) noexcept {
    const bool units = length.units != 0.0;
    return units;
}

bool stops_have_units(std::span<const AuthoredGradientStop> stops) noexcept {
    for (const AuthoredGradientStop& stop : stops) {
        if (stop.positioned && has_units(stop.position)) return true;
    }
    return false;
}

bool finite_length(BoxLength length) noexcept {
    const bool finite = std::isfinite(length.fraction) && std::isfinite(length.units);
    return finite;
}

void resolve_linear(const AuthoredGradient& gradient, Size box, std::vector<GradientStop>& placed,
                    MaterialFillLayer& layer) {
    const double angle = linear_angle(gradient, box);
    double turned_sine = 0.0;
    double turned_cosine = 0.0;
    stxlib::math::sincos(angle * degrees_to_radians, turned_sine, turned_cosine);
    // CSS's gradient line: its ends at the corners the angle reaches.
    const double line = std::abs(box.width * turned_sine) + std::abs(box.height * turned_cosine);
    place_gradient_stops(gradient, line, placed);
    std::vector<GradientStop> stops{};
    stops.reserve(maximum_gradient_stops);
    if (!gradient.repeating) {
        clipped_stops(placed, stops);
        separate_stops(stops);
        layer = MaterialFillLayer::linear_css_angle(angle, std::move(stops));
        return;
    }
    const double first = placed.front().offset;
    const double last = placed.back().offset;
    const double span = last - first;
    if (span <= 0.0) {
        layer = MaterialFillLayer::solid(average_colour(gradient.stops));
        return;
    }
    period_stops(placed, first, span, stops);
    separate_stops(stops);
    const GradientSpreadMode spread = gradient.reflecting ? GradientSpreadMode::reflect : GradientSpreadMode::repeat;
    if (first == 0.0 && last == 1.0) {
        layer = MaterialFillLayer::linear_css_angle(angle, std::move(stops), spread);
        return;
    }
    if (line <= 0.0) {
        // An empty box: the line has no length to repeat along.
        layer = MaterialFillLayer::solid(average_colour(gradient.stops));
        return;
    }
    // The CSS gradient line, from its 0 to its 1, narrowed to the period.
    const Point direction{turned_sine, -turned_cosine};
    const Point line_start{box.width * 0.5 - direction.x * line * 0.5, box.height * 0.5 - direction.y * line * 0.5};
    const Point start{line_start.x + direction.x * first * line, line_start.y + direction.y * first * line};
    const Point end{line_start.x + direction.x * last * line, line_start.y + direction.y * last * line};
    layer = MaterialFillLayer::repeating_linear(start, end, std::move(stops), MaterialCoordinateSpace::logical);
    layer.spread = spread;
}

// A radial gradient's radii about `centre` in a box of `box`.
Size radial_radii(const AuthoredGradient& gradient, Point centre, Size box) noexcept {
    const double left = std::abs(centre.x);
    const double right = std::abs(box.width - centre.x);
    const double top = std::abs(centre.y);
    const double bottom = std::abs(box.height - centre.y);
    const double near_x = std::min(left, right);
    const double far_x = std::max(left, right);
    const double near_y = std::min(top, bottom);
    const double far_y = std::max(top, bottom);
    switch (gradient.extent) {
    case RadialExtent::lengths: {
        if (gradient.circle) return Size{gradient.radius_x.units, gradient.radius_x.units};
        const Size radii{resolved_length(gradient.radius_x, box.width), resolved_length(gradient.radius_y, box.height)};
        return radii;
    }
    case RadialExtent::closest_side: {
        if (!gradient.circle) return Size{near_x, near_y};
        const double radius = std::min(near_x, near_y);
        return Size{radius, radius};
    }
    case RadialExtent::farthest_side: {
        if (!gradient.circle) return Size{far_x, far_y};
        const double radius = std::max(far_x, far_y);
        return Size{radius, radius};
    }
    case RadialExtent::closest_corner: {
        // An ellipse keeps closest-side's proportions.
        if (!gradient.circle) return Size{near_x * square_root_of_two, near_y * square_root_of_two};
        const double radius = std::sqrt(near_x * near_x + near_y * near_y);
        return Size{radius, radius};
    }
    case RadialExtent::farthest_corner: {
        if (!gradient.circle) return Size{far_x * square_root_of_two, far_y * square_root_of_two};
        const double radius = std::sqrt(far_x * far_x + far_y * far_y);
        return Size{radius, radius};
    }
    }
    return Size{};
}

void resolve_radial(const AuthoredGradient& gradient, Size box, MaterialCoordinateSpace space,
                    std::vector<GradientStop>& placed, MaterialFillLayer& layer) {
    const Point centre{resolved_length(gradient.centre_x, box.width), resolved_length(gradient.centre_y, box.height)};
    Size radii = radial_radii(gradient, centre, box);
    if (!(radii.width > 0.0) || !(radii.height > 0.0)) {
        // A gradient of no size draws its last colour, as CSS draws a
        // circle of none.
        layer = MaterialFillLayer::solid(gradient.stops.back().colour);
        return;
    }
    // The gradient ray is the horizontal radius.
    place_gradient_stops(gradient, radii.width, placed);
    std::vector<GradientStop> stops{};
    stops.reserve(maximum_gradient_stops);
    if (!gradient.repeating) {
        const double last = placed.back().offset;
        if (last > 1.0) {
            radii = Size{radii.width * last, radii.height * last};
            for (GradientStop& stop : placed) stop.offset = stop.offset / last;
        }
        clipped_stops(placed, stops);
        separate_stops(stops);
        layer = MaterialFillLayer::radial(centre, radii, std::move(stops), space);
        if (gradient.focused) {
            const Point focus{resolved_length(gradient.focus_x, box.width),
                              resolved_length(gradient.focus_y, box.height)};
            if (focus_inside_ellipse(centre, radii, focus)) {
                layer.focused = true;
                layer.focus = focus;
            }
        }
        return;
    }
    const double first = placed.front().offset;
    const double span = placed.back().offset - first;
    if (span <= 0.0) {
        layer = MaterialFillLayer::solid(average_colour(gradient.stops));
        return;
    }
    // The radii of one period; the engine's periods begin at the centre,
    // so the stops are rotated by the first stop's place in its period.
    radii = Size{radii.width * span, radii.height * span};
    std::vector<GradientStop> period{};
    period.reserve(maximum_gradient_stops);
    period_stops(placed, first, span, period);
    const double periods = first / span;
    GradientSpreadMode spread = GradientSpreadMode::repeat;
    if (!gradient.reflecting) {
        const double phase = periods - std::floor(periods);
        if (phase == 0.0) {
            stops = std::move(period);
        } else {
            rotated_stops(period, phase, stops);
        }
    } else {
        // Reflected periods repeat in pairs: begun at the centre, the
        // period reflects; begun part way into a pair, the pair (the period
        // and its mirror image) repeats from there, over twice the radii.
        const double pairs = periods * 0.5;
        const double phase = pairs - std::floor(pairs);
        if (phase == 0.0) {
            stops = std::move(period);
            spread = GradientSpreadMode::reflect;
        } else {
            std::vector<GradientStop> pair{};
            pair.reserve(maximum_gradient_stops);
            mirrored_stops(period, pair);
            rotated_stops(pair, phase, stops);
            radii = Size{radii.width * 2.0, radii.height * 2.0};
        }
    }
    separate_stops(stops);
    layer = MaterialFillLayer::repeating_radial(centre, radii, std::move(stops), space);
    layer.spread = spread;
    if (gradient.focused) {
        // The periods are counted from the focus, kept where it lies inside
        // one period's ellipse.
        const Point focus{resolved_length(gradient.focus_x, box.width), resolved_length(gradient.focus_y, box.height)};
        if (focus_inside_ellipse(centre, radii, focus)) {
            layer.focused = true;
            layer.focus = focus;
        }
    }
}

void resolve_conic(const AuthoredGradient& gradient, Size box, MaterialCoordinateSpace space,
                   std::vector<GradientStop>& placed, MaterialFillLayer& layer) {
    const Point centre{resolved_length(gradient.centre_x, box.width), resolved_length(gradient.centre_y, box.height)};
    place_gradient_stops(gradient, 0.0, placed);
    std::vector<GradientStop> stops{};
    stops.reserve(maximum_gradient_stops);
    if (!gradient.repeating) {
        clipped_stops(placed, stops);
        separate_stops(stops);
        layer = MaterialFillLayer::conic(centre, gradient.angle_degrees, std::move(stops), space);
        return;
    }
    const double first = placed.front().offset;
    const double span = placed.back().offset - first;
    if (span <= 0.0) {
        layer = MaterialFillLayer::solid(average_colour(gradient.stops));
        return;
    }
    const double from = gradient.angle_degrees + first * 360.0;
    if (span >= 1.0) {
        // One period covers the turn: it never repeats within it.
        for (GradientStop& stop : placed) stop.offset = stop.offset - first;
        clipped_stops(placed, stops);
        separate_stops(stops);
        layer = MaterialFillLayer::conic(centre, from, std::move(stops), space);
        return;
    }
    period_stops(placed, first, span, stops);
    separate_stops(stops);
    layer = MaterialFillLayer::repeating_conic(centre, from, span * 360.0, std::move(stops), space);
    // Reflected periods: where the turn closes after an odd count of them
    // the colours meet unmirrored, as at the from-angle of any conic.
    if (gradient.reflecting) layer.spread = GradientSpreadMode::reflect;
}

} // namespace

bool valid_authored_gradient(const AuthoredGradient& gradient) noexcept {
    const bool gradient_kind = gradient.kind == MaterialFillKind::linear_gradient ||
                               gradient.kind == MaterialFillKind::radial_gradient ||
                               gradient.kind == MaterialFillKind::conic_gradient;
    if (!gradient_kind || gradient.stops.empty() || gradient.stops.size() > maximum_authored_gradient_stops) {
        return false;
    }
    if (!std::isfinite(gradient.angle_degrees) || std::abs(gradient.angle_degrees) > 360'000.0) return false;
    if (static_cast<std::uint8_t>(gradient.corner) > static_cast<std::uint8_t>(GradientCorner::bottom_left) ||
        static_cast<std::uint8_t>(gradient.extent) > static_cast<std::uint8_t>(RadialExtent::farthest_corner)) {
        return false;
    }
    if (!finite_length(gradient.centre_x) || !finite_length(gradient.centre_y) ||
        !finite_length(gradient.radius_x) || !finite_length(gradient.radius_y) ||
        !finite_length(gradient.focus_x) || !finite_length(gradient.focus_y)) {
        return false;
    }
    if (gradient.focused && gradient.kind != MaterialFillKind::radial_gradient) return false;
    if (static_cast<std::uint8_t>(gradient.interpolation) > static_cast<std::uint8_t>(GradientInterpolation::srgb)) {
        return false;
    }
    if (gradient.reflecting && !gradient.repeating) return false;
    if (gradient.reflecting && gradient.kind == MaterialFillKind::radial_gradient &&
        gradient.stops.size() > maximum_reflecting_radial_stops) {
        return false;
    }
    const bool lengths = gradient.extent == RadialExtent::lengths;
    const bool negative = gradient.radius_x.fraction < 0.0 || gradient.radius_x.units < 0.0 ||
                          gradient.radius_y.fraction < 0.0 || gradient.radius_y.units < 0.0;
    if (lengths && negative) return false;
    if (lengths && gradient.circle && gradient.radius_x.fraction != 0.0) return false;
    for (const AuthoredGradientStop& stop : gradient.stops) {
        if (!finite_length(stop.position)) return false;
        if (gradient.kind == MaterialFillKind::conic_gradient && stop.position.units != 0.0) return false;
    }
    return true;
}

bool authored_gradient_fixed(const AuthoredGradient& gradient) noexcept {
    if (gradient.corner != GradientCorner::none || stops_have_units(gradient.stops)) return false;
    if (has_units(gradient.centre_x) || has_units(gradient.centre_y)) return false;
    if (gradient.focused && (has_units(gradient.focus_x) || has_units(gradient.focus_y))) return false;
    if (gradient.kind == MaterialFillKind::radial_gradient) {
        const bool fixed = !gradient.circle && !has_units(gradient.radius_x) && !has_units(gradient.radius_y);
        return fixed;
    }
    if (gradient.kind != MaterialFillKind::linear_gradient || !gradient.repeating) return true;
    // A repeating linear gradient keeps its CSS angle only over the whole
    // line; another period needs the box's line.
    if (gradient.stops.empty()) return true;
    const PlacedEnds ends = placed_ends(gradient.stops);
    const bool whole = ends.first == 0.0 && ends.last == 1.0;
    return whole;
}

void resolve_authored_gradient(const AuthoredGradient& gradient, Size box, MaterialFillLayer& layer) {
    if (gradient.stops.size() == 1U) {
        layer = MaterialFillLayer::solid(gradient.stops.front().colour);
        return;
    }
    const bool fixed = authored_gradient_fixed(gradient);
    // A fixed gradient's geometry is a fraction of the box: resolved for a
    // unit box, in normalized coordinates.
    const Size extent = fixed ? Size{1.0, 1.0} : box;
    const MaterialCoordinateSpace space = fixed ? MaterialCoordinateSpace::normalized : MaterialCoordinateSpace::logical;
    std::vector<GradientStop> placed{};
    placed.reserve(gradient.stops.size());
    switch (gradient.kind) {
    case MaterialFillKind::linear_gradient: resolve_linear(gradient, extent, placed, layer); return;
    case MaterialFillKind::radial_gradient: resolve_radial(gradient, extent, space, placed, layer); return;
    case MaterialFillKind::conic_gradient: resolve_conic(gradient, extent, space, placed, layer); return;
    case MaterialFillKind::solid:
    case MaterialFillKind::image:
    case MaterialFillKind::procedural:
    case MaterialFillKind::finish: break;
    // A value outside the enumeration is no gradient: the empty layer.
    default: break;
    }
    layer = MaterialFillLayer{};
}

} // namespace gui_forms
