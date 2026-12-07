#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/animation/animation_timer/animation_timer.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/controls/lcd_values.hpp"
#include "gui_forms/controls/lcd_pane_capabilities.hpp"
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

// A reflective dot-matrix LCD pane, as on a pager (owner, 2026-11-29; the
// spec is theme-perception/LCD-PANE.md): a pearly film backing, a grid of
// dark liquid-crystal dots that cast a soft shadow onto the film, the
// unlit cells' faint lattice, and the pane's glass over it all. `text` is
// set onto the grid in Portsmouth Mono, a dot lit where a glyph covers more
// than half of it; icon_dots lights further dots over the text (an icon, a
// bar, a level meter), on the same grid.
//
// The lamp (backlight) adds light on the same film, never covering it: off
// is the room's light alone; on, timed, slow_blink and flash light it as
// LcdBacklight says, never brighter than the theme's ceiling (half, at
// most engine_lcd::maximum_lcd_lamp_ceiling). As the lamp rises the dots'
// shadow fades, the lattice shows more and the dots pass a little lamp and
// soften. Flashing stays under three flashes a second; under reduced motion
// a blink or flash is steadily lit and timed goes dark without a fade.
//
// Painted as one part through paint_part, drawn by the texture generator
// its theme selects for the backing (engine/part_generator/
// part_generator.hpp): the film, the dots and the glass in one raster,
// each by its own part's settings (lcd_film.hpp, "one raster a control").
// The pane gives the generator only what a theme cannot know: its lit
// dots, the lamp's level and color. Retained: the window's part table
// keeps the raster until its theme, size, display scale or those inputs
// change (never per frame), and panes alike in all of them share one; the
// dots are set from the text once per change of the text, icons, grid or
// theme; while the lamp blinks or fades, each step only combines the
// face's kept planes at the new level.
//
// It takes no input or focus. To assistive technology it is static text,
// named by its accessible name (else its text), with the text as its value.
//
// Theme: every number is the theme's, the parameters of three generators
// (`lcd-film` on the `backing` part, `lcd-ink` on `dots`, `lcd-glass` on
// `glass`; gui.material's base sets them). Under a theme that selects no
// lcd-film or lcd-ink for it, and in forced high contrast, the pane is
// drawn plainly: the plot part with the text as a label.
class GUI_FORMS_API LcdPane final : public Control, public LcdPaneCapabilities<LcdPane> {
public:
    explicit LcdPane(StableId stable_id);

    // Raised after `text` changes, with the new text.
    [[nodiscard]] Event<const std::string&>& text_changed() noexcept { return text_changed_; }
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;

    // Something happened worth seeing: a timed lamp lights again and holds
    // for the theme's timed_hold from now. Nothing for the other modes.
    void note_activity();
    // The dots lit over the text, from the grid's top-left dot; dots past
    // the grid are not shown. An empty buffer (the default) adds none.
    void set_icon_dots(engine_lcd::DotBuffer dots);
    [[nodiscard]] const engine_lcd::DotBuffer& icon_dots() const noexcept { return icon_dots_; }
    // The grid the pane shows at its current size under its theme's
    // settings (the defaults outside a window): its columns and rows of
    // dots, and where it starts.
    [[nodiscard]] engine_lcd::LcdGridShape grid() const;
    // The dots lit at the last paint (text and icons together), as the dots
    // layer's generator was given them; empty before the pane is first
    // painted, and after it leaves its window.
    [[nodiscard]] const engine_lcd::DotBuffer& lit_dots() const noexcept { return lit_dots_; }
    // The lamp's level now, 0 (dark) to 1 (full), from the state machine
    // (lcd_lamp_level), before the ceiling.
    [[nodiscard]] double lamp_level() const noexcept { return level_; }
    // The backlight drawn now: lamp_level held under the theme's ceiling
    // (engine_lcd::lcd_backlight).
    [[nodiscard]] double shown_backlight() const;
    // Whether the lamp's frames are running (a timed fade, a blink, a
    // flash).
    [[nodiscard]] bool animating() const noexcept;

