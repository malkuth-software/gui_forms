#pragma once
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/engine/light_planes/light_planes.hpp"
#include "gui_forms/engine/part_generator/part_generator.hpp"
#include "gui_forms/types/engine_types/engine_types.hpp"
#include "gui_forms/theme/types/theme_types.hpp"
#include "gui_forms/types/item_pieces/item_pieces.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <stxlib/optional.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace gui_forms {

class PartRaster;

class Control;
class LiveSurface;
class Painter;

// The by-role paint path (owner ruling, 2026-10-14: the atom vocabulary is the
// canonical source). A control describes each part it paints with words from
// the vocabulary (its PartRole, the AnatomyStates it is in) plus the content
// it shows, and paint_part draws it. A control never draws a part itself:
// paint_part hands the part to its theme's engine (ThemeEngine), which draws
// it with a primitive where a theme rule selects one (from T3) and with the
// built-in recipe otherwise.
//
// The built-in recipe draws from today's theme records: `family` names the
// ControlVisualRole whose recipe the part uses, and the part's states select
// the recipe's surface state, focus and default cues.

// The drawn mark of a glyph or indicator part. Marks are engine vocabulary
// (design language §8.5): a control names the mark, never strokes it.
// dialog_launcher, more, overflow and customize were admitted with the
// ribbon plan: the dialog launcher of a ribbon
// group, the "more" button of a gallery, the overflow (double chevron) of a
// strip, and the customize button of a Quick Access Toolbar. pin and
// dock_shape were admitted with the docking plan (owner decision DK-35,
// §12.10): a panel's pin, drawn pinned when the part is `checked` and
// unpinned otherwise, and a docking target's shape, a small window with the
// region a drop gives the panel filled (PartPaint::dock_region). underline
// was admitted for links: a one-unit rule along
// the bottom edge of the mark's box, in the recipe's glyph color, which the
// link families set to their text color.
enum class PartMark : std::uint8_t {
    none,
    check,
    indeterminate,
    radio_dot,
    toggle_knob,
    arrow_up,
    arrow_down,
    arrow_left,
    arrow_right,
    chevron_down,
    chevron_right,
    close,
    grip_dots,
    dialog_launcher,
    more,
    overflow,
    customize,
    pin,
    dock_shape,
    underline,
    // DataGridView's row header and error glyphs: the
    // dirty row's pencil, the new row's star and the error mark. Provisional
    // drawings in glyph ink; their look is T4's.
    pencil,
    asterisk,
    error,
    // W-4 (T4's answer to D8): SearchField's magnifier, and the severity
    // marks of InfoBanner and Toast beside `error`: an information `i`, a
    // warning triangle and a success check, each in a one-unit ring or
    // outline. Provisional drawings in glyph ink; their look is T4's.
    search,
    information,
    warning,
    success,
    // A right-to-left menu's submenu chevron (the mirror of chevron_right).
    chevron_left,
    // The window-state marks of a frame's caption buttons (the MDI
    // follow-up to DK decisions 60 to 63): an in-window frame's minimize (a
    // one-unit rule across the lower middle), maximize (a one-unit square
    // with a two-unit top) and restore (two such squares, the back one up
    // and to the right, showing only where the front one leaves it).
    // Provisional drawings in glyph ink; their look is T4's.
    minimize,
    maximize,
    restore,
    // The command capsule's marks (PlaySuite and Pocket Library, owner
    // ruling 2026-12-04: the capsule is drawn by GUI.Forms): three dots in
    // a row; a pair of beamed quavers; a speaker cone with two sound
    // waves; a ball with three speed lines; and a cog of eight teeth. The
    // `_off` forms draw the figure crossed by a slash from the lower left
    // to the upper right in the recipe's muted color (`muted-color`), and
    // the speaker loses its waves. Each is drawn in proportion to the
    // largest square in the box.
    ellipsis,
    music,
    music_off,
    speaker,
    speaker_off,
    motion,
    motion_off,
    gear,
    // The capsule's back arrow: an open chevron pointing left, its arms a
    // stroke of 2.4 units reaching 0.28 of the square's side above and
    // below its point, as the shell drew it. Heavier and larger than
    // chevron_left, which sizes a navigation control's caret.
    back,
    // Rating's item (gui-study item 35): a five-pointed star, point up,
    // filling the largest square in the box, its inner points at 0.38 of
    // its outer radius and its height centred.
    star,
    count,
};

