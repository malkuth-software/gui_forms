#include "lcd_primitives.hpp"

#include "../kernel/pixel_kernel.hpp"

#include "gui_forms/engine/lcd_film/lcd_film.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <string_view>

namespace gui_forms::engine_primitives {
namespace {

// -- descriptors ------------------------------------------------------------------------------
// Each parameter is its settings record's field of the same name, with the
// record's default (lcd_film.hpp); the positions are the read functions'.

const PartRole film_roles[] = {PartRole::plot, PartRole::well, PartRole::face};
const PartRole ink_roles[] = {PartRole::trace, PartRole::graticule};
const PartRole glass_roles[] = {PartRole::sheen};
const PartRole needle_roles[] = {PartRole::indicator};

const PrimitiveParameterDeclaration film_parameters[] = {
    {"base", PrimitiveParameterKind::colour, 0.0, 0.0, 0.0, {184, 196, 175, 255}},
    {"sheen", PrimitiveParameterKind::number, 0.0, 1.0, 0.10, {}},
    {"sheen_across", PrimitiveParameterKind::number, 0.0, 2.0, 0.55, {}},
    {"sheen_down", PrimitiveParameterKind::number, 0.0, 2.0, 0.75, {}},
    {"grain", PrimitiveParameterKind::number, 0.0, 0.5, 0.05, {}},
    {"streak", PrimitiveParameterKind::number, 0.0, 0.5, 0.035, {}},
    {"streak_run", PrimitiveParameterKind::number, 0.5, 32.0, 2.5, {}},
    {"mottle", PrimitiveParameterKind::number, 0.0, 0.5, 0.03, {}},
    {"mottle_cell", PrimitiveParameterKind::number, 0.5, 64.0, 3.0, {}},
    {"pearl", PrimitiveParameterKind::number, 0.0, 0.2, 0.012, {}},
    {"lamp_colour", PrimitiveParameterKind::colour, 0.0, 0.0, 0.0, {107, 219, 214, 255}},
    {"lamp_ceiling", PrimitiveParameterKind::number, 0.0, engine_lcd::maximum_lcd_lamp_ceiling,
     engine_lcd::maximum_lcd_lamp_ceiling, {}},
    {"lamp_floor", PrimitiveParameterKind::number, 0.0, 2.0, 0.30, {}},
    {"lamp_rise", PrimitiveParameterKind::number, 0.0, 2.0, 0.36, {}},
    {"lamp_reach", PrimitiveParameterKind::number, 0.05, 4.0, 0.55, {}},
    {"lamp_spots", PrimitiveParameterKind::number, 0.0, 2.0, 0.10, {}},
    {"lamp_spot_width", PrimitiveParameterKind::number, 0.01, 1.0, 0.10, {}},
    {"lamp_corner", PrimitiveParameterKind::number, 0.0, 1.0, 0.22, {}},
    {"lamp_dim", PrimitiveParameterKind::number, 0.0, 1.0, 0.25, {}},
    {"blink_period", PrimitiveParameterKind::number, 1.0, 30.0, 2.4, {}},
    {"flash_rate", PrimitiveParameterKind::number, 0.1, 2.9, 2.0, {}},
    {"timed_hold", PrimitiveParameterKind::number, 0.0, 600.0, 6.0, {}},
    {"timed_fade", PrimitiveParameterKind::number, 0.0, 60.0, 1.5, {}},
    {"lamp", PrimitiveParameterKind::number, 0.0, 1.0, 0.0, {}},
};

const PrimitiveParameterDeclaration ink_parameters[] = {
    {"ink", PrimitiveParameterKind::colour, 0.0, 0.0, 0.0, {19, 24, 22, 255}},
    {"ink_opacity", PrimitiveParameterKind::number, 0.0, 1.0, 0.90, {}},
    {"pitch", PrimitiveParameterKind::number, 1.0, 16.0, 2.0, {}},
    {"lit_share", PrimitiveParameterKind::number, 0.1, 1.0, 0.75, {}},
    {"coverage", PrimitiveParameterKind::number, 0.01, 0.99, 0.5, {}},
    {"ghost", PrimitiveParameterKind::number, 0.0, 0.5, 0.03, {}},
    {"ghost_lamp", PrimitiveParameterKind::number, 0.0, 0.5, 0.03, {}},
    {"shadow_x", PrimitiveParameterKind::number, 0.0, 8.0, 1.0, {}},
    {"shadow_y", PrimitiveParameterKind::number, 0.0, 8.0, 1.5, {}},
    {"shadow_blur", PrimitiveParameterKind::number, 0.0, 8.0, 0.65, {}},
    {"shadow", PrimitiveParameterKind::number, 0.0, 1.0, 0.30, {}},
    {"shadow_fade", PrimitiveParameterKind::number, 0.0, 2.0, 0.85, {}},
    {"edge", PrimitiveParameterKind::number, 0.0, 2.0, 0.225, {}},
    {"edge_lamp", PrimitiveParameterKind::number, 0.0, 2.0, 0.175, {}},
    {"ink_drop", PrimitiveParameterKind::number, 0.0, 1.0, 0.02, {}},
    {"leak", PrimitiveParameterKind::number, 0.0, 1.0, 0.08, {}},
    {"font_dots", PrimitiveParameterKind::number, 4.0, 64.0, 13.0, {}},
    {"line_dots", PrimitiveParameterKind::number, 4.0, 96.0, 15.0, {}},
    {"margin_x", PrimitiveParameterKind::number, 0.0, 64.0, 2.0, {}},
    {"margin_y", PrimitiveParameterKind::number, 0.0, 64.0, 3.0, {}},
    {"glass_margin", PrimitiveParameterKind::number, 0.0, 64.0, 7.0, {}},
    {"lamp", PrimitiveParameterKind::number, 0.0, 1.0, 0.0, {}},
};

const std::string_view glass_style_choices[] = {"none", "band", "window", "scatter"};

const PrimitiveParameterDeclaration glass_parameters[] = {
    {"bezel", PrimitiveParameterKind::number, 0.0, 32.0, 4.5, {}},
    {"bezel_shade", PrimitiveParameterKind::number, 0.0, 1.0, 0.34, {}},
    {"style", PrimitiveParameterKind::choice, 0.0, 0.0, 2.0, {}, false, glass_style_choices},
    {"band", PrimitiveParameterKind::number, 0.0, 1.0, 0.06, {}},
    {"window", PrimitiveParameterKind::number, 0.0, 1.0, 0.15, {}},
    {"window_x", PrimitiveParameterKind::number, -1.0, 2.0, 0.56, {}},
    {"window_width", PrimitiveParameterKind::number, 0.01, 2.0, 0.30, {}},
    {"window_y", PrimitiveParameterKind::number, -1.0, 2.0, 0.36, {}},
    {"window_height", PrimitiveParameterKind::number, 0.01, 2.0, 0.52, {}},
    {"window_lean", PrimitiveParameterKind::number, 0.1, 100.0, 2.6, {}},
    {"mullion", PrimitiveParameterKind::number, 0.0, 1.0, 0.045, {}},
    {"transom", PrimitiveParameterKind::number, 0.0, 1.0, 0.05, {}},
    {"window_blur", PrimitiveParameterKind::number, 0.0, 16.0, 2.5, {}},
    {"window_falloff", PrimitiveParameterKind::number, 0.0, 1.0, 0.45, {}},
    {"wash", PrimitiveParameterKind::number, 0.0, 1.0, 0.025, {}},
    {"scatter", PrimitiveParameterKind::number, 0.0, 1.0, 0.30, {}},
    {"haze", PrimitiveParameterKind::number, 0.0, 0.2, 0.012, {}},
};

const PrimitiveParameterDeclaration needle_parameters[] = {
    {"blade", PrimitiveParameterKind::colour, 0.0, 0.0, 0.0, {204, 33, 23, 255}},
    {"blade_shade", PrimitiveParameterKind::number, 0.0, 2.0, 0.78, {}},
    {"blade_flank", PrimitiveParameterKind::number, 0.0, 2.0, 0.34, {}},
    {"ridge", PrimitiveParameterKind::number, 0.0, 2.0, 0.42, {}},
    {"tip_deepen", PrimitiveParameterKind::number, 0.0, 1.0, 0.18, {}},
    {"boss", PrimitiveParameterKind::number, 0.0, 1.0, 0.13, {}},
    {"boss_sectors", PrimitiveParameterKind::number, 0.0, 2.0, 0.34, {}},
    {"boss_rings", PrimitiveParameterKind::number, 0.0, 32.0, 7.0, {}},
    {"boss_bevel", PrimitiveParameterKind::number, 0.0, 2.0, 0.32, {}},
    {"cap_steel", PrimitiveParameterKind::number, 0.0, 2.0, 0.50, {}},
    {"cap_dome", PrimitiveParameterKind::number, 0.0, 2.0, 0.42, {}},
    {"cap_slot", PrimitiveParameterKind::number, 0.0, 1.0, 0.62, {}},
    {"long_x", PrimitiveParameterKind::number, 0.0, 64.0, 10.0, {}},
    {"long_y", PrimitiveParameterKind::number, 0.0, 64.0, 14.0, {}},
    {"long_blur", PrimitiveParameterKind::number, 0.0, 32.0, 4.6, {}},
    {"long_shadow", PrimitiveParameterKind::number, 0.0, 1.0, 0.38, {}},
    {"tight_x", PrimitiveParameterKind::number, 0.0, 32.0, 3.0, {}},
    {"tight_y", PrimitiveParameterKind::number, 0.0, 32.0, 4.0, {}},
    {"tight_blur", PrimitiveParameterKind::number, 0.0, 16.0, 1.2, {}},
    {"tight_shadow", PrimitiveParameterKind::number, 0.0, 1.0, 0.20, {}},
    {"shadow_fade", PrimitiveParameterKind::number, 0.0, 2.0, 0.85, {}},
    {"sweep", PrimitiveParameterKind::number, 5.0, 175.0, 58.0, {}},
    {"value", PrimitiveParameterKind::number, 0.0, 1.0, 0.5, {}},
    {"lamp", PrimitiveParameterKind::number, 0.0, 1.0, 0.0, {}},
};

// Costs per device pixel, generous: the film's noise and hot spots, the
// glass's box passes, the needle's sixteen samples in its boxes. A bake
// runs once per geometry and parameter set (no parameter is animated).
const PrimitiveDescriptor film_descriptor{
    "lcd_film", EngineVersion{0, 3}, film_roles, {}, film_parameters, PrimitiveCost{160U, 64U, 0U}, Insets{}, 0U};
const PrimitiveDescriptor ink_descriptor{
    "lcd_ink", EngineVersion{0, 3}, ink_roles, {}, ink_parameters, PrimitiveCost{96U, 64U, 0U}, Insets{}, 0U};
const PrimitiveDescriptor glass_descriptor{
    "lcd_glass", EngineVersion{0, 3}, glass_roles, {}, glass_parameters, PrimitiveCost{160U, 64U, 0U}, Insets{}, 0U};
const PrimitiveDescriptor needle_descriptor{
    "lcd_needle", EngineVersion{0, 3}, needle_roles, {}, needle_parameters, PrimitiveCost{400U, 64U, 0U}, Insets{}, 0U};

// The film's grain is placed by the part's own seed: one value for every
// part a primitive draws, so a theme's film repeats run to run.
constexpr std::uint32_t primitive_seed = 0x1cd5eedU;

double number_at(const PrimitiveParameterBlock& block, std::size_t index) noexcept {
    return block.values[index].number;
}

Color colour_at(const PrimitiveParameterBlock& block, std::size_t index) noexcept {
    return block.values[index].colour;
}

// Whether `primitive` is the one `descriptor` describes and `block` holds
// its every parameter.
bool block_of(const EnginePrimitive* primitive, const PrimitiveParameterBlock& block,
              const PrimitiveDescriptor& descriptor) noexcept {
    if (primitive == nullptr) return false;
    if (&(*primitive).descriptor() != &descriptor) return false;
    const bool complete = block.count == descriptor.parameters.size();
    return complete;
}

void film_from(const PrimitiveParameterBlock& block, engine_lcd::LcdFilmSettings& film) noexcept {
    film.base = colour_at(block, 0U);
    film.sheen = number_at(block, 1U);
    film.sheen_across = number_at(block, 2U);
    film.sheen_down = number_at(block, 3U);
    film.grain = number_at(block, 4U);
    film.streak = number_at(block, 5U);
    film.streak_run = number_at(block, 6U);
    film.mottle = number_at(block, 7U);
    film.mottle_cell = number_at(block, 8U);
    film.pearl = number_at(block, 9U);
    film.lamp_colour = colour_at(block, 10U);
    film.lamp_ceiling = number_at(block, 11U);
    film.lamp_floor = number_at(block, 12U);
    film.lamp_rise = number_at(block, 13U);
    film.lamp_reach = number_at(block, 14U);
    film.lamp_spots = number_at(block, 15U);
    film.lamp_spot_width = number_at(block, 16U);
    film.lamp_corner = number_at(block, 17U);
    film.lamp_dim = number_at(block, 18U);
    film.blink_period = number_at(block, 19U);
    film.flash_rate = number_at(block, 20U);
    film.timed_hold = number_at(block, 21U);
    film.timed_fade = number_at(block, 22U);
}

void ink_from(const PrimitiveParameterBlock& block, engine_lcd::LcdInkSettings& ink) noexcept {
    ink.ink = colour_at(block, 0U);
    ink.ink_opacity = number_at(block, 1U);
    ink.pitch = number_at(block, 2U);
    ink.lit_share = number_at(block, 3U);
    ink.coverage = number_at(block, 4U);
    ink.ghost = number_at(block, 5U);
    ink.ghost_lamp = number_at(block, 6U);
    ink.shadow_x = number_at(block, 7U);
    ink.shadow_y = number_at(block, 8U);
    ink.shadow_blur = number_at(block, 9U);
    ink.shadow = number_at(block, 10U);
    ink.shadow_fade = number_at(block, 11U);
    ink.edge = number_at(block, 12U);
    ink.edge_lamp = number_at(block, 13U);
    ink.ink_drop = number_at(block, 14U);
    ink.leak = number_at(block, 15U);
    ink.font_dots = number_at(block, 16U);
    ink.line_dots = number_at(block, 17U);
    ink.margin_x = number_at(block, 18U);
    ink.margin_y = number_at(block, 19U);
    ink.glass_margin = number_at(block, 20U);
}

engine_lcd::LcdGlassStyle glass_style_from(double position) noexcept {
    const int chosen = static_cast<int>(position);
    switch (chosen) {
    case 0: return engine_lcd::LcdGlassStyle::none;
    case 1: return engine_lcd::LcdGlassStyle::band;
    case 2: return engine_lcd::LcdGlassStyle::window;
    case 3: return engine_lcd::LcdGlassStyle::scatter;
    default: break;
    }
    // A position outside the choices (the registry's checks refuse one)
    // reads as the default window.
    return engine_lcd::LcdGlassStyle::window;
}

void glass_from(const PrimitiveParameterBlock& block, engine_lcd::LcdGlassSettings& glass) noexcept {
    glass.bezel = number_at(block, 0U);
    glass.bezel_shade = number_at(block, 1U);
    glass.style = glass_style_from(number_at(block, 2U));
    glass.band = number_at(block, 3U);
    glass.window = number_at(block, 4U);
    glass.window_x = number_at(block, 5U);
    glass.window_width = number_at(block, 6U);
    glass.window_y = number_at(block, 7U);
    glass.window_height = number_at(block, 8U);
    glass.window_lean = number_at(block, 9U);
    glass.mullion = number_at(block, 10U);
    glass.transom = number_at(block, 11U);
    glass.window_blur = number_at(block, 12U);
    glass.window_falloff = number_at(block, 13U);
    glass.wash = number_at(block, 14U);
    glass.scatter = number_at(block, 15U);
    glass.haze = number_at(block, 16U);
}

void needle_from(const PrimitiveParameterBlock& block, engine_lcd::LcdNeedleSettings& needle) noexcept {
    needle.blade = colour_at(block, 0U);
    needle.blade_shade = number_at(block, 1U);
    needle.blade_flank = number_at(block, 2U);
    needle.ridge = number_at(block, 3U);
    needle.tip_deepen = number_at(block, 4U);
    needle.boss = number_at(block, 5U);
    needle.boss_sectors = number_at(block, 6U);
    needle.boss_rings = number_at(block, 7U);
    needle.boss_bevel = number_at(block, 8U);
    needle.cap_steel = number_at(block, 9U);
    needle.cap_dome = number_at(block, 10U);
    needle.cap_slot = number_at(block, 11U);
    needle.long_x = number_at(block, 12U);
    needle.long_y = number_at(block, 13U);
    needle.long_blur = number_at(block, 14U);
    needle.long_shadow = number_at(block, 15U);
    needle.tight_x = number_at(block, 16U);
    needle.tight_y = number_at(block, 17U);
    needle.tight_blur = number_at(block, 18U);
    needle.tight_shadow = number_at(block, 19U);
    needle.shadow_fade = number_at(block, 20U);
    needle.sweep = number_at(block, 21U);
}

// Writes one premultiplied pixel.
void store_premultiplied(const PartRasterView& destination, std::size_t x, std::size_t y, double red, double green,
                         double blue, double alpha) noexcept {
    std::uint8_t* const pixel = destination.pixels.data() + y * destination.row_bytes + x * 4U;
    pixel[0] = to_byte(blue);
    pixel[1] = to_byte(green);
    pixel[2] = to_byte(red);
    pixel[3] = to_byte(alpha);
}

// Every pixel transparent: what a layer draws when its planes cannot be
// held.
void clear_destination(const PartRasterView& destination) noexcept {
    for (std::uint32_t y = 0U; y < destination.extent.height; ++y) {
        std::uint8_t* const row = destination.pixels.data() + static_cast<std::size_t>(y) * destination.row_bytes;
        std::fill(row, row + static_cast<std::size_t>(destination.extent.width) * 4U, std::uint8_t{0U});
    }
}

} // namespace

// -- LcdFilmPrimitive -------------------------------------------------------------------------

const PrimitiveDescriptor& LcdFilmPrimitive::descriptor() const noexcept {
    return film_descriptor;
}

void LcdFilmPrimitive::derive(const PrimitiveParameterBlock&, const PrimitiveTarget&, std::span<double>) const noexcept {}

void LcdFilmPrimitive::fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                            std::span<const double>, const PartRasterView& destination) const noexcept {
    engine_lcd::LcdFilmSettings film{};
    film_from(parameters, film);
    const double backlight = engine_lcd::lcd_backlight(number_at(parameters, 23U), film.lamp_ceiling);
    try {
        engine_lcd::LcdFilmPlanes planes{};
        engine_lcd::bake_lcd_film(film, destination.extent, target.scale.value, primitive_seed, planes);
        const double room = 1.0 - film.lamp_dim * backlight;
        const double lamp_red = static_cast<double>(film.lamp_colour.red) / 255.0 * backlight;
        const double lamp_green = static_cast<double>(film.lamp_colour.green) / 255.0 * backlight;
        const double lamp_blue = static_cast<double>(film.lamp_colour.blue) / 255.0 * backlight;
        const std::size_t width = destination.extent.width;
        for (std::size_t y = 0U; y < destination.extent.height; ++y) {
            for (std::size_t x = 0U; x < width; ++x) {
                const std::size_t at = y * width + x;
                const double field = planes.lamp_field[at];
                store_premultiplied(destination, x, y, planes.red[at] * room + field * lamp_red,
                                    planes.green[at] * room + field * lamp_green,
                                    planes.blue[at] * room + field * lamp_blue, 1.0);
            }
        }
    } catch (...) {
        clear_destination(destination);
    }
}

