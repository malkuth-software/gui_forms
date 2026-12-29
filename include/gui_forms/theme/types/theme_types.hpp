#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/allocation/library_memory/library_containers.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/theme/theme_rules/theme_rules.hpp"
#include "gui_forms/theme/types/control_visual_types.hpp"
#include "gui_forms/host/compositor/window_backdrop.hpp"
#include "gui_forms/resources/stock_icons/stock_icon_vectors.hpp"
#include "gui_forms/surface_material.hpp"

#include <stxlib/optional.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {

// The primitives a theme's rules may select (engine/primitive_registry);
// the theme only borrows one.
class PrimitiveRegistry;

struct GUI_FORMS_API BasicControlStyle final {
    Color face{Color::rgba(229, 234, 239)};
    Color face_light{Color::rgba(247, 249, 251)};
    Color paper{Color::rgba(255, 255, 255)};
    Color highlight{Color::rgba(255, 255, 255)};
    Color border{Color::rgba(148, 162, 175)};
    Color dark_border{Color::rgba(76, 94, 111)};
    Color text{Color::rgba(27, 39, 51)};
    Color disabled_text{Color::rgba(132, 143, 153)};
    Color accent{Color::rgba(38, 114, 185)};
    Color accent_light{Color::rgba(216, 235, 249)};
    Color link{Color::rgba(25, 82, 139)};
    Color visited_link{Color::rgba(93, 65, 145)};
    friend constexpr bool operator==(const BasicControlStyle& left,
                                     const BasicControlStyle& right) noexcept {
        return left.face == right.face && left.face_light == right.face_light &&
               left.paper == right.paper && left.highlight == right.highlight &&
               left.border == right.border &&
               left.dark_border == right.dark_border && left.text == right.text &&
               left.disabled_text == right.disabled_text &&
               left.accent == right.accent &&
               left.accent_light == right.accent_light &&
               left.link == right.link &&
               left.visited_link == right.visited_link;
    }
};

// A text shadow follows the glyphs' coverage. The shadow alone grows
// by `spread` before the blur (radius 2σ), then moves by `offset`.
// All three distances are in logical units. Part painting records one
// glyph run. Without group effects a painter can only displace a sharp
// copy. Forced colours omit all text shadows.
struct GUI_FORMS_API ControlTextShadow final {
    Point offset{};
    double blur_radius{};
    Color color{Color::rgba(0, 0, 0, 0)};
    double spread{};

    friend bool operator==(const ControlTextShadow& left, const ControlTextShadow& right) noexcept {
        return left.offset == right.offset && left.blur_radius == right.blur_radius &&
               left.color == right.color && left.spread == right.spread;
    }
};
// A part's metrics and shape as a theme sets them (RecipeField::block_size
// to edge_shadow_colour), each unset where no rule sets it: the control then
// keeps its own metric and the part its rectangle. Lengths are logical
// units; a taper, flare or edge shadow of zero draws nothing.
// A part's stripe pattern (RecipeField::stripe_pitch to
// stripe_reduced_motion; the barber pole, owner rulings of 2026-11-11), each
// unset where no rule sets it, when the stripe effect keeps its own value:
// pitch auto (the fill's inner thickness, at least 8), a pale share of 0.4,
// 45 degrees, a backward lean travelling forward at 0.8 pitches a second,
// the fill as the theme paints it under translucent pale bands, a gloss
// over opaque stripe colors, and still bands under reduced motion. A pitch
// of 0 is `auto`.
struct GUI_FORMS_API ControlStripePattern final {
    stxlib::Optional<double> pitch{};
    stxlib::Optional<double> ratio{};
    stxlib::Optional<double> angle_degrees{};
    stxlib::Optional<StripeSense> lean{};
    stxlib::Optional<StripeSense> direction{};
    stxlib::Optional<double> speed{};
    stxlib::Optional<Color> colour{};
    stxlib::Optional<Color> ground{};
    stxlib::Optional<StripeGloss> gloss{};
    stxlib::Optional<StripeReducedMotion> reduced_motion{};
    friend bool operator==(const ControlStripePattern& left, const ControlStripePattern& right) noexcept {
        return left.pitch == right.pitch && left.ratio == right.ratio && left.angle_degrees == right.angle_degrees &&
               left.lean == right.lean && left.direction == right.direction && left.speed == right.speed &&
               left.colour == right.colour && left.ground == right.ground && left.gloss == right.gloss &&
               left.reduced_motion == right.reduced_motion;
    }
};