    [[nodiscard]] Size measure(Size available) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    [[nodiscard]] bool hit_test_local(Point local_point) const override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // The parts it publishes, as dot members (see Control::Parts). `backing` is
    // the film, `dots` the grid's active area and `glass` the pane's glass
    // (all three the client area but `dots`).
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry backing;
        PartGeometry dots;
        PartGeometry glass;
    };
    [[nodiscard]] Parts parts() const;

protected:
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    void on_attached_to_window() override;
    void on_detached_from_window() noexcept override;

private:
    // The lamp's frames: observes the pane, so a destroyed pane's tick is
    // skipped.
    struct LampTick final {
        std::weak_ptr<LcdPane> pane;
        AnimationTickResult operator()(FrameTime now) const;
    };
    // The lamp's frame interval: 30 a second, ample for a blink and for a
    // flash under three a second.
    static constexpr FrameInterval lamp_interval = std::chrono::milliseconds(33);

    // The theme's numbers for the three parts, and whether the theme
    // dresses the pane (it selects lcd-film and lcd-ink for its parts).
    struct Settings final {
        engine_lcd::LcdFilmSettings film{};
        engine_lcd::LcdInkSettings ink{};
        engine_lcd::LcdGlassSettings glass{};
        bool themed{};
    };
    // What the dots were set from; a paint sets them again when any of it
    // differs.
    struct DotsKey final {
        std::string text{};
        engine_lcd::DotBuffer icons{};
        engine_lcd::LcdInkSettings ink{};
        std::uint32_t columns{};
        std::uint32_t rows{};
    };

    [[nodiscard]] Settings resolve_settings() const;
    [[nodiscard]] bool reduced_motion() const noexcept;
    // Sets the dots for the current text, icons and grid when they changed;
    // false (dots released) when they cannot be drawn or held.
    bool refresh_dots(const engine_lcd::LcdInkSettings& ink, Rect client);
    // The pane drawn plainly (forced high contrast, an undressing theme, or
    // no dots).
    void paint_plain(Painter& painter, Rect client);
    // Restarts the lamp's clock at the current mode: the level at its
    // start, and the frames where the level will change.
    void restart_lamp();
    AnimationTickResult advance(FrameTime now);
    void release_dots() noexcept;

    Event<const std::string&> text_changed_{};
    engine_lcd::DotBuffer icon_dots_{};
    engine_lcd::DotBuffer lit_dots_{};
    // The lamp: its level now, its clock's first frame, the theme's timing
    // as last read, and its frames.
    double level_{};
    stxlib::Optional<FrameTime> lamp_since_{};
    LcdLampTiming timing_{};
    AnimationTimer lamp_timer_;
    // Whether the level steps from frame to frame (a blink, a fade), so the
    // face keeps its planes and draws into its own raster.
    bool lamp_moving_{};
    // The dots' content and what it was set from, and the face's content
    // (the dots under the ink's and the glass's settings).
    std::shared_ptr<const engine_lcd::LcdDotContent> dots_content_{};
    DotsKey dots_key_{};
    std::shared_ptr<const engine_lcd::LcdStackContent> stack_content_{};
    // property_codemod begin LcdPane (tools/property_families/lcd_pane.json; generated, do not edit)
public:
    // LcdPane's property table: Control's entries, then its own.
    static constexpr std::size_t lcd_pane_property_count = Control::control_property_count + 3U;
    [[nodiscard]] static const std::array<PropertyEntry, lcd_pane_property_count>& lcd_pane_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

private:
    friend struct LcdPaneTextCapability<LcdPane>;
    friend struct LcdPaneBacklightCapability<LcdPane>;
    friend struct LcdPaneLampColorCapability<LcdPane>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(text)& cell, std::string& incoming);
    void written(const decltype(text)& cell);
    void prepare_write(const decltype(backlight)& cell, LcdBacklight& incoming);
    void written(const decltype(backlight)& cell);
    void prepare_write(const decltype(lamp_color)& cell, stxlib::Optional<Color>& incoming);
    void written(const decltype(lamp_color)& cell);
    // property_codemod end LcdPane
};

} // namespace gui_forms