// -- LcdInkPrimitive --------------------------------------------------------------------------

const PrimitiveDescriptor& LcdInkPrimitive::descriptor() const noexcept {
    return ink_descriptor;
}

void LcdInkPrimitive::derive(const PrimitiveParameterBlock&, const PrimitiveTarget&, std::span<double>) const noexcept {}

void LcdInkPrimitive::fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                           std::span<const double>, const PartRasterView& destination) const noexcept {
    engine_lcd::LcdInkSettings ink{};
    ink_from(parameters, ink);
    const double backlight = engine_lcd::lcd_backlight(number_at(parameters, 21U), engine_lcd::maximum_lcd_lamp_ceiling);
    try {
        const engine_lcd::LcdGridShape shape =
            engine_lcd::lcd_grid_shape(target.logical_size.width, target.logical_size.height, ink);
        const engine_lcd::DotBuffer empty(shape.columns, shape.rows);
        engine_lcd::LcdInkPlanes planes{};
        engine_lcd::bake_lcd_dots(ink, empty, shape.left, shape.top, destination.extent, target.scale.value,
                                  engine_lcd::maximum_lcd_lamp_ceiling, planes);
        const double ghost = ink.ghost + ink.ghost_lamp * backlight;
        const std::size_t width = destination.extent.width;
        for (std::size_t y = 0U; y < destination.extent.height; ++y) {
            for (std::size_t x = 0U; x < width; ++x) {
                store_premultiplied(destination, x, y, 0.0, 0.0, 0.0, ghost * planes.lattice[y * width + x]);
            }
        }
    } catch (...) {
        clear_destination(destination);
    }
}