struct GUI_FORMS_API ControlPartMetrics final {
    stxlib::Optional<double> block_size{};
    stxlib::Optional<double> minimum_inline_size{};
    stxlib::Optional<double> minimum_block_size{};
    stxlib::Optional<double> padding_inline{};
    stxlib::Optional<double> gap{};
    stxlib::Optional<double> margin_block_start{};
    stxlib::Optional<double> margin_block_end{};
    double taper{};
    stxlib::Optional<Color> taper_colour{};
    double flare{};
    stxlib::Optional<Color> flare_colour{};
    double edge_shadow_width{};
    Color edge_shadow_colour{};
    ControlStripePattern stripes{};
    friend bool operator==(const ControlPartMetrics& left, const ControlPartMetrics& right) noexcept {
        return left.block_size == right.block_size && left.minimum_inline_size == right.minimum_inline_size &&
               left.minimum_block_size == right.minimum_block_size &&
               left.padding_inline == right.padding_inline && left.gap == right.gap &&
               left.margin_block_start == right.margin_block_start &&
               left.margin_block_end == right.margin_block_end && left.taper == right.taper &&
               left.taper_colour == right.taper_colour && left.flare == right.flare &&
               left.flare_colour == right.flare_colour && left.edge_shadow_width == right.edge_shadow_width &&
               left.edge_shadow_colour == right.edge_shadow_colour && left.stripes == right.stripes;
    }
};

// A node canvas part's paint as a theme sets it (RecipeField::fill_colour
// to flow_spacing, and RecipeField::stroke_width as `stroke_width`; cp31),
// each unset where no rule sets it:
// resolve_canvas_look (gui_forms/theme/canvas_look) then takes the stock
// value it states for the part. Lengths are logical units, the grid's
// spacing world units, the flow's speed world units a second. The forced
// high-contrast records set the colors: the plate, the state's edge and
// the focus color. `texture` holds no layer for `background-texture:
// none`.
struct GUI_FORMS_API ControlCanvasPaint final {
    stxlib::Optional<Color> fill{};
    stxlib::Optional<Color> stroke{};
    stxlib::Optional<double> stroke_width{};
    stxlib::Optional<double> dash{};
    stxlib::Optional<double> gap{};
    stxlib::Optional<double> halo_width{};
    stxlib::Optional<Color> halo{};
    stxlib::Optional<double> corner_radius{};
    stxlib::Optional<double> grid_spacing{};
    stxlib::Optional<double> grid_band{};
    stxlib::Optional<CanvasTextureLayers> texture{};
    stxlib::Optional<CanvasFlowStyle> flow{};
    stxlib::Optional<double> flow_speed{};
    stxlib::Optional<double> flow_spacing{};
    friend bool operator==(const ControlCanvasPaint& left, const ControlCanvasPaint& right) noexcept {
        return left.fill == right.fill && left.stroke == right.stroke && left.stroke_width == right.stroke_width &&
               left.dash == right.dash &&
               left.gap == right.gap && left.halo_width == right.halo_width && left.halo == right.halo &&
               left.corner_radius == right.corner_radius && left.grid_spacing == right.grid_spacing &&
               left.grid_band == right.grid_band && left.texture == right.texture && left.flow == right.flow &&
               left.flow_speed == right.flow_speed && left.flow_spacing == right.flow_spacing;
    }
};

struct GUI_FORMS_API ControlVisualRecipe final {
    SurfaceMaterial material;
    Color text{Color::rgba(27, 39, 51)};
    Color muted_text{Color::rgba(132, 143, 153)};
    Color glyph{Color::rgba(27, 39, 51)};
    Color focus_ring{Color::rgba(38, 114, 185)};
    Color default_ring{Color::rgba(25, 82, 139)};
    double focus_width{1.0};
    double focus_offset{};
    bool authored_focus_outline{};
    // Whether the focus ring, the house ring or the authored outline, is
    // drawn as dots (design language: the default theme's ring is dotted):
    // square dots one focus width across, one every two widths, on the
    // ring's square path (a dotted ring ignores the corner radius).
    bool dotted_focus{};
    // An inner focus cue's mark in place of its ring (RecipeField::
    // focus_mark_width): a bar `focus_mark_width` wide at the part's
    // leading edge, inset at top and bottom by min(focus_mark_inset,
    // focus_mark_share x the part's height); width 0 draws the ring.
    double focus_mark_width{};
    double focus_mark_inset{};
    double focus_mark_share{};
    double default_width{2.0};
    Point visual_offset{};
    Point pressed_content_offset{1.0, 1.0};
    // The shadow under the recipe's text, if any (E9.6).
    stxlib::Optional<ControlTextShadow> text_shadow{};
    // The part's metrics and shape, where a rule naming the part sets them.
    ControlPartMetrics part_metrics{};
    // The text's color where it lies over a fill (`fill-text-color`, the
    // value bar study's section 3.6), if the theme sets one; none, the
    // built-in recipes' value, draws such text in the fill's own selected
    // text color.
    stxlib::Optional<Color> fill_text{};
    // The dial parts and the scrim (row 2.5; owner option (a)): an arc's
    // thickness and a needle's width at its hub, in logical units (0 to
    // maximum_recipe_stroke_width); the needle's outline; and the color,
    // its alpha the opacity, a scrim covers what lies behind with.
    double stroke_width{4.0};
    NeedleShape needle_shape{NeedleShape::tapered};
    // How a ring of progress is drawn (RecipeField::ring_style): every
    // built-in recipe draws dots.
    RingStyle ring_style{RingStyle::dots};
    Color scrim{Color::rgba(16, 24, 32, 96)};
    // A node canvas part's paint, where a rule naming the part sets it.
    ControlCanvasPaint canvas{};
    friend bool operator==(const ControlVisualRecipe& left,
                           const ControlVisualRecipe& right) noexcept(noexcept(
        left.material == right.material && left.text == right.text &&
        left.muted_text == right.muted_text && left.glyph == right.glyph &&
        left.focus_ring == right.focus_ring &&
        left.default_ring == right.default_ring &&
        left.focus_width == right.focus_width &&
        left.focus_offset == right.focus_offset &&
        left.authored_focus_outline == right.authored_focus_outline &&
        left.dotted_focus == right.dotted_focus &&
        left.focus_mark_width == right.focus_mark_width && left.focus_mark_inset == right.focus_mark_inset &&
        left.focus_mark_share == right.focus_mark_share &&
        left.default_width == right.default_width &&
        left.visual_offset == right.visual_offset &&
        left.pressed_content_offset == right.pressed_content_offset &&
        left.text_shadow == right.text_shadow && left.part_metrics == right.part_metrics &&
        left.fill_text == right.fill_text && left.stroke_width == right.stroke_width &&
        left.needle_shape == right.needle_shape && left.ring_style == right.ring_style &&
        left.scrim == right.scrim && left.canvas == right.canvas)) {
        return left.material == right.material && left.text == right.text &&
               left.muted_text == right.muted_text &&
               left.glyph == right.glyph &&
               left.focus_ring == right.focus_ring &&
               left.default_ring == right.default_ring &&
               left.focus_width == right.focus_width &&
               left.focus_offset == right.focus_offset &&
               left.authored_focus_outline == right.authored_focus_outline &&
               left.dotted_focus == right.dotted_focus &&
               left.focus_mark_width == right.focus_mark_width && left.focus_mark_inset == right.focus_mark_inset &&
               left.focus_mark_share == right.focus_mark_share &&
               left.default_width == right.default_width &&
               left.visual_offset == right.visual_offset &&
               left.pressed_content_offset == right.pressed_content_offset &&
               left.text_shadow == right.text_shadow && left.part_metrics == right.part_metrics &&
               left.fill_text == right.fill_text && left.stroke_width == right.stroke_width &&
               left.needle_shape == right.needle_shape && left.ring_style == right.ring_style &&
               left.scrim == right.scrim && left.canvas == right.canvas;
    }
};

