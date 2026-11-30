#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"
#include "gui_forms/engine/types/engine_types.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// The liquid crystal film (owner, 2026-11-29: "classic LCD pane like a
// pager"; theme-perception LCD-PANE.md, the settled look). A reflective
// pager display is drawn as the study drew it (tools/mock_lcd_pane.py and
// tools/mock_lcd_gauge.py, accepted in studies 1 to 3 and gauge studies 1
// and 2), bottom to top:
//
// 1. the backing: the reflector under the polariser, green-silver, lit from
//    the upper left and falling away toward the lower right, with a grain
//    one device pixel fine, a faint streak across and a slow pearly mottle
//    that drifts warm and cool (study 1, ported as drawn);
// 2. the ghost lattice: every dot of the grid darkens the backing a little;
// 3. the shadow: the lit dots (or the gauge's ink) thrown onto the
//    reflector by the room's light across the glass gap, offset and soft;
// 4. the dots: black with a little green, a little translucent, their
//    edges softened by under half a pixel (or the gauge's smooth ink);
// 5. the glass: the bezel's shade along the top and left, the room's light
//    on it (a window, a band or scattered daylight) and a faint haze; light
//    only adds.
//
// The backlight is an effect over the same stack: a lamp behind the
// reflector whose light adds to the room's on the same film, so the film's
// grain stays in it, hottest along the lower edge. Its brightest is the
// level the studies showed as "half" (owner: "anything beyond half cant be
// effectively done"): lcd_backlight never passes maximum_lcd_lamp_ceiling.
//
// Every number is a theme setting (LCD-PANE.md: "every number above is a
// theme setting, not a constant"): the four records below hold them, their
// defaults the accepted values, and a theme sets them as the parameters of
// the engine primitives lcd_film, lcd_ink, lcd_glass and lcd_needle on the
// LCD controls' parts (gui.material's base: assets/themes/gui-material/
// parts.css). read_lcd_*_settings read them from a part's resolution.
//
// Retained (LCD-PANE.md; the retained-mode discipline): a control bakes the
// planes below when its text, value, size, scale or theme changes, never
// per frame; a change of the lamp's level alone composes the kept planes
// again (compose_lcd_pane, compose_lcd_gauge), which reads each plane once
// per pixel and decides nothing per pixel.
//
// Lengths are logical units unless a field says otherwise, so a scale 2
// display shows the studies' device pixels at the stated halves (the
// studies were drawn at scale 2). Execution: the UI thread that paints.

namespace gui_forms::engine_lcd {

// The lamp's ceiling: the studies' "half" is the lamp at full.
inline constexpr double maximum_lcd_lamp_ceiling = 0.5;
// The largest dot grid, per side; a pane holds far fewer.
inline constexpr std::uint32_t maximum_lcd_dot_side = 4096U;
// The default lamp colours: aqua (the owner's choice) and green ("green is
// also good").
inline constexpr Color aqua_lamp = Color::rgba(107, 219, 214);
inline constexpr Color green_lamp = Color::rgba(153, 230, 107);

// The backing and the lamp (primitive lcd_film).
struct GUI_FORMS_API LcdFilmSettings final {
    // The reflector's colour in the room's light.
    Color base{Color::rgba(184, 196, 175)};
    // The sheen from the upper left: how much brighter the upper-left
    // corner is than the lower right, and how far across and down it falls
    // (shares of the width and height).
    double sheen{0.10};
    double sheen_across{0.55};
    double sheen_down{0.75};
    // The grain, one device pixel fine (a span of 0.05 is ±2.5%).
    double grain{0.05};
    // The streak across, and its run (logical units; 2.5 is five device
    // pixels at scale 2).
    double streak{0.035};
    double streak_run{2.5};
    // The pearly mottle, its cell (logical units) and its warm-cool drift.
    double mottle{0.03};
    double mottle_cell{3.0};
    double pearl{0.012};
    // The lamp: its colour, its ceiling (at most maximum_lcd_lamp_ceiling),
    // its field (a floor, a rise toward the lower edge reaching `lamp_reach`
    // of the height, four soft hot spots `lamp_spot_width` of the width
    // wide, and a fall `lamp_corner` into the upper corners), and how much
    // of the room's light the lit lamp outshines.
    Color lamp_colour{aqua_lamp};
    double lamp_ceiling{maximum_lcd_lamp_ceiling};
    double lamp_floor{0.30};
    double lamp_rise{0.36};
    double lamp_reach{0.55};
    double lamp_spots{0.10};
    double lamp_spot_width{0.10};
    double lamp_corner{0.22};
    double lamp_dim{0.25};
    // The lamp's motion (LcdBacklight): a slow blink's period, a flash's
    // rate (held under three a second whatever the theme says), the timed
    // lamp's hold after activity and its fade, in seconds.
    double blink_period{2.4};
    double flash_rate{2.0};
    double timed_hold{6.0};
    double timed_fade{1.5};

