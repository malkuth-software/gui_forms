#include "lcd_ink_coverage.hpp"

#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/paint_framebuffer.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/typography/font_families/font_families.hpp"
#include "gui_forms/window.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string_view>
#include <vector>

namespace gui_forms::detail {
namespace {

constexpr Color white = Color::rgba(255, 255, 255);

// The study's scale, in its pixels at 560 x 330 (gauge studies 1 and 2):
// the arc's width, each weight's tick length and width, where the numerals
// and the unit sit and how large they are.
constexpr double arc_width = 2.2;
constexpr double major_length = 20.0;
constexpr double middle_length = 13.0;
constexpr double minor_length = 7.0;
constexpr double major_width = 3.0;
constexpr double middle_width = 2.0;
constexpr double minor_width = 1.3;
constexpr double numeral_inset = 40.0;
constexpr double numeral_size = 22.0;
constexpr double numeral_lift = 12.0;
constexpr double unit_size = 15.0;
constexpr double unit_above = 96.0;
// Points along the arc.
constexpr std::size_t arc_points = 129U;

FontSpec lcd_font(double size) noexcept {
    FontSpec font{};
    font.family = portsmouth_mono_font_family;
    font.role = FontRole::monospace;
    font.size = size;
    return font;
}

// A cleared offscreen frame of `size` logical units at `density`, or null
// where the window cannot make one.
std::unique_ptr<PaintFramebuffer> clear_frame(SurfaceRoot& root, Size size, double density) {
    std::unique_ptr<PaintFramebuffer> frame{};
    try {
        frame = root.create_framebuffer(size, density);
    } catch (...) {
        frame.reset();
    }
    if (!frame) return frame;
    BorrowedMutableSpan<std::byte> clearing = (*frame).pixels();
    for (std::size_t index = 0U; index < clearing.size(); ++index) clearing[index] = std::byte{0};
    return frame;
}

// The frame's alpha over `columns` x `rows` pixels into `coverage`
// (replaced), 0 where the frame is smaller.
void read_alpha(PaintFramebuffer& frame, std::size_t columns, std::size_t rows, std::vector<float>& coverage) {
    coverage.assign(columns * rows, 0.0F);
    const BorrowedMutableSpan<std::byte> pixels = frame.pixels();
    const std::size_t row_bytes = frame.row_bytes();
    const std::size_t width = std::min<std::size_t>(columns, frame.width());
    const std::size_t height = std::min<std::size_t>(rows, frame.height());
    for (std::size_t y = 0U; y < height; ++y) {
        for (std::size_t x = 0U; x < width; ++x) {
            const std::size_t at = y * row_bytes + x * 4U + 3U;
            if (at >= pixels.size()) break;
            coverage[y * columns + x] = static_cast<float>(std::to_integer<unsigned>(pixels[at])) / 255.0F;
        }
    }
}

// The lines of `text`, split at '\n'.
std::vector<std::string_view> text_lines(std::string_view text) {
    std::vector<std::string_view> lines{};
    std::size_t start = 0U;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            lines.push_back(text.substr(start));
            break;
        }
        lines.push_back(text.substr(start, end - start));
        start = end + 1U;
    }
    return lines;
}

} // namespace