// A control's recipe for one role and state (T3 P6f): the theme's built-in
// recipe (the floor, Theme::resolve(role, context), borrowed from the
// theme) or, when the theme's rules set a recipe field for the control
// (RecipeField), the floor's copy with those fields in place, which this
// value owns. The copy is made only then, so a theme whose rules set no
// recipe field costs nothing. A value for one paint or measurement: it
// borrows the theme, so it is not kept past the theme's use. `recipe()`
// borrows from the value, so it is read from a named value and never from
// a temporary.
class GUI_FORMS_API ResolvedControlRecipe final {
public:
    explicit ResolvedControlRecipe(const ControlVisualRecipe& floor) noexcept : floor_(&floor) {}
    ResolvedControlRecipe(const ControlVisualRecipe& floor, ControlVisualRecipe&& authored,
                          bool important_text = false, bool important_glyph = false) noexcept
        : floor_(&floor), authored_(std::move(authored)), important_text_(important_text),
          important_glyph_(important_glyph) {}
    // The floor is borrowed, so it is never a temporary.
    explicit ResolvedControlRecipe(const ControlVisualRecipe&& floor) = delete;
    ResolvedControlRecipe(const ControlVisualRecipe&& floor, ControlVisualRecipe&& authored,
                          bool important_text = false, bool important_glyph = false) = delete;

    [[nodiscard]] const ControlVisualRecipe& recipe() const& noexcept {
        if (authored_) {
            return *authored_;
        }
        return *floor_;
    }
    const ControlVisualRecipe& recipe() const&& = delete;
    // Whether a rule's recipe field changed the floor.
    [[nodiscard]] bool authored() const noexcept { return authored_.has_value(); }
    // Whether the text color was declared at an important level
    // (CascadeLevel::important_user_theme or above), where it stands over
    // a part's authored foreground.
    [[nodiscard]] bool important_text() const noexcept { return important_text_; }
    // Whether the glyph color was declared at an important level, where it
    // stands over a part's authored foreground for the marks it inks.
    [[nodiscard]] bool important_glyph() const noexcept { return important_glyph_; }

private:
    const ControlVisualRecipe* floor_;
    std::optional<ControlVisualRecipe> authored_{};
    bool important_text_{};
    bool important_glyph_{};
};

inline constexpr std::size_t control_visual_role_count =
    static_cast<std::size_t>(ControlVisualRole::count);
// Registered (snake_case) name of a recipe family, as the schema's
// vocabulary lists it; empty for `count`.
[[nodiscard]] GUI_FORMS_API std::string_view control_visual_role_name(ControlVisualRole role) noexcept;
inline constexpr std::size_t control_surface_state_count =
    static_cast<std::size_t>(ControlSurfaceState::count);

