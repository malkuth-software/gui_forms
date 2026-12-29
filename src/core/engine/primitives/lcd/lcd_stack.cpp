#include "lcd_stack.hpp"

#include "../kernel/pixel_kernel.hpp"
#include "stxlib/rounding.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "../../../allocation/process_scope/process_lock.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <stdexcept>
#include <vector>

namespace gui_forms::engine_primitives::lcd_stack {
namespace {

constexpr double byte_unit = 1.0 / 255.0;
// The lamp's field under the dots, as its mean: the share of the lamp the
// dots leak is drawn against it (lcd_ink's).
constexpr double leak_field = 0.5;

// The pixels of `extent`, a part's (house style §8: the whole shape is
// checked before the planes are sized): each side within
// maximum_part_raster_side, which keeps the product far inside std::size_t.
// Throws std::invalid_argument past it, as the bakes do.
std::size_t checked_pixels(DeviceExtent extent) {
    if (extent.width > maximum_part_raster_side || extent.height > maximum_part_raster_side) {
        throw std::invalid_argument("LCD stack extent past the part raster bound");
    }
    const std::size_t pixels = static_cast<std::size_t>(extent.width) * static_cast<std::size_t>(extent.height);
    return pixels;
}

std::uint16_t to_lamp_step(float field) noexcept {
    const double steps = std::clamp(static_cast<double>(field) / lamp_field_unit, 0.0, 65535.0);
    const std::uint16_t step = static_cast<std::uint16_t>(stxlib::round_to_i64_saturated(steps));
    return step;
}

// `mask` (of `from`) over `to`, into `stretched` (replaced): pixel for
// pixel when the extents differ by a pixel at most each way (the control
// rounds its extent, the engine rounds a part's up), what is past the mask
// clear; otherwise stretched by its nearest pixel, as for a gauge whose
// scale was drawn at another display scale, until its control draws it
// again.
void stretch_mask(std::span<const float> mask, DeviceExtent from, DeviceExtent to, std::vector<float>& stretched) {
    const std::size_t width = to.width;
    const std::size_t height = to.height;
    stretched.assign(width * height, 0.0F);
    if (from.width == 0U || from.height == 0U) {
        return;
    }
    const bool aligned = std::max(from.width, to.width) - std::min(from.width, to.width) <= 1U &&
                         std::max(from.height, to.height) - std::min(from.height, to.height) <= 1U;
    if (aligned) {
        const std::size_t columns = std::min<std::size_t>(width, from.width);
        const std::size_t rows = std::min<std::size_t>(height, from.height);
        for (std::size_t y = 0U; y < rows; ++y) {
            for (std::size_t x = 0U; x < columns; ++x) {
                stretched[y * width + x] = mask[y * from.width + x];
            }
        }
        return;
    }
    for (std::size_t y = 0U; y < height; ++y) {
        const std::size_t source_y = std::min<std::size_t>(from.height - 1U, y * from.height / height);
        for (std::size_t x = 0U; x < width; ++x) {
            const std::size_t source_x = std::min<std::size_t>(from.width - 1U, x * from.width / width);
            stretched[y * width + x] = mask[source_y * from.width + source_x];
        }
    }
}

// The bezel's shade by the nearer edge's distance (lcd_glass's: the
// distance over its reach, squared), into `bezel` (replaced), up to the
// first distance past the reach, which reads 0.
void fill_bezel(const engine_lcd::LcdGlassSettings& glass, double scale, std::vector<float>& bezel) {
    const double reach = std::max(1e-6, glass.bezel * scale);
    const std::size_t last = static_cast<std::size_t>(std::ceil(reach));
    bezel.assign(last + 1U, 0.0F);
    for (std::size_t distance = 0U; distance <= last; ++distance) {
        const double edge = std::clamp(1.0 - static_cast<double>(distance) / reach, 0.0, 1.0);
        bezel[distance] = static_cast<float>(glass.bezel_shade * edge * edge);
    }
}

// Whether any of the ink's three planes has a byte above 0 at `at`.
bool inked_at(const engine_lcd::LcdInkPlanes& ink, std::size_t at) noexcept {
    const bool inked = to_byte(ink.shadow[at]) != 0U || to_byte(ink.sharp[at]) != 0U || to_byte(ink.soft[at]) != 0U;
    return inked;
}

// The box of the ink's pixels with any byte above 0; empty for none.
engine_lcd::LcdPixelBox ink_box_of(const engine_lcd::LcdInkPlanes& ink, DeviceExtent extent) noexcept {
    const std::size_t width = extent.width;
    const std::size_t height = extent.height;
    std::size_t first_row = height;
    std::size_t last_row = 0U;
    std::size_t first_column = width;
    std::size_t last_column = 0U;
    for (std::size_t y = 0U; y < height; ++y) {
        std::size_t first = width;
        std::size_t last = 0U;
        for (std::size_t x = 0U; x < width; ++x) {
            if (!inked_at(ink, y * width + x)) {
                continue; // Most of a pane is film alone.
            }
            first = std::min(first, x);
            last = x;
        }
        if (first == width) {
            continue; // A row with no ink widens nothing.
        }
        first_row = std::min(first_row, y);
        last_row = y;
        first_column = std::min(first_column, first);
        last_column = std::max(last_column, last);
    }
    engine_lcd::LcdPixelBox box{};
    if (first_row == height) {
        return box;
    }
    box.left = static_cast<std::uint32_t>(first_column);
    box.top = static_cast<std::uint32_t>(first_row);
    box.width = static_cast<std::uint32_t>(last_column - first_column + 1U);
    box.height = static_cast<std::uint32_t>(last_row - first_row + 1U);
    return box;
}

// One row of the face: its planes from column 0, and its row of the
// destination.
struct FaceRow final {
    const std::uint8_t* film{};
    const std::uint16_t* lamp{};
    const std::uint8_t* lattice{};
    const std::uint8_t* light{};
    std::uint8_t* out{};
    std::uint32_t y{};
};

// The ink's planes for a run of a row, read at column x - origin.
struct InkRun final {
    const std::uint8_t* shadow{};
    const std::uint8_t* sharp{};
    const std::uint8_t* soft{};
    std::size_t origin{};
};

// Columns [first, end) of `row`: over the film (the room's light, the
// lamp's on the same film) the lattice and the shadow darken, the dots
// cover and pass a little lamp, then the glass keeps (1 - shade)(1 - light)
// and adds its light.
void compose_face_run(const FaceRow& row, const InkRun& ink, std::size_t first, std::size_t end,
                      const std::vector<float>& bezel, const FaceLevels& levels) noexcept {
    const std::size_t last_distance = bezel.size() - 1U;
    const std::size_t y = row.y;
    for (std::size_t x = first; x < end; ++x) {
        const double red = static_cast<double>(row.film[x * 3U]) * byte_unit;
        const double green = static_cast<double>(row.film[x * 3U + 1U]) * byte_unit;
        const double blue = static_cast<double>(row.film[x * 3U + 2U]) * byte_unit;
        const double field = static_cast<double>(row.lamp[x]) * lamp_field_unit;
        const double film_red = red * levels.room + field * levels.lamp_red;
        const double film_green = green * levels.room + field * levels.lamp_green;
        const double film_blue = blue * levels.room + field * levels.lamp_blue;
        const double cells = static_cast<double>(row.lattice[x]) * byte_unit;
        const std::size_t at = x - ink.origin;
        const double shadow = static_cast<double>(ink.shadow[at]) * byte_unit;
        const double sharp = static_cast<double>(ink.sharp[at]) * byte_unit;
        const double soft = static_cast<double>(ink.soft[at]) * byte_unit;
        const double darken = (1.0 - levels.ghost * cells) * (1.0 - levels.shadow * shadow);
        const double dot = (sharp + (soft - sharp) * levels.soft_mix) * levels.block;
        const double cover = darken * (1.0 - dot);
        const double shade = bezel[std::min(std::min(x, y), last_distance)];
        const double light = static_cast<double>(row.light[x]) * byte_unit;
        const double keep = (1.0 - shade) * (1.0 - light);
        std::uint8_t* const pixel = row.out + x * 4U;
        pixel[0] = to_byte(light + keep * (film_blue * cover + levels.ink_blue * dot));
        pixel[1] = to_byte(light + keep * (film_green * cover + levels.ink_green * dot));
        pixel[2] = to_byte(light + keep * (film_red * cover + levels.ink_red * dot));
        pixel[3] = 255U;
    }
}

} // namespace

std::size_t FacePlanes::held_bytes() const noexcept {
    const std::size_t bytes = film.capacity() + lamp.capacity() * sizeof(std::uint16_t) + lattice.capacity() +
                              shadow.capacity() + sharp.capacity() + soft.capacity() + light.capacity() +
                              bezel.capacity() * sizeof(float) + zeros.capacity();
    return bytes;
}

std::size_t SpritePlanes::held_bytes() const noexcept {
    const std::size_t bytes = colour.capacity() + long_shadow.capacity() + tight_shadow.capacity() +
                              light.capacity() + bezel.capacity() * sizeof(float) + zeros.capacity();
    return bytes;
}

FaceLevels face_levels(const engine_lcd::LcdFilmSettings& film, const engine_lcd::LcdInkSettings& ink,
                       double film_backlight, double ink_backlight, double ceiling, Color lamp) noexcept {
    FaceLevels levels{};
    const double lamp_red = static_cast<double>(lamp.red) / 255.0;
    const double lamp_green = static_cast<double>(lamp.green) / 255.0;
    const double lamp_blue = static_cast<double>(lamp.blue) / 255.0;
    levels.room = 1.0 - film.lamp_dim * film_backlight;
    levels.lamp_red = lamp_red * film_backlight;
    levels.lamp_green = lamp_green * film_backlight;
    levels.lamp_blue = lamp_blue * film_backlight;
    levels.soft_mix = ceiling > 0.0 ? std::clamp(ink_backlight / ceiling, 0.0, 1.0) : 0.0;
    levels.ghost = ink.ghost + ink.ghost_lamp * ink_backlight;
    levels.shadow = ink.shadow * (1.0 - ink.shadow_fade * ink_backlight);
    levels.block = std::clamp(ink.ink_opacity - ink.ink_drop * ink_backlight, 0.0, 1.0);
    const double leak = ink.leak * leak_field * ink_backlight;
    levels.ink_red = static_cast<double>(ink.ink.red) / 255.0 + lamp_red * leak;
    levels.ink_green = static_cast<double>(ink.ink.green) / 255.0 + lamp_green * leak;
    levels.ink_blue = static_cast<double>(ink.ink.blue) / 255.0 + lamp_blue * leak;
    return levels;
}

void bake_ink_planes(const engine_lcd::LcdInkSettings& ink, const PartGeneratorContent* content, Size logical_size,
                     DeviceExtent extent, double scale, double ceiling, engine_lcd::LcdInkPlanes& planes) {
    // Each content's type, checked, never its kind() number (audit
    // 2026-12-20 Q19-005).
    const engine_lcd::LcdInkMaskContent* const masked =
        content != nullptr ? dynamic_cast<const engine_lcd::LcdInkMaskContent*>(content) : nullptr;
    if (masked != nullptr) {
        const engine_lcd::LcdInkMaskContent& scale_ink = *masked;
        std::vector<float> mask{};
        scale_ink.fill_mask(mask);
        if (scale_ink.extent() == extent) {
            engine_lcd::bake_lcd_ink(ink, mask, extent, scale, planes);
            return;
        }
        std::vector<float> stretched{};
        stretch_mask(mask, scale_ink.extent(), extent, stretched);
        engine_lcd::bake_lcd_ink(ink, stretched, extent, scale, planes);
        return;
    }
    const engine_lcd::LcdGridShape shape = engine_lcd::lcd_grid_shape(logical_size.width, logical_size.height, ink);
    const engine_lcd::LcdDotContent* const dotted =
        content != nullptr ? dynamic_cast<const engine_lcd::LcdDotContent*>(content) : nullptr;
    if (dotted != nullptr) {
        const engine_lcd::LcdDotContent& lit = *dotted;
        engine_lcd::bake_lcd_dots(ink, lit.dots(), shape.left, shape.top, extent, scale, ceiling, planes);
        return;
    }
    const engine_lcd::DotBuffer empty(shape.columns, shape.rows);
    engine_lcd::bake_lcd_dots(ink, empty, shape.left, shape.top, extent, scale, ceiling, planes);
}

void prepare_face(const engine_lcd::LcdFilmSettings& film, const engine_lcd::LcdStackContent* stack,
                  Size logical_size, DeviceExtent extent, double scale, std::uint32_t seed, double ceiling,
                  FacePlanes& planes) {
    const std::size_t width = extent.width;
    const std::size_t pixels = checked_pixels(extent);
    planes.extent = extent;
    {
        engine_lcd::LcdFilmPlanes backing{};
        engine_lcd::bake_lcd_film(film, extent, scale, seed, backing);
        planes.film.resize(pixels * 3U);
        planes.lamp.resize(pixels);
        for (std::size_t at = 0U; at < pixels; ++at) {
            planes.film[at * 3U] = to_byte(backing.red[at]);
            planes.film[at * 3U + 1U] = to_byte(backing.green[at]);
            planes.film[at * 3U + 2U] = to_byte(backing.blue[at]);
            planes.lamp[at] = to_lamp_step(backing.lamp_field[at]);
        }
    }
    planes.zeros.assign(std::max<std::size_t>(width, 1U), 0U);
    planes.lattice.clear();
    planes.ink_box = engine_lcd::LcdPixelBox{};
    planes.shadow.clear();
    planes.sharp.clear();
    planes.soft.clear();
    planes.light.clear();
    planes.bezel.assign(1U, 0.0F);
    if (stack == nullptr) {
        return;
    }
    {
        engine_lcd::LcdInkPlanes ink{};
        bake_ink_planes((*stack).ink(), (*stack).ink_content().get(), logical_size, extent, scale, ceiling, ink);
        if (ink.lattice.size() >= pixels) {
            planes.lattice.resize(pixels);
            for (std::size_t at = 0U; at < pixels; ++at) {
                planes.lattice[at] = to_byte(static_cast<double>(ink.lattice[at]));
            }
        }
        const engine_lcd::LcdPixelBox box = ink_box_of(ink, extent);
        const std::size_t box_pixels = static_cast<std::size_t>(box.width) * box.height;
        planes.shadow.resize(box_pixels);
        planes.sharp.resize(box_pixels);
        planes.soft.resize(box_pixels);
        for (std::size_t y = 0U; y < box.height; ++y) {
            const std::size_t from = (y + box.top) * width + box.left;
            const std::size_t to = y * box.width;
            for (std::size_t x = 0U; x < box.width; ++x) {
                planes.shadow[to + x] = to_byte(ink.shadow[from + x]);
                planes.sharp[to + x] = to_byte(ink.sharp[from + x]);
                planes.soft[to + x] = to_byte(ink.soft[from + x]);
            }
        }
        planes.ink_box = box;
    }
    {
        engine_lcd::LcdGlassPlanes glass{};
        engine_lcd::bake_lcd_glass((*stack).glass(), extent, scale, seed, glass);
        planes.light.resize(pixels);
        for (std::size_t at = 0U; at < pixels; ++at) {
            planes.light[at] = to_byte(static_cast<double>(glass.light[at]));
        }
        fill_bezel((*stack).glass(), scale, planes.bezel);
    }
}

void compose_face(const FacePlanes& planes, const FaceLevels& levels, const PartRasterView& destination) noexcept {
    const std::size_t width = planes.extent.width;
    const std::size_t height = planes.extent.height;
    if (width == 0U || height == 0U) {
        return;
    }
    const bool lattice = planes.lattice.size() >= width * height;
    const bool glass = planes.light.size() >= width * height;
    const engine_lcd::LcdPixelBox& box = planes.ink_box;
    const std::size_t box_left = box.left;
    const std::size_t box_end = static_cast<std::size_t>(box.left) + box.width;
    const InkRun none{planes.zeros.data(), planes.zeros.data(), planes.zeros.data(), 0U};
    for (std::size_t y = 0U; y < height; ++y) {
        FaceRow row{};
        row.film = planes.film.data() + y * width * 3U;
        row.lamp = planes.lamp.data() + y * width;
        row.lattice = lattice ? planes.lattice.data() + y * width : planes.zeros.data();
        row.light = glass ? planes.light.data() + y * width : planes.zeros.data();
        row.out = destination.pixels.data() + y * destination.row_bytes;
        row.y = static_cast<std::uint32_t>(y);
        const bool inked = box.width > 0U && y >= box.top && y < static_cast<std::size_t>(box.top) + box.height;
        if (!inked) {
            compose_face_run(row, none, 0U, width, planes.bezel, levels);
            continue;
        }
        // Inside the ink's box the run reads its planes; either side, the
        // zeros (offset so that column x reads within them).
        const std::size_t box_row = (y - box.top) * box.width;
        const InkRun inked_run{planes.shadow.data() + box_row, planes.sharp.data() + box_row,
                               planes.soft.data() + box_row, box_left};
        const InkRun after{planes.zeros.data(), planes.zeros.data(), planes.zeros.data(), box_end};
        compose_face_run(row, none, 0U, box_left, planes.bezel, levels);
        compose_face_run(row, inked_run, box_left, box_end, planes.bezel, levels);
        compose_face_run(row, after, box_end, width, planes.bezel, levels);
    }
}

namespace {

// A face's glass light as bytes, and what it was baked for: it depends on
// the glass settings, the face's extent, the scale and the seed, none of
// which a needle's value moves.
struct FaceGlassLight final {
    engine_lcd::LcdGlassSettings glass{};
    DeviceExtent face{};
    double scale{};
    std::uint32_t seed{};
    std::shared_ptr<const std::vector<std::uint8_t>> light{};
};

// The faces' glass lights the needles crop, the most recently made first:
// one per gauge face on screen, at most face_glass_lights of them. Made
// once for a face, so a needle's bake is its sprite's work.
constexpr std::size_t face_glass_lights = 4U;
struct FaceGlassLights final {
    stxlib::Mutex mutex{};
    std::array<FaceGlassLight, face_glass_lights> held{};
};

FaceGlassLights& glass_lights() {
    static gui_forms::detail::ProcessStatic<FaceGlassLights> value{};
    return value.get();
}

// The glass light over `face` for `glass`, `scale` and `seed`: the held one,
// or baked now (outside the lock) and held in place of the oldest.
std::shared_ptr<const std::vector<std::uint8_t>> face_glass_light(const engine_lcd::LcdGlassSettings& glass,
                                                                  DeviceExtent face, double scale,
                                                                  std::uint32_t seed) {
    FaceGlassLights& lights = glass_lights();
    {
        const gui_forms::detail::ProcessLock lock(lights.mutex);
        for (const FaceGlassLight& held : lights.held) {
            if (held.light && held.glass == glass && held.face == face && held.scale == scale && held.seed == seed) {
                return held.light;
            }
        }
    }
    engine_lcd::LcdGlassPlanes planes{};
    engine_lcd::bake_lcd_glass(glass, face, scale, seed, planes);
    // Made under the lock, which makes it the process heap's (ProcessLock):
    // it is shared across threads and kept past any run.
    const gui_forms::detail::ProcessLock lock(lights.mutex);
    const std::shared_ptr<std::vector<std::uint8_t>> made =
        gui_forms::detail::make_library_shared<std::vector<std::uint8_t>>(planes.light.size());
    for (std::size_t at = 0U; at < planes.light.size(); ++at) {
        (*made)[at] = to_byte(static_cast<double>(planes.light[at]));
    }
    FaceGlassLight entry{glass, face, scale, seed, made};
    for (std::size_t index = face_glass_lights - 1U; index > 0U; --index) {
        lights.held[index] = std::move(lights.held[index - 1U]);
    }
    lights.held[0] = std::move(entry);
    return made;
}

} // namespace

void prepare_sprite(const engine_lcd::LcdNeedleSettings& needle, const engine_lcd::LcdNeedlePlacement* placement,
                    double ratio, DeviceExtent extent, double scale, std::uint32_t seed, SpritePlanes& planes) {
    const std::size_t width = extent.width;
    const std::size_t height = extent.height;
    const std::size_t pixels = checked_pixels(extent);
    const DeviceExtent face = placement != nullptr ? (*placement).face() : extent;
    const std::uint32_t left = placement != nullptr ? (*placement).left() : 0U;
    const std::uint32_t top = placement != nullptr ? (*placement).top() : 0U;
    engine_lcd::LcdGaugeGeometry geometry = engine_lcd::lcd_gauge_geometry(face, needle.sweep);
    geometry.pivot_x -= static_cast<double>(left);
    geometry.pivot_y -= static_cast<double>(top);
    planes.extent = extent;
    planes.left = left;
    planes.top = top;
    {
        engine_lcd::LcdNeedlePlanes drawn{};
        engine_lcd::bake_lcd_needle(needle, geometry, ratio, extent, drawn);
        planes.colour.resize(pixels * 4U);
        planes.long_shadow.resize(pixels);
        planes.tight_shadow.resize(pixels);
        for (std::size_t at = 0U; at < pixels; ++at) {
            planes.colour[at * 4U] = to_byte(drawn.red[at]);
            planes.colour[at * 4U + 1U] = to_byte(drawn.green[at]);
            planes.colour[at * 4U + 2U] = to_byte(drawn.blue[at]);
            planes.colour[at * 4U + 3U] = to_byte(drawn.alpha[at]);
            planes.long_shadow[at] = to_byte(drawn.long_shadow[at]);
            planes.tight_shadow[at] = to_byte(drawn.tight_shadow[at]);
        }
    }
    planes.zeros.assign(std::max<std::size_t>(width, 1U), 0U);
    planes.light.clear();
    planes.bezel.assign(1U, 0.0F);
    if (placement == nullptr) {
        return;
    }
    // The sprite's part of the face's glass light (made once for the face,
    // face_glass_light); what lies past the face has none.
    const std::shared_ptr<const std::vector<std::uint8_t>> glass =
        face_glass_light((*placement).glass(), face, scale, seed);
    planes.light.assign(pixels, 0U);
    const std::size_t face_width = face.width;
    const std::size_t rows = std::min<std::size_t>(height, face.height > top ? face.height - top : 0U);
    const std::size_t columns = std::min<std::size_t>(width, face.width > left ? face.width - left : 0U);
    for (std::size_t y = 0U; y < rows; ++y) {
        const std::uint8_t* const from = (*glass).data() + (y + top) * face_width + left;
        std::uint8_t* const to = planes.light.data() + y * width;
        std::copy(from, from + columns, to);
    }
    fill_bezel((*placement).glass(), scale, planes.bezel);
}

void compose_sprite(const SpritePlanes& planes, double long_strength, double tight_strength,
                    const PartRasterView& destination) noexcept {
    const std::size_t width = planes.extent.width;
    const std::size_t height = planes.extent.height;
    if (width == 0U || height == 0U) {
        return;
    }
    const bool glass = planes.light.size() >= width * height;
    const std::size_t last_distance = planes.bezel.size() - 1U;
    for (std::size_t y = 0U; y < height; ++y) {
        const std::uint8_t* const colour = planes.colour.data() + y * width * 4U;
        const std::uint8_t* const long_row = planes.long_shadow.data() + y * width;
        const std::uint8_t* const tight_row = planes.tight_shadow.data() + y * width;
        const std::uint8_t* const light_row = glass ? planes.light.data() + y * width : planes.zeros.data();
        std::uint8_t* const out = destination.pixels.data() + y * destination.row_bytes;
        const std::size_t face_y = y + planes.top;
        for (std::size_t x = 0U; x < width; ++x) {
            const double alpha = static_cast<double>(colour[x * 4U + 3U]) * byte_unit;
            const double long_shadow = static_cast<double>(long_row[x]) * byte_unit;
            const double tight_shadow = static_cast<double>(tight_row[x]) * byte_unit;
            const double keep =
                (1.0 - alpha) * (1.0 - long_strength * long_shadow) * (1.0 - tight_strength * tight_shadow);
            const double shade = planes.bezel[std::min(std::min(x + planes.left, face_y), last_distance)];
            const double light = static_cast<double>(light_row[x]) * byte_unit;
            const double glass_keep = (1.0 - shade) * (1.0 - light);
            const double added = light * (1.0 - keep);
            std::uint8_t* const pixel = out + x * 4U;
            pixel[0] = to_byte(added + glass_keep * static_cast<double>(colour[x * 4U + 2U]) * byte_unit);
            pixel[1] = to_byte(added + glass_keep * static_cast<double>(colour[x * 4U + 1U]) * byte_unit);
            pixel[2] = to_byte(added + glass_keep * static_cast<double>(colour[x * 4U]) * byte_unit);
            pixel[3] = to_byte(1.0 - keep);
        }
    }
}

} // namespace gui_forms::engine_primitives::lcd_stack
