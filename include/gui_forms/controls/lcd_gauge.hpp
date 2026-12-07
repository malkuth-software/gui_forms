#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/animation/animation_timer/animation_timer.hpp"
#include "gui_forms/controls/gauge_base.hpp"
#include "gui_forms/controls/lcd_values.hpp"
#include "gui_forms/controls/lcd_gauge_capabilities.hpp"
#include "gui_forms/engine/lcd_film/lcd_film.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>
#include <stxlib/optional.hpp>

namespace gui_forms {

// A needle gauge on an LCD's film (owner, 2026-11-29; the spec is
// theme-perception/LCD-PANE.md, gauge study 2): the pane's pearly backing
// as a plain face, the scale drawn as smooth liquid-crystal ink with its
// close shadow, and a full pressure-gauge needle over it (a tapered red
// blade with its ridge and flanks, a domed counterweight tail, a turned
// black boss with two bright sectors, rings and a bevel, and a slotted
// steel cap screw), casting a tight and a long soft shadow onto the film.
// The glass is the scattered window light (glass style scatter).
//
// The scale follows GaugeBase: a mark every tick_frequency (eleven or
// fewer are all labeled majors; more are labeled every tenth, with a
// middle tick every fifth); with tick_frequency zero, ten labeled
// divisions with a minor tick between. The numerals carry decimal_places
// digits; the units sit above the pivot.
//
// The lamp is LcdPane's (backlight, lamp_color): it adds light on the same
// film, never above the theme's ceiling; the shadows fade as it rises. A
// timed lamp lights again on each new value.
//
// Painted as two parts through paint_part, each drawn by the texture
// generator its theme selects (engine/part_generator/part_generator.hpp;
// lcd_film.hpp, "one raster a control"): the face (the film, the scale's
// ink and the glass in one raster, each by its own part's settings) and
// the needle as a sprite over the box it and its shadows touch, under the
// glass. The gauge gives them only its scale's ink, its value and the
// lamp's level and color. Retained: the window's part table keeps each
// until its theme, size, display scale or those inputs change, and gauges
// alike share their face; the scale's ink is drawn once per size, scale,
// range, marks and sweep; the needle again only for a new value; while the
// lamp fades or blinks, each step only combines the kept planes.
//
// To assistive technology it is a meter with the value as its range value
// (GaugeBase). Theme: `lcd-film` on the `face` part, `lcd-ink` on `scale`,
// `lcd-needle` on `needle` and `lcd-glass` on `glass` (gui.material's base
// sets them); under a theme that selects no lcd-film, lcd-ink or
// lcd-needle for it, and in forced high contrast, it is drawn plainly.
class GUI_FORMS_API LcdGauge final : public GaugeBase, public LcdGaugeCapabilities<LcdGauge> {
public:
    explicit LcdGauge(StableId stable_id);

    // Something happened worth seeing: a timed lamp lights again. A new
    // value does this too.
    void note_activity();
    // The lamp's level now, 0 to 1, before the ceiling.
    [[nodiscard]] double lamp_level() const noexcept { return level_; }
    // The backlight drawn now: lamp_level under the theme's ceiling.
    [[nodiscard]] double shown_backlight() const;
    // Whether the lamp's frames are running.
    [[nodiscard]] bool animating() const noexcept;
    // The needle's angle now, in radians from straight up (negative to the
    // left), over the theme's sweep.
    [[nodiscard]] double needle_angle() const;

    [[nodiscard]] Size measure(Size available) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    [[nodiscard]] bool hit_test_local(Point local_point) const override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // The parts it publishes, as dot members (see Control::Parts). `face` is the
    // film, `scale` the arc's box, `needle` the hub's box and `glass` the
    // glass over the whole.
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry face;
        PartGeometry scale;
        PartGeometry needle;
        PartGeometry glass;
    };
    [[nodiscard]] Parts parts() const;

protected:
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    void on_attached_to_window() override;
    void on_detached_from_window() noexcept override;
    void on_value_changed() override;

private:
    struct LampTick final {
        std::weak_ptr<LcdGauge> gauge;
        AnimationTickResult operator()(FrameTime now) const;
    };
    static constexpr FrameInterval lamp_interval = std::chrono::milliseconds(33);

    // The theme's numbers for the four parts, and whether the theme dresses
    // the gauge (it selects lcd-film, lcd-ink and lcd-needle for its parts).
    struct Settings final {
        engine_lcd::LcdFilmSettings film{};
        engine_lcd::LcdInkSettings ink{};
        engine_lcd::LcdNeedleSettings needle{};
        engine_lcd::LcdGlassSettings glass{};
        bool themed{};
    };
    // What the scale's ink was drawn from.
    struct ScaleKey final {
        DeviceExtent extent{};
        double scale{};
        double sweep{};
        std::vector<double> ratios{};
        // Each mark's weight (detail::LcdMarkWeight's value) and numeral.
        std::vector<std::uint8_t> weights{};
        std::vector<std::string> labels{};
        std::string unit{};
    };
    [[nodiscard]] static bool same_scale(const ScaleKey& left, const ScaleKey& right) noexcept;

    [[nodiscard]] Settings resolve_settings() const;
    [[nodiscard]] ScaleKey scale_key(DeviceExtent extent, double scale, const Settings& settings) const;
    // Draws the scale's ink for `key` when it changed; false (ink
    // released) when it cannot be drawn or held.
    bool refresh_scale(const ScaleKey& key);
    void paint_plain(Painter& painter, Rect client);
    void restart_lamp();
    AnimationTickResult advance(FrameTime now);
    void release_scale() noexcept;

    double level_{};
    stxlib::Optional<FrameTime> lamp_since_{};
    LcdLampTiming timing_{};
    AnimationTimer lamp_timer_;
    // Whether the level steps from frame to frame (a blink, a fade).
    bool lamp_moving_{};
    // The scale's ink and what it was drawn from, the face's content (the
    // ink under the ink's and the glass's settings) and the needle's
    // placement on the face.
    std::shared_ptr<const engine_lcd::LcdInkMaskContent> scale_content_{};
    ScaleKey scale_key_{};
    std::shared_ptr<const engine_lcd::LcdStackContent> stack_content_{};
    std::shared_ptr<const engine_lcd::LcdNeedlePlacement> needle_placement_{};
    // property_codemod begin LcdGauge (tools/property_families/lcd_gauge.json; generated, do not edit)
public:
    // LcdGauge's property table: GaugeBase's entries, then its own.
    static constexpr std::size_t lcd_gauge_property_count = GaugeBase::gauge_base_property_count + 2U;
    [[nodiscard]] static const std::array<PropertyEntry, lcd_gauge_property_count>& lcd_gauge_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

private:
    friend struct LcdGaugeBacklightCapability<LcdGauge>;
    friend struct LcdGaugeLampColorCapability<LcdGauge>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(backlight)& cell, LcdBacklight& incoming);
    void written(const decltype(backlight)& cell);
    void prepare_write(const decltype(lamp_color)& cell, stxlib::Optional<Color>& incoming);
    void written(const decltype(lamp_color)& cell);
    // property_codemod end LcdGauge
};

} // namespace gui_forms