struct GUI_FORMS_API ControlStateRecipes final {
    std::array<ControlVisualRecipe, control_surface_state_count> values;
    [[nodiscard]] static ControlStateRecipes from_parts(
        const ControlVisualRecipe* values, std::size_t value_count);
    [[nodiscard]] const ControlVisualRecipe& resolve(
        ControlSurfaceState state) const noexcept {
        return values[static_cast<std::size_t>(state)];
    }
    friend bool operator==(const ControlStateRecipes& left,
                           const ControlStateRecipes& right) noexcept(noexcept(
        left.values == right.values)) {
        return left.values == right.values;
    }
};

[[nodiscard]] GUI_FORMS_API bool valid_control_visual_recipe(
    const ControlVisualRecipe& value) noexcept;
[[nodiscard]] GUI_FORMS_API bool valid_control_state_recipes(
    const ControlStateRecipes& value) noexcept;

struct GUI_FORMS_API ControlRoleRecipes final {
    std::array<ControlVisualRecipe, control_surface_state_count> ordinary;
    std::array<ControlVisualRecipe, control_surface_state_count> selected;
    std::array<ControlVisualRecipe, control_surface_state_count> high_contrast;
    std::array<ControlVisualRecipe, control_surface_state_count>
        high_contrast_selected;
    // The dark variant's records: derived from the
    // ordinary and selected ones when the theme asks for a derived dark
    // variant (ThemeDefinition::dark_variant), kept as written when it
    // asks for an authored one, otherwise copies of them.
    // Theme::create fills them; authored values are replaced.
    std::array<ControlVisualRecipe, control_surface_state_count> dark;
    std::array<ControlVisualRecipe, control_surface_state_count> dark_selected;
    friend bool operator==(const ControlRoleRecipes& left,
                           const ControlRoleRecipes& right) noexcept(noexcept(
        left.ordinary == right.ordinary && left.selected == right.selected &&
        left.high_contrast == right.high_contrast &&
        left.high_contrast_selected == right.high_contrast_selected)) {
        return left.ordinary == right.ordinary &&
               left.selected == right.selected &&
               left.high_contrast == right.high_contrast &&
               left.high_contrast_selected == right.high_contrast_selected &&
               left.dark == right.dark && left.dark_selected == right.dark_selected;
    }
};

// The forced high-contrast pass (T2 plan, E4; design language 5.8):
// `recipes` with its high_contrast and high_contrast_selected records
// derived from its ordinary ones. GUI.Forms' own high-contrast mode keeps
// each state's geometry and cues (corner radius, edge width, focus and
// default ring widths, offsets) and rebuilds the material as one solid
// plate inside one solid edge from a near-colourless palette by state,
// dropping gradients, images, keylines, per-edge borders and shadows; every
// colour it draws is the palette's (the default ring takes the state's
// edge; an authored text shadow and text-over-fill colour are dropped). Selected parts
// take a white plate and black text inside their state's edge; a family
// whose text does not lie on a plate of its own (window, panel and card,
// whose children paint over the plate in their own states; choice, whose
// label lies on its parent's ground; editor, whose text lies on its well)
// never inverts: pressed keeps the
// plain plate inside the pressed edge, and selected the state's plate inside
// the selection line. Theme::create applies it to every family (`family`), so authored
// high-contrast records are replaced.
[[nodiscard]] GUI_FORMS_API ControlRoleRecipes derive_high_contrast_recipes(ControlRoleRecipes recipes, ControlVisualRole family);
// As above in `palette` in place of GUI.Forms' own (a host's palette,
// Theme::with_high_contrast_palette).
[[nodiscard]] GUI_FORMS_API ControlRoleRecipes derive_high_contrast_recipes(ControlRoleRecipes recipes,
                                                                           ControlVisualRole family,
                                                                           const HighContrastPalette& palette);

// The dark pass: `recipes`
// with its dark and dark_selected records derived from its ordinary and
// selected ones by the dark color rule, for a family of role `family`.
// Geometry, cues and structure are kept; every color is mapped by what it
// paints (a face by its family: stock, well, chrome or accent; text, lines,
// cues, highlights and shades by their own rules), so the light stays upper
// left and inset stays inset.
[[nodiscard]] GUI_FORMS_API ControlRoleRecipes derive_dark_recipes(ControlRoleRecipes recipes, ControlVisualRole family);

// The color forced high contrast draws in place of one a theme declared
// (T3 EC4, owner decision D3 of 2026-10-28), for a part in `state`,
// `selected` or not, from the same palette as derive_high_contrast_recipes:
// - a literal, by its position: a fill takes the state's plate, an edge
//   its edge and text its text (a selected part's: a white plate and black
//   text); a color with no position takes the plate;
// - a role's color, by its side: a foreground takes the text, or the
//   edge in an edge position, and a background the plate; a single role
//   of the relief ramp (and `shadow`) takes the plate and a line the edge;
//   except that the disabled roles' foregrounds take the disabled state's
//   text or edge, `invalid-ink-on-tint`'s foreground the invalid edge,
//   `focus` and `selection-line` the hot edge, and the selection and
//   on-accent pairs black on white, as a selected part.
// The forced high-contrast pass that draws with it is T3 P9's (EC6).
[[nodiscard]] GUI_FORMS_API Color high_contrast_colour(ColourOrigin origin, ColourPosition position, ControlSurfaceState state,
                                         bool selected) noexcept;