inline constexpr std::size_t part_mark_count = static_cast<std::size_t>(PartMark::count);

// Registered (snake_case) name of a mark, as the schema's vocabulary lists it.
[[nodiscard]] GUI_FORMS_API std::string_view part_mark_name(PartMark mark) noexcept;

// The values admitted to the vocabulary beside states and marks (design
// language 12.7), as the schema lists them: they have no enum, so this is
// the order they were admitted in.
inline constexpr std::array<std::string_view, 10> part_value_names{
    {"accent_index", "text_orientation", "dock_region", "content_color", "authored_color",
     "text_tone", "pointed_face", "part_profile", "arc_angles", "text_angle"}};

enum class PartTextAlignment : std::uint8_t { start, center, end };

// An arc's or a needle's angles (design language 8.5; row 2.5, owner option
// (a)), in radians clockwise from twelve o'clock, on the circle inscribed in
// the part's bounds (centered in them, its diameter their shorter side). An
// arc runs from `start` through `sweep` (negative sweeps anticlockwise; at
// most one turn either way is drawn); a needle points at `start` and reads
// no sweep.
struct GUI_FORMS_API PartArc final {
    double start{};
    double sweep{};
};

// A text part's tone: an
// ordinary text is drawn in the recipe's text color, a secondary one (an
// item's secondary line, a shortcut, a column of metadata, a hint) in its
// muted ink. Disabled text of either tone is the theme's disabled text.
enum class PartTextTone : std::uint8_t { ordinary, secondary };

// Whether a surface part draws its frame (FD6 sweep defect D12): drawn, or
// none, when the part is its material's ground alone.
enum class PartFrame : std::uint8_t { drawn, none };

// The region the dock_shape mark fills (design language §8.5; owner
// decision DK-35, question J2): a drop on that side of a pane splits it and
// puts the panel there; tab_into puts the panel into the pane's stack as a
// tab.
enum class DockShapeRegion : std::uint8_t { top, bottom, left, right, tab_into };

// A part's profile beside its rectangle (look integration; the T4 rendering
// reference's tab stack and the owner's Plan Paint tab look), as a theme
// sets it on the part (ControlPartMetrics) and the control passes it on:
// - `taper`: the trailing (right) edge leans in by this many units at the
//   part's top, a file-folder tab's edge, drawn as a line in
//   `taper_colour` when it has one;
// - `flare`: the bottom corners flare outward by this many units in a
//   concave lip of `flare_colour`, where a selected tab meets the plane;
// - `edge_shadow`: a soft shadow beyond the trailing edge, following its
//   taper, falling off from `edge_shadow_colour` to clear over this many
//   units.
// A tapered part is cut to its shape, its outer shadows with it; the edge
// shadow then draws its cast. Each is bounded: the taper by the part's
// width, the flare by its height, all by maximum_part_shape.
struct GUI_FORMS_API PartProfile final {
    double taper{};
    stxlib::Optional<Color> taper_colour{};
    double flare{};
    Color flare_colour{};
    double edge_shadow{};
    Color edge_shadow_colour{};
};

// A part composited from baked light planes (skeudoindustrial surfaces;
// engine/light_planes): the bake, the one drive every lamp of it takes, the
// composite's settings (its shape, such as a jewel lamp seen through a dot,
// and its face filter), and the composite its control keeps between
// paints. See PartPaint::light_planes.
struct GUI_FORMS_API PartLightPlanes final {
    std::shared_ptr<const engine_light::LightPlanes> planes{};
    // A key's pressed bake, mixed in by settings.press_mix; empty: `planes`.
    std::shared_ptr<const engine_light::LightPlanes> down{};
    engine_light::LampDrive drive{};
    engine_light::LightComposite settings{};
    // The composite is kept by the presenter, per control and part name, in
    // the presenter's slot of the control's record, not here.
};

