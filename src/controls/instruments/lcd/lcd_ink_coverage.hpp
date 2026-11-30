#pragma once

#include "gui_forms/control.hpp"
#include "gui_forms/controls/lcd_values.hpp"
#include "gui_forms/engine/lcd_film/lcd_film.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The LCD controls' ink as coverage, drawn once per change in an offscreen
// frame of the host's own renderer (SurfaceRoot::create_framebuffer, as
// the automation console rasterises its glyphs): white on clear, the alpha
// kept. Text is Portsmouth Mono throughout ("can use portsmouth mono").
// Nothing here runs per frame. Execution: the UI thread that paints.

namespace gui_forms::detail {

// The pane's text set onto its grid of `columns` x `rows` dots: each line
// of `text` (split at '\n') in Portsmouth Mono ink.font_dots dots high,
// ink.line_dots apart, from ink.margin_x and ink.margin_y dots in, drawn at
// lcd_text_samples_per_dot samples a dot each way, and a dot lit where the
// glyphs cover more than ink.coverage of it (engine_lcd::
// rasterise_lcd_coverage). `dots` is replaced; it is a dark grid of that
// size where `control` is in no window or no frame can be made, and the
// result is then false.
inline constexpr std::uint32_t lcd_text_samples_per_dot = 4U;
bool lcd_text_dots(const Control& control, std::string_view text, const engine_lcd::LcdInkSettings& ink,
                   std::uint32_t columns, std::uint32_t rows, engine_lcd::DotBuffer& dots);

// One mark of a gauge's scale: where it lies (0 to 1 of the sweep), its
// weight (a minor, a middle or a major tick) and its numeral (empty for
// none; majors carry theirs).
enum class LcdMarkWeight : std::uint8_t { minor, middle, major };
struct LcdScaleMark final {
    double ratio{};
    LcdMarkWeight weight{LcdMarkWeight::minor};
    std::string label{};
};

// The gauge's scale as smooth crystal ink over `extent` device pixels at
// `scale` (the control's client area): the arc, the ticks, the numerals
// and `unit` above the pivot, after the study's layout (geometry), one
// float a pixel into `mask` (replaced). The mask is clear and the result
// false where `control` is in no window or no frame can be made.
bool lcd_scale_coverage(const Control& control, DeviceExtent extent, double scale,
                        const engine_lcd::LcdGaugeGeometry& geometry, std::span<const LcdScaleMark> marks,
                        std::string_view unit, std::vector<float>& mask);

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

} // namespace gui_forms::detail
