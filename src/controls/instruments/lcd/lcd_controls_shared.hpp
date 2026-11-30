#pragma once

#include "gui_forms/control.hpp"
#include "gui_forms/controls/lcd_values.hpp"
#include "gui_forms/engine/lcd_film/lcd_film.hpp"
#include "gui_forms/engine/part_generator/part_generator.hpp"
#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"

#include <cstdint>
#include <string_view>
#include <stxlib/optional.hpp>

// What the LCD controls share: their theme's settings, their device
// extent, their seed, the lamp's timing, the window's reduced motion, and
// their layers' generator inputs and painting. The controls draw nothing
// themselves: every layer is a part painted through paint_part, drawn by
// the texture generator the theme selects (part_generator.hpp).
// Execution: the UI thread.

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
// rounded and held to maximum_part_raster_side; empty for a non-finite or
// non-positive size or scale.
[[nodiscard]] DeviceExtent lcd_device_extent(Size size, double scale) noexcept;

// The film's grain and mottle seed for `control`: FNV-1a over its stable
// id, so a pane repeats run to run and two panes differ.
[[nodiscard]] std::uint32_t lcd_seed(const Control& control) noexcept;

// The lamp's motion as the film settings give it.
[[nodiscard]] LcdLampTiming lcd_lamp_timing(const engine_lcd::LcdFilmSettings& film) noexcept;

// Whether `control`'s window asks for reduced motion (false outside one).
[[nodiscard]] bool lcd_reduced_motion(const Control& control) noexcept;

// The generator inputs of `control`'s lamp-lit layers (lcd_film.hpp, "what
// the controls give the generators"): the backlight for the lamp at
// `level` under the film's ceiling, the ceiling, the needle's `value`
// (0 to 1), `control`'s seed, the lamp's colour (`lamp` when the
// application chose one, else the film's) and whether the lamp's frames
// are running (`moving`). `content` is left empty.
[[nodiscard]] PartGeneratorInputs lcd_lamp_inputs(const Control& control, double level,
                                                  const engine_lcd::LcdFilmSettings& film,
                                                  const stxlib::Optional<Color>& lamp, double value, bool moving);

// The glass's inputs: `control`'s seed alone, so the lamp never redraws it.
[[nodiscard]] PartGeneratorInputs lcd_glass_inputs(const Control& control);

// One layer of the stack: `control`'s part `part` (role `role`) over
// `bounds` in `states`, drawn by the generator its theme selects with
// `inputs` (paint_part).
void paint_lcd_layer(Painter& painter, const Control& control, PartRole role, std::string_view part, Rect bounds,
                     AnatomyStateSet states, const PartGeneratorInputs& inputs);

} // namespace gui_forms::detail