// As above in `palette` in place of GUI.Forms' own: a part takes its
// theme's (Theme::high_contrast_palette), which is the host's while the
// host's high-contrast mode is on.
[[nodiscard]] GUI_FORMS_API Color high_contrast_colour(ColourOrigin origin, ColourPosition position,
                                                       ControlSurfaceState state, bool selected,
                                                       const HighContrastPalette& palette) noexcept;

// The recipes of every control visual role, indexed by ControlVisualRole,
// held out of line. They are most of a theme's description (one family of
// four state tables per role, some 100 KB), so holding them on the heap
// keeps a ThemeDefinition small enough to be an ordinary value.
//
// A table made by its constructor holds one family per role, each with
// default recipes, and a copy copies every recipe. Moving takes the
// families without allocating, and leaves the source empty: an empty table
// answers every query as a table of default recipes does (each role's
// lookup misses the table's own storage and answers the default recipes,
// which are not blank: a default material has one white fill), compares
// equal to one, and copies as one. Writing through the non-const accessors gives an empty table its own
// default families first, so those accessors may allocate.
class GUI_FORMS_API ControlRoleTable final {
public:
    using Families = std::array<ControlRoleRecipes, control_visual_role_count>;

    // Allocates the families, value-initialized in place on the heap.
    ControlRoleTable() : families_(detail::make_library_unique<Families>()) {}
    // A copy of an empty table is empty.
    ControlRoleTable(const ControlRoleTable& other)
        : families_(other.empty() ? nullptr : detail::make_library_unique<Families>(*other.families_)) {}
    ControlRoleTable(ControlRoleTable&& other) noexcept = default;
    // Copies every recipe into this table's existing storage, allocating
    // it first when this table is empty and `other` is not.
    ControlRoleTable& operator=(const ControlRoleTable& other) {
        if (this == &other) {
            return *this;
        }
        if (families_ == nullptr) {
            if (!other.empty()) {
                families_ = detail::make_library_unique<Families>(*other.families_);
            }
        } else {
            *families_ = other.families();
        }
        return *this;
    }
    ControlRoleTable& operator=(ControlRoleTable&& other) noexcept = default;
    ~ControlRoleTable() = default;

    // Whether the table was moved from and holds no families of its own.
    [[nodiscard]] bool empty() const noexcept { return families_ == nullptr; }

    // `role` is a ControlVisualRole's index, below control_visual_role_count.
    [[nodiscard]] ControlRoleRecipes& operator[](std::size_t role) { return held()[role]; }
    [[nodiscard]] const ControlRoleRecipes& operator[](std::size_t role) const noexcept {
        return families()[role];
    }
    [[nodiscard]] static constexpr std::size_t size() noexcept { return control_visual_role_count; }
    [[nodiscard]] Families::iterator begin() { return held().begin(); }
    [[nodiscard]] Families::iterator end() { return held().end(); }
    [[nodiscard]] Families::const_iterator begin() const noexcept { return families().begin(); }
    [[nodiscard]] Families::const_iterator end() const noexcept { return families().end(); }

    friend bool operator==(const ControlRoleTable& left, const ControlRoleTable& right) noexcept(
        noexcept(std::declval<const Families&>() == std::declval<const Families&>())) {
        return left.families() == right.families();
    }

private:
    // The default families every empty table reads: built at the first
    // such read, which has no failure channel, so an allocation failure in
    // that build is stopped at the fail-fast gate (theme.cpp).
    [[nodiscard]] static const Families& default_families() noexcept;
    [[nodiscard]] const Families& families() const noexcept {
        return families_ == nullptr ? default_families() : *families_;
    }
    [[nodiscard]] Families& held() {
        if (families_ == nullptr) {
            families_ = detail::make_library_unique<Families>();
        }
        return *families_;
    }

    // Null only in an empty (moved-from) table.
    LibraryUnique<Families> families_;
};

class Theme;

// A theme's high-contrast records derived again in a host's palette
// (derive_high_contrast_recipes with `palette`): the records Theme::resolve
// draws for `theme` while a context carries them (ControlVisualContext::
// host_high_contrast). The theme makes and owns its records
// (Theme::host_high_contrast), one per palette the host showed, for its
// life; a context only observes one. `theme` names the theme that made it,
// with its rules' serial.
struct GUI_FORMS_API HostHighContrast final {
    const Theme* theme{};
    std::uint64_t rules_serial{};
    HighContrastPalette palette{};
    ControlRoleTable roles{};
};

// The palette forced high contrast draws `context` in: where the context
// carries host records, the palette of the records in force in the theme
// that made them (Theme::host_high_contrast), so a context kept from
// before a palette change reads the new one; else, and where none are in
// force, GUI.Forms' own. The carried record is valid while its theme
// lives (the theme owns it).
[[nodiscard]] GUI_FORMS_API HighContrastPalette high_contrast_palette_of(const ControlVisualContext& context) noexcept;

