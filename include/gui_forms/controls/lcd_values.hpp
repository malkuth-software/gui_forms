#pragma once

#include "gui_forms/export/application_export.hpp"

#include <cstdint>

namespace gui_forms {

// How an LCD's lamp behaves (LcdPane, LcdGauge; owner, 2026-11-29:
// "backlit is an effect that transforms the reflective pager. it could also
// flash or slowly blink or be togglable").
enum class LcdBacklight : std::uint8_t {
    off,         // reflective: the room's light alone
    on,          // the lamp lit, steadily
    timed,       // lit on activity (note_activity, a new reading), held, then fading out
    slow_blink,  // breathing slowly between dark and lit
    flash,       // an alert: lit and dark in turn, under three flashes a second
};

// The lamp's motion, in seconds, as the theme sets it (the lcd_film
// primitive's blink_period, flash_rate, timed_hold and timed_fade).
struct GUI_FORMS_API LcdLampTiming final {
    double blink_period{2.4};
    double flash_rate{2.0};
    double timed_hold{6.0};
    double timed_fade{1.5};
};

// A flash never passes this rate, whatever a theme asks (WCAG 2.3.1: no
// more than three flashes in any second).
inline constexpr double maximum_lcd_flash_rate = 2.9;
// A slow blink is never quicker than this period.
inline constexpr double minimum_lcd_blink_period = 1.0;

// The lamp's state machine, as pure functions of the mode, the seconds
// since the mode was set (for timed: since the last activity) and the
// window's reduced-motion setting.
//
// The level (0 dark, 1 the lamp at full, which lcd_backlight then holds
// under the ceiling):
// - off: 0; on: 1;
// - timed: 1 for timed_hold, then down to 0 over timed_fade (a smoothstep),
//   then 0; under reduced motion it goes dark at once when the hold ends;
// - slow_blink: 0.5 + 0.5 cos(2 pi t / period), lit at the start; under
//   reduced motion steadily 1;
// - flash: 1 for the first half of each period of 1 / rate and 0 for the
//   second, the rate clamped to [0.1, maximum_lcd_flash_rate]; under
//   reduced motion steadily 1;
// - a mode outside the enumeration: 0 (dark), as off.
// Non-finite or negative seconds read as 0.
[[nodiscard]] GUI_FORMS_API double lcd_lamp_level(LcdBacklight mode, double seconds, bool reduced_motion,
                                                  const LcdLampTiming& timing) noexcept;
// Whether the level still changes after `seconds`: the frames run only
// while it does (never for off and on; for timed until it is dark; for
// blink and flash always, except under reduced motion).
[[nodiscard]] GUI_FORMS_API bool lcd_lamp_changes(LcdBacklight mode, double seconds, bool reduced_motion,
                                                  const LcdLampTiming& timing) noexcept;
// The rate a flash runs at: timing.flash_rate clamped to [0.1,
// maximum_lcd_flash_rate] (0.1 for a non-finite rate).
[[nodiscard]] GUI_FORMS_API double lcd_flash_rate(const LcdLampTiming& timing) noexcept;

} // namespace gui_forms