// -- LcdGlassPrimitive ------------------------------------------------------------------------

const PrimitiveDescriptor& LcdGlassPrimitive::descriptor() const noexcept {
    return glass_descriptor;
}

void LcdGlassPrimitive::derive(const PrimitiveParameterBlock&, const PrimitiveTarget&, std::span<double>) const noexcept {}

void LcdGlassPrimitive::fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                             std::span<const double>, const PartRasterView& destination) const noexcept {
    engine_lcd::LcdGlassSettings glass{};
    glass_from(parameters, glass);
    try {
        engine_lcd::LcdGlassPlanes planes{};
        engine_lcd::bake_lcd_glass(glass, destination.extent, target.scale.value, primitive_seed, planes);
        // Over v beneath, the glass gives v (1 - shade), screened by its
        // light: light + v (1 - shade)(1 - light), a premultiplied source
        // of colour `light` and alpha 1 - (1 - shade)(1 - light).
        const std::size_t width = destination.extent.width;
        for (std::size_t y = 0U; y < destination.extent.height; ++y) {
            for (std::size_t x = 0U; x < width; ++x) {
                const std::size_t at = y * width + x;
                const double light = planes.light[at];
                const double alpha = 1.0 - (1.0 - planes.shade[at]) * (1.0 - light);
                store_premultiplied(destination, x, y, light, light, light, alpha);
            }
        }
    } catch (...) {
        clear_destination(destination);
    }
}