bool lcd_text_dots(const Control& control, std::string_view text, const engine_lcd::LcdInkSettings& ink,
                   std::uint32_t columns, std::uint32_t rows, engine_lcd::DotBuffer& dots) {
    dots = engine_lcd::DotBuffer(columns, rows);
    SurfaceRoot* const root = control.attached_surface_root();
    if (root == nullptr || columns == 0U || rows == 0U) return false;
    if (text.empty()) return true;
    // One logical unit a sample, so a dot is lcd_text_samples_per_dot units.
    const double per_dot = static_cast<double>(lcd_text_samples_per_dot);
    const Size size{static_cast<double>(columns) * per_dot, static_cast<double>(rows) * per_dot};
    std::unique_ptr<PaintFramebuffer> frame = clear_frame(*root, size, 1.0);
    if (!frame) return false;
    const FontSpec font = lcd_font(ink.font_dots * per_dot);
    const TextExtent extent = control.measure_text_extent_utf8("0", font);
    const double ascent = extent.ascent > 0.0 ? extent.ascent : ink.font_dots * per_dot * 0.8;
    const std::vector<std::string_view> lines = text_lines(text);
    if ((*frame).begin((*root).image_resources(), Rect{0.0, 0.0, size.width, size.height})) {
        Painter& painter = (*frame).painter();
        for (std::size_t line = 0U; line < lines.size(); ++line) {
            // The study set each line's ascender on the dot row one above
            // its margin (its glyph strip began a row early).
            const double top = (ink.margin_y - 1.0 + static_cast<double>(line) * ink.line_dots) * per_dot;
            if (top >= size.height) break;
            painter.draw_text_utf8(Point{ink.margin_x * per_dot, top + ascent}, lines[line], font, white);
        }
        (*frame).end();
    }
    std::vector<float> coverage{};
    const std::uint32_t sample_columns = columns * lcd_text_samples_per_dot;
    const std::uint32_t sample_rows = rows * lcd_text_samples_per_dot;
    read_alpha(*frame, sample_columns, sample_rows, coverage);
    engine_lcd::rasterise_lcd_coverage(coverage, sample_columns, sample_rows, lcd_text_samples_per_dot, ink.coverage,
                                       dots);
    return true;
}

bool lcd_scale_coverage(const Control& control, DeviceExtent extent, double scale,
                        const engine_lcd::LcdGaugeGeometry& geometry, std::span<const LcdScaleMark> marks,
                        std::string_view unit, std::vector<float>& mask) {
    const std::size_t columns = extent.width;
    const std::size_t rows = extent.height;
    mask.assign(columns * rows, 0.0F);
    SurfaceRoot* const root = control.attached_surface_root();
    if (root == nullptr || columns == 0U || rows == 0U || !(scale > 0.0) || !(geometry.unit > 0.0)) return false;
    const Size size{static_cast<double>(columns) / scale, static_cast<double>(rows) / scale};
    std::unique_ptr<PaintFramebuffer> frame = clear_frame(*root, size, scale);
    if (!frame) return false;
    // The geometry is in device pixels; the painter draws in logical units.
    const double to_logical = 1.0 / scale;
    const double u = geometry.unit * to_logical;
    const double pivot_x = geometry.pivot_x * to_logical;
    const double pivot_y = geometry.pivot_y * to_logical;
    const double radius = geometry.radius * to_logical;
    if ((*frame).begin((*root).image_resources(), Rect{0.0, 0.0, size.width, size.height})) {
        Painter& painter = (*frame).painter();
        std::vector<Point> arc(arc_points);
        for (std::size_t index = 0U; index < arc_points; ++index) {
            const double share = static_cast<double>(index) / static_cast<double>(arc_points - 1U);
            const double angle = -geometry.sweep + 2.0 * geometry.sweep * share;
            arc[index] = Point{pivot_x + radius * std::sin(angle), pivot_y - radius * std::cos(angle)};
        }
        StrokeStyle stroke{};
        stroke.color = white;
        stroke.width = arc_width * u;
        painter.stroke_polyline(arc, stroke);
        const FontSpec numeral_font = lcd_font(numeral_size * u);
        const TextExtent numeral_extent = control.measure_text_extent_utf8("0", numeral_font);
        const double numeral_ascent = numeral_extent.ascent > 0.0 ? numeral_extent.ascent : numeral_size * u * 0.8;
        for (const LcdScaleMark& mark : marks) {
            const double angle = engine_lcd::lcd_gauge_angle(geometry, mark.ratio);
            const double length = mark.weight == LcdMarkWeight::major    ? major_length
                                  : mark.weight == LcdMarkWeight::middle ? middle_length
                                                                         : minor_length;
            const double width = mark.weight == LcdMarkWeight::major    ? major_width
                                 : mark.weight == LcdMarkWeight::middle ? middle_width
                                                                        : minor_width;
            const double sine = std::sin(angle);
            const double cosine = std::cos(angle);
            const Point outer{pivot_x + radius * sine, pivot_y - radius * cosine};
            const Point inner{pivot_x + (radius - length * u) * sine, pivot_y - (radius - length * u) * cosine};
            painter.draw_line(outer, inner, white, width * u);
            if (mark.label.empty()) continue;
            const double label_radius = radius - numeral_inset * u;
            const double label_x = pivot_x + label_radius * sine;
            const double label_y = pivot_y - label_radius * cosine;
            const TextExtent label_extent = control.measure_text_extent_utf8(mark.label, numeral_font);
            const Point origin{label_x - label_extent.logical_size.width * 0.5,
                               label_y - numeral_lift * u + numeral_ascent};
            painter.draw_text_utf8(origin, mark.label, numeral_font, white);
        }
        if (!unit.empty()) {
            const FontSpec unit_font = lcd_font(unit_size * u);
            const TextExtent unit_extent = control.measure_text_extent_utf8(unit, unit_font);
            const double unit_ascent = unit_extent.ascent > 0.0 ? unit_extent.ascent : unit_size * u * 0.8;
            const Point origin{pivot_x - unit_extent.logical_size.width * 0.5, pivot_y - unit_above * u + unit_ascent};
            painter.draw_text_utf8(origin, unit, unit_font, white);
        }
        (*frame).end();
    }
    read_alpha(*frame, columns, rows, mask);
    return true;
}

