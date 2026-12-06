#pragma once

#include "gui_forms/control.hpp"
#include "gui_forms/engine/lcd_film/lcd_film.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The LCD controls' content as ink coverage, for the lcd_ink generator
// (lcd_film.hpp: LcdDotContent, LcdInkMaskContent): drawn once per change
// of the text or the scale in an offscreen frame of the host's own renderer
// (SurfaceRoot::create_framebuffer, as the automation console rasterises
// its glyphs), white on clear, the alpha kept. Text is Portsmouth Mono
// throughout ("can use portsmouth mono"). The engine draws it so that the
// controls draw nothing themselves (the paint census): they hand the
// coverage to their parts' generator inputs. Nothing here runs per frame.
// Execution: the window thread that paints.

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

} // namespace gui_forms::detail
