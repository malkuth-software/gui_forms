#include "lcd_controls_shared.hpp"

#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/theme/part_painting/part_painting.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/window.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gui_forms::detail {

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

PartGeneratorInputs lcd_lamp_inputs(const Control& control, double level, const engine_lcd::LcdFilmSettings& film,
                                    const stxlib::Optional<Color>& lamp, double value, bool moving) {
    PartGeneratorInputs inputs{};
    inputs.numbers[engine_lcd::lcd_backlight_input] = engine_lcd::lcd_backlight(level, film.lamp_ceiling);
    inputs.numbers[engine_lcd::lcd_ceiling_input] = film.lamp_ceiling;
    inputs.numbers[engine_lcd::lcd_value_input] = std::isfinite(value) ? std::clamp(value, 0.0, 1.0) : 0.0;
    inputs.numbers[engine_lcd::lcd_seed_input] = static_cast<double>(lcd_seed(control));
    inputs.number_count = 4U;
    const Color* const chosen = lamp.value();
    inputs.colour.set(chosen != nullptr ? *chosen : film.lamp_colour);
    inputs.moving = moving;
    return inputs;
}

PartGeneratorInputs lcd_glass_inputs(const Control& control) {
    PartGeneratorInputs inputs{};
    inputs.numbers[engine_lcd::lcd_seed_input] = static_cast<double>(lcd_seed(control));
    inputs.number_count = 4U;
    return inputs;
}

void paint_lcd_layer(Painter& painter, const Control& control, PartRole role, std::string_view part, Rect bounds,
                     AnatomyStateSet states, const PartGeneratorInputs& inputs) {
    PartPaint layer{.role = role, .bounds = bounds, .states = states, .family = ControlVisualRole::progress};
    layer.key.set(PartKey{part, {}, {}});
    layer.generator = &inputs;
    paint_part(painter, control, layer);
}

} // namespace gui_forms::detail