// PartPaint::text is lent for one paint call (borrow sanitizer study,
// section 2.5, row 7). lend_paint_text stamps `text` from the innermost
// paint scope on the calling thread; the window opens one around each
// control's on_paint, so in the checked build a record (or a view taken from
// it) kept past that call fails at its next read, and so does one whose
// owner's text was replaced during the call by a nested scope's end. Outside
// any paint scope (a test or a bake painting a part directly) the text is
// not tracked. The ordinary build returns `text` unchanged.
#if GUI_FORMS_CHECKED_BORROWS
[[nodiscard]] GUI_FORMS_API BorrowedText lend_paint_text(std::string_view text GUI_FORMS_LIFETIMEBOUND);
#else
[[nodiscard]] inline BorrowedText lend_paint_text(std::string_view text GUI_FORMS_LIFETIMEBOUND) noexcept {
    return text;
}
#endif

namespace detail {

// The owner of the text one paint call lends (lend_paint_text). Declared
// before the call it covers and destroyed after it; scopes nest (a nested
// window paint), the innermost lending. One thread: the painting one.
#if GUI_FORMS_CHECKED_BORROWS
class GUI_FORMS_API PaintScope final {
public:
    PaintScope() noexcept;
    ~PaintScope();
    PaintScope(const PaintScope&) = delete;
    PaintScope& operator=(const PaintScope&) = delete;

    [[nodiscard]] BorrowedText lend_text(std::string_view text GUI_FORMS_LIFETIMEBOUND) const;

private:
    BorrowScope scope_;
    // The scope this one hides, restored when it ends.
    const PaintScope* outer_;
};
#else
class GUI_FORMS_API PaintScope final {
public:
    PaintScope() noexcept {}
    PaintScope(const PaintScope&) = delete;
    PaintScope& operator=(const PaintScope&) = delete;
};
#endif

} // namespace detail

// The part a part is drawn inside (PartPaint::inside): its bounds, its
// drawn states and its anatomy name. Where that part's material, in the
// drawn part's family, rounds a leading corner (top left or bottom left),
// the drawn part is clipped to its inner contour: its bounds less its
// border's width, its corners less the same. A part whose leading corners
// are square is drawn unclipped. An InfoBanner's severity keyline runs to
// the frame this way, each end meeting the face's arc.
struct GUI_FORMS_API PartInside final {
    Rect bounds{};
    AnatomyStateSet states{};
    std::string_view part{};
};