    friend bool operator==(const LcdFilmSettings& left, const LcdFilmSettings& right) noexcept {
        return left.base == right.base && left.sheen == right.sheen && left.sheen_across == right.sheen_across &&
               left.sheen_down == right.sheen_down && left.grain == right.grain && left.streak == right.streak &&
               left.streak_run == right.streak_run && left.mottle == right.mottle &&
               left.mottle_cell == right.mottle_cell && left.pearl == right.pearl &&
               left.lamp_colour == right.lamp_colour && left.lamp_ceiling == right.lamp_ceiling &&
               left.lamp_floor == right.lamp_floor && left.lamp_rise == right.lamp_rise &&
               left.lamp_reach == right.lamp_reach && left.lamp_spots == right.lamp_spots &&
               left.lamp_spot_width == right.lamp_spot_width && left.lamp_corner == right.lamp_corner &&
               left.lamp_dim == right.lamp_dim && left.blink_period == right.blink_period &&
               left.flash_rate == right.flash_rate && left.timed_hold == right.timed_hold &&
               left.timed_fade == right.timed_fade;
    }
};

// The lattice, the shadow and the dots (primitive lcd_ink); the gauge's
// smooth ink reads the colour, the shadow and the lamp's terms.
struct GUI_FORMS_API LcdInkSettings final {
    // The dots' colour and opacity in the room's light.
    Color ink{Color::rgba(19, 24, 22)};
    double ink_opacity{0.90};
    // The grid: its pitch (2 units: four device pixels at scale 2), the lit
    // share of a cell (three of four), and the coverage a glyph must pass
    // to light a dot (more than half: lcd_dot_lit).
    double pitch{2.0};
    double lit_share{0.75};
    double coverage{0.5};
    // The ghost lattice, and how much more it shows at the lamp's ceiling
    // per unit of backlight.
    double ghost{0.03};
    double ghost_lamp{0.03};
    // The shadow: offset right and down, its blur (a Gaussian's sigma),
    // its darkness, and how much of it the lamp takes away per unit of
    // backlight. 1, 1.5 and 0.65 units are the studies' 2, 3 and 1.3
    // device pixels at scale 2.
    double shadow_x{1.0};
    double shadow_y{1.5};
    double shadow_blur{0.65};
    double shadow{0.30};
    double shadow_fade{0.85};
    // The dots' soft edge (a sigma, under half a device pixel at scale 2)
    // and how much softer per unit of backlight; how much opacity they lose
    // and how much of the lamp they pass per unit of backlight.
    double edge{0.225};
    double edge_lamp{0.175};
    double ink_drop{0.02};
    double leak{0.08};
    // The text on the grid: Portsmouth Mono's size and line pitch in dots,
    // the text's margin in dots, and the glass round the active area.
    double font_dots{13.0};
    double line_dots{15.0};
    double margin_x{2.0};
    double margin_y{3.0};
    double glass_margin{7.0};

