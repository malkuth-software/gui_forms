#include "../../collections/vector.hpp"
#include "../../collections/buffer.hpp"
#include "gui_forms/engine/lcd_film/lcd_film.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "stxlib/rounding.hpp"

#include "../primitives/kernel/box_blur.hpp"
#include "../primitives/kernel/engine_noise.hpp"
#include "../primitives/kernel/pixel_kernel.hpp"
#include "../../image/resource_pixels.hpp"
#include "../../resources/bundled_images/bundled_images.hpp"
#include "stxlib/math.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <new>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

// The liquid crystal film's bakes and composites (lcd_film.hpp states the
// stack). The procedures are the studies' (theme-perception
// tools/mock_lcd_pane.py and mock_lcd_gauge.py), ported: the study's numpy
// noise becomes the integer hash of engine_noise.hpp (its grain a lattice
// of grain_size logical units, so it keeps its size at every display
// scale; the study's device pixel at scale 2), its bicubic mottle a smoothstep
// value noise over the same cells, its Gaussian blurs the engine's three
// box passes (box_blur.hpp) where the sigma is a pixel or more and a small
// separable Gaussian (soften_plane, the one new kernel here) for the dots'
// sub-pixel edge, and its supersampled needle masks four by four samples a
// pixel, computed from the shapes instead of drawn.