// One part to paint, in the control's local coordinates. `text`, `image` and
// `mark` are read only by roles that show them (label, caption and content;
// icon and image; glyph and indicator). `text` is lent for the call
// (lend_paint_text). `font` is an
// effective font (Control::effective_font). `corner_radius`, when set, gives
// a surface part its shape; the theme (T4) will own shapes, so a control sets
// it only where today's recipe has no shape for the part. `orientation` and
// `alignment` are read with `text`; `dock_region` only by the dock_shape
// mark.
struct GUI_FORMS_API PartPaint final {
    PartRole role{PartRole::region};
    Rect bounds{};
    AnatomyStateSet states{};
    ControlVisualRole family{ControlVisualRole::panel};
    PartMark mark{PartMark::none};
    // The empty position in a row of stars or dots. Its outline stays
    // legible on the same paper as the filled mark, even in forced colours.
    bool hollow_mark{};
    BorrowedText text{};
    FontSpec font{};
    PartTextAlignment alignment{PartTextAlignment::start};
    // The text's reading direction. A
    // turned label lies along the part's height, its line centered across the
    // width; `alignment` then runs from the end reading starts at (the
    // bottom for bottom_to_top, the top for top_to_bottom).
    TextOrientation orientation{TextOrientation::horizontal};
    // The text's tone: ordinary text in the recipe's text color, secondary
    // text in its muted ink. Read only with `text`.
    PartTextTone tone{PartTextTone::ordinary};
    // The region the dock_shape mark fills.
    DockShapeRegion dock_region{DockShapeRegion::tab_into};
    ImageId image{};
    // A focus or preselect ring follows the same shape: a connected
    // segment's square corners, for one.
    stxlib::Optional<double> corner_radius{};
    // A pointed face: the
    // surface's trailing end is a nose this many units long, its tip at the
    // middle of the right edge, as a raised breadcrumb segment's. Only
    // surface roles read it; none is a rectangle. Hit testing uses the same
    // shape (pointed_face_contains).
    stxlib::Optional<double> point{};
    // The nose is at the left edge instead, its tip at the middle of the
    // left edge: a right-to-left breadcrumb segment's (Control::
    // right_to_left). Read only with `point`.
    bool point_leading{};
    // The part's profile beside its rectangle (PartProfile), or none. Only
    // surface roles read it; a pointed face ignores it.
    stxlib::Optional<PartProfile> profile{};
    // Whether the part draws its frame. A surface part with frame none is
    // its material's ground: the material's border and per-edge borders are
    // left out, and its fills, keylines, shadows and shape are kept. It is
    // the field of a borderless TextBox (Windows Forms BorderStyle.None),
    // whose composite (a ComboBox, an up-down, the grid's cell editor) draws
    // the frame itself. A primitive that draws no theme material has no
    // ground apart from its frame, so a frameless part it would draw is
    // drawn by the built-in recipe instead. A pointed face with frame none
    // draws no nose edges. Roles that are not surfaces ignore it.
    PartFrame frame{PartFrame::drawn};
    // The part's position in the theme's accent ramp (§8.5), or none. A
    // surface part with an accent is tinted from the ramp over its
    // material; text and mark roles ignore it.
    stxlib::Optional<AccentIndex> accent{};
    // The color the part shows as its content (design language 8.5; owner
    // decision W-7), such as a color picker's sample, or none. Only the
    // fill role honors it: a fill with a content color is painted that
    // color, flat, in the part's shape (corner_radius, else square), in
    // place of the recipe's material; every other role ignores it. A swatch
    // is therefore a fill inside a well part that frames it. The color is
    // data, as an image is: it is drawn as given in ordinary and
    // high-contrast presentation alike (the framing well follows the
    // high-contrast recipe, so the sample stays outlined), and when the
    // part is disabled (T2 GIVEN E2-1: a theme styles only what surrounds
    // it, so a disabled swatch shows through its well, edge and label).
    //
    // A surface part (face or well) with a content color draws its
    // material, and the colors its theme rules write as CSS's currentcolor
    // take the content color instead of the text color: a color picker's
    // field, spectrum and alpha ramp are gradient rules over the color
    // they show (the ColorPicker parts in the default and familiar themes'
    // content rules). The dark variant's rule does not darken such a
    // part's material. In forced high contrast (owner ruling, W-7: content
    // is data, not chrome) the part keeps those fills inside high
    // contrast's material: its border (or, without one, a 1-unit border in
    // high contrast's text color) frames them, and its shadows and glows
    // are dropped. Without the theme engine (no window, or a theme whose
    // rules write no fills for the part), the part draws its recipe and the
    // color is not shown.
    stxlib::Optional<Color> content_color{};
    // The colors an application authored for this part (design language
    // 8.5), or none, such as a DataGridView cell
    // style's BackColor and ForeColor. They stand where an inline style's
    // colors would stand for this one part: over the theme's ordinary
    // declarations, under its important ones, and never in high contrast,
    // where the role's colors stand (§5.8). Unlike the content color they
    // are a look, not data.
    // - The background: a surface role (and an indicator or glyph without a
    //   mark, which paints its ground) paints it flat in place of the
    //   material's fills, keeping the material's border, keylines and
    //   shadows and the part's shape. A fill with a content color shows
    //   the content color. A disabled part keeps it.
    // - The foreground: text roles and the caret draw in it, marks are
    //   inked with it and rules (keyline, divider, seam) are drawn in it. A
    //   disabled part keeps the theme's disabled colors, so disabled stays
    //   grayed; a theme text color declared important stands over it for
    //   text, and a glyph color declared important for marks.
    // A rule that chooses a primitive for the part at an important level
    // stands over both; a primitive that draws a theme material takes the
    // background in its material's fills, and a primitive's own color
    // parameters do not read them.
    stxlib::Optional<Color> authored_background{};
    stxlib::Optional<Color> authored_foreground{};
    // The part's identity across frames (T2 GIVEN H3-1), or none. A part
    // with a key has a record in its window's engine part table; one without
    // is drawn statically, with no transitions and no cached raster. It is
    // identity, not vocabulary: it changes nothing a part looks like today.
    // Its views are borrowed for the call.
    stxlib::Optional<PartKey> key{};
    // The control type whose theme rules style the part (an anatomy control
    // id, such as "v_scroll_bar"), when a control draws a part on behalf of
    // a stock control it embeds (a scrollable control's built-in scroll
    // bars, so that `v-scroll-bar::part(thumb)` styles them as it styles a
    // VScrollBar); empty, the default, for the painting control's own type.
    // Only the type selector changes: the painting control's id, classes,
    // ancestors and inline style still match. Borrowed for the call.
    std::string_view control_type{};
    // How far past `bounds` the control lets the part be drawn when a theme
    // scales it (T2 GIVEN D5-1, E8), in logical units. The presentational
    // scale grows the part about its center only as far as this allows:
    // with none granted, the default, a part never grows. Layout and the
    // part's hit region ignore it.
    Insets granted_overflow{};
    // The text's measurement in `font`, when the caller has already made it
    // (paint_text_part_at does), so the text is not measured again; none
    // otherwise. A cache, not vocabulary: it changes nothing drawn, and a
    // caller that sets it must have measured exactly `text` in `font`.
    stxlib::Optional<Size> measured_text{};
    // The arc and needle roles' angles (PartArc), or none, when neither
    // draws. Every other role ignores them.
    stxlib::Optional<PartArc> arc{};
    // The part this one is drawn inside, clipped to its inner contour
    // (PartInside), or none.
    stxlib::Optional<PartInside> inside{};
    // The baked light planes the part is composited from (PartLightPlanes),
    // or none. Such a part is drawn as the bake's light, room · R +
    // Σ color · power · L_i toned (engine_light::composite_light_planes),
    // stretched over `bounds` at the window's scale, in place of its recipe
    // and of any primitive a rule would choose: the bake carries the part's
    // whole look, its body included. The composite is transparent where the
    // bake's coverage is 0, so its light never reaches past the part; a
    // part with a corner radius is clipped to that shape as well. The
    // recipe draws the part instead in forced high contrast, where the
    // role's colors stand, and when no raster of the part's size can be
    // made (ornament gives way first).
    stxlib::Optional<PartLightPlanes> light_planes{};
    // A content surface's newest frame (the consumer's picture of a
    // ContentSurface or ContentTextEditor), or none. Only the image role
    // reads it: the frame is composed into `bounds` exactly as given
    // (Painter::draw_live_surface), in ordinary and high-contrast
    // presentation alike and disabled or not, as a content color is
    // (GIVEN E2-1); no rule or primitive restyles it. Shared for the call.
    std::shared_ptr<LiveSurface> live_surface{};
    // A text part's turn (D5 ruling of 2026-11-13: text at any angle), in
    // degrees anticlockwise as seen, or 0. The text is laid out in `bounds`
    // as an unturned horizontal line is, then the line turns this far about
    // the bounds' center (Painter::draw_rotated_text_utf8), clipped to the
    // rectangle bounding the turned bounds; `orientation` is not read. The
    // caller keeps that rectangle inside the control's paint area, so its
    // damage covers the text. Only text roles read it; a non-finite angle
    // draws no text.
    double text_angle{};
    // A picture the control rendered itself (a PartRaster, such as a 3D
    // plot's frame), or null. The image role draws it as given, never
    // tinted, dimmed or resampled, its top left at the top left of `bounds`
    // (Painter::draw_part_raster); a raster of another display scale than
    // the painter's is not drawn. It stands in place of `image`. Shared
    // read-only for the call; a recording keeps it for as long as the
    // recording lives, so its maker writes a raster again only while it
    // holds the last reference. Every other role ignores it.
    std::shared_ptr<const PartRaster> raster{};
    // The control's inputs to the generator its theme selects for the part
    // (texture generators, owner 2026-11-30; engine/part_generator/
    // part_generator.hpp), or null: the numbers it moves, a color it was
    // given and the content it shows. The theme names the generator and
    // its parameters; the window's part table keeps its raster until any of
    // these changes. Read only by a part drawn by a generator (a primitive
    // a rule selects) with a key; ignored otherwise. Borrowed for the call.
    const PartGeneratorInputs* generator{};
};