    friend bool operator==(const LcdInkSettings& left, const LcdInkSettings& right) noexcept {
        return left.ink == right.ink && left.ink_opacity == right.ink_opacity && left.pitch == right.pitch &&
               left.lit_share == right.lit_share && left.coverage == right.coverage && left.ghost == right.ghost &&
               left.ghost_lamp == right.ghost_lamp && left.shadow_x == right.shadow_x &&
               left.shadow_y == right.shadow_y && left.shadow_blur == right.shadow_blur &&
               left.shadow == right.shadow && left.shadow_fade == right.shadow_fade && left.edge == right.edge &&
               left.edge_lamp == right.edge_lamp && left.ink_drop == right.ink_drop && left.leak == right.leak &&
               left.font_dots == right.font_dots && left.line_dots == right.line_dots &&
               left.margin_x == right.margin_x && left.margin_y == right.margin_y &&
               left.glass_margin == right.glass_margin;
    }
};

// What the room shows on the glass (LCD-PANE.md, study 3): nothing, a broad
// soft band (A), a window across the room (B, the pane's) or scattered
// daylight (C, the gauge's: the reflected window light candy's wells
// carry, the bundled window-light-2 image).
enum class LcdGlassStyle : std::uint8_t { none, band, window, scatter };

// The glass (primitive lcd_glass).
struct GUI_FORMS_API LcdGlassSettings final {
    // The bezel's shade along the top and left: its reach (4.5 units: nine
    // device pixels at scale 2) and its darkness at the edge.
    double bezel{4.5};
    double bezel_shade{0.34};
    LcdGlassStyle style{LcdGlassStyle::window};
    // Glass A's peak.
    double band{0.06};
    // Glass B: its peak, its centre and half-size as shares of the pane
    // (across and down), its lean (the reflection on a tilted face: the
    // panes move one half-width across per `window_lean` heights), the
    // mullion's and the transom's half-widths (shares of the half-sizes),
    // its blur (a sigma, logical units), how much dimmer its far end is,
    // and the faint wash toward the top.
    double window{0.15};
    double window_x{0.56};
    double window_width{0.30};
    double window_y{0.36};
    double window_height{0.52};
    double window_lean{2.6};
    double mullion{0.045};
    double transom{0.05};
    double window_blur{2.5};
    double window_falloff{0.45};
    double wash{0.025};
    // Glass C's peak.
    double scatter{0.30};
    // The haze.
    double haze{0.012};

    friend bool operator==(const LcdGlassSettings& left, const LcdGlassSettings& right) noexcept {
        return left.bezel == right.bezel && left.bezel_shade == right.bezel_shade && left.style == right.style &&
               left.band == right.band && left.window == right.window && left.window_x == right.window_x &&
               left.window_width == right.window_width && left.window_y == right.window_y &&
               left.window_height == right.window_height && left.window_lean == right.window_lean &&
               left.mullion == right.mullion && left.transom == right.transom &&
               left.window_blur == right.window_blur && left.window_falloff == right.window_falloff &&
               left.wash == right.wash && left.scatter == right.scatter && left.haze == right.haze;
    }
};

// The gauge's needle (primitive lcd_needle; gauge studies 1 and 2): a
// pressure gauge's pointer riding well above the face. Lengths are the
// reference gauge's pixels (the study's 560 x 330), scaled with the gauge
// (LcdGaugeGeometry::unit).
struct GUI_FORMS_API LcdNeedleSettings final {
    // The blade: red enamel over a ridge; its shaded flank's level, how far
    // the lit flank rises above it, the ridge's highlight, and how much it
    // deepens toward the tip.
    Color blade{Color::rgba(204, 33, 23)};
    double blade_shade{0.78};
    double blade_flank{0.34};
    double ridge{0.42};
    double tip_deepen{0.18};
    // The boss: turned black metal, its two opposed bright sectors, its
    // turned rings (count across the radius) and the bevel's light.
    double boss{0.13};
    double boss_sectors{0.34};
    double boss_rings{7.0};
    double boss_bevel{0.32};
    // The cap screw: steel, its dome's highlight and the slot's depth.
    double cap_steel{0.50};
    double cap_dome{0.42};
    double cap_slot{0.62};
    // The needle's two shadows: the long soft one and the tight one, each
    // offset right and down, blurred (a sigma) and dark; how much of them
    // the lamp takes away per unit of backlight.
    double long_x{10.0};
    double long_y{14.0};
    double long_blur{4.6};
    double long_shadow{0.38};
    double tight_x{3.0};
    double tight_y{4.0};
    double tight_blur{1.2};
    double tight_shadow{0.20};
    double shadow_fade{0.85};
    // The scale's sweep either side of twelve o'clock, in degrees.
    double sweep{58.0};