struct GUI_FORMS_API ThemeSpacingTokens final {
    double micro{2.0};
    double xsmall{4.0};
    double small{6.0};
    double medium{8.0};
    double large{12.0};
    double xlarge{16.0};
    double section{24.0};
    friend constexpr bool operator==(const ThemeSpacingTokens& left,
                                     const ThemeSpacingTokens& right) noexcept {
        return left.micro == right.micro && left.xsmall == right.xsmall &&
               left.small == right.small && left.medium == right.medium &&
               left.large == right.large && left.xlarge == right.xlarge &&
               left.section == right.section;
    }
};
// The farthest a split seam's dotted grip reaches
// (ThemeGeometryTokens::splitter_grip_reach), in logical units.
inline constexpr double maximum_splitter_grip_reach = 256.0;
// The widest the window's focus ring's stroke, and the farthest its gap
// outside the focused part (ThemeGeometryTokens::focus_ring_width and
// focus_ring_offset), in logical units.
inline constexpr double maximum_focus_ring_length = 16.0;
struct GUI_FORMS_API ThemeGeometryTokens final {
    double compact_control_height{24.0};
    double control_height{30.0};
    double large_control_height{36.0};
    double minimum_touch_target{40.0};
    double splitter_width{3.0};
    double splitter_hit_width{9.0};
    // How near the pointer comes to a split seam before its dotted grip
    // shows, in logical units: the dots are hidden beyond it and grow to
    // full opacity on the seam. 0 keeps them hidden except while the seam
    // is dragged or shows its focus cue. From 0 to 256.
    double splitter_grip_reach{40.0};
    double navigation_extent{260.0};
    double navigation_minimum{120.0};
    double content_minimum{240.0};
    double compact_breakpoint{720.0};
    // Whether scroll bars draw their arrow buttons: false gives the track
    // the whole bar, as a macOS scroller (ScrollBar and the scroll bars of a
    // ScrollableControl; their button extent then reads as zero).
    bool scroll_arrows{true};
    // In a single-choice list the current choice keeps its label when the
    // pointer lends the highlight to another row. Multi-selection keeps
    // every selection visible.
    bool selection_follows_pointer{};
    // The window's focus ring (gui-study item 26) in logical units (owner
    // ruling, 2026-12-17: a device-pixel ring was too thin): its stroke's
    // width, above 0, and its gap outside the focused part, from 0, each up
    // to maximum_focus_ring_length, scaled with the window. The floor
    // sheet's `focus-ring: <width> <offset>`, 3px 2px by default.
    double focus_ring_width{3.0};
    double focus_ring_offset{2.0};
    friend constexpr bool operator==(const ThemeGeometryTokens& left,
                                     const ThemeGeometryTokens& right) noexcept {
        return left.compact_control_height == right.compact_control_height &&
               left.control_height == right.control_height &&
               left.large_control_height == right.large_control_height &&
               left.minimum_touch_target == right.minimum_touch_target &&
               left.splitter_width == right.splitter_width &&
               left.splitter_hit_width == right.splitter_hit_width &&
               left.splitter_grip_reach == right.splitter_grip_reach &&
               left.navigation_extent == right.navigation_extent &&
               left.navigation_minimum == right.navigation_minimum &&
               left.content_minimum == right.content_minimum &&
               left.compact_breakpoint == right.compact_breakpoint &&
               left.scroll_arrows == right.scroll_arrows &&
               left.selection_follows_pointer == right.selection_follows_pointer &&
               left.focus_ring_width == right.focus_ring_width &&
               left.focus_ring_offset == right.focus_ring_offset;
    }
};
struct GUI_FORMS_API ThemeTypographyTokens final {
    FontSpec control{FontRole::control, 12.0, 400, false, 0.24};
    FontSpec field{FontRole::content, 12.0, 400, false};
    FontSpec caption{FontRole::content, 10.0, 400, false};
    FontSpec heading{FontRole::control, 14.0, 650, false, 0.18};
    FontSpec title{FontRole::control, 20.0, 700, false, 0.12};
    FontSpec monospace{FontRole::monospace, 12.0, 400, false};
    friend constexpr bool operator==(const ThemeTypographyTokens& left,
                                     const ThemeTypographyTokens& right) noexcept {
        return left.control == right.control && left.field == right.field &&
               left.caption == right.caption && left.heading == right.heading &&
               left.title == right.title &&
               left.monospace == right.monospace;
    }
};
struct GUI_FORMS_API ThemeMotionTokens final {
    std::chrono::milliseconds quick{100};
    std::chrono::milliseconds standard{180};
    std::chrono::milliseconds emphasized{280};
    std::chrono::milliseconds busy_cycle{1400};
    friend constexpr bool operator==(const ThemeMotionTokens& left,
                                     const ThemeMotionTokens& right) noexcept {
        return left.quick == right.quick &&
               left.standard == right.standard &&
               left.emphasized == right.emphasized &&
               left.busy_cycle == right.busy_cycle;
    }
};
struct GUI_FORMS_API ThemeStructureTokens final {
    ThemeSpacingTokens spacing;
    ThemeGeometryTokens geometry;
    ThemeTypographyTokens typography;
    ThemeMotionTokens motion;
    // The state derivation's table (gui-study item 27): every unset state
    // slot of every family follows it.
    StateLayerTable state_layers;
    // Paint an inset line at the bounds of each control. A window may
    // mask this default in either direction without changing layout.
    bool show_diagnostics{};
    friend constexpr bool operator==(const ThemeStructureTokens& left,
                                     const ThemeStructureTokens& right) noexcept {
        return left.spacing == right.spacing &&
               left.geometry == right.geometry &&
               left.typography == right.typography &&
               left.motion == right.motion &&
               left.state_layers == right.state_layers &&
               left.show_diagnostics == right.show_diagnostics;
    }
};
// The accent ramp a theme offers parts that carry an AccentIndex (design
// language 8.5). Provisional: six translucent tints (amber, green, violet,
// orange, red, teal) laid over a part's material, until the default theme
// defines its own ramp and the engine (T2) its tint.
[[nodiscard]] inline std::vector<Color> provisional_accent_ramp() {
    std::vector<Color> ramp{
        Color::rgba(241, 196, 15, 72), Color::rgba(88, 170, 80, 72),
        Color::rgba(142, 108, 196, 72), Color::rgba(230, 126, 34, 72),
        Color::rgba(208, 72, 72, 72), Color::rgba(38, 166, 154, 72),
    };
    return ramp;
}

