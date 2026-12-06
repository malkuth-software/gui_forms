#pragma once

#include "gui_forms/engine/lcd_film/lcd_film.hpp"
#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

// The LCD controls' one raster (lcd_film.hpp, "one raster a control"): the
// face (the film, the ink and the glass composed in one pass) and the
// needle's sprite (the needle and its shadows under the glass), each from
// compact planes that keep what the lamp does not move. The planes are
// what a primitive keeps in its memo while the lamp moves, and what it
// makes and drops for a bake at rest, so a step and a bake at rest draw the
// same bytes.
//
// Quantization (a stated numerical freedom): the film's colour, the ink's
// coverages and the glass's light are kept as bytes, the lamp's field as
// sixteen bits; the face then differs from the layers composited one by one
// by a step or two of a byte at most, and the shadows (blurred in bytes)
// and the scale's ink (drawn in bytes) are kept exactly.
//
// Execution: the window thread that paints.

namespace gui_forms::engine_primitives::lcd_stack {

// The lamp's field is kept in steps of this, up to 16 (a field of the
// theme's largest floor, rise and spots under the film's brightest grain).
inline constexpr double lamp_field_unit = 16.0 / 65535.0;

// The face's planes, each row by row over the extent unless it says
// otherwise.
struct FacePlanes final {
    DeviceExtent extent{};
    // The film in the room's light: red, green and blue, a byte each a
    // pixel, interleaved.
    std::vector<std::uint8_t> film{};
    // The lamp's field times the film's grain (LcdFilmPlanes::lamp_field),
    // in lamp_field_unit steps.
    std::vector<std::uint16_t> lamp{};
    // The ghost lattice's coverage, a byte a pixel; empty without one (a
    // gauge's scale, or no ink).
    std::vector<std::uint8_t> lattice{};
    // The ink inside `ink_box`, row by row over the box: the shadow's
    // coverage before its strength and the dots' (or the scale's) two soft
    // edges, a byte each a pixel. The box is empty where nothing is inked.
    engine_lcd::LcdPixelBox ink_box{};
    std::vector<std::uint8_t> shadow{};
    std::vector<std::uint8_t> sharp{};
    std::vector<std::uint8_t> soft{};
    // The glass: its light, a byte a pixel (empty without glass), and its
    // bezel's shade by the nearer top or left edge's distance in pixels, the
    // last entry 0 and read for every distance past it.
    std::vector<std::uint8_t> light{};
    std::vector<float> bezel{};
    // A row of zeros, the extent's width, read for every absent plane.
    std::vector<std::uint8_t> zeros{};

    // The bytes the planes hold (their capacity).
    [[nodiscard]] std::size_t held_bytes() const noexcept;
};

// The lamp's terms for one step: the film's (the room's light outshone and
// the lamp's light at unit field), the ink's (the lattice, the shadow's
// strength, the share of the softer edge, the dots' opacity and colour with
// the lamp they pass).
struct FaceLevels final {
    double room{1.0};
    double lamp_red{};
    double lamp_green{};
    double lamp_blue{};
    double ghost{};
    double shadow{};
    double soft_mix{};
    double block{};
    double ink_red{};
    double ink_green{};
    double ink_blue{};
};

// The levels at the film's backlight `film_backlight` and the ink's
// `ink_backlight` under `ceiling`, for the lamp `lamp` (lcd_film.hpp: the
// formulas of lcd_film and lcd_ink).
[[nodiscard]] FaceLevels face_levels(const engine_lcd::LcdFilmSettings& film, const engine_lcd::LcdInkSettings& ink,
                                     double film_backlight, double ink_backlight, double ceiling, Color lamp) noexcept;

// The ink's planes for `content` over a part of `logical_size` at `extent`
// (its dots on the part's grid, a gauge's scale stretched when its extent
// differs, or the empty grid's lattice alone), into `planes`. Throws as the
// bakes do.
void bake_ink_planes(const engine_lcd::LcdInkSettings& ink, const PartGeneratorContent* content, Size logical_size,
                     DeviceExtent extent, double scale, double ceiling, engine_lcd::LcdInkPlanes& planes);

// The face's planes for `film` with `stack`'s ink and glass over it (null:
// the film alone), into `planes` (replaced). The film's planes, the ink's
// and the glass's are each made, kept compactly and dropped in turn.
// Throws std::bad_alloc or std::invalid_argument as the bakes do; `planes`
// is then unspecified.
void prepare_face(const engine_lcd::LcdFilmSettings& film, const engine_lcd::LcdStackContent* stack,
                  Size logical_size, DeviceExtent extent, double scale, std::uint32_t seed, double ceiling,
                  FacePlanes& planes);

// The face at `levels` into `destination` (planes.extent), opaque.
void compose_face(const FacePlanes& planes, const FaceLevels& levels, const PartRasterView& destination) noexcept;

// The needle's sprite: its planes over the part's extent, the sprite's
// corner on the face, and the glass over it.
struct SpritePlanes final {
    DeviceExtent extent{};
    // The needle, premultiplied: red, green, blue and alpha, a byte each a
    // pixel, interleaved.
    std::vector<std::uint8_t> colour{};
    // The two shadows' coverage before their strengths, a byte a pixel.
    std::vector<std::uint8_t> long_shadow{};
    std::vector<std::uint8_t> tight_shadow{};
    // The glass's light over the sprite (empty without glass) and its
    // bezel's shade (FacePlanes::bezel), read at the face's coordinates:
    // the sprite's pixel plus (left, top).
    std::vector<std::uint8_t> light{};
    std::vector<float> bezel{};
    std::uint32_t left{};
    std::uint32_t top{};
    std::vector<std::uint8_t> zeros{};

    [[nodiscard]] std::size_t held_bytes() const noexcept;
};

// The sprite's planes for the needle at `ratio` over `extent` where
// `placement` puts it (null: a part that is the whole face, no glass), into
// `planes` (replaced). Throws as prepare_face does.
void prepare_sprite(const engine_lcd::LcdNeedleSettings& needle, const engine_lcd::LcdNeedlePlacement* placement,
                    double ratio, DeviceExtent extent, double scale, std::uint32_t seed, SpritePlanes& planes);

// The sprite with its shadows at `long_strength` and `tight_strength` into
// `destination` (planes.extent): over v, the face beneath (which carries
// the glass), it gives light (1 - keep) + glass_keep needle + keep v, where
// keep = (1 - alpha)(1 - long)(1 - tight) is what the needle and its
// shadows leave of the face and glass_keep = (1 - shade)(1 - light) what
// the glass leaves of the needle.
void compose_sprite(const SpritePlanes& planes, double long_strength, double tight_strength,
                    const PartRasterView& destination) noexcept;

} // namespace gui_forms::engine_primitives::lcd_stack