    friend bool operator==(const LcdNeedleSettings& left, const LcdNeedleSettings& right) noexcept {
        return left.blade == right.blade && left.blade_shade == right.blade_shade &&
               left.blade_flank == right.blade_flank && left.ridge == right.ridge &&
               left.tip_deepen == right.tip_deepen && left.boss == right.boss &&
               left.boss_sectors == right.boss_sectors && left.boss_rings == right.boss_rings &&
               left.boss_bevel == right.boss_bevel && left.cap_steel == right.cap_steel &&
               left.cap_dome == right.cap_dome && left.cap_slot == right.cap_slot && left.long_x == right.long_x &&
               left.long_y == right.long_y && left.long_blur == right.long_blur &&
               left.long_shadow == right.long_shadow && left.tight_x == right.tight_x &&
               left.tight_y == right.tight_y && left.tight_blur == right.tight_blur &&
               left.tight_shadow == right.tight_shadow && left.shadow_fade == right.shadow_fade &&
               left.sweep == right.sweep;
    }
};

// The settings a part's resolution gives (ThemeEngine::plan): the
// parameters of the primitive its rules select when that is the record's
// primitive (lcd_film, lcd_ink, lcd_glass, lcd_needle), each read into its
// field; otherwise `settings` is left as it is (the defaults, for a theme
// that does not dress the controls). Returns whether the theme's values
// were read. `primitive` may be null.
GUI_FORMS_API bool read_lcd_film_settings(const EnginePrimitive* primitive, const PrimitiveParameterBlock& block,
                                          LcdFilmSettings& settings) noexcept;
GUI_FORMS_API bool read_lcd_ink_settings(const EnginePrimitive* primitive, const PrimitiveParameterBlock& block,
                                         LcdInkSettings& settings) noexcept;
GUI_FORMS_API bool read_lcd_glass_settings(const EnginePrimitive* primitive, const PrimitiveParameterBlock& block,
                                           LcdGlassSettings& settings) noexcept;
GUI_FORMS_API bool read_lcd_needle_settings(const EnginePrimitive* primitive, const PrimitiveParameterBlock& block,
                                            LcdNeedleSettings& settings) noexcept;

// -- the lamp's ceiling -----------------------------------------------------------------------

// The backlight the stack is drawn at for a lamp at `level` (0 dark, 1 the
// lamp at full) under a theme's `ceiling`: level clamped to [0, 1] times
// ceiling clamped to [0, maximum_lcd_lamp_ceiling], so no level and no
// theme draws it brighter than the studies' "half". A non-finite level or
// ceiling reads as 0.
[[nodiscard]] GUI_FORMS_API double lcd_backlight(double level, double ceiling) noexcept;

// -- the dot grid -----------------------------------------------------------------------------

// Whether a dot whose cell a glyph covers by `coverage` (0 to 1) is lit
// under the theme's `threshold`: strictly more than it (LCD-PANE.md: "a
// dot is lit where the glyph covers more than half of it").
[[nodiscard]] GUI_FORMS_API bool lcd_dot_lit(double coverage, double threshold) noexcept;

// A grid of dots, lit or dark: the pane's text set onto its grid, or an
// application's icons and bars (LcdPane::icon_dots), `columns` x `rows`,
// row by row. A value: copy it, keep it, compare it.
class GUI_FORMS_API DotBuffer final {
public:
    DotBuffer() = default;
    // A dark grid. Throws std::invalid_argument when a side passes
    // maximum_lcd_dot_side.
    DotBuffer(std::uint32_t columns, std::uint32_t rows);