// The overlay shadow (owner decision RB-37, design language 12.9; the E4
// level of 3.4 scaled to small overlays): a soft shadow cast down and right,
// away from the one upper-left light, by surfaces that really overlap
// content (tooltips, overlays, menus). The `shadow` part role paints it around
// the casting surface. Two layers, in the units of MaterialShadow (blur is
// a CSS blur radius): a wide soft layer and a close contact layer, each
// offset right by at most half its drop (3.3). Provisional starting tokens
// until the default theme owns them.
[[nodiscard]] inline std::vector<MaterialShadow> provisional_overlay_shadow() {
    std::vector<MaterialShadow> layers{
        MaterialShadow{.offset = {2.0, 4.0}, .blur_radius = 10.0, .spread = 0.0,
                       .color = Color::rgba(20, 30, 42, 64), .inset = false},
        MaterialShadow{.offset = {0.5, 1.0}, .blur_radius = 3.0, .spread = 0.0,
                       .color = Color::rgba(20, 30, 42, 56), .inset = false},
    };
    return layers;
}

// One backplane base: the material a window's backplane is drawn from
// while it is granted `backdrop` (ThemeWindowBackdrop).
struct GUI_FORMS_API ThemeBackdropBase final {
    WindowBackdrop backdrop{WindowBackdrop::transparent};
    SurfaceMaterial material{};

    friend bool operator==(const ThemeBackdropBase& left, const ThemeBackdropBase& right) noexcept {
        return left.backdrop == right.backdrop && left.material == right.material;
    }
};

// The theme's window backdrop:
// what a window showing the theme asks the compositor for, and the base its
// backplane is drawn from over each backdrop the window may be granted
// (notes:planning/stages/T5-compositor/PLAN.md §4.1).
struct GUI_FORMS_API ThemeWindowBackdrop final {
    // The request a window makes while its application has made none
    // (Window::request_backdrop). Value-initialized: `opaque` alone, so a
    // theme that says nothing asks for nothing. Theme::create refuses a
    // request window_backdrop_request_valid refuses.
    WindowBackdropRequest request{};
    // At most one base per non-opaque backdrop, in any order; held out of
    // line, so the definition stays small. Over a granted non-opaque
    // backdrop the window's backplane is drawn from that backdrop's base,
    // typically a partly clear tint over a material, or clear around a
    // drawn shape over `transparent`. Without one it is drawn from the
    // window recipe's material, as over `opaque`, which has no base.
    std::vector<ThemeBackdropBase> bases{};

    // The base for `backdrop`, or null when the theme gives none.
    [[nodiscard]] const SurfaceMaterial* base_for(WindowBackdrop backdrop) const noexcept {
        for (const ThemeBackdropBase& base : bases) {
            if (base.backdrop == backdrop) {
                return &base.material;
            }
        }
        return nullptr;
    }

    friend bool operator==(const ThemeWindowBackdrop& left, const ThemeWindowBackdrop& right) noexcept {
        return left.request == right.request && left.bases == right.bases;
    }
};

// Whether a theme has a dark variant: none (a dark
// color scheme resolves the ordinary records), derived from the
// ordinary records by the dark color rule (derive_dark_recipes), or
// authored: the definition's own dark and dark_selected records stand
// (a familiar theme's dark floor sheet, T4 phase 7).
enum class ThemeDarkVariant : std::uint8_t { none, derived, authored };

// Which accent derivation made a theme (ThemeDefinition::accent_seeding).
enum class ThemeAccentDerivation : std::uint8_t { none, lodestone, candy, gui_theme };

// One GUI.Theme package and two interaction treatments. A host accent
// change preserves the choice made by the application.
enum class GuiThemeMode : std::uint8_t { depth, color };