// -- LcdNeedlePrimitive -----------------------------------------------------------------------

const PrimitiveDescriptor& LcdNeedlePrimitive::descriptor() const noexcept {
    return needle_descriptor;
}

void LcdNeedlePrimitive::derive(const PrimitiveParameterBlock&, const PrimitiveTarget&, std::span<double>) const noexcept {}

void LcdNeedlePrimitive::fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget&,
                              std::span<const double>, const PartRasterView& destination) const noexcept {
    engine_lcd::LcdNeedleSettings needle{};
    needle_from(parameters, needle);
    const double backlight = engine_lcd::lcd_backlight(number_at(parameters, 23U), engine_lcd::maximum_lcd_lamp_ceiling);
    try {
        const engine_lcd::LcdGaugeGeometry geometry = engine_lcd::lcd_gauge_geometry(destination.extent, needle.sweep);
        engine_lcd::LcdNeedlePlanes planes{};
        engine_lcd::bake_lcd_needle(needle, geometry, number_at(parameters, 22U), destination.extent, planes);
        const double room_share = 1.0 - needle.shadow_fade * backlight;
        const double long_shadow = needle.long_shadow * room_share;
        const double tight_shadow = needle.tight_shadow * room_share;
        const std::size_t width = destination.extent.width;
        for (std::size_t y = 0U; y < destination.extent.height; ++y) {
            for (std::size_t x = 0U; x < width; ++x) {
                const std::size_t at = y * width + x;
                const double shade = 1.0 - (1.0 - long_shadow * planes.long_shadow[at]) *
                                               (1.0 - tight_shadow * planes.tight_shadow[at]);
                const double alpha = planes.alpha[at] + shade * (1.0 - planes.alpha[at]);
                store_premultiplied(destination, x, y, planes.red[at], planes.green[at], planes.blue[at], alpha);
            }
        }
    } catch (...) {
        clear_destination(destination);
    }
}

} // namespace gui_forms::engine_primitives