namespace gui_forms::engine_lcd {
namespace {

using engine_primitives::BoxBlurWork;

constexpr double pi = 3.14159265358979323846;

// The study's needle and scale, in its pixels at 560 x 330 (gauge studies
// 1 and 2): the arc's radius, the boss's and the cap's radii, the blade's
// half-widths at the boss and before the tip, where its taper begins and
// ends short of the arc, the tail's end and half-width, the counterweight's
// place and radius.
constexpr double reference_width = 560.0;
constexpr double reference_height = 330.0;
constexpr double reference_radius = 208.0;
constexpr double reference_pivot_down = 0.80;
constexpr double hub_radius = 19.0;
constexpr double cap_radius = 6.5;
constexpr double blade_root_half = 5.5;
constexpr double blade_neck_half = 1.3;
constexpr double blade_neck_short = 30.0;
constexpr double blade_tip_short = 5.0;
constexpr double blade_root = -10.0;
constexpr double tail_end = -40.0;
constexpr double tail_half = 4.0;
constexpr double weight_along = -44.0;
constexpr double weight_radius = 8.5;
// The study's light on the needle: from the upper left and a little in
// front.
constexpr double light_x = -0.6;
constexpr double light_y = -0.8;
// The lamp's four hot spots across the lower edge, as shares of the width,
// and how far below the edge they sit (three units: the study's six device
// pixels at scale 2).
constexpr stx::Array<double, 4> lamp_spot_places{0.14, 0.38, 0.62, 0.86};
constexpr double lamp_spot_below = 3.0;
// The bundled image glass C reads (the scattered window light candy's
// wells carry).
constexpr std::string_view scatter_image = "window-light-2";
// Samples a pixel along each axis for the needle's masks.
constexpr std::int32_t needle_samples = 4;

// -- noise ------------------------------------------------------------------------------------

using engine_noise::lattice_grain;
using engine_noise::unit_noise;

double clamp_unit(double value) noexcept {
    const double clamped = std::clamp(value, 0.0, 1.0);
    return clamped;
}

double smoothstep_unit(double value) noexcept {
    const double t = clamp_unit(value);
    const double eased = t * t * (3.0 - 2.0 * t);
    return eased;
}

// -- checks -----------------------------------------------------------------------------------

std::size_t checked_pixels(DeviceExtent extent, double scale) {
    if (extent.width > maximum_part_raster_side || extent.height > maximum_part_raster_side) {
        throw std::invalid_argument("LCD bake extent past the part raster bound");
    }
    if (!(scale >= minimum_device_scale && scale <= maximum_device_scale)) {
        throw std::invalid_argument("LCD bake scale outside the device scale range");
    }
    const std::size_t pixels = static_cast<std::size_t>(extent.width) * static_cast<std::size_t>(extent.height);
    return pixels;
}

// -- blurs ------------------------------------------------------------------------------------

// `plane` (width x height) moved `dx`, `dy` whole pixels right and down
// (what moves past the edge is dropped, what is uncovered is 0) and blurred
// by `sigma` device pixels with the engine's three box passes, into
// `result`. The plane is quantized to 8 bits for the passes. A sigma whose
// box would be empty leaves the moved plane unblurred.
void shift_and_blur(std::span<const float> plane, std::uint32_t width, std::uint32_t height, std::int32_t dx, std::int32_t dy,
                    double sigma, BoxBlurWork& work, std::vector<float>& result) {
    const std::uint32_t half = engine_primitives::box_blur_half(2.0 * std::max(0.0, sigma), 1.0);
    const std::size_t margin = static_cast<std::size_t>(half) * 3U;
    const std::size_t columns = static_cast<std::size_t>(width) + 2U * margin;
    const std::size_t rows = static_cast<std::size_t>(height) + 2U * margin;
    engine_primitives::prepare_box_blur(work, columns, rows, 1U);
    const std::size_t shift_x = static_cast<std::size_t>(std::clamp(dx, 0, static_cast<std::int32_t>(width)));
    const std::size_t shift_y = static_cast<std::size_t>(std::clamp(dy, 0, static_cast<std::int32_t>(height)));
    const std::size_t copied_columns = width - shift_x;
    const std::size_t copied_rows = height - shift_y;
    for (std::size_t y = 0U; y < copied_rows; ++y) {
        const float* const from = plane.data() + y * width;
        std::uint32_t* const to = work.first.data() + (y + shift_y + margin) * columns + shift_x + margin;
        for (std::size_t x = 0U; x < copied_columns; ++x) {
            to[x] = static_cast<std::uint32_t>(engine_primitives::to_byte(from[x]));
        }
    }
    engine_primitives::blur_three_boxes(work, columns, rows, 1U, half);
    // The passes leave the blurred image at the start of `first`, its rows
    // still `columns` apart; without passes the image sits inside the
    // margin, which is then 0 wide.
    result.resize(static_cast<std::size_t>(width) * height);
    for (std::size_t y = 0U; y < height; ++y) {
        const std::uint32_t* const from = work.first.data() + y * columns;
        float* const to = result.data() + y * width;
        for (std::size_t x = 0U; x < width; ++x) {
            to[x] = static_cast<float>(from[x]) * (1.0F / 255.0F);
        }
    }
}

// Keep the horizontal rows needed for the current vertical window.
// Once y advances, row y - Radius is dead and its slot can be reused.
// A clamped edge borrows the nearest row again. Both sums retain the
// reference tap order, with independent output columns for vectorization.
template <std::size_t Radius>
void filter_rows(std::span<const float> plane, std::size_t width, std::size_t height,
                 const float* taps, float* result) {
    constexpr std::size_t count = Radius * 2U + 1U;
    const std::size_t live = std::min(count, height);
    stx::Buffer<float> storage = stx::Buffer<float>::rectangle(live + 1U, width + Radius * 2U);
    const stx::Buffer<float>::Write loan = storage.mutable_view();
    float* const line = loan.unchecked_span().data();
    float* const ring = line + width + Radius * 2U;
    std::size_t produced = 0;
    for (std::size_t y = 0; y < height; ++y) {
        const std::size_t through = std::min(y + Radius + 1U, height);
        while (produced < through) {
            const float* const source = plane.data() + produced * width;
            std::fill_n(line, Radius, source[0]);
            std::copy_n(source, width, line + Radius);
            std::fill_n(line + Radius + width, Radius, source[width - 1U]);
            float* const dest = ring + (produced % count) * width;
            for (std::size_t x = 0; x < width; ++x) {
                float sum = 0.0F;
                for (std::size_t k = 0; k < count; ++k) {
                    sum += taps[k] * line[x + k];
                }
                dest[x] = sum;
            }
            ++produced;
        }
        stx::Array<const float*, count> rows{};
        for (const stx::Index<count> k : stx::indices<count>()) {
            const std::size_t row = std::clamp(y + k.value(), Radius, height - 1U + Radius) - Radius;
            rows[k] = ring + (row % count) * width;
        }
        float* const dest = result + y * width;
        for (std::size_t x = 0; x < width; ++x) {
            float sum = 0.0F;
            for (const stx::Index<count> k : stx::indices<count>()) {
                sum += taps[k.value()] * rows[k][x];
            }
            dest[x] = sum;
        }
    }
}

// A separable Gaussian of `sigma` device pixels over `plane` (the dots'
// soft edge, under a pixel, where a box pass would be empty), its edges
// extended. Up to four taps either side; a sigma under a twentieth of a
// pixel copies the plane.
void soften_plane(std::span<const float> plane, std::uint32_t width, std::uint32_t height, double sigma,
                  std::vector<float>& result) {
    if (!(sigma >= 0.05) || width == 0U || height == 0U) {
        result.assign(plane.begin(), plane.end());
        return;
    }
    const std::int32_t reach = std::clamp(static_cast<std::int32_t>(std::ceil(sigma * 3.0)), 1, 4);
    stx::Array<float, 9> taps{};
    const stx::View<float> taps_loan = taps.mutable_view();
    std::span<float> taps_view = taps_loan.unchecked_span();
    double total = 0.0;
    std::span<float>::iterator tap_position = taps_view.begin();
    for (std::int32_t offset = -reach; offset <= reach; ++offset) {
        const double weight = std::exp(-0.5 * (static_cast<double>(offset) * offset) / (sigma * sigma));
        *tap_position = static_cast<float>(weight);
        ++tap_position;
        total += weight;
    }
    tap_position = taps_view.begin();
    for (std::int32_t offset = -reach; offset <= reach; ++offset) {
        *tap_position = *tap_position / static_cast<float>(total);
        ++tap_position;
    }
    // The source mask and output planes have distinct owners.
    result.resize(plane.size());
    switch (reach) {
    case 1: filter_rows<1>(plane, width, height, taps.data(), result.data()); break;
    case 2: filter_rows<2>(plane, width, height, taps.data(), result.data()); break;
    case 3: filter_rows<3>(plane, width, height, taps.data(), result.data()); break;
    default: filter_rows<4>(plane, width, height, taps.data(), result.data()); break;
    }
}

// -- the scattered daylight -------------------------------------------------------------------

// The bundled window light's alpha, decoded once for the process: its size
// and one float a pixel. Empty where the image is not shipped, cannot be
// decoded or its storage cannot be had; glass C then shows its wash and
// haze alone.
struct ScatterAlpha final {
    std::uint32_t width{};
    std::uint32_t height{};
    std::vector<float> alpha{};
};

ScatterAlpha decode_scatter_alpha() noexcept {
    ScatterAlpha decoded{};
    try {
        const detail::BundledImage* const found = detail::find_bundled_image(scatter_image);
        if (found == nullptr) {
            return decoded;
        }
        const stxlib::Optional<ImageResourceView> view = detail::bundled_image_view((*found).image);
        if (view.absent()) {
            return decoded;
        }
        const ImageResourceView& resource = *view.value();
        const std::uint32_t width = resource.metadata.width;
        const std::uint32_t height = resource.metadata.height;
        if (width == 0U || height == 0U || width > 4096U || height > 4096U) {
            return decoded;
        }
        const std::size_t row_bytes = static_cast<std::size_t>(width) * 4U;
        stx::Buffer<std::byte> pixels(row_bytes * height);
        const stx::Buffer<std::byte>::Write pixels_loan = pixels.mutable_view();
        std::span<std::byte> pixels_view = pixels_loan.unchecked_span();
        image::ResourcePixelDecoder decoder{};
        const image::PixelTarget target{image::PixelOrder::bgra, image::PixelAlpha::premultiplied};
        const image::ResourcePixelResult result = decoder.decode(resource, target, pixels_view, row_bytes);
        if (result.error != image::ResourcePixelError::none || result.width != width || result.height != height) {
            return decoded;
        }
        decoded.alpha.assign(static_cast<std::size_t>(width) * height, 0.0F);
        std::span<std::byte>::iterator pixel_position = pixels_view.begin();
        // Advance from the start of each BGRA pixel so the last step
        // reaches exactly the end. Alpha is its fourth byte.
        std::vector<float>::iterator alpha_position = decoded.alpha.begin();
        const std::vector<float>::iterator alpha_end = decoded.alpha.end();
        for (; alpha_position != alpha_end; ++alpha_position) {
            *alpha_position = static_cast<float>(std::to_integer<std::uint32_t>(*(pixel_position + 3))) / 255.0F;
            pixel_position += 4;
        }
        decoded.width = width;
        decoded.height = height;
    } catch (const std::bad_alloc&) {
        // The decode's storage (bounded above at 4096 x 4096) cannot be
        // had: no scatter, as for an image not shipped. The finding, the
        // view and the decoder are noexcept, so nothing else is thrown.
        decoded = ScatterAlpha{};
    } catch (const std::length_error&) {
        decoded = ScatterAlpha{};
    }
    return decoded;
}

// Made on first use (thread-safe), never changed after and never destroyed
// (it outlives every bake, exit included).
const ScatterAlpha& scatter_alpha() noexcept {
    static const gui_forms::detail::ProcessStatic<const ScatterAlpha> decoded{&decode_scatter_alpha};
    return decoded.get();
}

// -- the backing ------------------------------------------------------------------------------

// The study's backing (study 1, as drawn) and the lamp's field over it.
void fill_backing(const LcdFilmSettings& film, std::uint32_t width, std::uint32_t height, double scale,
                  std::uint32_t seed, LcdFilmPlanes& planes) {
    const std::size_t pixels = static_cast<std::size_t>(width) * height;
    planes.red.assign(pixels, 0.0F);
    planes.green.assign(pixels, 0.0F);
    planes.blue.assign(pixels, 0.0F);
    planes.lamp_field.assign(pixels, 0.0F);
    if (pixels == 0U) {
        return;
    }
    const double w = static_cast<double>(width);
    const double h = static_cast<double>(height);
    const double base_red = static_cast<double>(film.base.red) / 255.0;
    const double base_green = static_cast<double>(film.base.green) / 255.0;
    const double base_blue = static_cast<double>(film.base.blue) / 255.0;
    // The grain's lattice: grain_size logical units at this exact scale.
    const double grain_cell = std::max(1e-3, film.grain_size) * scale;
    // The streak: a running mean of `run` pixels across each row of its own
    // grain, read from a row of prefix sums.
    // The noise coordinate is a uint32_t. Validate the last coordinate
    // and the prefix sentinel before converting the rounded input.
    const double requested_run = std::max(1.0, std::round(film.streak_run * scale));
    const std::size_t maximum_run = std::min<std::size_t>(UINT32_MAX, SIZE_MAX - 1U) - width;
    if (requested_run > static_cast<double>(maximum_run)) {
        throw std::length_error("LCD streak length exceeds the noise coordinate range");
    }
    const std::size_t run = static_cast<std::size_t>(requested_run);
    stx::Buffer<double> prefix(static_cast<std::size_t>(width) + run + 1U);
    const stx::Buffer<double>::Write prefix_loan = prefix.mutable_view();
    std::span<double> prefix_view = prefix_loan.unchecked_span();
    // The mottle's cells: a coarse grid of noise, each node the mean of a
    // two-by-two block (the study's smoothing), read between nodes with a
    // smoothstep.
    const double cell = std::max(1.0, film.mottle_cell * scale);
    const std::size_t nodes_across = static_cast<std::size_t>(std::ceil(w / cell)) + 2U;
    const std::size_t nodes_down = static_cast<std::size_t>(std::ceil(h / cell)) + 2U;
    stx::Buffer<double> nodes = stx::Buffer<double>::rectangle(nodes_down, nodes_across);
    const stx::Buffer<double>::Write nodes_loan = nodes.mutable_view();
    std::span<double> nodes_view = nodes_loan.unchecked_span();
    std::span<double>::iterator node_position = nodes_view.begin();
    for (std::size_t row = 0U; row < nodes_down; ++row) {
        for (std::size_t column = 0U; column < nodes_across; ++column) {
            const std::uint32_t c = static_cast<std::uint32_t>(column);
            const std::uint32_t r = static_cast<std::uint32_t>(row);
            const double mean = (unit_noise(c, r, seed ^ 11U) + unit_noise(c + 1U, r, seed ^ 11U) +
                                 unit_noise(c, r + 1U, seed ^ 11U) + unit_noise(c + 1U, r + 1U, seed ^ 11U)) *
                                0.25;
            *node_position = mean;
            ++node_position;
        }
    }
    // The lamp's field, separable: its rise and the hot spots' fall down
    // the rows, the hot spots' shape across the columns.
    const double reach = std::max(1e-6, film.lamp_reach) * h;
    const double spot_width = std::max(1e-6, film.lamp_spot_width) * w;
    const double spot_below = lamp_spot_below * scale;
    stx::Buffer<double> spots_across(width);
    const stx::Buffer<double>::Write spots_across_loan = spots_across.mutable_view();
    std::span<double> spots_view = spots_across_loan.unchecked_span();
    stx::Buffer<double> corner_across(width);
    const stx::Buffer<double>::Write corner_across_loan = corner_across.mutable_view();
    std::span<double> corners_view = corner_across_loan.unchecked_span();
    std::span<double>::iterator spot_position = spots_view.begin();
    std::span<double>::iterator corner_position = corners_view.begin();
    for (std::uint32_t x = 0U; x < width; ++x) {
        const double px = static_cast<double>(x) + 0.5;
        double sum = 0.0;
        for (const double place : lamp_spot_places.view()) {
            const double offset = (px - place * w) / spot_width;
            sum += std::exp(-(offset * offset));
        }
        *spot_position = sum;
        const double centred = (px / w - 0.5) * 2.0;
        *corner_position = centred * centred;
        ++spot_position;
        ++corner_position;
    }
    const std::span<double>::iterator prefix_start = prefix_view.begin();
    double green_sum = 0.0;
    for (std::uint32_t y = 0U; y < height; ++y) {
        const double py = static_cast<double>(y) + 0.5;
        std::span<double>::iterator prefix_position = prefix_start;
        std::span<double>::iterator next_prefix_position = prefix_position + 1;
        *prefix_position = 0.0;
        for (std::size_t index = 0U; index < static_cast<std::size_t>(width) + run; ++index) {
            const std::uint32_t sample_x = static_cast<std::uint32_t>(index);
            *next_prefix_position = *prefix_position + lattice_grain(sample_x, y, grain_cell, seed ^ 7U);
            ++prefix_position;
            ++next_prefix_position;
        }
        std::span<double>::iterator prefix_low = prefix_start;
        std::span<double>::iterator prefix_high = prefix_start + static_cast<std::ptrdiff_t>(run);
        std::span<double>::iterator spot_sample = spots_view.begin();
        std::span<double>::iterator corner_sample = corners_view.begin();
        const double rise = std::exp(-(h - py) / reach);
        const double spot_down = (h + spot_below - py) / reach;
        const double spots_down = std::exp(-(spot_down * spot_down));
        const double corner_down = 1.0 - py / h;
        const double cell_y = py / cell;
        const std::size_t node_row = static_cast<std::size_t>(cell_y);
        const double between_y = smoothstep_unit(cell_y - static_cast<double>(node_row));
        const double* const upper = nodes_view.data() + node_row * nodes_across;
        const double* const lower = upper + nodes_across;
        for (std::uint32_t x = 0U; x < width; ++x) {
            const double px = static_cast<double>(x) + 0.5;
            const double sheen = 1.0 + film.sheen * (1.0 - (px / w * film.sheen_across + py / h * film.sheen_down));
            const double grain = lattice_grain(x, y, grain_cell, seed ^ 3U);
            const double streak = (*prefix_high - *prefix_low) / static_cast<double>(run);
            const double cell_x = px / cell;
            const std::size_t node_column = static_cast<std::size_t>(cell_x);
            const double between_x = smoothstep_unit(cell_x - static_cast<double>(node_column));
            const double top = upper[node_column] + (upper[node_column + 1U] - upper[node_column]) * between_x;
            const double bottom = lower[node_column] + (lower[node_column + 1U] - lower[node_column]) * between_x;
            const double mottle = top + (bottom - top) * between_y - 0.5;
            const double tone = sheen + film.grain * grain + film.streak * streak + film.mottle * mottle;
            const std::size_t at = static_cast<std::size_t>(y) * width + x;
            const double red = clamp_unit(tone * base_red + film.pearl * mottle);
            const double green = clamp_unit(tone * base_green);
            const double blue = clamp_unit(tone * base_blue - film.pearl * mottle);
            planes.red[at] = static_cast<float>(red);
            planes.green[at] = static_cast<float>(green);
            planes.blue[at] = static_cast<float>(blue);
            green_sum += green;
            const double corner = 1.0 - film.lamp_corner * *corner_sample * corner_down;
            const double field =
                (film.lamp_floor + film.lamp_rise * rise + film.lamp_spots * spots_down * *spot_sample) * corner;
            planes.lamp_field[at] = static_cast<float>(field);
            ++prefix_low;
            ++prefix_high;
            ++spot_sample;
            ++corner_sample;
        }
    }
    // The film's grain and mottle as a gain on the lamp's light: its green
    // over the mean green, so the lamp's light carries the film's texture.
    const double mean_green = green_sum / static_cast<double>(pixels);
    const float gain = static_cast<float>(mean_green > 0.0 ? 1.0 / mean_green : 0.0);
    for (std::size_t at = 0U; at < pixels; ++at) {
        planes.lamp_field[at] = planes.lamp_field[at] * planes.green[at] * gain;
    }
}

// -- the glass --------------------------------------------------------------------------------

// The faint haze: the study's smooth(noise, 3), a three-pixel box each way
// over its noise at scale 2, as a grain of a box's size (1.5 logical
// units) at a third of the deviation, so it keeps its size at any scale.
void fill_haze(std::uint32_t width, std::uint32_t height, double scale, std::uint32_t seed, double strength,
               std::vector<float>& haze) {
    const std::size_t pixels = static_cast<std::size_t>(width) * height;
    haze.assign(pixels, 0.0F);
    const double cell = 1.5 * scale;
    for (std::uint32_t y = 0U; y < height; ++y) {
        for (std::uint32_t x = 0U; x < width; ++x) {
            const double mean = 0.5 + lattice_grain(x, y, cell, seed ^ 31U) / 3.0;
            haze[static_cast<std::size_t>(y) * width + x] = static_cast<float>(strength * mean);
        }
    }
}

// Glass A: a broad soft band, a pale wall or ceiling.
void add_band(const LcdGlassSettings& glass, std::uint32_t width, std::uint32_t height, std::vector<float>& light) {
    const double h = static_cast<double>(height);
    for (std::uint32_t y = 0U; y < height; ++y) {
        for (std::uint32_t x = 0U; x < width; ++x) {
            const double reach = std::abs((static_cast<double>(x) * 0.45 + static_cast<double>(y)) - 0.42 * h);
            const double band = clamp_unit(1.0 - reach / (0.50 * h));
            light[static_cast<std::size_t>(y) * width + x] += static_cast<float>(glass.band * band * band);
        }
    }
}

// Glass B: a window across the room, two soft panes with a mullion
// between (and the transom across), leaning as a reflection on a tilted
// face does, brightest at one end, with a faint wash toward the top.
void add_window(const LcdGlassSettings& glass, std::uint32_t width, std::uint32_t height, double scale,
                std::vector<float>& light) {
    const double w = static_cast<double>(width);
    const double h = static_cast<double>(height);
    const std::size_t pixels = static_cast<std::size_t>(width) * height;
    const double across_scale = std::max(1e-6, glass.window_width * w);
    const double down_scale = std::max(1e-6, glass.window_height * h);
    const double lean = std::max(1e-6, glass.window_lean * h);
    stx::Buffer<float> panes(pixels);
    stx::Buffer<float> falloff(pixels);
    const stx::Buffer<float>::Write pane_values = panes.mutable_view();
    const stx::Buffer<float>::Write falloff_values = falloff.mutable_view();
    stx::Buffer<float>::Write::Iterator pane = pane_values.begin();
    stx::Buffer<float>::Write::Iterator factor = falloff_values.begin();
    for (std::uint32_t y = 0U; y < height; ++y) {
        const double py = static_cast<double>(y) + 0.5;
        const double v = (py - glass.window_y * h) / down_scale;
        for (std::uint32_t x = 0U; x < width; ++x) {
            const double px = static_cast<double>(x) + 0.5;
            const double u = (px - glass.window_x * w) / across_scale + (py - 0.5 * h) / lean;
            const bool inside = std::abs(u) < 1.0 && std::abs(v) < 1.0;
            const bool frame = std::abs(u) < glass.mullion || std::abs(v + glass.transom) < glass.transom;
            *pane = inside && !frame ? 1.0F : 0.0F;
            *factor = static_cast<float>((1.0 - glass.window_falloff) + glass.window_falloff * (u + 1.0) * 0.5);
            ++pane;
            ++factor;
        }
    }
    BoxBlurWork work{};
    std::vector<float> soft{};
    shift_and_blur(pane_values.unchecked_span(), width, height, 0, 0, glass.window_blur * scale, work, soft);
    factor = falloff_values.begin();
    for (std::uint32_t y = 0U; y < height; ++y) {
        const double wash = glass.wash * clamp_unit(1.0 - (static_cast<double>(y) + 0.5) / h);
        for (std::uint32_t x = 0U; x < width; ++x) {
            const std::size_t at = static_cast<std::size_t>(y) * width + x;
            const double lit = glass.window * static_cast<double>(soft[at]) * static_cast<double>(*factor);
            light[at] += static_cast<float>(lit + wash);
            ++factor;
        }
    }
}

// The scatter alpha at (sx, sy), read bilinearly. sx and sy are clamped to
// the source's last column and row, and the neighbours to the source, so
// every read is inside a source whose alpha holds width x height values.
[[nodiscard]] double sample_scatter(const ScatterAlpha& source, double sx, double sy) noexcept {
    const std::size_t width = source.width;
    const std::size_t last_column = width - 1U;
    const std::size_t last_row = static_cast<std::size_t>(source.height) - 1U;
    const double x = std::clamp(sx, 0.0, static_cast<double>(last_column));
    const double y = std::clamp(sy, 0.0, static_cast<double>(last_row));
    const std::size_t column = std::min(static_cast<std::size_t>(x), last_column);
    const std::size_t row = std::min(static_cast<std::size_t>(y), last_row);
    const std::size_t next_column = std::min(column + 1U, last_column);
    const std::size_t next_row = std::min(row + 1U, last_row);
    const double between_x = x - static_cast<double>(column);
    const double between_y = y - static_cast<double>(row);
    const std::vector<float>& alpha = source.alpha;
    const double top = static_cast<double>(alpha[row * width + column]) +
                       static_cast<double>(alpha[row * width + next_column] - alpha[row * width + column]) * between_x;
    const double bottom =
        static_cast<double>(alpha[next_row * width + column]) +
        static_cast<double>(alpha[next_row * width + next_column] - alpha[next_row * width + column]) * between_x;
    return top + (bottom - top) * between_y;
}

// Glass C: the bundled window light's alpha stretched over the pane and
// turned left for right (the study's alpha[:, ::-1]), read bilinearly, with
// the wash toward the top. Without the image (or with one that does not
// hold its size's values) the wash shows alone, and nothing is read.
void add_scatter(const LcdGlassSettings& glass, std::uint32_t width, std::uint32_t height,
                 std::vector<float>& light) {
    const ScatterAlpha& held = scatter_alpha();
    const bool shown = held.width > 1U && held.height > 1U &&
                       held.alpha.size() == static_cast<std::size_t>(held.width) * held.height;
    const double h = static_cast<double>(height);
    const double step_x = shown ? static_cast<double>(held.width) / static_cast<double>(width) : 0.0;
    const double step_y = shown ? static_cast<double>(held.height) / h : 0.0;
    for (std::uint32_t y = 0U; y < height; ++y) {
        const double wash = glass.wash * clamp_unit(1.0 - (static_cast<double>(y) + 0.5) / h);
        const double sy = (static_cast<double>(y) + 0.5) * step_y - 0.5;
        for (std::uint32_t x = 0U; x < width; ++x) {
            double value = 0.0;
            if (shown) {
                const double turned = static_cast<double>(width - 1U - x) + 0.5;
                value = glass.scatter * sample_scatter(held, turned * step_x - 0.5, sy);
            }
            light[static_cast<std::size_t>(y) * width + x] += static_cast<float>(value + wash);
        }
    }
}

// -- the dots ---------------------------------------------------------------------------------

// The two cells of a grid axis a device pixel can touch, and how much of
// the pixel each lit share covers: indices into a grid padded by one dark
// cell on each side (so a pixel beyond the grid reads a dark cell), with
// their overlaps. A pitch under a device pixel can reach a third cell,
// which is dropped (scales under 1 at the narrowest pitch only).
struct AxisCells final {
    std::uint32_t first{};
    std::uint32_t second{};
    float first_share{};
    float second_share{};
};

stx::Vector<AxisCells> axis_cells(std::uint32_t pixels, double origin, double pitch, double lit,
                                  std::uint32_t cells) {
    stx::Vector<AxisCells> axis(pixels);
    const double padded_last = static_cast<double>(cells) + 1.0;
    std::uint32_t pixel = 0U;
    const stx::Vector<AxisCells>::Write axis_loan = axis.mutable_view();
    for (AxisCells& touched : axis_loan.unchecked_span()) {
        const double position = static_cast<double>(pixel);
        const double cell = std::floor((position - origin) / pitch);
        const double start = origin + cell * pitch;
        const double next_start = start + pitch;
        touched.first = static_cast<std::uint32_t>(std::clamp(cell + 1.0, 0.0, padded_last));
        touched.second = static_cast<std::uint32_t>(std::clamp(cell + 2.0, 0.0, padded_last));
        touched.first_share = static_cast<float>(engine_primitives::interval_overlap(position, start, start + lit));
        touched.second_share =
            static_cast<float>(engine_primitives::interval_overlap(position, next_start, next_start + lit));
        ++pixel;
    }
    return axis;
}

// The coverage of the lit cells of `padded` ((columns + 2) x (rows + 2),
// a dark border round the grid) at every pixel.
void fill_cells(std::span<const AxisCells> across, std::span<const AxisCells> down,
                std::span<const std::uint8_t> padded, std::size_t padded_columns, std::span<float> plane) {
    // One output per Cartesian pair. Both axes clamp their two lookups to
    // the padded grid, including the dark cell at each end.
    std::span<float>::iterator output = plane.begin();
    for (const AxisCells& row : down) {
        const std::uint8_t* const upper = padded.data() + row.first * padded_columns;
        const std::uint8_t* const lower = padded.data() + row.second * padded_columns;
        for (const AxisCells& column : across) {
            const float top = static_cast<float>(upper[column.first]) * column.first_share +
                              static_cast<float>(upper[column.second]) * column.second_share;
            const float bottom = static_cast<float>(lower[column.first]) * column.first_share +
                                 static_cast<float>(lower[column.second]) * column.second_share;
            *output = top * row.first_share + bottom * row.second_share;
            ++output;
        }
    }
}

// -- the needle -------------------------------------------------------------------------------

// A point in the needle's frame: `along` the blade from the pivot, `across`
// it, in device pixels.
struct NeedlePoint final {
    double along{};
    double across{};
};

// Whether (along, across) lies inside the convex polygon `corners` (wound
// either way).
template <std::size_t Count>
bool inside_convex(const stx::Array<NeedlePoint, Count>& corners, double along, double across) noexcept {
    bool any_positive = false;
    bool any_negative = false;
    NeedlePoint from = corners.back();
    for (const NeedlePoint& to : corners.view()) {
        const double cross = (to.along - from.along) * (across - from.across) -
                             (to.across - from.across) * (along - from.along);
        any_positive = any_positive || cross > 0.0;
        any_negative = any_negative || cross < 0.0;
        from = to;
    }
    const bool inside = !(any_positive && any_negative);
    return inside;
}

// The needle's frame at its angle.
struct NeedleFrame final {
    double pivot_x{};
    double pivot_y{};
    double ux{};
    double uy{};
    double vx{};
    double vy{};
    double unit{};
};

NeedlePoint to_needle(const NeedleFrame& frame, double x, double y) noexcept {
    const double dx = x - frame.pivot_x;
    const double dy = y - frame.pivot_y;
    const NeedlePoint point{dx * frame.ux + dy * frame.uy, dx * frame.vx + dy * frame.vy};
    return point;
}

// A rectangle of pixels, [left, right) x [top, bottom), inside the extent.
struct PixelBox final {
    std::uint32_t left{};
    std::uint32_t top{};
    std::uint32_t right{};
    std::uint32_t bottom{};
};

PixelBox box_around(double centre_x, double centre_y, double radius, std::uint32_t width, std::uint32_t height) noexcept {
    PixelBox box{};
    box.left = static_cast<std::uint32_t>(std::clamp(std::floor(centre_x - radius - 1.0), 0.0, static_cast<double>(width)));
    box.top = static_cast<std::uint32_t>(std::clamp(std::floor(centre_y - radius - 1.0), 0.0, static_cast<double>(height)));
    box.right = static_cast<std::uint32_t>(std::clamp(std::ceil(centre_x + radius + 1.0), 0.0, static_cast<double>(width)));
    box.bottom = static_cast<std::uint32_t>(std::clamp(std::ceil(centre_y + radius + 1.0), 0.0, static_cast<double>(height)));
    return box;
}

// One needle part over its box: its coverage at needle_samples squared
// samples a pixel and its colour at the pixel's centre, composited over the
// planes (premultiplied source-over), and its coverage added to `body`.
struct NeedleLayer final {
    double red{};
    double green{};
    double blue{};
};

void composite_needle_pixel(LcdNeedlePlanes& planes, std::size_t at, double coverage, NeedleLayer colour) noexcept {
    const double keep = 1.0 - coverage;
    planes.red[at] = static_cast<float>(clamp_unit(colour.red) * coverage + planes.red[at] * keep);
    planes.green[at] = static_cast<float>(clamp_unit(colour.green) * coverage + planes.green[at] * keep);
    planes.blue[at] = static_cast<float>(clamp_unit(colour.blue) * coverage + planes.blue[at] * keep);
    planes.alpha[at] = static_cast<float>(coverage + planes.alpha[at] * keep);
}

// Whether a coverage rounds to a byte above 0 (the scale mask's box).
bool covers_a_byte(float coverage) noexcept {
    const bool covers = engine_primitives::to_byte(coverage) != 0U;
    return covers;
}

} // namespace

// -- read settings, ceilings and grids --------------------------------------------------------

double lcd_backlight(double level, double ceiling) noexcept {
    const double safe_level = std::isfinite(level) ? std::clamp(level, 0.0, 1.0) : 0.0;
    const double safe_ceiling = std::isfinite(ceiling) ? std::clamp(ceiling, 0.0, maximum_lcd_lamp_ceiling) : 0.0;
    const double backlight = safe_level * safe_ceiling;
    return backlight;
}

bool lcd_dot_lit(double coverage, double threshold) noexcept {
    const bool lit = coverage > threshold;
    return lit;
}

DotBuffer::DotBuffer(std::uint32_t columns, std::uint32_t rows) {
    if (columns > maximum_lcd_dot_side || rows > maximum_lcd_dot_side) {
        throw std::invalid_argument("DotBuffer side past maximum_lcd_dot_side");
    }
    cells_.assign(static_cast<std::size_t>(columns) * rows, 0U);
    columns_ = columns;
    rows_ = rows;
}

bool DotBuffer::lit(std::uint32_t column, std::uint32_t row) const noexcept {
    if (column >= columns_ || row >= rows_) {
        return false;
    }
    const bool shown = cells_[static_cast<std::size_t>(row) * columns_ + column] != 0U;
    return shown;
}

void DotBuffer::set(std::uint32_t column, std::uint32_t row, bool lit) noexcept {
    if (column >= columns_ || row >= rows_) {
        return;
    }
    cells_[static_cast<std::size_t>(row) * columns_ + column] = lit ? 1U : 0U;
}

void DotBuffer::fill(std::uint32_t column, std::uint32_t row, std::uint32_t width, std::uint32_t height,
                     bool lit) noexcept {
    const std::uint32_t right = column >= columns_ ? columns_ : column + std::min(width, columns_ - column);
    const std::uint32_t bottom = row >= rows_ ? rows_ : row + std::min(height, rows_ - row);
    const std::uint8_t value = lit ? 1U : 0U;
    for (std::uint32_t y = row; y < bottom; ++y) {
        for (std::uint32_t x = column; x < right; ++x) {
            cells_[static_cast<std::size_t>(y) * columns_ + x] = value;
        }
    }
}

void DotBuffer::merge(const DotBuffer& other) noexcept {
    const std::uint32_t columns = std::min(columns_, other.columns_);
    const std::uint32_t rows = std::min(rows_, other.rows_);
    for (std::uint32_t y = 0U; y < rows; ++y) {
        for (std::uint32_t x = 0U; x < columns; ++x) {
            const std::uint8_t theirs = other.cells_[static_cast<std::size_t>(y) * other.columns_ + x];
            std::uint8_t& mine = cells_[static_cast<std::size_t>(y) * columns_ + x];
            mine = static_cast<std::uint8_t>(mine | theirs);
        }
    }
}

void DotBuffer::clear() noexcept {
    std::fill(cells_.begin(), cells_.end(), std::uint8_t{0U});
}

std::size_t DotBuffer::lit_count() const noexcept {
    const std::size_t count = static_cast<std::size_t>(std::count(cells_.begin(), cells_.end(), std::uint8_t{1U}));
    return count;
}

void rasterise_lcd_coverage(std::span<const float> samples, std::uint32_t sample_columns, std::uint32_t sample_rows,
                            std::uint32_t samples_per_dot, double threshold, DotBuffer& dots) {
    if (samples_per_dot == 0U) {
        throw std::invalid_argument("rasterise_lcd_coverage needs a sample a dot");
    }
    const std::size_t needed = static_cast<std::size_t>(sample_columns) * sample_rows;
    if (samples.size() < needed) {
        throw std::invalid_argument("rasterise_lcd_coverage has fewer samples than its size");
    }
    const std::uint32_t columns = sample_columns / samples_per_dot;
    const std::uint32_t rows = sample_rows / samples_per_dot;
    DotBuffer grid(columns, rows);
    const double per_dot = static_cast<double>(samples_per_dot) * samples_per_dot;
    for (std::uint32_t row = 0U; row < rows; ++row) {
        for (std::uint32_t column = 0U; column < columns; ++column) {
            double sum = 0.0;
            for (std::uint32_t sy = 0U; sy < samples_per_dot; ++sy) {
                const std::size_t line = static_cast<std::size_t>(row * samples_per_dot + sy) * sample_columns;
                for (std::uint32_t sx = 0U; sx < samples_per_dot; ++sx) {
                    sum += static_cast<double>(samples[line + column * samples_per_dot + sx]);
                }
            }
            grid.set(column, row, lcd_dot_lit(sum / per_dot, threshold));
        }
    }
    dots = std::move(grid);
}

LcdGridShape lcd_grid_shape(double width, double height, const LcdInkSettings& ink) noexcept {
    LcdGridShape shape{};
    if (!(ink.pitch > 0.0) || !std::isfinite(width) || !std::isfinite(height)) {
        return shape;
    }
    const double margin = std::max(0.0, ink.glass_margin);
    const double active_width = std::max(0.0, width - 2.0 * margin);
    const double active_height = std::max(0.0, height - 2.0 * margin);
    const double columns = std::min(std::floor(active_width / ink.pitch), static_cast<double>(maximum_lcd_dot_side));
    const double rows = std::min(std::floor(active_height / ink.pitch), static_cast<double>(maximum_lcd_dot_side));
    shape.columns = static_cast<std::uint32_t>(columns);
    shape.rows = static_cast<std::uint32_t>(rows);
    // The grid centred in the active area, so its spare fraction of a cell
    // falls evenly on both sides.
    shape.left = margin + (active_width - columns * ink.pitch) * 0.5;
    shape.top = margin + (active_height - rows * ink.pitch) * 0.5;
    return shape;
}

LcdGaugeGeometry lcd_gauge_geometry(DeviceExtent extent, double sweep_degrees) noexcept {
    LcdGaugeGeometry geometry{};
    const double width = static_cast<double>(extent.width);
    const double height = static_cast<double>(extent.height);
    geometry.unit = std::min(width / reference_width, height / reference_height);
    geometry.pivot_x = width * 0.5;
    geometry.pivot_y = height * reference_pivot_down;
    geometry.radius = reference_radius * geometry.unit;
    const double degrees = std::isfinite(sweep_degrees) ? std::clamp(sweep_degrees, 5.0, 175.0) : 58.0;
    geometry.sweep = degrees * pi / 180.0;
    return geometry;
}

double lcd_gauge_angle(const LcdGaugeGeometry& geometry, double ratio) noexcept {
    const double safe = std::isfinite(ratio) ? std::clamp(ratio, 0.0, 1.0) : 0.0;
    const double angle = -geometry.sweep + 2.0 * geometry.sweep * safe;
    return angle;
}

LcdPixelBox lcd_needle_box(const LcdNeedleSettings& needle, const LcdGaugeGeometry& geometry, double ratio,
                           DeviceExtent extent) noexcept {
    LcdPixelBox box{};
    if (extent.width == 0U || extent.height == 0U || !(geometry.unit > 0.0)) {
        return box;
    }
    const double u = geometry.unit;
    const double angle = lcd_gauge_angle(geometry, ratio);
    NeedleFrame frame{};
    frame.pivot_x = geometry.pivot_x;
    frame.pivot_y = geometry.pivot_y;
    double angle_sine = 0.0;
    double angle_cosine = 1.0;
    stxlib::math::sincos(angle, angle_sine, angle_cosine);
    frame.ux = angle_sine;
    frame.uy = -angle_cosine;
    frame.vx = -frame.uy;
    frame.vy = frame.ux;
    // The blade's and the tail's corners (bake_lcd_needle's shapes), then
    // the counterweight's and the boss's circles.
    const double radius = geometry.radius;
    const stx::Array<NeedlePoint, 7> corners{{{radius - blade_tip_short * u, 0.0},
                                              {radius - blade_neck_short * u, blade_neck_half * u},
                                              {radius - blade_neck_short * u, -blade_neck_half * u},
                                              {blade_root * u, blade_root_half * u},
                                              {blade_root * u, -blade_root_half * u},
                                              {tail_end * u, tail_half * u},
                                              {tail_end * u, -tail_half * u}}};
    double left = geometry.pivot_x - hub_radius * u;
    double right = geometry.pivot_x + hub_radius * u;
    double top = geometry.pivot_y - hub_radius * u;
    double bottom = geometry.pivot_y + hub_radius * u;
    for (const NeedlePoint& corner : corners.view()) {
        const double x = frame.pivot_x + corner.along * frame.ux + corner.across * frame.vx;
        const double y = frame.pivot_y + corner.along * frame.uy + corner.across * frame.vy;
        left = std::min(left, x);
        right = std::max(right, x);
        top = std::min(top, y);
        bottom = std::max(bottom, y);
    }
    const double weight_x = frame.pivot_x + frame.ux * weight_along * u;
    const double weight_y = frame.pivot_y + frame.uy * weight_along * u;
    left = std::min(left, weight_x - weight_radius * u);
    right = std::max(right, weight_x + weight_radius * u);
    top = std::min(top, weight_y - weight_radius * u);
    bottom = std::max(bottom, weight_y + weight_radius * u);
    // The body's pixels (box_around's spare pixel), then each shadow: the
    // body moved right and down by whole pixels (never left or up, as
    // shift_and_blur moves it) and spread by its three box passes.
    const double body_left = std::floor(left) - 1.0;
    const double body_top = std::floor(top) - 1.0;
    const double body_right = std::ceil(right) + 1.0;
    const double body_bottom = std::ceil(bottom) + 1.0;
    double box_left = body_left;
    double box_top = body_top;
    double box_right = body_right;
    double box_bottom = body_bottom;
    struct Shadow final {
        double x;
        double y;
        double blur;
    };
    const stx::Array<Shadow, 2> shadows{{
        {needle.long_x * u, needle.long_y * u, needle.long_blur * u},
        {needle.tight_x * u, needle.tight_y * u, needle.tight_blur * u},
    }};
    for (const Shadow& shadow : shadows.view()) {
        const std::int64_t shift_x = stxlib::round_to_i64_saturated(shadow.x);
        const double dx = static_cast<double>(std::max(std::int64_t{0}, shift_x));
        const std::int64_t shift_y = stxlib::round_to_i64_saturated(shadow.y);
        const double dy = static_cast<double>(std::max(std::int64_t{0}, shift_y));
        const std::uint32_t half = engine_primitives::box_blur_half(2.0 * std::max(0.0, shadow.blur), 1.0);
        const double reach = static_cast<double>(half) * 3.0 + 1.0;
        box_left = std::min(box_left, body_left + dx - reach);
        box_top = std::min(box_top, body_top + dy - reach);
        box_right = std::max(box_right, body_right + dx + reach);
        box_bottom = std::max(box_bottom, body_bottom + dy + reach);
    }
    const double width = static_cast<double>(extent.width);
    const double height = static_cast<double>(extent.height);
    const double clipped_left = std::clamp(box_left, 0.0, width);
    const double clipped_top = std::clamp(box_top, 0.0, height);
    const double clipped_right = std::clamp(box_right, clipped_left, width);
    const double clipped_bottom = std::clamp(box_bottom, clipped_top, height);
    box.left = static_cast<std::uint32_t>(clipped_left);
    box.top = static_cast<std::uint32_t>(clipped_top);
    box.width = static_cast<std::uint32_t>(clipped_right - clipped_left);
    box.height = static_cast<std::uint32_t>(clipped_bottom - clipped_top);
    return box;
}

// -- bakes ------------------------------------------------------------------------------------

void bake_lcd_film(const LcdFilmSettings& film, DeviceExtent extent, double scale, std::uint32_t seed,
                   LcdFilmPlanes& planes) {
    static_cast<void>(checked_pixels(extent, scale));
    fill_backing(film, extent.width, extent.height, scale, seed, planes);
}

void bake_lcd_glass(const LcdGlassSettings& glass, DeviceExtent extent, double scale, std::uint32_t seed,
                    LcdGlassPlanes& planes) {
    const std::size_t pixels = checked_pixels(extent, scale);
    const std::uint32_t width = extent.width;
    const std::uint32_t height = extent.height;
    planes.shade.assign(pixels, 0.0F);
    planes.light.assign(pixels, 0.0F);
    if (pixels == 0U) {
        return;
    }
    // The bezel's shade along the top and left: the nearer edge's distance
    // over its reach, squared.
    const double reach = std::max(1e-6, glass.bezel * scale);
    for (std::uint32_t y = 0U; y < height; ++y) {
        for (std::uint32_t x = 0U; x < width; ++x) {
            const double nearer = static_cast<double>(std::min(x, y));
            const double edge = clamp_unit(1.0 - nearer / reach);
            planes.shade[static_cast<std::size_t>(y) * width + x] = static_cast<float>(glass.bezel_shade * edge * edge);
        }
    }
    // The room on the glass, then the haze; with no room there is no haze
    // either (the study's glass "none").
    switch (glass.style) {
    case LcdGlassStyle::none: return;
    case LcdGlassStyle::band: add_band(glass, width, height, planes.light); break;
    case LcdGlassStyle::window: add_window(glass, width, height, scale, planes.light); break;
    case LcdGlassStyle::scatter: add_scatter(glass, width, height, planes.light); break;
    default: return; // An unknown style shows the bezel alone, as none does.
    }
    std::vector<float> haze{};
    fill_haze(width, height, scale, seed, glass.haze, haze);
    for (std::size_t at = 0U; at < pixels; ++at) {
        planes.light[at] = static_cast<float>(clamp_unit(planes.light[at] + haze[at]));
    }
}

void bake_lcd_dots(const LcdInkSettings& ink, const DotBuffer& dots, double left, double top, DeviceExtent extent,
                   double scale, double ceiling, LcdInkPlanes& planes) {
    const std::size_t pixels = checked_pixels(extent, scale);
    const std::uint32_t width = extent.width;
    const std::uint32_t height = extent.height;
    if (pixels == 0U || !(ink.pitch > 0.0)) {
        planes.lattice.assign(pixels, 0.0F);
        planes.shadow.assign(pixels, 0.0F);
        planes.sharp.assign(pixels, 0.0F);
        planes.soft.assign(pixels, 0.0F);
        return;
    }
    // Each producer overwrites its whole plane. Keep the warmed bytes
    // until then instead of clearing all four planes on every bake.
    planes.lattice.resize(pixels);
    const double pitch = ink.pitch * scale;
    const double lit = std::clamp(ink.lit_share, 0.0, 1.0) * pitch;
    const std::uint32_t columns = dots.columns();
    const std::uint32_t rows = dots.rows();
    if (static_cast<std::size_t>(columns) > SIZE_MAX - 2U || static_cast<std::size_t>(rows) > SIZE_MAX - 2U) {
        throw std::bad_array_new_length();
    }
    const std::size_t padded_columns = static_cast<std::size_t>(columns) + 2U;
    const std::size_t padded_rows = static_cast<std::size_t>(rows) + 2U;
    stx::Buffer<std::uint8_t> every = stx::Buffer<std::uint8_t>::rectangle(padded_rows, padded_columns);
    const stx::Buffer<std::uint8_t>::Write every_loan = every.mutable_view();
    std::span<std::uint8_t> every_view = every_loan.unchecked_span();
    stx::Buffer<std::uint8_t> shown = stx::Buffer<std::uint8_t>::rectangle(padded_rows, padded_columns);
    const stx::Buffer<std::uint8_t>::Write shown_loan = shown.mutable_view();
    std::span<std::uint8_t> shown_view = shown_loan.unchecked_span();
    std::span<std::uint8_t>::iterator every_position = every_view.begin() +
        static_cast<std::ptrdiff_t>(padded_columns + 1U);
    std::span<std::uint8_t>::iterator shown_position = shown_view.begin() +
        static_cast<std::ptrdiff_t>(padded_columns + 1U);
    for (std::uint32_t row = 0U; row < rows; ++row) {
        for (std::uint32_t column = 0U; column < columns; ++column) {
            *every_position = 1U;
            *shown_position = dots.lit(column, row) ? 1U : 0U;
            ++every_position;
            ++shown_position;
        }
        every_position += 2;
        shown_position += 2;
    }
    const stx::Vector<AxisCells> across = axis_cells(width, left * scale, pitch, lit, columns);
    const stx::Vector<AxisCells> down = axis_cells(height, top * scale, pitch, lit, rows);
    const stx::Vector<AxisCells>::Read across_loan = across.view();
    const std::span<const AxisCells> horizontal = across_loan.unchecked_span();
    const stx::Vector<AxisCells>::Read down_loan = down.view();
    const std::span<const AxisCells> vertical = down_loan.unchecked_span();
    fill_cells(horizontal, vertical, every_view, padded_columns, planes.lattice);
    stx::Buffer<float> mask_storage(pixels);
    const stx::Buffer<float>::Write mask_storage_loan = mask_storage.mutable_view();
    const std::span<float> mask = mask_storage_loan.unchecked_span();
    fill_cells(horizontal, vertical, shown_view, padded_columns, mask);
    BoxBlurWork work{};
    const std::int32_t shift_x = static_cast<std::int32_t>(stxlib::round_to_i64_saturated(ink.shadow_x * scale));
    const std::int32_t shift_y = static_cast<std::int32_t>(stxlib::round_to_i64_saturated(ink.shadow_y * scale));
    shift_and_blur(mask, width, height, shift_x, shift_y, ink.shadow_blur * scale, work, planes.shadow);
    const double safe_ceiling = std::clamp(ceiling, 0.0, maximum_lcd_lamp_ceiling);
    soften_plane(mask, width, height, ink.edge * scale, planes.sharp);
    soften_plane(mask, width, height, (ink.edge + ink.edge_lamp * safe_ceiling) * scale, planes.soft);
}

void bake_lcd_ink(const LcdInkSettings& ink, std::span<const float> mask, DeviceExtent extent, double scale,
                  LcdInkPlanes& planes) {
    const std::size_t pixels = checked_pixels(extent, scale);
    if (mask.size() < pixels) {
        throw std::invalid_argument("bake_lcd_ink's mask is smaller than its extent");
    }
    planes.lattice.clear();
    planes.sharp.assign(mask.begin(), mask.begin() + static_cast<std::ptrdiff_t>(pixels));
    planes.soft = planes.sharp;
    BoxBlurWork work{};
    const std::int32_t shift_x = static_cast<std::int32_t>(stxlib::round_to_i64_saturated(ink.shadow_x * scale));
    const std::int32_t shift_y = static_cast<std::int32_t>(stxlib::round_to_i64_saturated(ink.shadow_y * scale));
    shift_and_blur(planes.sharp, extent.width, extent.height, shift_x, shift_y, ink.shadow_blur * scale, work,
                   planes.shadow);
}

void bake_lcd_needle(const LcdNeedleSettings& needle, const LcdGaugeGeometry& geometry, double ratio,
                     DeviceExtent extent, LcdNeedlePlanes& planes) {
    if (extent.width > maximum_part_raster_side || extent.height > maximum_part_raster_side) {
        throw std::invalid_argument("LCD needle extent past the part raster bound");
    }
    const std::uint32_t width = extent.width;
    const std::uint32_t height = extent.height;
    const std::size_t pixels = static_cast<std::size_t>(width) * height;
    planes.red.assign(pixels, 0.0F);
    planes.green.assign(pixels, 0.0F);
    planes.blue.assign(pixels, 0.0F);
    planes.alpha.assign(pixels, 0.0F);
    planes.long_shadow.assign(pixels, 0.0F);
    planes.tight_shadow.assign(pixels, 0.0F);
    if (pixels == 0U || !(geometry.unit > 0.0)) {
        return;
    }
    const double u = geometry.unit;
    const double angle = lcd_gauge_angle(geometry, ratio);
    NeedleFrame frame{};
    frame.pivot_x = geometry.pivot_x;
    frame.pivot_y = geometry.pivot_y;
    double angle_sine = 0.0;
    double angle_cosine = 1.0;
    stxlib::math::sincos(angle, angle_sine, angle_cosine);
    frame.ux = angle_sine;
    frame.uy = -angle_cosine;
    frame.vx = -frame.uy;
    frame.vy = frame.ux;
    frame.unit = u;
    const double radius = geometry.radius;
    const stx::Array<NeedlePoint, 5> blade{{{blade_root * u, blade_root_half * u},
                                            {radius - blade_neck_short * u, blade_neck_half * u},
                                            {radius - blade_tip_short * u, 0.0},
                                            {radius - blade_neck_short * u, -blade_neck_half * u},
                                            {blade_root * u, -blade_root_half * u}}};
    const stx::Array<NeedlePoint, 4> tail{{{blade_root * u, blade_root_half * u},
                                           {tail_end * u, tail_half * u},
                                           {tail_end * u, -tail_half * u},
                                           {blade_root * u, -blade_root_half * u}}};
    const double weight_x = geometry.pivot_x + frame.ux * weight_along * u;
    const double weight_y = geometry.pivot_y + frame.uy * weight_along * u;
    const double red = static_cast<double>(needle.blade.red) / 255.0;
    const double green = static_cast<double>(needle.blade.green) / 255.0;
    const double blue = static_cast<double>(needle.blade.blue) / 255.0;
    stx::Buffer<float> body_storage(pixels);
    const stx::Buffer<float>::Write body_storage_loan = body_storage.mutable_view();
    const std::span<float> body = body_storage_loan.unchecked_span();
    const double sample_step = 1.0 / static_cast<double>(needle_samples);
    const double per_pixel = 1.0 / static_cast<double>(needle_samples * needle_samples);
    // Which flank faces the light, once for the needle: the ridge's
    // highlight sits half a reference pixel toward it.
    const double facing_light = frame.vx * light_x + frame.vy * light_y;
    const double ridge_side = facing_light > 0.0 ? 1.0 : (facing_light < 0.0 ? -1.0 : 0.0);
    const double taper_length = (reference_radius - blade_neck_short) * u;

    // The blade and its tail: red enamel over a ridge, the flank turned to
    // the light bright and the other in shade, a fine highlight on the
    // ridge, deepening toward the tip. Over the box that holds the tip and
    // the tail's end.
    const PixelBox blade_box = box_around(geometry.pivot_x, geometry.pivot_y, radius + 2.0 * u,
                                          width, height);
    for (std::uint32_t y = blade_box.top; y < blade_box.bottom; ++y) {
        for (std::uint32_t x = blade_box.left; x < blade_box.right; ++x) {
            std::int32_t inside = 0;
            for (std::int32_t sy = 0; sy < needle_samples; ++sy) {
                for (std::int32_t sx = 0; sx < needle_samples; ++sx) {
                    const double px = static_cast<double>(x) + (static_cast<double>(sx) + 0.5) * sample_step;
                    const double py = static_cast<double>(y) + (static_cast<double>(sy) + 0.5) * sample_step;
                    const NeedlePoint point = to_needle(frame, px, py);
                    const bool covered = inside_convex(blade, point.along, point.across) ||
                                         inside_convex(tail, point.along, point.across);
                    inside += covered ? 1 : 0;
                }
            }
            if (inside == 0) {
                continue; // The box is mostly empty; nothing to composite there.
            }
            const double coverage = static_cast<double>(inside) * per_pixel;
            const NeedlePoint centre = to_needle(frame, static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
            const double half = std::clamp(blade_root_half * u - 4.2 * u * clamp_unit(centre.along / taper_length),
                                           0.8 * u, blade_root_half * u);
            const double side = std::clamp(centre.across / half, -1.0, 1.0);
            const double facing = -side * facing_light;
            const double shade = needle.blade_shade + needle.blade_flank * std::tanh(3.0 * facing);
            const double ridge_offset = (centre.across + 0.5 * u * ridge_side) / (0.6 * u);
            const double ridge = std::exp(-(ridge_offset * ridge_offset));
            const double depth = 1.0 - needle.tip_deepen * clamp_unit(centre.along / radius);
            const NeedleLayer colour{red * shade * depth + needle.ridge * ridge,
                                     green * shade * depth + needle.ridge * ridge,
                                     blue * shade * depth + needle.ridge * ridge};
            const std::size_t at = static_cast<std::size_t>(y) * width + x;
            composite_needle_pixel(planes, at, coverage, colour);
            body[at] = static_cast<float>(clamp_unit(body[at] + coverage));
        }
    }
    // The counterweight: a small red dome at the tail's end.
    const double weight_r = weight_radius * u;
    const PixelBox weight_box = box_around(weight_x, weight_y, weight_r, width, height);
    for (std::uint32_t y = weight_box.top; y < weight_box.bottom; ++y) {
        for (std::uint32_t x = weight_box.left; x < weight_box.right; ++x) {
            std::int32_t inside = 0;
            for (std::int32_t sy = 0; sy < needle_samples; ++sy) {
                for (std::int32_t sx = 0; sx < needle_samples; ++sx) {
                    const double dx = static_cast<double>(x) + (static_cast<double>(sx) + 0.5) * sample_step - weight_x;
                    const double dy = static_cast<double>(y) + (static_cast<double>(sy) + 0.5) * sample_step - weight_y;
                    inside += dx * dx + dy * dy <= weight_r * weight_r ? 1 : 0;
                }
            }
            const double coverage = static_cast<double>(inside) * per_pixel;
            const double lit_x = static_cast<double>(x) + 0.5 - (weight_x - 2.2 * u);
            const double lit_y = static_cast<double>(y) + 0.5 - (weight_y - 2.6 * u);
            const double reach = stxlib::math::hypot(lit_x, lit_y) / weight_r;
            const double dome = clamp_unit(1.0 - reach * reach);
            const double body_tone = 0.62 + 0.55 * dome;
            const double highlight = 0.30 * std::pow(dome, 6.0);
            const NeedleLayer colour{red * body_tone + highlight, green * body_tone + highlight,
                                     blue * body_tone + highlight};
            const std::size_t at = static_cast<std::size_t>(y) * width + x;
            composite_needle_pixel(planes, at, coverage, colour);
            body[at] = static_cast<float>(clamp_unit(body[at] + coverage));
        }
    }
    // The boss: turned black metal. Turning leaves fine rings, the light
    // runs across them as two opposed bright sectors, and the bevel round
    // the rim is light toward the lamp and dark away from it.
    const double hub_r = hub_radius * u;
    const double light_angle = stxlib::math::atan2(light_y, light_x);
    const PixelBox hub_box = box_around(geometry.pivot_x, geometry.pivot_y, hub_r, width, height);
    for (std::uint32_t y = hub_box.top; y < hub_box.bottom; ++y) {
        for (std::uint32_t x = hub_box.left; x < hub_box.right; ++x) {
            std::int32_t inside = 0;
            for (std::int32_t sy = 0; sy < needle_samples; ++sy) {
                for (std::int32_t sx = 0; sx < needle_samples; ++sx) {
                    const double dx = static_cast<double>(x) + (static_cast<double>(sx) + 0.5) * sample_step - geometry.pivot_x;
                    const double dy = static_cast<double>(y) + (static_cast<double>(sy) + 0.5) * sample_step - geometry.pivot_y;
                    inside += dx * dx + dy * dy <= hub_r * hub_r ? 1 : 0;
                }
            }
            const double coverage = static_cast<double>(inside) * per_pixel;
            const double hx = static_cast<double>(x) + 0.5 - geometry.pivot_x;
            const double hy = static_cast<double>(y) + 0.5 - geometry.pivot_y;
            const double reach = stxlib::math::hypot(hx, hy) / hub_r;
            const double theta = stxlib::math::atan2(hy, hx);
            const double sectors = std::pow(std::abs(stxlib::math::cos(theta - light_angle)), 6.0);
            // cos(2 pi reach rings) in half turns, so no multiple of pi is rounded.
            const double rings = 0.5 + 0.5 * stxlib::math::cospi(2.0 * reach * needle.boss_rings);
            const double bevel = clamp_unit((reach - 0.80) / 0.20);
            const double toward = -(hx * light_x + hy * light_y) / (hub_r * std::max(reach, 1e-6));
            const double metal = needle.boss + needle.boss_sectors * sectors * (0.75 + 0.25 * rings) * (1.0 - bevel) +
                                 bevel * (0.20 + needle.boss_bevel * toward);
            const double tone = clamp_unit(metal);
            const NeedleLayer colour{tone * 0.96, tone, tone * 1.02};
            const std::size_t at = static_cast<std::size_t>(y) * width + x;
            composite_needle_pixel(planes, at, coverage, colour);
            body[at] = static_cast<float>(clamp_unit(body[at] + coverage));
        }
    }
    // The cap screw: bright domed steel with a slot.
    const double cap_r = cap_radius * u;
    const PixelBox cap_box = box_around(geometry.pivot_x, geometry.pivot_y, cap_r, width, height);
    for (std::uint32_t y = cap_box.top; y < cap_box.bottom; ++y) {
        for (std::uint32_t x = cap_box.left; x < cap_box.right; ++x) {
            std::int32_t inside = 0;
            for (std::int32_t sy = 0; sy < needle_samples; ++sy) {
                for (std::int32_t sx = 0; sx < needle_samples; ++sx) {
                    const double dx = static_cast<double>(x) + (static_cast<double>(sx) + 0.5) * sample_step - geometry.pivot_x;
                    const double dy = static_cast<double>(y) + (static_cast<double>(sy) + 0.5) * sample_step - geometry.pivot_y;
                    inside += dx * dx + dy * dy <= cap_r * cap_r ? 1 : 0;
                }
            }
            const double coverage = static_cast<double>(inside) * per_pixel;
            const double hx = static_cast<double>(x) + 0.5 - geometry.pivot_x;
            const double hy = static_cast<double>(y) + 0.5 - geometry.pivot_y;
            const double reach = stxlib::math::hypot(hx + 1.6 * u, hy + 2.0 * u) / cap_r;
            const double dome = clamp_unit(1.0 - reach * reach);
            const double steel_tone = needle.cap_steel + needle.cap_dome * dome + 0.25 * std::pow(dome, 8.0);
            const double slot_offset = (hx * 0.7071 + hy * 0.7071) / (0.9 * u);
            const double slot = std::exp(-(slot_offset * slot_offset));
            const double tone = clamp_unit(steel_tone * (1.0 - needle.cap_slot * slot));
            const NeedleLayer colour{tone, tone, tone * 0.98};
            const std::size_t at = static_cast<std::size_t>(y) * width + x;
            composite_needle_pixel(planes, at, coverage, colour);
        }
    }
    // The needle rides well above the face: a long soft shadow and a tight
    // one, the distance between them the depth.
    BoxBlurWork work{};
    shift_and_blur(body, width, height,
                   static_cast<std::int32_t>(stxlib::round_to_i64_saturated(needle.long_x * u)),
                   static_cast<std::int32_t>(stxlib::round_to_i64_saturated(needle.long_y * u)),
                   needle.long_blur * u, work, planes.long_shadow);
    shift_and_blur(body, width, height,
                   static_cast<std::int32_t>(stxlib::round_to_i64_saturated(needle.tight_x * u)),
                   static_cast<std::int32_t>(stxlib::round_to_i64_saturated(needle.tight_y * u)),
                   needle.tight_blur * u, work, planes.tight_shadow);
}

// -- contents -----------------------------------------------------------------------------------

LcdDotContent::LcdDotContent(DotBuffer dots) noexcept : dots_(std::move(dots)) {}

std::uint32_t LcdDotContent::kind() const noexcept {
    return lcd_dot_content_kind;
}

bool LcdDotContent::same_content(const PartGeneratorContent& other) const noexcept {
    // The other's type, checked, never its kind() number (audit 2026-12-20
    // Q19-005); the same below.
    const LcdDotContent* const theirs = dynamic_cast<const LcdDotContent*>(&other);
    if (theirs == nullptr) {
        return false;
    }
    const bool same = (*theirs).dots_ == dots_;
    return same;
}

LcdInkMaskContent::LcdInkMaskContent(DeviceExtent extent, std::span<const float> mask) : extent_(extent) {
    const std::size_t width = extent.width;
    const std::size_t height = extent.height;
    if (mask.size() != width * height) {
        throw std::invalid_argument("LcdInkMaskContent's mask is not its extent's size");
    }
    // The box: the first and last rows and columns with any coverage.
    std::size_t first_row = height;
    std::size_t last_row = 0U;
    std::size_t first_column = width;
    std::size_t last_column = 0U;
    for (std::size_t y = 0U; y < height; ++y) {
        const float* const row = mask.data() + y * width;
        const float* const end = row + width;
        const float* const first = std::find_if(row, end, covers_a_byte);
        if (first == end) {
            continue; // A clear row widens nothing.
        }
        const std::reverse_iterator<const float*> reversed_end(row);
        const std::reverse_iterator<const float*> last = std::find_if(std::reverse_iterator<const float*>(end),
                                                                      reversed_end, covers_a_byte);
        first_row = std::min(first_row, y);
        last_row = y;
        first_column = std::min(first_column, static_cast<std::size_t>(first - row));
        last_column = std::max(last_column, static_cast<std::size_t>(last.base() - row) - 1U);
    }
    if (first_row == height) {
        return;
    }
    box_.left = static_cast<std::uint32_t>(first_column);
    box_.top = static_cast<std::uint32_t>(first_row);
    box_.width = static_cast<std::uint32_t>(last_column - first_column + 1U);
    box_.height = static_cast<std::uint32_t>(last_row - first_row + 1U);
    coverage_.resize(static_cast<std::size_t>(box_.width) * box_.height);
    for (std::size_t y = 0U; y < box_.height; ++y) {
        const float* const from = mask.data() + (y + box_.top) * width + box_.left;
        std::uint8_t* const to = coverage_.data() + y * box_.width;
        for (std::size_t x = 0U; x < box_.width; ++x) {
            to[x] = engine_primitives::to_byte(static_cast<double>(from[x]));
        }
    }
}

std::uint32_t LcdInkMaskContent::kind() const noexcept {
    return lcd_ink_mask_content_kind;
}

bool LcdInkMaskContent::same_content(const PartGeneratorContent& other) const noexcept {
    const LcdInkMaskContent* const typed = dynamic_cast<const LcdInkMaskContent*>(&other);
    if (typed == nullptr) {
        return false;
    }
    const LcdInkMaskContent& theirs = *typed;
    const bool same = theirs.extent_ == extent_ && theirs.box_ == box_ && theirs.coverage_ == coverage_;
    return same;
}

void LcdInkMaskContent::fill_mask(std::vector<float>& mask) const {
    const std::size_t width = extent_.width;
    mask.assign(width * extent_.height, 0.0F);
    for (std::size_t y = 0U; y < box_.height; ++y) {
        const std::uint8_t* const from = coverage_.data() + y * box_.width;
        float* const to = mask.data() + (y + box_.top) * width + box_.left;
        for (std::size_t x = 0U; x < box_.width; ++x) {
            to[x] = static_cast<float>(from[x]) * (1.0F / 255.0F);
        }
    }
}

LcdStackContent::LcdStackContent(const LcdInkSettings& ink, const LcdGlassSettings& glass,
                                 std::shared_ptr<const PartGeneratorContent> ink_content) noexcept
    : ink_(ink), glass_(glass), ink_content_(std::move(ink_content)) {}

std::uint32_t LcdStackContent::kind() const noexcept {
    return lcd_stack_content_kind;
}

bool LcdStackContent::same_content(const PartGeneratorContent& other) const noexcept {
    const LcdStackContent* const typed = dynamic_cast<const LcdStackContent*>(&other);
    if (typed == nullptr) {
        return false;
    }
    const LcdStackContent& theirs = *typed;
    if (!(theirs.ink_ == ink_) || !(theirs.glass_ == glass_)) {
        return false;
    }
    const PartGeneratorContent* const mine = ink_content_.get();
    const PartGeneratorContent* const their_ink = theirs.ink_content_.get();
    if (mine == their_ink) {
        return true;
    }
    if (mine == nullptr || their_ink == nullptr || (*mine).kind() != (*their_ink).kind()) {
        return false;
    }
    const bool same = (*mine).same_content(*their_ink);
    return same;
}

LcdNeedlePlacement::LcdNeedlePlacement(DeviceExtent face, std::uint32_t left, std::uint32_t top,
                                       const LcdGlassSettings& glass) noexcept
    : face_(face), left_(left), top_(top), glass_(glass) {}

std::uint32_t LcdNeedlePlacement::kind() const noexcept {
    return lcd_needle_placement_kind;
}

bool LcdNeedlePlacement::same_content(const PartGeneratorContent& other) const noexcept {
    const LcdNeedlePlacement* const typed = dynamic_cast<const LcdNeedlePlacement*>(&other);
    if (typed == nullptr) {
        return false;
    }
    const LcdNeedlePlacement& theirs = *typed;
    const bool same = theirs.face_ == face_ && theirs.left_ == left_ && theirs.top_ == top_ && theirs.glass_ == glass_;
    return same;
}

} // namespace gui_forms::engine_lcd