// The theme context a part's states select: hot, pressed or captured,
// selection (selected, checked, current, open, active_tool), the visible focus
// cue and preselect. The control supplies what the part does not carry: its
// enabled, invalid and pending status, window activity and high contrast. A
// part that is itself disabled or unavailable is drawn disabled.
[[nodiscard]] GUI_FORMS_API ControlVisualContext part_visual_context(
    const Control& control, AnatomyStateSet states) noexcept;

// Paints one part of `control` by its role (see PartPaint), through the
// engine of the control's effective theme. Roles that draw nothing of their
// own (region, edge, perimeter, sheen) are no-ops: the material of the
// surface they belong to draws them. An empty or non-finite `bounds` paints
// nothing.
//
// What disabled means (owner, 2026-10-20: "a change in font color or control
// highlighting. grayed out"): a disabled part grays the control's chrome,
// through the recipes' disabled states: the text color of labels and
// captions, and the highlighting (edge, well, hot and selected plates).
// Content never changes:
// - the image role (T2 GIVEN H1-1) is a content picture, such as the docking
//   stamp's snapshot, drawn exactly as given into `bounds`, never tinted,
//   dimmed or resized by a theme, disabled or not;
// - a content color (GIVEN E2-1) is drawn exactly as given, disabled or
//   not.
// An icon is chrome, the theme's or the command's symbol, and keeps its
// disabled treatment: 45 % opacity.
//
// The shadow role paints the theme's overlay shadow:
// `bounds` is the rect of the surface that casts it (a tooltip's face, a
// menu's panel), with the corner radius of `corner_radius` or else of the
// `family` recipe, and the shadow falls outside it, down and right. Paint it
// before the surface. Only surfaces that really overlap content cast it; a
// control's own contact shadow stays in its material. Nothing is painted
// where the theme casts no overlay shadow (high contrast, by default). A
// control that paints a shadow part reports overlay_shadow_outsets from its
// visual_outsets, so that damage and replay cover the blur.
//
// A part without its own authored colors takes the control's
// (Control::set_back_color and set_fore_color): the control's own or
// inherited foreground, and its own background, or an inherited one on any
// role but a well.
GUI_FORMS_API void paint_part(Painter& painter, const Control& control, const PartPaint& part);
// Whether `control`'s window draws the focus ring (gui-study item 26): the
// window's ring then replaces the control's own outer focus ring, whatever
// recipe it comes from, stock or the program's own (the focus part named
// `focus`, or one painted with no key). Inner cues, the keyed focus parts
// of other names that show which row, cell, tab or item has focus, still
// draw.
[[nodiscard]] GUI_FORMS_API bool window_draws_focus_ring(const Control& control) noexcept;