    [[nodiscard]] std::uint32_t columns() const noexcept { return columns_; }
    [[nodiscard]] std::uint32_t rows() const noexcept { return rows_; }
    // Whether the dot at (column, row) is lit; false outside the grid.
    [[nodiscard]] bool lit(std::uint32_t column, std::uint32_t row) const noexcept;
    // Lights or darkens one dot; nothing outside the grid.
    void set(std::uint32_t column, std::uint32_t row, bool lit) noexcept;
    // Lights or darkens the dots of [column, column + width) x [row, row +
    // height), clipped to the grid: a bar, a block of an icon.
    void fill(std::uint32_t column, std::uint32_t row, std::uint32_t width, std::uint32_t height, bool lit) noexcept;
    // Lights every dot `other` lights where both grids have it (from the
    // top-left corner); the rest is unchanged.
    void merge(const DotBuffer& other) noexcept;
    // Darkens every dot; the size stays.
    void clear() noexcept;
    // How many dots are lit.
    [[nodiscard]] std::size_t lit_count() const noexcept;
    // The cells, 1 for lit, row by row.
    [[nodiscard]] std::span<const std::uint8_t> cells() const& noexcept { return cells_; }
    std::span<const std::uint8_t> cells() const&& = delete;

    friend bool operator==(const DotBuffer& left, const DotBuffer& right) noexcept {
        return left.columns_ == right.columns_ && left.rows_ == right.rows_ && left.cells_ == right.cells_;
    }

private:
    std::uint32_t columns_{};
    std::uint32_t rows_{};
    std::vector<std::uint8_t> cells_{};
};

// Sets glyph coverage onto a grid (the over-half rule): `samples` holds
// `sample_columns` x `sample_rows` coverages (0 to 1, row by row), a dot
// every `samples_per_dot` samples each way, and the result is a grid of
// sample_columns / samples_per_dot by sample_rows / samples_per_dot dots
// (the remainder samples are dropped), each lit where lcd_dot_lit holds for
// the mean of its samples. `dots` is replaced. Throws std::invalid_argument
// when samples_per_dot is 0, the samples are fewer than the sizes say, or
// the grid passes maximum_lcd_dot_side.
GUI_FORMS_API void rasterise_lcd_coverage(std::span<const float> samples, std::uint32_t sample_columns,
                                          std::uint32_t sample_rows, std::uint32_t samples_per_dot,
                                          double threshold, DotBuffer& dots);

// The grid a pane of `logical` size shows under `ink`: the dots that fit
// the active area (the pane less glass_margin on every side) at the pitch.
// Empty for a pane too small or a pitch that is not positive.
struct GUI_FORMS_API LcdGridShape final {
    std::uint32_t columns{};
    std::uint32_t rows{};
    // The active area's top-left corner, in logical units from the pane's.
    double left{};
    double top{};
};
[[nodiscard]] GUI_FORMS_API LcdGridShape lcd_grid_shape(double width, double height,
                                                       const LcdInkSettings& ink) noexcept;

// -- the gauge's geometry ---------------------------------------------------------------------

// Where a gauge of `extent` device pixels lays its scale and needle, after
// the study: the pivot centred across, four fifths down; the scale's arc
// 208 reference pixels out; `unit` device pixels per reference pixel, the
// largest scale at which the study's 560 x 330 fits; `sweep` either side of
// twelve o'clock, in radians.
struct GUI_FORMS_API LcdGaugeGeometry final {
    double pivot_x{};
    double pivot_y{};
    double radius{};
    double unit{};
    double sweep{};
};
[[nodiscard]] GUI_FORMS_API LcdGaugeGeometry lcd_gauge_geometry(DeviceExtent extent, double sweep_degrees) noexcept;
// The needle's angle for `ratio` (0 the minimum, 1 the maximum, clamped),
// in radians clockwise from twelve o'clock.
[[nodiscard]] GUI_FORMS_API double lcd_gauge_angle(const LcdGaugeGeometry& geometry, double ratio) noexcept;

// -- the baked planes -------------------------------------------------------------------------

// Each plane is extent.width x extent.height floats, row by row.
// The backing in the room's light (linear in the study's tone units) and
// the lamp's field times the film's grain (the lamp's light at unit colour
// and unit backlight is lamp_field x lamp colour).
struct GUI_FORMS_API LcdFilmPlanes final {
    std::vector<float> red{};
    std::vector<float> green{};
    std::vector<float> blue{};
    std::vector<float> lamp_field{};
};
// The glass: the share of what lies beneath that its shade takes away, and
// the light it adds over that (screened: v + (1 - v) x light).
struct GUI_FORMS_API LcdGlassPlanes final {
    std::vector<float> shade{};
    std::vector<float> light{};
};
// The ink: the ghost lattice's coverage (the pane only), the shadow's
// coverage before its strength, and the dots (or the gauge's ink) at the
// dark lamp's soft edge and at the ceiling's softer one.
struct GUI_FORMS_API LcdInkPlanes final {
    std::vector<float> lattice{};
    std::vector<float> shadow{};
    std::vector<float> sharp{};
    std::vector<float> soft{};
};
// The needle, premultiplied (its blade, counterweight, boss and cap
// composited bottom to top), and its two shadows' coverage before their
// strengths.
struct GUI_FORMS_API LcdNeedlePlanes final {
    std::vector<float> red{};
    std::vector<float> green{};
    std::vector<float> blue{};
    std::vector<float> alpha{};
    std::vector<float> long_shadow{};
    std::vector<float> tight_shadow{};
};

// Each bake replaces its planes at `extent` (each side at most
// maximum_part_raster_side) for display `scale`; `seed` places the film's
// grain and mottle, so two panes differ and one pane repeats. Throws
// std::bad_alloc when the planes cannot be held (they are then
// unspecified), std::invalid_argument for an extent past the bound or a
// scale outside [minimum_device_scale, maximum_device_scale].
GUI_FORMS_API void bake_lcd_film(const LcdFilmSettings& film, DeviceExtent extent, double scale, std::uint32_t seed,
                                 LcdFilmPlanes& planes);
GUI_FORMS_API void bake_lcd_glass(const LcdGlassSettings& glass, DeviceExtent extent, double scale,
                                  std::uint32_t seed, LcdGlassPlanes& planes);
// The dots of `dots` on the grid whose top-left corner is `left`, `top`
// (logical units from the extent's corner) at ink.pitch: the lattice over
// every cell of the grid, the lit cells' shadow and their two soft edges
// (the softer at `ceiling`'s backlight).
GUI_FORMS_API void bake_lcd_dots(const LcdInkSettings& ink, const DotBuffer& dots, double left, double top,
                                 DeviceExtent extent, double scale, double ceiling, LcdInkPlanes& planes);
// The gauge's smooth ink from its coverage `mask` (one float a device
// pixel, the extent's size): its shadow, and the mask itself as both edges.
// No lattice.
GUI_FORMS_API void bake_lcd_ink(const LcdInkSettings& ink, std::span<const float> mask, DeviceExtent extent,
                                double scale, LcdInkPlanes& planes);
// The needle at `ratio` of the scale, with its shadows.
GUI_FORMS_API void bake_lcd_needle(const LcdNeedleSettings& needle, const LcdGaugeGeometry& geometry, double ratio,
                                   DeviceExtent extent, LcdNeedlePlanes& planes);

// -- composing a lamp level -------------------------------------------------------------------

// The pane at `backlight` (lcd_backlight's value) into `destination`, whose
// extent is the planes': opaque premultiplied BGRA8, one pass. `lamp` is
// the lamp's colour (the film's, or the control's lamp_color). Writes
// nothing when the destination's extent differs from the planes' or a plane
// is short; returns whether it wrote.
GUI_FORMS_API bool compose_lcd_pane(const LcdFilmPlanes& film, const LcdInkPlanes& ink, const LcdGlassPlanes& glass,
                                    const LcdFilmSettings& film_settings, const LcdInkSettings& ink_settings,
                                    Color lamp, double backlight, const PartRasterView& destination) noexcept;
// The gauge at `backlight`: the backing, the scale's shadow and ink, the
// needle's shadows and the needle, then the glass.
GUI_FORMS_API bool compose_lcd_gauge(const LcdFilmPlanes& film, const LcdInkPlanes& ink,
                                     const LcdNeedlePlanes& needle, const LcdGlassPlanes& glass,
                                     const LcdFilmSettings& film_settings, const LcdInkSettings& ink_settings,
                                     const LcdNeedleSettings& needle_settings, Color lamp, double backlight,
                                     const PartRasterView& destination) noexcept;

} // namespace gui_forms::engine_lcd
