#pragma once

#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/layout/types/layout_types.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/types.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>

// Pieces shared by the details views of ObjectView, ListView and
// TreeListView: the layout of one column header, the order of a column sort
// and the elision of cell text. All three publish their column headers as a
// "column" item system with the same part names; column_header_geometry is
// the one geometry function for those parts.
namespace gui_forms::details_detail {

// One column header's parts in the control's local coordinates. `cell` is
// the column's full header cell, which may extend past the visible header
// band when the view is scrolled sideways.
struct ColumnHeaderGeometry final {
    Rect header{};
    Rect label{};
    Rect sort_glyph{};
    Rect divider{};
    Rect grip{};
};

// Lays out one column header. Distances are logical units multiplied by
// `scale` (ObjectView passes 1, ListView its text scale): the label starts
// six units in and stops 22 units short of the right edge when the column
// is sorted (12 otherwise), the sort glyph is a six-unit square centred ten
// units in from the right edge, the divider is one unit wide inside the
// right edge and three units short of the top and bottom, and the resize
// grip spans four units either side of the right edge. Every part is
// clipped to the visible header (`clip`); the label, glyph and divider also
// to the visible part of their own cell.
inline ColumnHeaderGeometry column_header_geometry(Rect cell, Rect clip, bool sorted,
                                                   double scale) noexcept {
    const double reserved = (sorted ? 22.0 : 12.0) * scale;
    const Rect label{cell.x + 6.0 * scale, cell.y, std::max(0.0, cell.width - reserved), cell.height};
    const double edge = cell.x + cell.width;
    const Rect divider{edge - 1.5, cell.y + 3.0 * scale, 1.0,
                       std::max(0.0, cell.height - 6.0 * scale)};
    const Rect grip{edge - 4.0 * scale, cell.y, 8.0 * scale, cell.height};
    Rect glyph{};
    if (sorted) {
        const double centre = edge - 10.0 * scale;
        glyph = {centre - 3.0 * scale, cell.y + cell.height * 0.5 - 3.0 * scale, 6.0 * scale,
                 6.0 * scale};
    }
    const Rect visible_cell = Rect::intersection(cell, clip);
    ColumnHeaderGeometry result;
    result.header = visible_cell;
    result.label = Rect::intersection(label, visible_cell);
    result.sort_glyph = Rect::intersection(glyph, visible_cell);
    result.divider = Rect::intersection(divider, visible_cell);
    result.grip = Rect::intersection(grip, clip);
    return result;
}

// The band a press on the divider at the right edge of `cell` lands in:
// with the window's hit slop on (SurfaceRoot::set_hit_slop), `reach`
// either side of the edge over the visible header `clip`, the resize
// grip's zone; off, the divider column_header_geometry draws, alone. The
// views' hit tests and their hit areas (collect_hit_areas) both read it.
inline Rect divider_hit_area(Rect cell, Rect clip, double scale, double reach, bool slop) noexcept {
    if (!slop) {
        const Rect drawn = column_header_geometry(cell, clip, false, scale).divider;
        return drawn;
    }
    const double edge = cell.x + cell.width;
    const Rect band{edge - reach, clip.y, reach * 2.0, clip.height};
    const Rect area = Rect::intersection(band, clip);
    return area;
}

// `byte` with ASCII upper case folded to lower case; every other byte as is.
inline unsigned char folded_byte(unsigned char byte) noexcept {
    const bool upper = byte >= 'A' && byte <= 'Z';
    const unsigned char result = upper ? static_cast<unsigned char>(byte - 'A' + 'a') : byte;
    return result;
}

// The order of a column sort: ASCII case folded, then byte order, so
// "apple" and "Apple" keep a fixed order. A shorter text that is a folded
// prefix of a longer one sorts first.
inline bool folded_text_less(std::string_view left, std::string_view right) noexcept {
    const std::size_t shared = std::min(left.size(), right.size());
    for (std::size_t index = 0; index < shared; ++index) {
        const unsigned char a = folded_byte(static_cast<unsigned char>(left[index]));
        const unsigned char b = folded_byte(static_cast<unsigned char>(right[index]));
        if (a != b) {
            return a < b;
        }
    }
    if (left.size() != right.size()) {
        return left.size() < right.size();
    }
    return left < right;
}

// Writes `text` into `out`, cut at a grapheme boundary and ended with an
// ellipsis when it is wider than `width`; `out` is empty when not even the
// ellipsis fits or `width` is not positive. `out` is reused, so a caller
// that elides many cells keeps one buffer. The search is a bounded interval
// search over grapheme counts: each accepted length was measured to fit, but
// shaping that is not monotonic in length can make the result shorter than
// the longest fitting prefix.
inline void elide_to_width(Painter& painter, std::string_view text, FontSpec font, double width,
                           std::string& out) {
    if (width <= 0.0) {
        out.clear();
        return;
    }
    out.assign(text);
    if (painter.measure_text_utf8(text, font).width <= width) {
        return;
    }
    constexpr std::string_view ellipsis = "…";
    if (painter.measure_text_utf8(ellipsis, font).width > width) {
        out.clear();
        return;
    }
    const TextStore store(text);
    std::size_t lower = 0U;
    std::size_t upper = store.grapheme_count().value();
    while (lower < upper) {
        const std::size_t middle = lower + (upper - lower + 1U) / 2U;
        const std::size_t end = store.utf8_offset(GraphemeIndex(middle)).value();
        out.assign(text.substr(0U, end));
        out.append(ellipsis);
        if (painter.measure_text_utf8(out, font).width <= width) {
            lower = middle;
        } else {
            upper = middle - 1U;
        }
    }
    const std::size_t end = store.utf8_offset(GraphemeIndex(lower)).value();
    out.assign(text.substr(0U, end));
    out.append(ellipsis);
}

// elide_to_width measured with `measurer`'s text measurement instead of a
// painter's (the window's text metrics, which a recording painter measures
// with too, assumption A2 of the structure refactor's stage C): for a part
// declaration, which has no painter. The same search and the same result.
inline void elide_to_width(const Control& measurer, std::string_view text, FontSpec font, double width,
                           std::string& out) {
    if (width <= 0.0) {
        out.clear();
        return;
    }
    out.assign(text);
    if (measurer.measure_text_extent_utf8(text, font).logical_size.width <= width) {
        return;
    }
    constexpr std::string_view ellipsis = "…";
    if (measurer.measure_text_extent_utf8(ellipsis, font).logical_size.width > width) {
        out.clear();
        return;
    }
    const TextStore store(text);
    std::size_t lower = 0U;
    std::size_t upper = store.grapheme_count().value();
    while (lower < upper) {
        const std::size_t middle = lower + (upper - lower + 1U) / 2U;
        const std::size_t end = store.utf8_offset(GraphemeIndex(middle)).value();
        out.assign(text.substr(0U, end));
        out.append(ellipsis);
        if (measurer.measure_text_extent_utf8(out, font).logical_size.width <= width) {
            lower = middle;
        } else {
            upper = middle - 1U;
        }
    }
    const std::size_t end = store.utf8_offset(GraphemeIndex(lower)).value();
    out.assign(text.substr(0U, end));
    out.append(ellipsis);
}

// The byte length of `text`'s first `graphemes` graphemes, without the
// spaces an ellipsis would follow, as Painter's ellipsis cut drops them.
inline std::size_t shortened_prefix(const TextStore& store, std::string_view text, std::size_t graphemes) {
    std::size_t bytes = store.utf8_offset(GraphemeIndex(graphemes)).value();
    while (bytes > 0U && text[bytes - 1U] == ' ') {
        --bytes;
    }
    return bytes;
}

// For a layout pass (retained mode: shortened when the layout changes, never
// in paint): writes into `out` the longest grapheme prefix of `text` that,
// ended with an ellipsis, measures at most `width` in `font` by `measurer`'s
// text measurement, or the ellipsis alone when not even one grapheme fits
// (the caller's part clips it), so a cut label still shows that it goes on.
// The caller has found `text` wider than `width`. `out` keeps its capacity
// between passes. The search is elide_to_width's.
inline void shorten_to_width(const Control& measurer, std::string_view text, FontSpec font, double width,
                             std::string& out) {
    constexpr std::string_view ellipsis = "\u2026";
    const TextStore store(text);
    std::size_t lower = 0U;
    std::size_t upper = store.grapheme_count().value();
    while (lower < upper) {
        const std::size_t middle = lower + (upper - lower + 1U) / 2U;
        out.assign(text.substr(0U, shortened_prefix(store, text, middle)));
        out.append(ellipsis);
        if (measurer.measure_text_extent_utf8(out, font).logical_size.width <= width) {
            lower = middle;
        } else {
            upper = middle - 1U;
        }
    }
    out.assign(text.substr(0U, shortened_prefix(store, text, lower)));
    out.append(ellipsis);
}

// Right to left (Control::right_to_left), a details view keeps its layout
// in reading order and mirrors it once at its edges, as Windows Forms'
// RightToLeftLayout does: every rectangle it paints, publishes or places a
// child at goes through shown_rect, and every pointer position through
// reading_point. `frame` is the view's whole local rectangle.

// `reading` as drawn: mirrored about `frame` when `mirrored`.
inline Rect shown_rect(Rect reading, Rect frame, bool mirrored) noexcept {
    if (!mirrored || reading.empty()) {
        return reading;
    }
    const Rect drawn = horizontally_mirrored(reading, frame);
    return drawn;
}

// A drawn point in reading order (a mirror is its own inverse).
inline Point reading_point(Point drawn, Rect frame, bool mirrored) noexcept {
    if (!mirrored) {
        return drawn;
    }
    const Point reading{frame.x + frame.x + frame.width - drawn.x, drawn.y};
    return reading;
}

// Text alignment as drawn: start and end exchange right to left.
inline PartTextAlignment shown_alignment(PartTextAlignment alignment, bool mirrored) noexcept {
    if (!mirrored) {
        return alignment;
    }
    if (alignment == PartTextAlignment::start) {
        return PartTextAlignment::end;
    }
    if (alignment == PartTextAlignment::end) {
        return PartTextAlignment::start;
    }
    return alignment;
}

// Mirrors each present part of `record` (an anatomy record laid out in
// reading order) about `frame`, before it is published.
template <typename Record, std::size_t Count>
void mirror_record(const stx::Array<PartField<Record>, Count>& fields, Record& record, Rect frame) noexcept {
    for (const PartField<Record>& field : fields.view()) {
        PartGeometry& part = record.*(field.member);
        if (part.present) {
            part.bounds = horizontally_mirrored(part.bounds, frame);
        }
    }
}

} // namespace gui_forms::details_detail