namespace detail {
// paint_part's first step: while the
// surface root of `control` runs a control's specification and `painter` is
// that run's recorder (the identity test engine_paint_place makes), the part
// is stored as an entry of the specification, and true is answered: paint_part
// then paints nothing now. False for any other painter (an application
// painter that wraps the one it was handed among them, whose parts paint at
// once into it), for a control in no surface, and past the specification's
// bound. Defined with the surface root (surface_root_specification.cpp).
[[nodiscard]] GUI_FORMS_API bool specified_part_stored(Painter& painter, const Control& control,
                                                       const PartPaint& part);
class RecordingServices;
// set_item_pieces and item_pieces: gui_forms/types/item_pieces.
// The presenting services of the surface root whose segment indexes
// `control` (stage C, 2.7; gui_forms/engine/presenting/
// recording_services.hpp): the cover report, the recording control, the
// scale and the light-plane composites. Null for a control in no surface.
// Defined with the control (control.cpp), which reaches its record's link.
[[nodiscard]] GUI_FORMS_API RecordingServices* recording_services_of(const Control& control) noexcept;
} // namespace detail

// One row or item of a list, as its routine names it to a PartItemScope
// (stage C, 2.9): the row's index, or a stable identity the list keeps per
// item, and the list's item or model revision where it has one (else 0).
struct GUI_FORMS_API PartItemIdentity final {
    std::size_t id{};
    std::uint64_t revision{};
};