namespace gui_forms::engine_lcd {

bool read_lcd_film_settings(const EnginePrimitive* primitive, const PrimitiveParameterBlock& block,
                            LcdFilmSettings& settings) noexcept {
    if (!engine_primitives::block_of(primitive, block, engine_primitives::film_descriptor)) return false;
    engine_primitives::film_from(block, settings);
    return true;
}

bool read_lcd_ink_settings(const EnginePrimitive* primitive, const PrimitiveParameterBlock& block,
                           LcdInkSettings& settings) noexcept {
    if (!engine_primitives::block_of(primitive, block, engine_primitives::ink_descriptor)) return false;
    engine_primitives::ink_from(block, settings);
    return true;
}

bool read_lcd_glass_settings(const EnginePrimitive* primitive, const PrimitiveParameterBlock& block,
                             LcdGlassSettings& settings) noexcept {
    if (!engine_primitives::block_of(primitive, block, engine_primitives::glass_descriptor)) return false;
    engine_primitives::glass_from(block, settings);
    return true;
}

bool read_lcd_needle_settings(const EnginePrimitive* primitive, const PrimitiveParameterBlock& block,
                              LcdNeedleSettings& settings) noexcept {
    if (!engine_primitives::block_of(primitive, block, engine_primitives::needle_descriptor)) return false;
    engine_primitives::needle_from(block, settings);
    return true;
}

} // namespace gui_forms::engine_lcd
