#include "lcd_controls_shared.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>

namespace gui_forms::detail {

LcdPartTheme lcd_part_theme(const Control& control, PartRole role, std::string_view part, Rect bounds) {
    LcdPartTheme theme{};
    if (control.attached_surface_root() == nullptr) {
        return theme;
    }
    PartPaint paint{.role = role, .bounds = bounds, .states = control.anatomy_states(),
                    .family = ControlVisualRole::progress};
    paint.key.set(PartKey{part, {}, {}});
    const ThemeEngine::PartPlan plan = product::part_plan(control, paint);
    theme.primitive = plan.resolution.primitive;
    theme.parameters = plan.resolution.parameters;
    return theme;
}

DeviceExtent lcd_device_extent(Size size, double scale) noexcept {
    DeviceExtent extent{};
    const bool usable = std::isfinite(size.width) && std::isfinite(size.height) && std::isfinite(scale) &&
                        size.width > 0.0 && size.height > 0.0 && scale > 0.0;
    if (!usable) {
        return extent;
    }
    const double limit = static_cast<double>(maximum_part_raster_side);
    extent.width =
        gui_forms::detail::saturating_cast<std::uint32_t>(std::clamp(std::ceil(size.width * scale), 0.0, limit));
    extent.height =
        gui_forms::detail::saturating_cast<std::uint32_t>(std::clamp(std::ceil(size.height * scale), 0.0, limit));
    return extent;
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

bool lcd_lamp_moving(LcdBacklight mode, double seconds, bool reduced_motion, const LcdLampTiming& timing) noexcept {
    if (reduced_motion) {
        return false;
    }
    switch (mode) {
    case LcdBacklight::slow_blink: return true;
    case LcdBacklight::timed: {
        const double hold = std::isfinite(timing.timed_hold) ? std::max(0.0, timing.timed_hold) : 0.0;
        const double fade = std::isfinite(timing.timed_fade) ? std::max(0.0, timing.timed_fade) : 0.0;
        const bool fading = seconds >= hold && seconds < hold + fade;
        return fading;
    }
    case LcdBacklight::off:
    case LcdBacklight::on:
    case LcdBacklight::flash:
        // Off, on and a flash hold their level between frames.
        return false;
    }
    return false;
}

PartGeneratorInputs lcd_lamp_inputs(double level, const engine_lcd::LcdFilmSettings& film,
                                    const stxlib::Optional<Color>& lamp, double value, bool moving) {
    PartGeneratorInputs inputs{};
    inputs.numbers[engine_lcd::lcd_backlight_input] = engine_lcd::lcd_backlight(level, film.lamp_ceiling);
    inputs.numbers[engine_lcd::lcd_ceiling_input] = film.lamp_ceiling;
    inputs.numbers[engine_lcd::lcd_value_input] = std::isfinite(value) ? std::clamp(value, 0.0, 1.0) : 0.0;
    inputs.numbers[engine_lcd::lcd_seed_input] = static_cast<double>(lcd_film_seed);
    inputs.number_count = 4U;
    const Color* const chosen = lamp.value();
    inputs.colour.set(chosen != nullptr ? *chosen : film.lamp_colour);
    inputs.moving = moving;
    inputs.shareable = true;
    return inputs;
}

void refresh_lcd_stack(std::shared_ptr<const engine_lcd::LcdStackContent>& held,
                       const engine_lcd::LcdInkSettings& ink, const engine_lcd::LcdGlassSettings& glass,
                       const std::shared_ptr<const PartGeneratorContent>& ink_content) {
    const bool current = held && (*held).ink() == ink && (*held).glass() == glass &&
                         (*held).ink_content() == ink_content;
    if (current) {
        return;
    }
    std::shared_ptr<const engine_lcd::LcdStackContent> made =
        gui_forms::detail::make_library_shared<const engine_lcd::LcdStackContent>(ink, glass, ink_content);
    held = std::move(made);
}

void refresh_lcd_placement(std::shared_ptr<const engine_lcd::LcdNeedlePlacement>& held, DeviceExtent face,
                           const engine_lcd::LcdPixelBox& box, const engine_lcd::LcdGlassSettings& glass) {
    const bool current = held && (*held).face() == face && (*held).left() == box.left && (*held).top() == box.top &&
                         (*held).glass() == glass;
    if (current) {
        return;
    }
    std::shared_ptr<const engine_lcd::LcdNeedlePlacement> made =
        gui_forms::detail::make_library_shared<const engine_lcd::LcdNeedlePlacement>(face, box.left, box.top, glass);
    held = std::move(made);
}

void paint_lcd_layer(Painter& painter, const Control& control, PartRole role, std::string_view part, Rect bounds,
                     AnatomyStateSet states, const PartGeneratorInputs& inputs) {
    PartPaint layer{.role = role, .bounds = bounds, .states = states, .family = ControlVisualRole::progress};
    layer.key.set(PartKey{part, {}, {}});
    layer.generator = &inputs;
    paint_part(painter, control, layer);
}

} // namespace gui_forms::detail
