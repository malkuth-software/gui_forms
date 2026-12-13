#include "frame_image_painter.hpp"

#include <stxlib/require.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace gui_forms::render::frame {
namespace {

// A weight of one (12 bits): a tap's weight and its partner's sum to it.
constexpr std::uint32_t weight_one = 4096U;
// Half of the last rounding: the horizontal step's product carries both
// weights (24 bits), the vertical row's one (12).
constexpr std::uint32_t half_of_both = 1U << 23U;
constexpr std::uint32_t half_of_one = 1U << 11U;
// A band's bytes: rows painted then blended together while they are hot.
constexpr std::size_t band_bytes = 64U * 1024U;

// Device pixels [first, last) along one axis.
struct AxisSpan final {
    std::int64_t first{};
    std::int64_t last{};
};

[[nodiscard]] std::int64_t floor_div(const std::int64_t value, const std::int64_t divisor) noexcept {
    const std::int64_t quotient = value / divisor;
    const bool below = (value % divisor != 0) && ((value < 0) != (divisor < 0));
    return below ? quotient - 1 : quotient;
}

[[nodiscard]] std::int64_t dot8_fraction(const std::int64_t value) noexcept {
    return value - floor_div(value, 256) * 256;
}

// SkScalarRoundToInt: floor(value + 0.5) in float.
[[nodiscard]] std::int64_t rounded_edge(const double value) noexcept {
    const float edge = static_cast<float>(value);
    return static_cast<std::int64_t>(std::floor(edge + 0.5F));
}

// A source index folded into [0, size) by the wrap.
[[nodiscard]] std::int64_t wrapped(const std::int64_t index, const std::int64_t size,
                                   const FrameImageWrap wrap) noexcept {
    switch (wrap) {
    case FrameImageWrap::tile: return index - floor_div(index, size) * size;
    case FrameImageWrap::mirror: {
        const std::int64_t period = size * 2;
        const std::int64_t folded = index - floor_div(index, period) * period;
        return folded < size ? folded : period - 1 - folded;
    }
    case FrameImageWrap::clamp: break;
    default:
        // A wrap outside the enumeration clamps too: the edge pixel, never a
        // read outside the image.
        break;
    }
    return std::clamp<std::int64_t>(index, 0, size - 1);
}

// lround of a value in [0, 4096): the whole part, plus one when the rest is at least a half. The
// rest is exact (value minus its truncation), so this is lround's result for every such value,
// and it is vector code where lround is a call.
[[nodiscard]] std::uint32_t rounded_part(const double value) noexcept {
    const double whole = std::trunc(value);
    const std::uint32_t result = static_cast<std::uint32_t>(whole) + ((value - whole) >= 0.5 ? 1U : 0U);
    return result;
}

// Each device pixel of `span` on one axis: its two source pixels (wrapped)
// and the second's weight, its centre mapped back through the plan's axis.
// True when every weight is zero (the axis is one to one). Two passes: the
// unwrapped lower pixel and the weight per tap, with no decision (vector
// code: the division, floor and rounding in double lanes), then the wrap,
// chosen once for the axis.
bool axis_taps(const AxisSpan span, const double origin, const double scale, const std::uint32_t size,
               const FrameImageWrap wrap, std::vector<std::uint32_t>& first, std::vector<std::uint32_t>& second,
               std::vector<std::uint32_t>& weight, std::vector<std::int64_t>& lower) {
    const std::size_t count = static_cast<std::size_t>(span.last - span.first);
    first.resize(count);
    second.resize(count);
    weight.resize(count);
    lower.resize(count);
    std::int64_t* const lowers = lower.data();
    std::uint32_t* const weights = weight.data();
    std::uint32_t any = 0U;
    for (std::size_t index = 0U; index < count; ++index) {
        const double centre = static_cast<double>(span.first + static_cast<std::int64_t>(index)) + 0.5;
        const double at = (centre - origin) / scale - 0.5;
        const double floor_at = std::floor(at);
        std::uint32_t part = rounded_part((at - floor_at) * static_cast<double>(weight_one));
        // A fraction that rounds to one is the next pixel whole.
        lowers[index] = static_cast<std::int64_t>(floor_at) + static_cast<std::int64_t>(part >> 12U);
        part &= weight_one - 1U;
        weights[index] = part;
        any |= part;
    }
    const std::int64_t extent = static_cast<std::int64_t>(size);
    std::uint32_t* const firsts = first.data();
    std::uint32_t* const seconds = second.data();
    if (wrap == FrameImageWrap::clamp) {
        for (std::size_t index = 0U; index < count; ++index) {
            firsts[index] = static_cast<std::uint32_t>(std::clamp<std::int64_t>(lowers[index], 0, extent - 1));
            seconds[index] = static_cast<std::uint32_t>(std::clamp<std::int64_t>(lowers[index] + 1, 0, extent - 1));
        }
    } else {
        for (std::size_t index = 0U; index < count; ++index) {
            firsts[index] = static_cast<std::uint32_t>(wrapped(lowers[index], extent, wrap));
            seconds[index] = static_cast<std::uint32_t>(wrapped(lowers[index] + 1, extent, wrap));
        }
    }
    return any == 0U;
}

// The antialiased rectangle's coverage (SkScan_Antihair.cpp antifilldot8 and
// do_scanline), for the columns and rows of the spans: a column's coverage
// in a whole row and its fraction in an edge row; a row's alpha (256 for a
// whole row). An edge row's pixel is (alpha * fraction) >> 8 (SkAlphaMul).
void edge_coverage(const std::int64_t left, const std::int64_t top, const std::int64_t right,
                   const std::int64_t bottom, const AxisSpan columns, const AxisSpan rows, FrameImageScratch& scratch) {
    const std::size_t width = static_cast<std::size_t>(columns.last - columns.first);
    const std::size_t height = static_cast<std::size_t>(rows.last - rows.first);
    scratch.column_cover.resize(width);
    scratch.column_fraction.resize(width);
    scratch.row_alpha.resize(height);
    const std::int64_t first_column = floor_div(left, 256);
    const bool one_column = first_column == floor_div(right - 1, 256);
    const std::int64_t left_part = dot8_fraction(left);
    const std::int64_t right_part = dot8_fraction(right);
    const std::int64_t right_column = floor_div(right, 256);
    // The scratch rows read once, so the loops keep their starts in registers.
    std::uint16_t* const column_cover = scratch.column_cover.data();
    std::uint16_t* const column_fraction = scratch.column_fraction.data();
    std::uint16_t* const row_alpha = scratch.row_alpha.data();
    for (std::size_t index = 0U; index < width; ++index) {
        const std::int64_t x = columns.first + static_cast<std::int64_t>(index);
        std::int64_t cover = 255;
        std::int64_t fraction = 256;
        if (one_column) {
            cover = right - left - 1;
            fraction = right - left;
        } else if (x == first_column && left_part != 0) {
            cover = 256 - left_part;
            fraction = cover;
        } else if (x == right_column && right_part != 0) {
            cover = right_part;
            fraction = cover;
        }
        column_cover[index] = static_cast<std::uint16_t>(std::clamp<std::int64_t>(cover, 0, 255));
        column_fraction[index] = static_cast<std::uint16_t>(std::clamp<std::int64_t>(fraction, 0, 256));
    }
    const std::int64_t first_row = floor_div(top, 256);
    const bool one_row = first_row == floor_div(bottom - 1, 256);
    const std::int64_t top_part = dot8_fraction(top);
    const std::int64_t bottom_part = dot8_fraction(bottom);
    const std::int64_t bottom_row = floor_div(bottom, 256);
    for (std::size_t index = 0U; index < height; ++index) {
        const std::int64_t y = rows.first + static_cast<std::int64_t>(index);
        std::int64_t alpha = 256;
        if (one_row) {
            alpha = bottom - top - 1;
        } else if (y == first_row && top_part != 0) {
            alpha = 256 - top_part;
        } else if (y == bottom_row && bottom_part != 0) {
            alpha = bottom_part;
        }
        row_alpha[index] = static_cast<std::uint16_t>(std::clamp<std::int64_t>(alpha, 0, 256));
    }
}

// round(value / 255) for value up to 255 * 255.
[[nodiscard]] std::uint32_t divide_255(const std::uint32_t value) noexcept {
    const std::uint32_t lifted = value + 128U;
    return (lifted + (lifted >> 8U)) >> 8U;
}

// A pixel's four channels scaled by coverage 0..255.
void cover_pixel(std::uint8_t* const pixel, const std::uint32_t cover) noexcept {
    for (std::size_t channel = 0U; channel < 4U; ++channel) {
        pixel[channel] = static_cast<std::uint8_t>(divide_255(static_cast<std::uint32_t>(pixel[channel]) * cover));
    }
}

// The vertical step: one source row pair blended over `channels` channels
// (contiguous; 4096 times the colour).
void blend_rows(const std::uint8_t* const upper, const std::uint8_t* const lower, const std::uint32_t lower_weight,
                std::uint32_t* const out, const std::size_t channels) noexcept {
    const std::uint32_t upper_weight = weight_one - lower_weight;
    for (std::size_t index = 0U; index < channels; ++index) {
        out[index] = static_cast<std::uint32_t>(upper[index]) * upper_weight +
                     static_cast<std::uint32_t>(lower[index]) * lower_weight;
    }
}

// The horizontal step, filtered: each device pixel from its two taps of the
// vertical row, rounded once to bytes.
void filter_columns(const std::uint32_t* const vertical, const std::uint32_t* const first,
                    const std::uint32_t* const second, const std::uint32_t* const weight, const std::size_t count,
                    std::uint8_t* const out) noexcept {
    for (std::size_t x = 0U; x < count; ++x) {
        const std::uint32_t* const left = vertical + first[x];
        const std::uint32_t* const right = vertical + second[x];
        const std::uint32_t right_weight = weight[x];
        const std::uint32_t left_weight = weight_one - right_weight;
        for (std::size_t channel = 0U; channel < 4U; ++channel) {
            out[x * 4U + channel] = static_cast<std::uint8_t>(
                (left[channel] * left_weight + right[channel] * right_weight + half_of_both) >> 24U);
        }
    }
}

// The horizontal step, one to one: each device pixel its tap of the
// vertical row, rounded to bytes.
void pick_columns(const std::uint32_t* const vertical, const std::uint32_t* const first, const std::size_t count,
                  std::uint8_t* const out) noexcept {
    for (std::size_t x = 0U; x < count; ++x) {
        const std::uint32_t* const tap = vertical + first[x];
        for (std::size_t channel = 0U; channel < 4U; ++channel) {
            out[x * 4U + channel] = static_cast<std::uint8_t>((tap[channel] + half_of_one) >> 12U);
        }
    }
}

// An edge row's pixels, each scaled by (alpha * fraction) >> 8.
void cover_edge_row(std::uint8_t* const out, const std::uint16_t* const fraction, const std::uint32_t alpha,
                    const std::size_t count) noexcept {
    for (std::size_t x = 0U; x < count; ++x) {
        cover_pixel(out + x * 4U, (alpha * static_cast<std::uint32_t>(fraction[x])) >> 8U);
    }
}

// Runs of consecutive source indices along one axis's taps, as [start,
// end) positions in the taps; appended to `starts`.
// Whether each of the 16 taps from `taps` follows the one before it by one: one vector
// compare, with no decision per tap.
// `taps` is never the first tap (consecutive_runs starts at index 1), so the tap before it exists.
[[nodiscard]] bool consecutive_block(const std::uint32_t* const taps) noexcept {
    const std::uint32_t* const before = taps - 1;
    std::uint32_t breaks = 0U;
    for (std::size_t offset = 0U; offset < 16U; ++offset) {
        breaks |= taps[offset] ^ (before[offset] + 1U);
    }
    return breaks == 0U;
}

void consecutive_runs(const std::vector<std::uint32_t>& taps, std::vector<std::size_t>& starts) {
    starts.clear();
    const std::uint32_t* const data = taps.data();
    const std::size_t count = taps.size();
    if (count != 0U) {
        starts.push_back(0U);
    }
    // A one-to-one axis is long runs with few breaks: whole blocks of 16 consecutive taps are
    // passed over at once, and only a block holding a break is walked tap by tap. A scaled axis
    // breaks every few taps, so the block test is tried only after a walk with at most one
    // break, and a dense axis is walked as before.
    std::size_t index = 1U;
    bool sparse = true;
    while (index < count) {
        if (sparse) {
            while (index + 16U <= count && consecutive_block(data + index)) {
                index += 16U;
            }
        }
        const std::size_t stop = std::min(index + 16U, count);
        const std::size_t before = starts.size();
        for (; index < stop; ++index) {
            if (data[index] != data[index - 1U] + 1U) {
                starts.push_back(index);
            }
        }
        sparse = starts.size() - before <= 1U;
    }
    starts.push_back(count);
}

// The source's pixels from (column, row), `width` x `height` of them.
[[nodiscard]] stx_skia::blit::PixelSource source_block(const FrameImageView& source, const std::uint32_t column,
                                                       const std::uint32_t row, const std::uint32_t width,
                                                       const std::uint32_t height) noexcept {
    const std::size_t offset = static_cast<std::size_t>(row) * source.row_bytes + static_cast<std::size_t>(column) * 4U;
    const std::size_t bytes =
        static_cast<std::size_t>(height - 1U) * source.row_bytes + static_cast<std::size_t>(width) * 4U;
    const stx_skia::blit::PixelSource block{source.pixels.subspan(offset, bytes), width, height, source.row_bytes};
    return block;
}

// The source's solid interior within a block, in the block's pixels.
[[nodiscard]] stx_skia::blit::PixelRect block_interior(const stx_skia::blit::PixelRect& interior,
                                                       const std::int64_t column, const std::int64_t row,
                                                       const std::int64_t width, const std::int64_t height) noexcept {
    stx_skia::blit::PixelRect kept{};
    kept.left = std::clamp<std::int64_t>(interior.left - column, 0, width);
    kept.right = std::clamp<std::int64_t>(interior.right - column, 0, width);
    kept.top = std::clamp<std::int64_t>(interior.top - row, 0, height);
    kept.bottom = std::clamp<std::int64_t>(interior.bottom - row, 0, height);
    if (kept.left >= kept.right || kept.top >= kept.bottom) {
        return stx_skia::blit::PixelRect{};
    }
    return kept;
}

// One to one on both axes with whole edges: the source's own rows, a block
// per run of consecutive columns and rows (one for a raster in place, one
// per tile of a pattern). False when it would take too many blocks.
bool blit_blocks(const FrameImageView& source, const AxisSpan columns, const AxisSpan rows,
                 const std::uint8_t opacity, const bool replaces, const stx_skia::blit::BlitTarget& target,
                 const stx_skia::blit::BlitClip& clip, FrameImageScratch& scratch, bool& drawn) {
    std::vector<std::size_t> column_runs;
    std::vector<std::size_t> row_runs;
    consecutive_runs(scratch.column_first, column_runs);
    consecutive_runs(scratch.row_first, row_runs);
    const std::size_t blocks = (column_runs.size() - 1U) * (row_runs.size() - 1U);
    if (blocks > maximum_frame_image_blocks) {
        return false;
    }
    scratch.blocks.clear();
    scratch.copies.clear();
    for (std::size_t down = 0U; down + 1U < row_runs.size(); ++down) {
        const std::size_t row_start = row_runs[down];
        const std::uint32_t height = static_cast<std::uint32_t>(row_runs[down + 1U] - row_start);
        const std::uint32_t source_row = scratch.row_first[row_start];
        for (std::size_t across = 0U; across + 1U < column_runs.size(); ++across) {
            const std::size_t column_start = column_runs[across];
            const std::uint32_t width = static_cast<std::uint32_t>(column_runs[across + 1U] - column_start);
            const std::uint32_t source_column = scratch.column_first[column_start];
            const stx_skia::blit::PixelSource block = source_block(source, source_column, source_row, width, height);
            const std::int64_t left = columns.first + static_cast<std::int64_t>(column_start);
            const std::int64_t top = rows.first + static_cast<std::int64_t>(row_start);
            if (replaces) {
                scratch.copies.push_back(stx_skia::blit::CopyRow{block, left, top});
                continue;
            }
            stx_skia::blit::PixelsRow row{};
            row.source = block;
            row.left = left;
            row.top = top;
            row.opacity = opacity;
            row.solid = source.solid;
            row.solid_interior = block_interior(source.solid_interior, source_column, source_row, width, height);
            scratch.blocks.push_back(row);
        }
    }
    stx_skia::blit::BlitStatus status = stx_skia::blit::BlitStatus::success;
    if (replaces) {
        status = stx_skia::blit::copy_rows(
            target, clip, std::span<const stx_skia::blit::CopyRow>(scratch.copies.data(), scratch.copies.size()));
    } else {
        status = stx_skia::blit::blend_pixels(
            target, clip, std::span<const stx_skia::blit::PixelsRow>(scratch.blocks.data(), scratch.blocks.size()));
    }
    drawn = status == stx_skia::blit::BlitStatus::success;
    return true;
}

// The device pixels a clip can reach, within the target.
void clip_reach(const stx_skia::blit::BlitTarget& target, const stx_skia::blit::BlitClip& clip, AxisSpan& columns,
                AxisSpan& rows) noexcept {
    columns.first = std::max<std::int64_t>(0, floor_div(clip.rect.left, 256));
    columns.last = std::min<std::int64_t>(static_cast<std::int64_t>(target.width), floor_div(clip.rect.right + 255, 256));
    rows.first = std::max<std::int64_t>(0, floor_div(clip.rect.top, 256));
    rows.last = std::min<std::int64_t>(static_cast<std::int64_t>(target.height), floor_div(clip.rect.bottom + 255, 256));
}

[[nodiscard]] bool readable(const FrameImageView& source) noexcept {
    if (source.width == 0U || source.height == 0U || source.width > stx_skia::blit::maximum_extent ||
        source.height > stx_skia::blit::maximum_extent) {
        return false;
    }
    if (source.row_bytes < static_cast<std::size_t>(source.width) * 4U) {
        return false;
    }
    const std::size_t needed = static_cast<std::size_t>(source.height - 1U) * source.row_bytes +
                               static_cast<std::size_t>(source.width) * 4U;
    return source.pixels.size() >= needed;
}

[[nodiscard]] bool finite_plan(const FrameImagePlan& plan) noexcept {
    const double values[] = {plan.scale_x, plan.scale_y, plan.origin_x, plan.origin_y,
                             plan.left,    plan.top,     plan.right,    plan.bottom};
    for (const double value : values) {
        if (!std::isfinite(value) || std::fabs(value) > stx_skia::blit::coordinate_limit) {
            return false;
        }
    }
    return plan.scale_x > 0.0 && plan.scale_y > 0.0 && static_cast<std::size_t>(plan.wrap) < frame_image_wrap_count &&
           static_cast<std::size_t>(plan.edges) < frame_image_edges_count;
}

} // namespace

