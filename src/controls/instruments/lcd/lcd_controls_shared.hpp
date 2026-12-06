#pragma once

#include "gui_forms/control.hpp"
#include "gui_forms/controls/lcd_values.hpp"
#include "gui_forms/engine/lcd_film/lcd_film.hpp"
#include "gui_forms/engine/part_generator/part_generator.hpp"
#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"

#include <cstdint>
#include <memory>
#include <string_view>
#include <stxlib/optional.hpp>

// What the LCD controls share: their theme's settings, their device
// extent, their seed, the lamp's timing and motion, the window's reduced
// motion, and their parts' generator inputs, contents and painting. The
// controls draw nothing themselves: the face (and the gauge's needle) is a
// part painted through paint_part, drawn by the texture generator the theme
// selects (part_generator.hpp; lcd_film.hpp, "one raster a control").
// Execution: the window thread.

namespace gui_forms::detail {

// -- what both LCD controls share ------------------------------------------------------------

// The theme's primitive and parameters for the part named `part` (role
// `role`) of `control` over `bounds`, from its effective theme's cascade
// (ThemeEngine::plan); no primitive where the theme names none or the
// control is in no window, so the settings keep their defaults.
struct LcdPartTheme final {
    const EnginePrimitive* primitive{};
    PrimitiveParameterBlock parameters{};
};
[[nodiscard]] LcdPartTheme lcd_part_theme(const Control& control, PartRole role, std::string_view part, Rect bounds);

// The device pixels `size` logical units cover at `scale`, each side
// rounded up as the engine rounds a part's raster and held to
// maximum_part_raster_side; empty for a non-finite or non-positive size or
// scale.
[[nodiscard]] DeviceExtent lcd_device_extent(Size size, double scale) noexcept;

// The film's grain and mottle seed, one for every LCD control: identical
// controls (one size, theme, lamp and content) then draw identical faces
// and share them through the part table's shared bakes. The spec asks for
// no variation between panes (LCD-PANE.md), and the grain never repeats
// within one.
inline constexpr std::uint32_t lcd_film_seed = 0x5eed1cdU;

// The lamp's motion as the film settings give it.
[[nodiscard]] LcdLampTiming lcd_lamp_timing(const engine_lcd::LcdFilmSettings& film) noexcept;

// Whether `control`'s window asks for reduced motion (false outside one).
[[nodiscard]] bool lcd_reduced_motion(const Control& control) noexcept;

// Whether the lamp in `mode`, `seconds` after its clock started, changes
// level from frame to frame: a slow blink, and a timed lamp while it
// fades; never under reduced motion. A flash steps between two levels and
// holds each, so its frames are rasters kept at rest, not steps.
[[nodiscard]] bool lcd_lamp_moving(LcdBacklight mode, double seconds, bool reduced_motion,
                                   const LcdLampTiming& timing) noexcept;

// The generator inputs of `control`'s layers (lcd_film.hpp, "what the
// controls give the generators"): the backlight for the lamp at `level`
// under the film's ceiling, the ceiling, the needle's `value` (0 to 1),
// lcd_film_seed, the lamp's colour (`lamp` when the application chose one,
// else the film's), whether the lamp's frames are steps (`moving`), and
// shareable: the inputs fix the raster. `content` is left empty.
[[nodiscard]] PartGeneratorInputs lcd_lamp_inputs(double level, const engine_lcd::LcdFilmSettings& film,
                                                  const stxlib::Optional<Color>& lamp, double value, bool moving);

// The face's content for `ink_content` under `ink` and `glass`, in `held`:
// kept when it is already that (the same ink content object and equal
// settings), else replaced. Throws std::bad_alloc, `held` then unchanged.
void refresh_lcd_stack(std::shared_ptr<const engine_lcd::LcdStackContent>& held,
                       const engine_lcd::LcdInkSettings& ink, const engine_lcd::LcdGlassSettings& glass,
                       const std::shared_ptr<const PartGeneratorContent>& ink_content);

// The needle sprite's placement at `box` on a face of `face` under
// `glass`, in `held`: kept when equal, else replaced. Throws
// std::bad_alloc, `held` then unchanged.
void refresh_lcd_placement(std::shared_ptr<const engine_lcd::LcdNeedlePlacement>& held, DeviceExtent face,
                           const engine_lcd::LcdPixelBox& box, const engine_lcd::LcdGlassSettings& glass);

// One layer of the stack: `control`'s part `part` (role `role`) over
// `bounds` in `states`, drawn by the generator its theme selects with
// `inputs` (paint_part).
void paint_lcd_layer(Painter& painter, const Control& control, PartRole role, std::string_view part, Rect bounds,
                     AnatomyStateSet states, const PartGeneratorInputs& inputs);

} // namespace gui_forms::detail