struct GUI_FORMS_API ThemeAccentSeeding final {
    ThemeAccentDerivation derivation{ThemeAccentDerivation::none};
    // Candy's tint strength, 0 to 1. Other derivations ignore it.
    double tint_strength{};
    // Whether the theme takes the host's accent; false for a theme built
    // from a color the program or its user chose.
    bool follows_host{};
    GuiThemeMode mode{GuiThemeMode::depth};
    friend bool operator==(const ThemeAccentSeeding& left, const ThemeAccentSeeding& right) noexcept {
        return left.derivation == right.derivation && left.tint_strength == right.tint_strength &&
               left.follows_host == right.follows_host && left.mode == right.mode;
    }
};

// A theme's whole authored description. Its role recipes are held out of
// line (ControlRoleTable), so the definition itself is a small value, but
// copying one still copies every recipe: pass it by reference, and let
// Theme::create make the theme's own copy.
struct GUI_FORMS_API ThemeDefinition final : public LibraryAllocated {
    std::string id{"windows-professional"};
    BasicControlStyle compatibility;
    ControlRoleTable roles;
    ThemeStructureTokens structure;
    // At least one color; Theme::create refuses an empty ramp.
    std::vector<Color> accent_ramp{provisional_accent_ramp()};
    // The overlay shadow's layers, outer (not inset) and at most
    // SurfaceMaterial::maximum_shadows; empty casts none.
    std::vector<MaterialShadow> overlay_shadow{provisional_overlay_shadow()};
    // The overlay shadow in high contrast, under the same rules. Empty by
    // default: high contrast draws no cast shadow, and the overlay's
    // high-contrast edge separates it from the content below.
    std::vector<MaterialShadow> high_contrast_overlay_shadow{};
    // The theme's rules (the cascade, T2 E4): which primitive draws which
    // part. Empty by default: every part keeps the built-in recipe. They are
    // compiled when the theme is made; an invalid rule or declaration is
    // dropped with a diagnostic (Theme::engine().rules().diagnostics()).
    ThemeRuleSheet rules{};
    // Whether the rules are a program's theme or a user theme's (T3 user
    // themes): a user theme's rules are at the user levels only, and its
    // other fields are unused while it is layered under a program's.
    ThemeRuleSet rule_set{ThemeRuleSet::program};
    // The primitives the rules may select (ThemeCompileOptions::primitives):
    // borrowed for the theme's life; null, the built-in ones.
    const PrimitiveRegistry* primitives{};
    // The backdrop request and backplane bases. Empty by
    // default: an opaque window, drawn as before.
    ThemeWindowBackdrop window_backdrop{};
    // The dark variant. None by default.
    ThemeDarkVariant dark_variant{ThemeDarkVariant::none};
    // The color schemes the theme has variants for (T4 theme variants):
    // light alone by default. A window in a scheme its theme lacks shows
    // GUI.Forms' own theme in that scheme (Window::theme_fallback). A
    // sheet declaring `color-scheme` (rules.colour_schemes) replaces it
    // when the theme is made.
    ColourSchemeSet colour_schemes{};
    // Stock icon variants the theme draws its own way: each
    // replaces the built-in drawing of its icon (a name in
    // stock_icon_names, a style and a size) wherever that variant is shown.
    // Theme::create refuses a replacement without vectors or of an unknown
    // name. Empty by default: every icon keeps the built-in drawing.
    std::vector<StockIconReplacement> stock_icons{};
    // How much color a window keeps while a model drives it (the
    // automation's wash, MCP round 1; Window::set_content_wash): 0 is gray,
    // 1 is no wash. Clamped to [0, 1] where it is used.
    double model_wash_saturation{0.12};
    // A theme derived from an accent:
    // which derivation, candy's tint strength, and whether it follows the
    // host's accent. ApplicationResources rebuilds such a program theme
    // from the accent the host reports, when it first reports one and at
    // each change (system_colour_hints_changed). The package chooses
    // how to interpret the hint. `none` for every other theme.
    ThemeAccentSeeding accent_seeding{};
    friend bool operator==(const ThemeDefinition& left,
                           const ThemeDefinition& right) noexcept(noexcept(
        left.id == right.id && left.compatibility == right.compatibility &&
        left.roles == right.roles && left.structure == right.structure)) {
        return left.id == right.id &&
               left.compatibility == right.compatibility &&
               left.roles == right.roles && left.structure == right.structure &&
               left.accent_ramp == right.accent_ramp &&
               left.overlay_shadow == right.overlay_shadow &&
               left.high_contrast_overlay_shadow == right.high_contrast_overlay_shadow &&
               left.rules == right.rules && left.rule_set == right.rule_set &&
               left.primitives == right.primitives &&
               left.window_backdrop == right.window_backdrop &&
               left.dark_variant == right.dark_variant && left.colour_schemes == right.colour_schemes &&
               left.stock_icons == right.stock_icons &&
               left.model_wash_saturation == right.model_wash_saturation &&
               left.accent_seeding == right.accent_seeding;
    }
};

} // namespace gui_forms