std::int64_t frame_image_dot8(const double value) noexcept {
    // SkScalarToFixed (a saturating truncation of value * 65536 in float),
    // then SkFixedToFDot8: (fixed + 0x80) >> 8.
    const float scaled = static_cast<float>(value) * 65536.0F;
    const float limit = static_cast<float>(std::numeric_limits<std::int32_t>::max());
    const float held = std::clamp(scaled, -limit, limit);
    const std::int64_t fixed = static_cast<std::int64_t>(held);
    return floor_div(fixed + 128, 256);
}

bool paint_frame_image(const FrameImageView& source, const FrameImagePlan& plan, const std::uint8_t opacity,
                       const bool replaces, const stx_skia::blit::BlitTarget& target,
                       const stx_skia::blit::BlitClip& clip, FrameImageScratch& scratch) {
    if (!plan.planned || !readable(source) || !finite_plan(plan)) {
        return false;
    }
    if (opacity == 0U && !replaces) {
        return true;
    }
    // The device rectangle, by its edges' treatment.
    const bool antialiased = plan.edges == FrameImageEdges::antialiased;
    std::int64_t left_dot8 = 0;
    std::int64_t top_dot8 = 0;
    std::int64_t right_dot8 = 0;
    std::int64_t bottom_dot8 = 0;
    AxisSpan columns{};
    AxisSpan rows{};
    if (antialiased) {
        left_dot8 = frame_image_dot8(plan.left);
        top_dot8 = frame_image_dot8(plan.top);
        right_dot8 = frame_image_dot8(plan.right);
        bottom_dot8 = frame_image_dot8(plan.bottom);
        if (left_dot8 >= right_dot8 || top_dot8 >= bottom_dot8) {
            return true;
        }
        columns = AxisSpan{floor_div(left_dot8, 256), floor_div(right_dot8 + 255, 256)};
        rows = AxisSpan{floor_div(top_dot8, 256), floor_div(bottom_dot8 + 255, 256)};
    } else {
        columns = AxisSpan{rounded_edge(plan.left), rounded_edge(plan.right)};
        rows = AxisSpan{rounded_edge(plan.top), rounded_edge(plan.bottom)};
    }
    AxisSpan reach_columns{};
    AxisSpan reach_rows{};
    clip_reach(target, clip, reach_columns, reach_rows);
    columns = AxisSpan{std::max(columns.first, reach_columns.first), std::min(columns.last, reach_columns.last)};
    rows = AxisSpan{std::max(rows.first, reach_rows.first), std::min(rows.last, reach_rows.last)};
    if (columns.last <= columns.first || rows.last <= rows.first) {
        return true;
    }
    const std::int64_t limit = static_cast<std::int64_t>(stx_skia::blit::maximum_extent);
    if (columns.last - columns.first > limit || rows.last - rows.first > limit) {
        return false;
    }
    const std::size_t width = static_cast<std::size_t>(columns.last - columns.first);
    const std::size_t height = static_cast<std::size_t>(rows.last - rows.first);

    // The map's shape, fixed here: the taps of every column and row.
    const bool exact_x = axis_taps(columns, plan.origin_x, plan.scale_x, source.width, plan.wrap,
                                   scratch.column_first, scratch.column_second, scratch.column_weight,
                                   scratch.tap_lower);
    const bool exact_y = axis_taps(rows, plan.origin_y, plan.scale_y, source.height, plan.wrap, scratch.row_first,
                                   scratch.row_second, scratch.row_weight, scratch.tap_lower);
    const bool whole_edges = !antialiased || (dot8_fraction(left_dot8) == 0 && dot8_fraction(top_dot8) == 0 &&
                                              dot8_fraction(right_dot8) == 0 && dot8_fraction(bottom_dot8) == 0);
    if (exact_x && exact_y && whole_edges) {
        bool drawn = false;
        if (blit_blocks(source, columns, rows, opacity, replaces, target, clip, scratch, drawn)) {
            return drawn;
        }
    }
    const bool covered = antialiased && !whole_edges;
    if (covered) {
        edge_coverage(left_dot8, top_dot8, right_dot8, bottom_dot8, columns, rows, scratch);
    }

    // The columns the taps reach, and each tap as an offset into the
    // vertical row.
    std::uint32_t first_column = source.width;
    std::uint32_t last_column = 0U;
    for (std::size_t x = 0U; x < width; ++x) {
        first_column = std::min({first_column, scratch.column_first[x], scratch.column_second[x]});
        last_column = std::max({last_column, scratch.column_first[x], scratch.column_second[x]});
    }
    for (std::size_t x = 0U; x < width; ++x) {
        scratch.column_first[x] = (scratch.column_first[x] - first_column) * 4U;
        scratch.column_second[x] = (scratch.column_second[x] - first_column) * 4U;
    }
    const std::size_t channels = static_cast<std::size_t>(last_column - first_column + 1U) * 4U;
    scratch.vertical.resize(channels);
    const std::size_t row_bytes = width * 4U;
    // Nonzero: the empty span returned above, and width is at most
    // maximum_extent, so the product does not wrap.
    STXLIB_REQUIRE(row_bytes != 0U, "paint_frame_image: an empty row past the span test");
    const std::size_t band_rows = std::max<std::size_t>(1U, std::min(height, band_bytes / row_bytes));
    std::size_t band_size = 0U;
    if (__builtin_mul_overflow(band_rows, row_bytes, &band_size)) {
        return false;
    }
    scratch.band.resize(band_size);
    const std::uint8_t* const pixels = source.pixels.data() + static_cast<std::size_t>(first_column) * 4U;
    const bool copy = replaces && !covered;
    for (std::size_t band_top = 0U; band_top < height; band_top += band_rows) {
        const std::size_t count = std::min(band_rows, height - band_top);
        for (std::size_t line = 0U; line < count; ++line) {
            const std::size_t y = band_top + line;
            const std::uint8_t* const upper = pixels + static_cast<std::size_t>(scratch.row_first[y]) * source.row_bytes;
            const std::uint8_t* const lower =
                pixels + static_cast<std::size_t>(scratch.row_second[y]) * source.row_bytes;
            blend_rows(upper, lower, scratch.row_weight[y], scratch.vertical.data(), channels);
            std::uint8_t* const out = scratch.band.data() + line * row_bytes;
            if (exact_x) {
                pick_columns(scratch.vertical.data(), scratch.column_first.data(), width, out);
            } else {
                filter_columns(scratch.vertical.data(), scratch.column_first.data(), scratch.column_second.data(),
                               scratch.column_weight.data(), width, out);
            }
            if (!covered) {
                continue;
            }
            const std::uint32_t alpha = scratch.row_alpha[y];
            if (alpha >= 256U) {
                // A whole row: only its end columns can be partial.
                cover_pixel(out, scratch.column_cover[0]);
                cover_pixel(out + (width - 1U) * 4U, scratch.column_cover[width - 1U]);
            } else {
                cover_edge_row(out, scratch.column_fraction.data(), alpha, width);
            }
        }
        const stx_skia::blit::PixelSource painted{
            std::span<const std::uint8_t>(scratch.band.data(), count * row_bytes), static_cast<std::uint32_t>(width),
            static_cast<std::uint32_t>(count), row_bytes};
        const std::int64_t top = rows.first + static_cast<std::int64_t>(band_top);
        stx_skia::blit::BlitStatus status = stx_skia::blit::BlitStatus::success;
        if (copy) {
            const stx_skia::blit::CopyRow row{painted, columns.first, top};
            status = stx_skia::blit::copy_rows(target, clip, std::span<const stx_skia::blit::CopyRow>(&row, 1U));
        } else {
            stx_skia::blit::PixelsRow row{};
            row.source = painted;
            row.left = columns.first;
            row.top = top;
            row.opacity = opacity;
            row.solid = source.solid && !covered;
            status = stx_skia::blit::blend_pixels(target, clip, std::span<const stx_skia::blit::PixelsRow>(&row, 1U));
        }
        if (status != stx_skia::blit::BlitStatus::success) {
            return false;
        }
    }
    return true;
}

} // namespace gui_forms::render::frame