// An item scope: opened by a list's paint
// routine around one row, naming the row and its rectangle (in the
// routine's coordinates). While the routine runs in its surface root's
// specification, what it specifies inside the scope is that row's item
// piece, replayed at its place in the control's sequence; a scroll that
// moves rows (Control::mark_items_moved, and no other paint mark) lets the
// routine keep a row it specified before, unchanged, at its new place:
//
//     PartItemScope scope(painter, *this, PartItemIdentity{row, 0U}, bounds);
//     if (scope.keep()) continue;
//
// keep() is true only then, for a row whose piece exists and was specified
// wholly inside the clips in force and lies wholly inside them again, at
// the same extent. keep() decides: it appends the kept piece, so it is
// asked once, before anything is drawn inside the scope (asked after, it
// answers false; under published checking it fails fast). A routine that
// never asks draws the row, which is then specified in the control's own
// block: a row is never both kept and drawn. The
// routine and its delegates draw at the control's coordinates as before:
// the scope moves nothing. On any other painter (the immediate path, a
// print, a capture at another scale), with item pieces off, inside another
// scope, or for a control in no surface, the scope does nothing and keep()
// is false. `control` names the row's control (its surface root's
// specification is the one written); the piece belongs to the control
// whose routine runs. Scopes do not nest. Not copied or moved.
class GUI_FORMS_API PartItemScope final {
public:
    PartItemScope(Painter& painter, const Control& control, PartItemIdentity identity, Rect row);
    PartItemScope(const PartItemScope&) = delete;
    PartItemScope& operator=(const PartItemScope&) = delete;
    PartItemScope(PartItemScope&&) = delete;
    PartItemScope& operator=(PartItemScope&&) = delete;
    ~PartItemScope();

    // Whether the routine keeps the row it specified before: it then draws
    // nothing for it. Answered once; a later call repeats the answer.
    [[nodiscard]] bool keep() noexcept;

private:
    Painter* painter_{};
    detail::RecordingServices* services_{};
    bool opened_{};
    bool keepable_{};
    bool asked_{};
    bool kept_{};
};

// A text part (label, caption or content) placed by its baseline, as
// controls that lay out text by baseline draw it: `part`'s bounds become
// its line box with the text starting at `origin` (a point on the
// baseline), at least `width` wide and never narrower than the text, and
// paint_part draws it. The line box is the one paint_part centers text in,
// so the text lands on `origin` exactly. A part without text draws nothing.
// A part that carries its text's measurement (PartPaint::measured_text) is
// not measured again.
GUI_FORMS_API void paint_text_part_at(Painter& painter, const Control& control, PartPaint part, Point origin,
                        double width);

// Whether `position` lies in the pointed face of `bounds` whose nose is
// `point` units long (PartPaint::point): inside the bounds and left of the
// nose's edges. A point of zero or less is the whole rectangle.
[[nodiscard]] GUI_FORMS_API bool pointed_face_contains(Rect bounds, double point, Point position) noexcept;
// The same for a face whose nose is at its left edge (PartPaint::
// point_leading): inside the bounds and right of the nose's edges.
[[nodiscard]] GUI_FORMS_API bool leading_pointed_face_contains(Rect bounds, double point, Point position) noexcept;

// How far `control`'s theme's overlay shadow reaches outside the casting
// surface's rect, in the control's presentation (ordinary or high
// contrast). Zero on every side when the theme casts none.
[[nodiscard]] GUI_FORMS_API Insets overlay_shadow_outsets(const Control& control) noexcept;

// paint_part's drawing, with the recipe and context already resolved. For
// helpers that resolve a recipe themselves (the existing controls' focus and
// default cues), so that every part is drawn by one implementation. The
// shadow role paints nothing here: the overlay shadow is the theme's value,
// not the recipe's, so it is drawn only through paint_part.
GUI_FORMS_API void paint_part_from_recipe(Painter& painter, const PartPaint& part,
                            const ControlVisualRecipe& recipe, ControlVisualContext context);

} // namespace gui_forms
