#include "gui_forms/controls/lcd_values.hpp"
#include "gui_forms/binding/property_spec/property_spec.hpp"
#include "../../../core/collections/array.hpp"

#include "lcd_backlight_property.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "stxlib/math.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

namespace gui_forms {
namespace {

double safe_seconds(double seconds) noexcept {
    const double safe = std::isfinite(seconds) ? std::max(0.0, seconds) : 0.0;
    return safe;
}

double safe_duration(double seconds) noexcept {
    const double safe = std::isfinite(seconds) ? std::max(0.0, seconds) : 0.0;
    return safe;
}

double blink_period(const LcdLampTiming& timing) noexcept {
    const double period =
        std::isfinite(timing.blink_period) ? std::max(minimum_lcd_blink_period, timing.blink_period) : 2.4;
    return period;
}

double timed_level(double seconds, bool reduced_motion, const LcdLampTiming& timing) noexcept {
    const double hold = safe_duration(timing.timed_hold);
    const double fade = safe_duration(timing.timed_fade);
    if (seconds < hold) {
        return 1.0;
    }
    // Under reduced motion, and with no fade, the lamp goes dark at once.
    if (reduced_motion || !(fade > 0.0)) {
        return 0.0;
    }
    const double into = std::clamp((seconds - hold) / fade, 0.0, 1.0);
    const double eased = into * into * (3.0 - 2.0 * into);
    const double level = 1.0 - eased;
    return level;
}

} // namespace

namespace {

constexpr stx::Array<PropertyEnumChoiceSpec, 5U> lcd_backlight_enum_choices{{
    {"off", 0}, {"on", 1}, {"timed", 2}, {"slow_blink", 3}, {"flash", 4},
}};
constexpr PropertyEnumerationSpec lcd_backlight_enum_spec{"lcd_backlight", lcd_backlight_enum_choices, false};

} // namespace

std::shared_ptr<const PropertyEnumDescriptor> lcd_detail::lcd_backlight_enum() {
    std::shared_ptr<const PropertyEnumDescriptor> held = property_enumeration<lcd_backlight_enum_spec>();
    return held;
}

bool lcd_detail::lcd_backlight_known(LcdBacklight mode) noexcept {
    const bool known = mode == LcdBacklight::off || mode == LcdBacklight::on || mode == LcdBacklight::timed ||
                       mode == LcdBacklight::slow_blink || mode == LcdBacklight::flash;
    return known;
}

double lcd_flash_rate(const LcdLampTiming& timing) noexcept {
    const double rate = std::isfinite(timing.flash_rate) ? std::clamp(timing.flash_rate, 0.1, maximum_lcd_flash_rate)
                                                         : 0.1;
    return rate;
}

double lcd_lamp_level(LcdBacklight mode, double seconds, bool reduced_motion, const LcdLampTiming& timing) noexcept {
    const double t = safe_seconds(seconds);
    switch (mode) {
    case LcdBacklight::off: return 0.0;
    case LcdBacklight::on: return 1.0;
    case LcdBacklight::timed: return timed_level(t, reduced_motion, timing);
    case LcdBacklight::slow_blink: {
        if (reduced_motion) {
            return 1.0;
        }
        // cos(2 pi t / period) in half turns, so no multiple of pi is rounded.
        const double level = 0.5 + 0.5 * stxlib::math::cospi(2.0 * t / blink_period(timing));
        return level;
    }
    case LcdBacklight::flash: {
        if (reduced_motion) {
            return 1.0;
        }
        const double cycles = t * lcd_flash_rate(timing);
        const double phase = cycles - std::floor(cycles);
        const double level = phase < 0.5 ? 1.0 : 0.0;
        return level;
    }
    default: break;
    }
    // A mode outside the enumeration is drawn dark, as off.
    return 0.0;
}

bool lcd_lamp_changes(LcdBacklight mode, double seconds, bool reduced_motion, const LcdLampTiming& timing) noexcept {
    const double t = safe_seconds(seconds);
    switch (mode) {
    case LcdBacklight::off: return false;
    case LcdBacklight::on: return false;
    case LcdBacklight::timed: {
        const double hold = safe_duration(timing.timed_hold);
        const double end = reduced_motion ? hold : hold + safe_duration(timing.timed_fade);
        return t < end;
    }
    case LcdBacklight::slow_blink: return !reduced_motion;
    case LcdBacklight::flash: return !reduced_motion;
    default: break;
    }
    // A mode outside the enumeration is steady (dark).
    return false;
}

} // namespace gui_forms