LcdPartTheme lcd_part_theme(const Control& control, PartRole role, std::string_view part, Rect bounds) {
    LcdPartTheme theme{};
    if (control.attached_surface_root() == nullptr) return theme;
    PartPaint paint{.role = role, .bounds = bounds, .states = control.anatomy_states(),
                    .family = ControlVisualRole::progress};
    paint.key.set(PartKey{part, {}, {}});
    const ThemeEngine::PartPlan plan = control.effective_theme().engine().plan(control, paint);
    theme.primitive = plan.resolution.primitive;
    theme.parameters = plan.resolution.parameters;
    return theme;
}

DeviceExtent lcd_device_extent(Size size, double scale) noexcept {
    DeviceExtent extent{};
    const bool usable = std::isfinite(size.width) && std::isfinite(size.height) && std::isfinite(scale) &&
                        size.width > 0.0 && size.height > 0.0 && scale > 0.0;
    if (!usable) return extent;
    const double limit = static_cast<double>(maximum_part_raster_side);
    extent.width = static_cast<std::uint32_t>(std::clamp(std::round(size.width * scale), 0.0, limit));
    extent.height = static_cast<std::uint32_t>(std::clamp(std::round(size.height * scale), 0.0, limit));
    return extent;
}

std::uint32_t lcd_seed(const Control& control) noexcept {
    std::uint32_t hash = 2166136261U;
    for (const char character : control.stable_id().value()) {
        hash = hash ^ static_cast<std::uint8_t>(character);
        hash = hash * 16777619U;
    }
    return hash;
}

LcdLampTiming lcd_lamp_timing(const engine_lcd::LcdFilmSettings& film) noexcept {
    LcdLampTiming timing{};
    timing.blink_period = film.blink_period;
    timing.flash_rate = film.flash_rate;
    timing.timed_hold = film.timed_hold;
    timing.timed_fade = film.timed_fade;
    return timing;
}

bool lcd_reduced_motion(const Control& control) noexcept {
    const Window* const owner = control.attached_window();
    const bool reduced = owner != nullptr && (*owner).presentation_settings().reduced_motion;
    return reduced;
}

} // namespace gui_forms::detail
