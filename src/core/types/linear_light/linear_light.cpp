#include "gui_forms/types/linear_light/linear_light_stops.hpp"

#include "gui_forms/types/linear_light/linear_light.hpp"

#include <cstddef>
#include <cstdint>

#include <stxlib/view.hpp>

// Integer arithmetic throughout, apart from linear_light_weight's exact
// scaling and the added stops' offsets: no fused multiply-add can change a
// colour, so no contraction pragma is needed.

namespace gui_forms {

namespace {

// Half an 8-bit step, on the scale the chord test compares: twice a
// premultiplied channel (channel × alpha, at most 255 × 255), so half of
// one step of 255 is 255 again.
constexpr std::int64_t chord_tolerance = 255;

// How many times a span between two stops is halved at most: 1/256 of the
// span, finer than any span's curvature needs.
constexpr std::uint32_t maximum_split_depth = 8U;

std::int64_t premultiplied_channel(std::uint8_t channel, std::uint8_t alpha) noexcept {
    const std::int64_t product = static_cast<std::int64_t>(channel) * static_cast<std::int64_t>(alpha);
    return product;
}

// Whether the middle of a span is within half a step of its ends'
// premultiplied sRGB chord in one channel.
bool channel_follows(std::int64_t low, std::int64_t middle, std::int64_t high) noexcept {
    const std::int64_t difference = 2 * middle - low - high;
    const bool follows = difference <= chord_tolerance && difference >= -chord_tolerance;
    return follows;
}

// Whether a renderer interpolating premultiplied sRGB from `low` to `high`
// reaches `middle` (the exact linear-light colour) at the span's middle,
// within half a step in every colour channel. Alpha interpolates linearly
// in both and is not compared.
bool chord_follows(Color low, Color middle, Color high) noexcept {
    const bool red = channel_follows(premultiplied_channel(low.red, low.alpha),
                                     premultiplied_channel(middle.red, middle.alpha),
                                     premultiplied_channel(high.red, high.alpha));
    const bool green = channel_follows(premultiplied_channel(low.green, low.alpha),
                                       premultiplied_channel(middle.green, middle.alpha),
                                       premultiplied_channel(high.green, high.alpha));
    const bool blue = channel_follows(premultiplied_channel(low.blue, low.alpha),
                                      premultiplied_channel(middle.blue, middle.alpha),
                                      premultiplied_channel(high.blue, high.alpha));
    const bool follows = red && green && blue;
    return follows;
}

// The expanded stops being written: `count` written so far into `out`, and
// `reserved` original stops still to come, for which room is always kept.
struct StopWriter final {
    stxlib::MutableView<GradientStop> out{};
    std::size_t count{};
    std::size_t reserved{};
};

bool room_to_add(const StopWriter& writer) noexcept {
    const bool room = writer.count + writer.reserved < writer.out.count();
    return room;
}

// One span between the original stops `low` and `high`: the part from
// weight `from` (colour `from_colour`) to weight `to` (`to_colour`), split
// at its middle when the chord strays, the left half's stops first, then
// the middle, then the right half's, so the stops stay in order.
struct SpanPart final {
    std::uint32_t from{};
    Color from_colour{};
    std::uint32_t to{};
    Color to_colour{};
    std::uint32_t depth{};
};

// recursion-bound: maximum_split_depth; stack 112 bytes per level
void split_span(const GradientStop& low, const GradientStop& high, SpanPart part, StopWriter& writer) noexcept {
    if (part.depth >= maximum_split_depth || part.to - part.from < 2U) {
        return;
    }
    if (!room_to_add(writer)) {
        return;
    }
    const std::uint32_t middle = part.from + (part.to - part.from) / 2U;
    const Color middle_colour = interpolate_linear_light(low.color, high.color, middle);
    if (chord_follows(part.from_colour, middle_colour, part.to_colour)) {
        return;
    }
    const SpanPart left{part.from, part.from_colour, middle, middle_colour, part.depth + 1U};
    split_span(low, high, left, writer);
    if (!room_to_add(writer)) {
        return;
    }
    const double span = high.offset - low.offset;
    const double fraction = static_cast<double>(middle) / static_cast<double>(linear_light_weight_one);
    const double along = span * fraction;
    const double offset = low.offset + along;
    writer.out[writer.count] = GradientStop{offset, middle_colour};
    writer.count = writer.count + 1U;
    const SpanPart right{middle, middle_colour, part.to, part.to_colour, part.depth + 1U};
    split_span(low, high, right, writer);
}

// One premultiplied channel's distance, in 1/65536 of channel × alpha,
// between `drawn` and the exact sRGB mix `weight` of the way from `from` to
// `to`: within one 8-bit step (chord_tolerance on this undoubled scale).
bool channel_follows_srgb(std::uint8_t from, std::uint8_t from_alpha, std::uint8_t to, std::uint8_t to_alpha,
                          std::uint8_t drawn, std::uint8_t drawn_alpha, std::uint32_t weight) noexcept {
    const std::int64_t later = weight;
    const std::int64_t keep = static_cast<std::int64_t>(linear_light_weight_one) - later;
    const std::int64_t exact =
        premultiplied_channel(from, from_alpha) * keep + premultiplied_channel(to, to_alpha) * later;
    const std::int64_t one = linear_light_weight_one;
    const std::int64_t made = premultiplied_channel(drawn, drawn_alpha) * one;
    const std::int64_t difference = made - exact;
    const std::int64_t bound = chord_tolerance * one;
    const bool follows = difference <= bound && difference >= -bound;
    return follows;
}

// Whether a renderer interpolating in linear light from `part.from_colour`
// to `part.to_colour` stays within one step of the exact sRGB mix of `low`
// and `high` at the part's quarters, in every colour channel. Alpha mixes
// linearly in both and is not compared.
bool part_follows_srgb(const GradientStop& low, const GradientStop& high, const SpanPart& part) noexcept {
    const Color from = low.color;
    const Color to = high.color;
    for (std::uint32_t quarter = 1U; quarter < 4U; ++quarter) {
        const std::uint32_t weight = part.from + (part.to - part.from) * quarter / 4U;
        const Color drawn = interpolate_linear_light(part.from_colour, part.to_colour,
                                                     linear_light_weight_one / 4U * quarter);
        const bool red = channel_follows_srgb(from.red, from.alpha, to.red, to.alpha, drawn.red, drawn.alpha, weight);
        const bool green =
            channel_follows_srgb(from.green, from.alpha, to.green, to.alpha, drawn.green, drawn.alpha, weight);
        const bool blue =
            channel_follows_srgb(from.blue, from.alpha, to.blue, to.alpha, drawn.blue, drawn.alpha, weight);
        if (!(red && green && blue)) {
            return false;
        }
    }
    return true;
}

// As split_span, the other way round: a part is split at its middle, its
// colour the sRGB mix there, where its linear-light ramp strays from the
// sRGB ramp (part_follows_srgb).
// recursion-bound: maximum_split_depth; stack 112 bytes per level
void split_srgb_span(const GradientStop& low, const GradientStop& high, SpanPart part,
                     StopWriter& writer) noexcept {
    if (part.depth >= maximum_split_depth || part.to - part.from < 2U) {
        return;
    }
    if (!room_to_add(writer)) {
        return;
    }
    if (part_follows_srgb(low, high, part)) {
        return;
    }
    const std::uint32_t middle = part.from + (part.to - part.from) / 2U;
    const Color middle_colour = interpolate_srgb(low.color, high.color, middle);
    const SpanPart left{part.from, part.from_colour, middle, middle_colour, part.depth + 1U};
    split_srgb_span(low, high, left, writer);
    if (!room_to_add(writer)) {
        return;
    }
    const double span = high.offset - low.offset;
    const double fraction = static_cast<double>(middle) / static_cast<double>(linear_light_weight_one);
    const double along = span * fraction;
    const double offset = low.offset + along;
    writer.out[writer.count] = GradientStop{offset, middle_colour};
    writer.count = writer.count + 1U;
    const SpanPart right{middle, middle_colour, part.to, part.to_colour, part.depth + 1U};
    split_srgb_span(low, high, right, writer);
}

} // namespace

std::size_t expand_srgb_stops(stxlib::View<GradientStop> stops, stxlib::MutableView<GradientStop> expanded) noexcept {
    if (stops.empty() || expanded.count() < stops.count()) {
        return 0U;
    }
    StopWriter writer{expanded, 0U, stops.count()};
    writer.out[0] = stops[0];
    writer.count = 1U;
    writer.reserved = stops.count() - 1U;
    for (std::size_t index = 1U; index < stops.count(); ++index) {
        const GradientStop& low = stops[index - 1U];
        const GradientStop& high = stops[index];
        const bool varies = high.offset > low.offset && !(low.color == high.color);
        if (varies) {
            const SpanPart whole{0U, low.color, linear_light_weight_one, high.color, 0U};
            split_srgb_span(low, high, whole, writer);
        }
        writer.out[writer.count] = high;
        writer.count = writer.count + 1U;
        writer.reserved = writer.reserved - 1U;
    }
    return writer.count;
}

std::size_t expand_linear_light_stops(stxlib::View<GradientStop> stops,
                                      stxlib::MutableView<GradientStop> expanded) noexcept {
    if (stops.empty() || expanded.count() < stops.count()) {
        return 0U;
    }
    StopWriter writer{expanded, 0U, stops.count()};
    writer.out[0] = stops[0];
    writer.count = 1U;
    writer.reserved = stops.count() - 1U;
    for (std::size_t index = 1U; index < stops.count(); ++index) {
        const GradientStop& low = stops[index - 1U];
        const GradientStop& high = stops[index];
        const bool varies = high.offset > low.offset && !(low.color == high.color);
        if (varies) {
            const SpanPart whole{0U, low.color, linear_light_weight_one, high.color, 0U};
            split_span(low, high, whole, writer);
        }
        writer.out[writer.count] = high;
        writer.count = writer.count + 1U;
        writer.reserved = writer.reserved - 1U;
    }
    return writer.count;
}

} // namespace gui_forms
