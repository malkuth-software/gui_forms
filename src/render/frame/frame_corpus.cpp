#include "frame_corpus.hpp"
#include "../../core/collections/array.hpp"

#include <stxlib/casts.hpp>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The kernel lab's corpus (frame_corpus.hpp).

namespace gui_forms::render::frame {
namespace {

constexpr stx::Array<std::uint8_t, 8> corpus_magic{'G', 'F', 'C', 'O', 'R', 'P', 'U', 'S'};
constexpr std::uint8_t frame_tag = 1U;
constexpr std::uint8_t item_tag = 2U;
// A record's body is at most this long (a 8192 x 8192 area's two pixel
// copies and a raster of as much, with room): a longer one is malformed.
constexpr std::uint64_t maximum_body_bytes = std::uint64_t{1} << 31U;

std::atomic<FrameCorpusWriter*> capture_writer{nullptr};

// ---- encoding -------------------------------------------------------------

void put_u8(std::vector<std::uint8_t>& out, const std::uint8_t value) {
    out.push_back(value);
}

void put_u32(std::vector<std::uint8_t>& out, const std::uint32_t value) {
    for (std::uint32_t shift = 0U; shift < 32U; shift += 8U) {
        out.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

void put_u64(std::vector<std::uint8_t>& out, const std::uint64_t value) {
    for (std::uint32_t shift = 0U; shift < 64U; shift += 8U) {
        out.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

void put_i64(std::vector<std::uint8_t>& out, const std::int64_t value) {
    put_u64(out, static_cast<std::uint64_t>(value));
}

void put_f64(std::vector<std::uint8_t>& out, const double value) {
    put_u64(out, std::bit_cast<std::uint64_t>(value));
}

void put_bool(std::vector<std::uint8_t>& out, const bool value) {
    out.push_back(value ? 1U : 0U);
}

void put_rect(std::vector<std::uint8_t>& out, const Rect rect) {
    put_f64(out, rect.x);
    put_f64(out, rect.y);
    put_f64(out, rect.width);
    put_f64(out, rect.height);
}

void put_point(std::vector<std::uint8_t>& out, const Point point) {
    put_f64(out, point.x);
    put_f64(out, point.y);
}

void put_colour(std::vector<std::uint8_t>& out, const Color colour) {
    put_u8(out, colour.red);
    put_u8(out, colour.green);
    put_u8(out, colour.blue);
    put_u8(out, colour.alpha);
}

void put_pixel_rect(std::vector<std::uint8_t>& out, const FramePixelRect rect) {
    put_i64(out, rect.left);
    put_i64(out, rect.top);
    put_i64(out, rect.right);
    put_i64(out, rect.bottom);
}

void put_bytes(std::vector<std::uint8_t>& out, const std::span<const std::uint8_t> bytes) {
    put_u64(out, static_cast<std::uint64_t>(bytes.size()));
    out.insert(out.end(), bytes.begin(), bytes.end());
}

void put_font(std::vector<std::uint8_t>& out, const FontSpec& font) {
    put_u8(out, static_cast<std::uint8_t>(font.role));
    put_f64(out, font.size);
    put_u32(out, font.weight);
    put_bool(out, font.italic);
    put_f64(out, font.letter_spacing);
    put_u32(out, font.family.value);
    put_u32(out, font.stack.value);
    put_u32(out, font.language.tag);
}

void put_stroke(std::vector<std::uint8_t>& out, const StrokeStyle& stroke) {
    put_colour(out, stroke.color);
    put_f64(out, stroke.width);
    put_u8(out, static_cast<std::uint8_t>(stroke.join));
    put_f64(out, stroke.miter_limit);
    put_u8(out, static_cast<std::uint8_t>(stroke.cap));
    const std::size_t dashes = stroke.dash_count <= maximum_dash_intervals ? stroke.dash_count : 0U;
    put_u32(out, static_cast<std::uint32_t>(dashes));
    for (std::size_t index = 0U; index < dashes; ++index) {
        put_f64(out, stroke.dashes[index]);
    }
    put_f64(out, stroke.dash_phase);
    put_f64(out, stroke.trim.start);
    put_f64(out, stroke.trim.end);
    put_f64(out, stroke.trim.offset);
}

// The item record's body: the one statement of its field order.
void encode_item(std::vector<std::uint8_t>& out, const FrameCorpusItem& item) {
    const FrameKernelInput& input = *item.input;
    put_u8(out, static_cast<std::uint8_t>(input.kind));
    put_u8(out, static_cast<std::uint8_t>(item.route));
    put_bool(out, item.kernel_takes);
    put_u8(out, static_cast<std::uint8_t>(input.plane));
    put_u32(out, item.level);
    put_bool(out, input.axis_aligned);
    put_bool(out, input.shaped_clip);
    put_bool(out, input.transformed);
    put_f64(out, input.map_a);
    put_f64(out, input.map_d);
    put_f64(out, input.map_e);
    put_f64(out, input.map_f);
    put_rect(out, input.box);
    put_rect(out, input.clip);
    put_colour(out, input.colour);
    // Geometry.
    put_rect(out, input.rect);
    put_f64(out, input.radii.top_left);
    put_f64(out, input.radii.top_right);
    put_f64(out, input.radii.bottom_right);
    put_f64(out, input.radii.bottom_left);
    put_point(out, input.from);
    put_point(out, input.to);
    put_u8(out, static_cast<std::uint8_t>(input.fill_rule));
    put_u32(out, static_cast<std::uint32_t>(input.verbs.size()));
    for (const PaintPathVerb verb : input.verbs) {
        put_u8(out, static_cast<std::uint8_t>(verb));
    }
    put_u32(out, static_cast<std::uint32_t>(input.points.size()));
    for (const Point point : input.points) {
        put_point(out, point);
    }
    put_stroke(out, input.stroke);
    // A raster's or a mask's bytes.
    put_u32(out, input.source_width);
    put_u32(out, input.source_height);
    put_u64(out, static_cast<std::uint64_t>(input.source_row_bytes));
    put_bytes(out, input.source);
    put_i64(out, input.left);
    put_i64(out, input.top);
    put_u8(out, input.opacity);
    put_bool(out, input.replaces);
    put_bool(out, input.solid);
    put_pixel_rect(out, input.interior);
    put_bool(out, input.one_to_one);
    // Gradient.
    put_u8(out, static_cast<std::uint8_t>(input.gradient));
    put_point(out, input.gradient_start);
    put_point(out, input.gradient_end);
    put_f64(out, input.gradient_radius);
    put_f64(out, input.gradient_radii.width);
    put_f64(out, input.gradient_radii.height);
    put_f64(out, input.focal_radius);
    put_u8(out, static_cast<std::uint8_t>(input.spread));
    put_u32(out, static_cast<std::uint32_t>(input.stops.size()));
    for (const GradientStop& stop : input.stops) {
        put_f64(out, stop.offset);
        put_colour(out, stop.color);
    }
    // Shadow.
    put_point(out, input.shadow_offset);
    put_f64(out, input.shadow_blur);
    put_f64(out, input.shadow_spread);
    put_bool(out, input.inset);
    // What was captured.
    put_pixel_rect(out, item.area);
    put_bytes(out, item.before);
    put_bytes(out, item.after);
    put_u64(out, item.old_route_nanoseconds);
    put_u64(out, item.old_route_commands);
    // Version 5: the rest of a turned map, the shaped clip's coverage, the
    // pixels' source and sizes, and a glyph run's state and run.
    put_f64(out, input.map_b);
    put_f64(out, input.map_c);
    put_i64(out, input.clip_left);
    put_i64(out, input.clip_top);
    put_u32(out, input.clip_width);
    put_u32(out, input.clip_height);
    put_u64(out, static_cast<std::uint64_t>(input.clip_coverage.size()));
    for (const std::uint16_t entry : input.clip_coverage) {
        put_u8(out, static_cast<std::uint8_t>(entry));
        put_u8(out, static_cast<std::uint8_t>(entry >> 8U));
    }
    put_u8(out, static_cast<std::uint8_t>(input.pixel_source));
    put_bool(out, input.tiled);
    put_f64(out, input.own_size.width);
    put_f64(out, input.own_size.height);
    put_u32(out, input.shown_width);
    put_u32(out, input.shown_height);
    put_u8(out, static_cast<std::uint8_t>(input.text_state));
    put_u32(out, static_cast<std::uint32_t>(input.text.size()));
    out.insert(out.end(), input.text.begin(), input.text.end());
    put_font(out, input.font);
    put_f64(out, input.text_degrees);
    put_u8(out, static_cast<std::uint8_t>(input.orientation));
    // The shaped clip's outline and its map.
    put_bool(out, input.clip_geometry);
    put_bool(out, input.clip_nested);
    put_bool(out, input.unprepared);
    put_u8(out, static_cast<std::uint8_t>(input.clip_outline));
    put_rect(out, input.clip_rect);
    put_f64(out, input.clip_radii.top_left);
    put_f64(out, input.clip_radii.top_right);
    put_f64(out, input.clip_radii.bottom_right);
    put_f64(out, input.clip_radii.bottom_left);
    put_u8(out, static_cast<std::uint8_t>(input.clip_fill_rule));
    put_u32(out, static_cast<std::uint32_t>(input.clip_verbs.size()));
    for (const PaintPathVerb verb : input.clip_verbs) {
        put_u8(out, static_cast<std::uint8_t>(verb));
    }
    put_u32(out, static_cast<std::uint32_t>(input.clip_points.size()));
    for (const Point point : input.clip_points) {
        put_point(out, point);
    }
    const detail::PaintMap& map = input.clip_map;
    for (const double value : {map.a, map.b, map.c, map.d, map.e, map.f}) {
        put_f64(out, value);
    }
    // Version 6: the image painter's plan.
    const FrameImagePlan& plan = input.image_plan;
    put_bool(out, plan.planned);
    for (const double value : {plan.scale_x, plan.scale_y, plan.origin_x, plan.origin_y, plan.left, plan.top,
                               plan.right, plan.bottom}) {
        put_f64(out, value);
    }
    put_u8(out, static_cast<std::uint8_t>(plan.wrap));
    put_u8(out, static_cast<std::uint8_t>(plan.edges));
}

// ---- decoding -------------------------------------------------------------

// A record's body read field by field; `good` falls at the first field cut
// short and stays down (every later read gives zero).
struct Cursor final {
    std::span<const std::uint8_t> bytes{};
    std::size_t at{};
    bool good{true};

    [[nodiscard]] bool take(const std::size_t count) noexcept {
        if (!good || bytes.size() - at < count) {
            good = false;
            return false;
        }
        return true;
    }
    [[nodiscard]] std::uint8_t u8() noexcept {
        if (!take(1U)) {
            return 0U;
        }
        const std::uint8_t value = bytes[at];
        at += 1U;
        return value;
    }
    [[nodiscard]] std::uint32_t u32() noexcept {
        if (!take(4U)) {
            return 0U;
        }
        std::uint32_t value = 0U;
        for (std::uint32_t index = 0U; index < 4U; ++index) {
            value |= static_cast<std::uint32_t>(bytes[at + index]) << (index * 8U);
        }
        at += 4U;
        return value;
    }
    [[nodiscard]] std::uint64_t u64() noexcept {
        if (!take(8U)) {
            return 0U;
        }
        std::uint64_t value = 0U;
        for (std::uint32_t index = 0U; index < 8U; ++index) {
            value |= static_cast<std::uint64_t>(bytes[at + index]) << (index * 8U);
        }
        at += 8U;
        return value;
    }
    [[nodiscard]] std::int64_t i64() noexcept { return static_cast<std::int64_t>(u64()); }
    [[nodiscard]] double f64() noexcept { return std::bit_cast<double>(u64()); }
    [[nodiscard]] bool flag() noexcept { return u8() != 0U; }
    [[nodiscard]] Rect rect() noexcept {
        const double x = f64();
        const double y = f64();
        const double width = f64();
        const double height = f64();
        const Rect value{x, y, width, height};
        return value;
    }
    [[nodiscard]] Point point() noexcept {
        const double x = f64();
        const double y = f64();
        const Point value{x, y};
        return value;
    }
    [[nodiscard]] Color colour() noexcept {
        const std::uint8_t red = u8();
        const std::uint8_t green = u8();
        const std::uint8_t blue = u8();
        const std::uint8_t alpha = u8();
        const Color value{red, green, blue, alpha};
        return value;
    }
    [[nodiscard]] FramePixelRect pixel_rect() noexcept {
        const std::int64_t left = i64();
        const std::int64_t top = i64();
        const std::int64_t right = i64();
        const std::int64_t bottom = i64();
        const FramePixelRect value{left, top, right, bottom};
        return value;
    }
    // A counted run of bytes copied into `into` (false when cut short).
    void byte_run(std::vector<std::uint8_t>& into) {
        const std::uint64_t count = u64();
        if (!good || count > bytes.size() - at) {
            good = false;
            into.clear();
            return;
        }
        const std::size_t length = static_cast<std::size_t>(count);
        into.assign(bytes.begin() + static_cast<std::ptrdiff_t>(at),
                    bytes.begin() + static_cast<std::ptrdiff_t>(at + length));
        at += length;
    }
};

// An enumeration value read as a byte, or false beyond its count.
[[nodiscard]] bool below(const std::uint8_t value, const std::size_t count) noexcept {
    return static_cast<std::size_t>(value) < count;
}

void decode_font(Cursor& cursor, FontSpec& font) {
    font = FontSpec{};
    const std::uint8_t role = cursor.u8();
    if (!below(role, 3U)) {
        cursor.good = false;
    }
    font.role = static_cast<FontRole>(role);
    font.size = cursor.f64();
    const std::uint32_t weight = cursor.u32();
    font.italic = cursor.flag();
    font.letter_spacing = cursor.f64();
    const std::uint32_t family = cursor.u32();
    const std::uint32_t stack = cursor.u32();
    font.language.tag = cursor.u32();
    if (weight > 0xFFFFU || family > 0xFFFFU || stack > 0xFFFFU) {
        cursor.good = false;
    }
    font.weight = static_cast<std::uint16_t>(weight);
    font.family.value = static_cast<std::uint16_t>(family);
    font.stack.value = static_cast<std::uint16_t>(stack);
}

// Version 5's fields (encode_item's last block).
[[nodiscard]] bool decode_version_5(Cursor& cursor, FrameCorpusRecord& record) {
    FrameKernelInput& input = record.input;
    input.map_b = cursor.f64();
    input.map_c = cursor.f64();
    input.clip_left = cursor.i64();
    input.clip_top = cursor.i64();
    input.clip_width = cursor.u32();
    input.clip_height = cursor.u32();
    const std::uint64_t entries = cursor.u64();
    if (!cursor.good || entries > (cursor.bytes.size() - cursor.at) / 2U) {
        return false;
    }
    record.clip_coverage.resize(static_cast<std::size_t>(entries));
    for (std::uint16_t& entry : record.clip_coverage) {
        const std::uint32_t low = cursor.u8();
        const std::uint32_t high = cursor.u8();
        entry = static_cast<std::uint16_t>(low | (high << 8U));
    }
    const std::uint8_t source = cursor.u8();
    if (!below(source, static_cast<std::size_t>(detail::PixelSource::hatch) + 1U)) {
        return false;
    }
    input.pixel_source = static_cast<detail::PixelSource>(source);
    input.tiled = cursor.flag();
    input.own_size.width = cursor.f64();
    input.own_size.height = cursor.f64();
    input.shown_width = cursor.u32();
    input.shown_height = cursor.u32();
    const std::uint8_t state = cursor.u8();
    if (!below(state, frame_text_state_count)) {
        return false;
    }
    input.text_state = static_cast<FrameTextState>(state);
    const std::uint32_t text = cursor.u32();
    if (!cursor.good || text > cursor.bytes.size() - cursor.at) {
        return false;
    }
    record.text.assign(stxlib::byte_view<const char>(cursor.bytes.data() + cursor.at), text);
    cursor.at += text;
    decode_font(cursor, input.font);
    input.text_degrees = cursor.f64();
    const std::uint8_t orientation = cursor.u8();
    if (!below(orientation, 3U)) {
        return false;
    }
    input.orientation = static_cast<TextOrientation>(orientation);
    input.clip_geometry = cursor.flag();
    input.clip_nested = cursor.flag();
    input.unprepared = cursor.flag();
    const std::uint8_t outline = cursor.u8();
    if (!below(outline, static_cast<std::size_t>(detail::PaintOutline::path) + 1U)) {
        return false;
    }
    input.clip_outline = static_cast<detail::PaintOutline>(outline);
    input.clip_rect = cursor.rect();
    input.clip_radii.top_left = cursor.f64();
    input.clip_radii.top_right = cursor.f64();
    input.clip_radii.bottom_right = cursor.f64();
    input.clip_radii.bottom_left = cursor.f64();
    const std::uint8_t rule = cursor.u8();
    if (!below(rule, 2U)) {
        return false;
    }
    input.clip_fill_rule = static_cast<PolygonFillRule>(rule);
    const std::uint32_t verbs = cursor.u32();
    if (!cursor.good || verbs > cursor.bytes.size() - cursor.at) {
        return false;
    }
    record.clip_verbs.resize(verbs);
    for (PaintPathVerb& verb : record.clip_verbs) {
        const std::uint8_t value = cursor.u8();
        if (!below(value, static_cast<std::size_t>(PaintPathVerb::close) + 1U)) {
            return false;
        }
        verb = static_cast<PaintPathVerb>(value);
    }
    const std::uint32_t points = cursor.u32();
    if (!cursor.good || points > (cursor.bytes.size() - cursor.at) / 16U) {
        return false;
    }
    record.clip_points.resize(points);
    for (Point& point : record.clip_points) {
        point = cursor.point();
    }
    detail::PaintMap& map = input.clip_map;
    for (double* const value : {&map.a, &map.b, &map.c, &map.d, &map.e, &map.f}) {
        *value = cursor.f64();
    }
    return cursor.good;
}

// Version 6's field: the image painter's plan.
[[nodiscard]] bool decode_version_6(Cursor& cursor, FrameKernelInput& input) {
    FrameImagePlan& plan = input.image_plan;
    plan.planned = cursor.flag();
    for (double* const value : {&plan.scale_x, &plan.scale_y, &plan.origin_x, &plan.origin_y, &plan.left, &plan.top,
                                &plan.right, &plan.bottom}) {
        *value = cursor.f64();
    }
    const std::uint8_t wrap = cursor.u8();
    const std::uint8_t edges = cursor.u8();
    if (!below(wrap, frame_image_wrap_count) || !below(edges, frame_image_edges_count)) {
        return false;
    }
    plan.wrap = static_cast<FrameImageWrap>(wrap);
    plan.edges = static_cast<FrameImageEdges>(edges);
    return cursor.good;
}

void decode_stroke(Cursor& cursor, StrokeStyle& stroke) {
    stroke = StrokeStyle{};
    stroke.color = cursor.colour();
    stroke.width = cursor.f64();
    const std::uint8_t join = cursor.u8();
    stroke.miter_limit = cursor.f64();
    const std::uint8_t cap = cursor.u8();
    if (!below(join, 3U) || !below(cap, 3U)) {
        cursor.good = false;
    }
    stroke.join = static_cast<StrokeJoin>(join);
    stroke.cap = static_cast<StrokeCap>(cap);
    const std::uint32_t dashes = cursor.u32();
    if (dashes > maximum_dash_intervals) {
        cursor.good = false;
        return;
    }
    stroke.dash_count = dashes;
    for (std::uint32_t index = 0U; index < dashes; ++index) {
        stroke.dashes[index] = cursor.f64();
    }
    stroke.dash_phase = cursor.f64();
    stroke.trim.start = cursor.f64();
    stroke.trim.end = cursor.f64();
    stroke.trim.offset = cursor.f64();
}

// A kind as numbered in corpus `version`, numbered as now: versions 1 and 2
// had coverage_kept (5) after coverage_mask, read as coverage_mask (its
// records carry no source, so no kernel takes them); the kinds after it
// move down one.
[[nodiscard]] std::uint8_t current_kind(const std::uint8_t kind, const std::uint32_t version) noexcept {
    constexpr std::uint8_t old_coverage_kept = 5U;
    if (version >= 3U || kind < old_coverage_kept) {
        return kind;
    }
    if (kind == old_coverage_kept) {
        return static_cast<std::uint8_t>(FrameRouteKind::coverage_mask);
    }
    return static_cast<std::uint8_t>(kind - 1U);
}

// Decodes an item record of corpus `version` (1 has no gradient radii;
// before 4 no transform flag, found from the map against its frame's
// device scale, `frame_scale`).
[[nodiscard]] bool decode_item(Cursor& cursor, const std::uint32_t version, const double frame_scale,
                               FrameCorpusRecord& record) {
    FrameKernelInput& input = record.input;
    input = FrameKernelInput{};
    const std::uint8_t kind = current_kind(cursor.u8(), version);
    const std::uint8_t route = cursor.u8();
    record.kernel_takes = cursor.flag();
    const std::uint8_t plane = cursor.u8();
    record.level = cursor.u32();
    if (!below(kind, frame_route_kind_count) || !below(route, 2U) || !below(plane, paint_plane_count)) {
        return false;
    }
    input.kind = static_cast<FrameRouteKind>(kind);
    record.route = static_cast<FrameRoute>(route);
    input.plane = static_cast<PaintPlane>(plane);
    input.axis_aligned = cursor.flag();
    input.shaped_clip = cursor.flag();
    if (version >= 4U) {
        input.transformed = cursor.flag();
    }
    input.map_a = cursor.f64();
    input.map_d = cursor.f64();
    if (version < 4U && input.kind != FrameRouteKind::coverage_mask && frame_scale > 0.0) {
        // As frame_kernel_input finds it, the frame's scale for the picture's.
        const double inverse = 1.0 / frame_scale;
        input.transformed = !input.axis_aligned || input.map_a * inverse != 1.0 || input.map_d * inverse != 1.0;
    }
    // Not recorded: a map other than the frame's device scale (a material
    // lies in no transform group, so its map is its picture's scale).
    input.scaled_frame = frame_scale > 0.0 && (input.map_a != frame_scale || input.map_d != frame_scale);
    input.map_e = cursor.f64();
    input.map_f = cursor.f64();
    input.box = cursor.rect();
    input.clip = cursor.rect();
    input.colour = cursor.colour();
    input.rect = cursor.rect();
    input.radii.top_left = cursor.f64();
    input.radii.top_right = cursor.f64();
    input.radii.bottom_right = cursor.f64();
    input.radii.bottom_left = cursor.f64();
    input.from = cursor.point();
    input.to = cursor.point();
    const std::uint8_t rule = cursor.u8();
    if (!below(rule, 2U)) {
        return false;
    }
    input.fill_rule = static_cast<PolygonFillRule>(rule);
    const std::uint32_t verbs = cursor.u32();
    if (!cursor.good || verbs > maximum_paint_path_verbs || verbs > cursor.bytes.size() - cursor.at) {
        return false;
    }
    record.verbs.resize(verbs);
    for (std::uint32_t index = 0U; index < verbs; ++index) {
        record.verbs[index] = static_cast<PaintPathVerb>(cursor.u8());
    }
    const std::uint32_t points = cursor.u32();
    if (!cursor.good || points > maximum_paint_path_points || points > (cursor.bytes.size() - cursor.at) / 16U) {
        return false;
    }
    record.points.resize(points);
    for (std::uint32_t index = 0U; index < points; ++index) {
        record.points[index] = cursor.point();
    }
    decode_stroke(cursor, input.stroke);
    input.source_width = cursor.u32();
    input.source_height = cursor.u32();
    input.source_row_bytes = static_cast<std::size_t>(cursor.u64());
    cursor.byte_run(record.source);
    input.left = cursor.i64();
    input.top = cursor.i64();
    input.opacity = cursor.u8();
    input.replaces = cursor.flag();
    input.solid = cursor.flag();
    input.interior = cursor.pixel_rect();
    input.one_to_one = cursor.flag();
    const std::uint8_t gradient = cursor.u8();
    if (!below(gradient, 4U)) {
        return false;
    }
    input.gradient = static_cast<detail::PaintGradientKind>(gradient);
    input.gradient_start = cursor.point();
    input.gradient_end = cursor.point();
    input.gradient_radius = cursor.f64();
    if (version >= 2U) {
        input.gradient_radii.width = cursor.f64();
        input.gradient_radii.height = cursor.f64();
    }
    input.focal_radius = cursor.f64();
    const std::uint8_t spread = cursor.u8();
    if (!below(spread, 3U)) {
        return false;
    }
    input.spread = static_cast<GradientSpreadMode>(spread);
    const std::uint32_t stops = cursor.u32();
    if (!cursor.good || stops > (cursor.bytes.size() - cursor.at) / 12U) {
        return false;
    }
    record.stops.resize(stops);
    for (std::uint32_t index = 0U; index < stops; ++index) {
        record.stops[index].offset = cursor.f64();
        record.stops[index].color = cursor.colour();
    }
    input.shadow_offset = cursor.point();
    input.shadow_blur = cursor.f64();
    input.shadow_spread = cursor.f64();
    input.inset = cursor.flag();
    record.area = cursor.pixel_rect();
    cursor.byte_run(record.before);
    cursor.byte_run(record.after);
    record.old_route_nanoseconds = cursor.u64();
    record.old_route_commands = cursor.u64();
    if (!cursor.good) {
        return false;
    }
    record.clip_coverage.clear();
    record.text.clear();
    input.image_plan = FrameImagePlan{};
    if (version >= 5U) {
        if (!decode_version_5(cursor, record)) {
            return false;
        }
        if (version >= 6U && !decode_version_6(cursor, input)) {
            return false;
        }
    } else if (input.kind == FrameRouteKind::glyphs) {
        // Before 5 a run's state was not recorded: kept coverage the
        // record carries was current, else the run was the painter's.
        input.text_state = record.source.empty() ? FrameTextState::not_kept : FrameTextState::current;
    }
    // The area's pixels, both copies whole.
    if (record.area.empty() && (!record.before.empty() || !record.after.empty())) {
        return false;
    }
    if (!record.area.empty()) {
        const std::uint64_t width = static_cast<std::uint64_t>(record.area.right - record.area.left);
        const std::uint64_t height = static_cast<std::uint64_t>(record.area.bottom - record.area.top);
        if (width > 65536U || height > 65536U) {
            return false;
        }
        const std::uint64_t pixel_bytes = width * height * 4U;
        if (record.before.size() != pixel_bytes || record.after.size() != pixel_bytes) {
            return false;
        }
    }
    // The spans borrow the record's arrays.
    input.verbs = std::span<const PaintPathVerb>(record.verbs.data(), record.verbs.size());
    input.points = std::span<const Point>(record.points.data(), record.points.size());
    input.source = std::span<const std::uint8_t>(record.source.data(), record.source.size());
    input.stops = std::span<const GradientStop>(record.stops.data(), record.stops.size());
    input.clip_coverage = std::span<const std::uint16_t>(record.clip_coverage.data(), record.clip_coverage.size());
    input.clip_verbs = std::span<const PaintPathVerb>(record.clip_verbs.data(), record.clip_verbs.size());
    input.clip_points = std::span<const Point>(record.clip_points.data(), record.clip_points.size());
    input.text = std::string_view(record.text);
    detail::sample_gradient_ramp(input.stops, record.ramp);
    input.ramp_offsets = std::span<const float>(record.ramp.offsets.data(), record.ramp.offsets.size());
    input.ramp_samples = std::span<const std::uint32_t>(record.ramp.samples.data(), record.ramp.samples.size());
    // Before 6 no plan was recorded: planned as the route plans it.
    if (version < 6U) {
        plan_frame_image(input);
    }
    return true;
}

} // namespace

// ---- writer ---------------------------------------------------------------

FrameCorpusWriter::FrameCorpusWriter(const FrameCorpusSink sink) : sink_(sink) {}

void FrameCorpusWriter::set_label(const std::string_view label) {
    label_.assign(label.data(), label.size());
}

void FrameCorpusWriter::emit(const std::uint8_t tag) {
    if (!good_) {
        return;
    }
    if (sink_.write == nullptr || body_.size() > maximum_body_bytes) {
        good_ = false;
        return;
    }
    record_.clear();
    if (!header_written_) {
        record_.insert(record_.end(), corpus_magic.begin(), corpus_magic.end());
        put_u32(record_, frame_corpus_version);
        put_u32(record_, 0U);
        header_written_ = true;
    }
    put_u8(record_, tag);
    put_u32(record_, static_cast<std::uint32_t>(body_.size()));
    record_.insert(record_.end(), body_.begin(), body_.end());
    good_ = sink_.write(sink_.context, std::span<const std::uint8_t>(record_.data(), record_.size()));
}

void FrameCorpusWriter::begin_frame(const std::uint32_t width, const std::uint32_t height, const double scale,
                                    const bool opaque) {
    body_.clear();
    put_u32(body_, width);
    put_u32(body_, height);
    put_f64(body_, scale);
    put_bool(body_, opaque);
    put_u32(body_, static_cast<std::uint32_t>(label_.size()));
    body_.insert(body_.end(), label_.begin(), label_.end());
    emit(frame_tag);
    if (good_) {
        ++frames_;
    }
}

void FrameCorpusWriter::write_item(const FrameCorpusItem& item) {
    if (item.input == nullptr) {
        return;
    }
    body_.clear();
    encode_item(body_, item);
    emit(item_tag);
    if (good_) {
        ++items_;
    }
}

// ---- reader ---------------------------------------------------------------

FrameCorpusReader::FrameCorpusReader(const FrameCorpusSource source) : source_(source) {}

bool FrameCorpusReader::fill(const std::size_t bytes) {
    body_.resize(bytes);
    if (bytes == 0U) {
        return true;
    }
    if (source_.read == nullptr) {
        return false;
    }
    const std::size_t given = source_.read(source_.context, std::span<std::uint8_t>(body_.data(), body_.size()));
    return given == bytes;
}

FrameCorpusRead FrameCorpusReader::next() {
    if (failed_) {
        return FrameCorpusRead::malformed;
    }
    if (!header_read_) {
        if (!fill(16U)) {
            failed_ = true;
            return FrameCorpusRead::malformed;
        }
        Cursor header{std::span<const std::uint8_t>(body_.data(), body_.size())};
        for (const std::uint8_t expected : corpus_magic) {
            if (header.u8() != expected) {
                failed_ = true;
                return FrameCorpusRead::malformed;
            }
        }
        version_ = header.u32();
        if (version_ < frame_corpus_oldest_version || version_ > frame_corpus_version) {
            failed_ = true;
            return FrameCorpusRead::malformed;
        }
        header_read_ = true;
    }
    while (true) {
        stx::Array<std::uint8_t, 5> head{};
        const std::size_t given =
            source_.read == nullptr ? 0U : source_.read(source_.context, std::span<std::uint8_t>(head.data(), head.size()));
        if (given == 0U) {
            return FrameCorpusRead::end;
        }
        if (given != head.size()) {
            failed_ = true;
            return FrameCorpusRead::malformed;
        }
        Cursor tag_cursor{std::span<const std::uint8_t>(head.data(), head.size())};
        const std::uint8_t tag = tag_cursor.u8();
        const std::uint32_t length = tag_cursor.u32();
        if (length > maximum_body_bytes || !fill(length)) {
            failed_ = true;
            return FrameCorpusRead::malformed;
        }
        Cursor cursor{std::span<const std::uint8_t>(body_.data(), body_.size())};
        if (tag == frame_tag) {
            frame_.width = cursor.u32();
            frame_.height = cursor.u32();
            frame_.scale = cursor.f64();
            frame_.opaque = cursor.flag();
            const std::uint32_t label = cursor.u32();
            if (!cursor.good || label > body_.size() - cursor.at) {
                failed_ = true;
                return FrameCorpusRead::malformed;
            }
            frame_.label.assign(stxlib::byte_view<const char>(body_.data() + cursor.at), label);
            return FrameCorpusRead::frame;
        }
        if (tag == item_tag) {
            if (!decode_item(cursor, version_, frame_.scale, record_)) {
                failed_ = true;
                return FrameCorpusRead::malformed;
            }
            return FrameCorpusRead::item;
        }
        // A tag this version does not know: skipped whole.
    }
}

void set_frame_corpus_capture(FrameCorpusWriter* const writer) noexcept {
    capture_writer.store(writer, std::memory_order_release);
}

FrameCorpusWriter* frame_corpus_capture() noexcept {
    return capture_writer.load(std::memory_order_acquire);
}

} // namespace gui_forms::render::frame
