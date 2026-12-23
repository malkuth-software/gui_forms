// The focus ring (gui-study item 26, owner's words of 2026-12-15): the MCP
// effect that draws around a window, made small, gold and blue, drawn
// around the focused control as a non-invalidating animation on top of the
// controls. Its blue is #0088FF, macOS 26's system blue (owner ruling,
// 2026-12-21, option A of work/focus-ring-blue/choices.html); it and the
// gold are the ring's own, fixed: no theme sets them and they never follow
// the accent colour (owner, 2026-12-21: for consistency).
//
// The MCP effect is the window's outer band in WindowBandState::sweeping
// (gui_forms/presentation/band/window_band.hpp; painted by
// surface_root_band.cpp's paint_band_pattern, set by the automation
// presenter's sign_appearance): a rest stroke along the outline with a
// glint fading over three layers. The ring is that pattern on the focused
// control's outline: a blue stroke with two gold glints, tapered both
// ways over the same three layers, on opposite corners. Its motion is a
// soft pulse of the gold, not a sweep, so it never draws the eye round the
// window.
//
// Where it lies. The window computes it at the settle (refresh_focus_ring,
// from FrameSequence::prepare_frame after the layout), from committed
// geometry: the active control's `focus` part, else its client rectangle,
// mapped into the window and cut to what its ancestors show (each one's
// client rectangle), grown by a fixed offset. So the ring follows the part
// of the control the user can see: a control a panel clips is ringed
// around its visible part, and one scrolled wholly out of view has none.
// The ring is the window's, a splash on top (owner ruling, 2026-12-15):
// over every plane, every overlay and the window's band, clipped only by
// the window. The ring lies its outset past a clipping panel's edge, where
// the panel's clip would have cut a control's own ring. It moves with focus
// in one frame, with no motion between, and no control is invalidated. The
// controls' own outer `focus` parts stand down (paint_part's
// window_draws_focus_ring check), and so does the room they kept outside
// their boxes (ButtonBase::resolved_visual_outsets), so focus damages no
// neighbour. Inner cues (a row's, a cell's, a tab's, an item's) still draw.
//
// Where it is drawn. Where the host composes the band as it presents
// (set_band_presented), the ring is composed there too, after the band and
// at no other place (compose_band): the window's raster never holds any of
// it, so a scroll copy carries no ring and what lies beneath is never
// painted again for it. A present that touches pixels under the ring
// composes the ring over them in that same present (present_areas). A ring
// that moved is presented with the frame it moved in: its old and new
// pieces join that frame's damage (take_damage), or, when the frame has
// none, are presented alone (take_band_presentation). Any other host's
// raster holds the ring, as it holds the band, still at full gold.
//
// Captures. A window capture draws the ring, as the screen shows it; a
// control capture is the control's own paint and has none
// (FrameSequence::capture_control).
//
// Lengths. Its width and offset are logical units, scaled with the window
// (owner ruling, 2026-12-17, on the b82 Gallery: the device-pixel ring was
// "too thin" and "too similar to the button itself"), read from the theme
// (ThemeGeometryTokens::focus_ring_width and focus_ring_offset, the floor
// sheet's `focus-ring: <width> <offset>`, 3px and 2px by default): a
// 3-unit stroke whose outer edge lies 5 units outside the control, so a gap
// of the ground keeps it from reading as the control's own border. The
// stroke is a whole number of device pixels wide, at least one, and its
// outer edge is snapped to a device pixel, so both its edges land on
// pixels. No text scale or text class factor reaches them. The gold glints
// are as wide as the stroke and cover it where they run: a hairline glint
// on the thick ring was too faint to draw the eye.
//
// The pulse has a clock of its own, outside the window's schedule: no frame
// request, no poll, no damage, no settle and no frame of the window. The
// host arms a timer for next_focus_ring_step and, when it fires, presents
// the areas step_focus_ring returns, the glints' pieces alone, from its
// raster with the ring composed. A step due while the window owes a frame
// presents nothing, so the ring never runs ahead of the program's frames.
// Reduced motion, ambient motion off and an occluded window still it at
// full gold (MotionClock::ambient_suppressed).
// High contrast draws the theme's high-contrast focus colour, solid and
// still.

#include "gui_forms/surface_root/surface_root.hpp"

#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/control/product/resolved_product.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/layout/geometry/geometry_access.hpp"
#include "gui_forms/semantics/types/semantic_types.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"
#include "gui_forms/types/painter/painter.hpp"
#include "gui_forms/types/scale_frame/scale_frame.hpp"
#include "../../collections/array.hpp"
#include "../../display/recording_painter/recording_painter.hpp"
#include "focus_ring_glints.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <stxlib/inline_vector.hpp>
#include <stxlib/math.hpp>
#include <stxlib/require.hpp>
#include <stxlib/rounding.hpp>

namespace gui_forms {

// Show me's deadline target: the window whose ring goes back to focus.
struct SurfaceRoot::PointOutWake final {
    SurfaceRoot* root{};

    void operator()(FrameTime now) const { (*root).point_out_due(now); }
};

namespace {

// The colours, fixed (owner, 2026-12-21: not the theme's, not the accent):
// macOS 26's system blue under the gold of perception's reserved active gold
// (PerceptualPalette::reserved_gold), so the ring reads as the window's own
// active sign. The blue replaces the sapphire (15, 82, 186), which read dim
// when still (owner, 2026-12-17: "about twice as bright").
constexpr Color focus_ring_blue = Color::rgba(0x00, 0x88, 0xFF);
constexpr Color focus_ring_gold = Color::rgba(255, 207, 102);

// The pulse: one breath every two seconds, the gold between
// focus_ring_gold_low and 1 of itself, stepped at
// focus_ring_frames_per_second.
constexpr double focus_ring_pulse_frequency = 0.5;
constexpr double focus_ring_gold_low = 0.55;
constexpr double focus_ring_frames_per_second = 24.0;

// Each glint's three layers: the whole glint faint, its middle two thirds
// stronger, its middle third full (the band's shares, tapered both ways).
constexpr stx::Array<double, 3> glint_lengths{1.0, 2.0 / 3.0, 1.0 / 3.0};
constexpr std::array<double, 3> glint_shares{0.35, 0.6, 1.0};

FrameInterval focus_ring_step() noexcept {
    const std::chrono::duration<double> seconds(1.0 / focus_ring_frames_per_second);
    const FrameInterval step = std::chrono::ceil<FrameInterval>(seconds);
    return step;
}

// The pulse's next step after `now`: step n falls at `start` plus n steps,
// phase-locked to the breath, so a host timer's lateness never adds up. A
// step answered late by more than a step skips to the next one still ahead,
// never two at once.
FrameTime focus_ring_step_after(const FrameTime start, const FrameTime now) noexcept {
    const FrameInterval step = focus_ring_step();
    if (step.count() <= 0 || now < start) {
        return now + step;
    }
    const FrameInterval::rep steps_done = (now - start) / step;
    const FrameTime next = start + step * (steps_done + 1);
    return next;
}

// The ring's centre line as a path: a rectangle with each corner rounded by
// `radius` (0 keeps it square), clockwise from the end of the top-left
// corner, closed: a move, four corners, a close.
struct RingOutline final {
    // The outline is a move, four corners and a close: at most six verbs and
    // thirteen points, which the capacities hold; a push past them refuses.
    stxlib::InlineVector<PaintPathVerb, 6> verbs{};
    stxlib::InlineVector<Point, 13> points{};

    void append(PaintPathVerb verb) { static_cast<void>(verbs.push(verb)); }
    void append(Point point) { static_cast<void>(points.push(point)); }
    [[nodiscard]] PaintPathView view() const& noexcept {
        const PaintPathView path{std::span<const PaintPathVerb>(verbs.begin(), verbs.count()),
                                 std::span<const Point>(points.begin(), points.count())};
        return path;
    }
    PaintPathView view() const&& = delete;
};

void append_corner(RingOutline& outline, Point corner, Point centre, double radius, double start_degrees) {
    if (radius <= 0.0) {
        outline.append(PaintPathVerb::line_to);
        outline.append(corner);
        return;
    }
    outline.append(PaintPathVerb::arc_to);
    outline.append(centre);
    outline.append(Point{radius, radius});
    outline.append(Point{start_degrees, 90.0});
}

void fill_ring_outline(Rect line, double radius, RingOutline& outline) {
    const double right = line.x + line.width;
    const double bottom = line.y + line.height;
    outline.append(PaintPathVerb::move_to);
    outline.append(Point{line.x + radius, line.y});
    append_corner(outline, Point{right, line.y}, Point{right - radius, line.y + radius}, radius, -90.0);
    append_corner(outline, Point{right, bottom}, Point{right - radius, bottom - radius}, radius, 0.0);
    append_corner(outline, Point{line.x, bottom}, Point{line.x + radius, bottom - radius}, radius, 90.0);
    append_corner(outline, Point{line.x, line.y}, Point{line.x + radius, line.y + radius}, radius, 180.0);
    outline.append(PaintPathVerb::close);
}

Color with_share(Color colour, double share) noexcept {
    const double alpha = std::clamp(static_cast<double>(colour.alpha) * share, 0.0, 255.0);
    Color shaded = colour;
    shaded.alpha = static_cast<std::uint8_t>(stxlib::round_to_i64_saturated(alpha));
    return shaded;
}

// The rectangle the ring's stroke covers: its centre line grown by its
// whole width (round joins and antialiasing reach past half of it).
Rect ring_reach(Rect line, double width) noexcept {
    const Rect reach{line.x - width, line.y - width, line.width + 2.0 * width, line.height + 2.0 * width};
    return reach;
}

// The control's `focus` part in its own coordinates, or none: the part a
// control declares for its focus cue.
stxlib::Optional<Rect> focus_part_bounds(const Control& control) {
    const ControlAnatomy& anatomy = control.anatomy();
    std::size_t found = anatomy.parts.size();
    for (std::size_t index = 0U; index < anatomy.parts.size(); ++index) {
        const PartDeclaration& part = anatomy.parts[index];
        if (part.role == PartRole::focus && part.name == "focus") {
            found = index;
            break;
        }
    }
    if (found == anatomy.parts.size() || anatomy.parts.size() > maximum_control_parts) {
        return stxlib::Optional<Rect>::none();
    }
    PartGeometryBuffer buffer{};
    buffer.count = anatomy.parts.size();
    control.fill_part_geometry(std::span<PartGeometry>(buffer.geometry.data(), buffer.count));
    const PartGeometry& geometry = buffer.geometry[found];
    if (!geometry.present || geometry.bounds.empty()) {
        return stxlib::Optional<Rect>::none();
    }
    return stxlib::Optional<Rect>::of(geometry.bounds);
}

// Read the part whose face occupies the focus box. A round button can
// have a very different profile from the theme's ordinary key.
double focus_radius(const Control& control, const Rect box, const double fallback) {
    const ControlAnatomy& anatomy = control.anatomy();
    if (anatomy.parts.size() > maximum_control_parts) {
        return fallback;
    }
    PartGeometryBuffer buffer{};
    buffer.count = anatomy.parts.size();
    control.fill_part_geometry(std::span<PartGeometry>(buffer.geometry.data(), buffer.count));
    for (std::size_t index = 0U; index < buffer.count; ++index) {
        const PartGeometry& shape = buffer.geometry[index];
        const PartDeclaration& declared = anatomy.parts[index];
        if (!shape.present || shape.bounds != box) {
            continue;
        }
        PartPaint face;
        switch (declared.role) {
        case PartRole::face:
        case PartRole::thumb: face.family = ControlVisualRole::button; break;
        case PartRole::well: face.family = ControlVisualRole::editor; break;
        case PartRole::track: face.family = ControlVisualRole::choice; break;
        // Every other role is not a control's face: no ring face from this part.
        case PartRole::region:
        case PartRole::shadow:
        case PartRole::edge:
        case PartRole::keyline:
        case PartRole::perimeter:
        case PartRole::sheen:
        case PartRole::seam:
        case PartRole::divider:
        case PartRole::caption:
        case PartRole::cap:
        case PartRole::fill:
        case PartRole::actuator:
        case PartRole::indicator:
        case PartRole::activity:
        case PartRole::glyph:
        case PartRole::icon:
        case PartRole::label:
        case PartRole::content:
        case PartRole::caret:
        case PartRole::disclosure:
        case PartRole::grip:
        case PartRole::chip:
        case PartRole::focus:
        case PartRole::preselect:
        case PartRole::selection:
        case PartRole::validation:
        case PartRole::drop:
        case PartRole::image:
        case PartRole::plot:
        case PartRole::graticule:
        case PartRole::trace:
        case PartRole::axis:
        case PartRole::tick:
        case PartRole::tick_label:
        case PartRole::grid_major:
        case PartRole::grid_minor:
        case PartRole::legend:
        case PartRole::legend_entry:
        case PartRole::marker:
        case PartRole::crosshair:
        case PartRole::annotation:
        case PartRole::color_scale:
        case PartRole::series:
        case PartRole::arc:
        case PartRole::needle:
        case PartRole::beak:
        case PartRole::scrim:
        case PartRole::node:
        case PartRole::header:
        case PartRole::port:
        case PartRole::link:
        case PartRole::lamp:
        case PartRole::marquee:
        case PartRole::count:
            continue;
        default: continue; // Not a PartRole value: no ring face.
        }
        face.role = declared.role;
        face.bounds = box;
        face.states = control.anatomy_states();
        face.key.set(PartKey{declared.name, {}, {}});
        const ControlVisualContext context = part_visual_context(control, face.states);
        const SurfaceMaterial& floor = product::floor_recipe(control, face.family, context).material;
        const ThemeEngine::PartPlan plan = product::part_plan(control, face);
        if (plan.drawing != ThemeEngine::PartDrawing::primitive || !plan.resolution.materials_authored) {
            return floor.corner_radius;
        }
        SurfaceMaterial material{};
        assemble_material(floor, plan.resolution.materials, Size{box.width, box.height}, material);
        return material.corner_radius;
    }
    return fallback;
}

// The part of `rect` (window coordinates) inside every ancestor's client
// rectangle, or none: what the user sees of the control. The ring goes
// around this, so it marks what can be seen, not what a clip hides; a
// control scrolled wholly out of its viewport shows no ring.
stxlib::Optional<Rect> visible_through_ancestors(const Control& control, Rect rect) {
    Rect visible = rect;
    for (Control::Ptr above = control.parent(); above; above = (*above).parent()) {
        const Rect box = frame_to_outer(detail::ControlGeometryAccess::committed_window_frame(*above), (*above).client_rectangle());
        visible = Rect::intersection(visible, box);
        if (visible.empty()) {
            return stxlib::Optional<Rect>::none();
        }
    }
    return stxlib::Optional<Rect>::of(visible);
}

} // namespace

void SurfaceRoot::note_focus_ring_changed() {
    if (!focus_ring_.shown) {
        return;
    }
    // The splash holds the ring as it was: rendered again at the next compose.
    ++focus_ring_generation_;
    if (!band_composed_at_present()) {
        add_damage(focus_ring_reach(), PaintPlane::overlay);
        touch_paint();
        return;
    }
    add_focus_ring_areas(false, focus_ring_changed_);
    request_paint_wake();
}

Rect SurfaceRoot::focus_ring_reach() const noexcept {
    const Rect reach = ring_reach(focus_ring_.line, focus_ring_.width);
    return reach;
}

void SurfaceRoot::point_out(const Control::Ptr& control, FrameInterval duration, std::string_view virtual_item) {
    point_out_wake_.disconnect();
    const SurfaceRoot* const owner =
        control ? static_cast<const SurfaceRoot*>((*control).attached_surface_root()) : nullptr;
    if (!control || !(*control).is_alive() || owner != this) {
        clear_pointed_out();
        return;
    }
    pointed_out_ = control;
    pointed_out_item_.assign(virtual_item);
    pointing_out_ = true;
    const FrameInterval held = duration > FrameInterval::zero() ? duration : FrameInterval::zero();
    // Ambient: the deadline never holds the window from settling.
    point_out_wake_ = request_ambient_wake(motion_clock_.now() + held, PointOutWake{this});
    refresh_focus_ring();
}

void SurfaceRoot::clear_pointed_out() {
    point_out_wake_.disconnect();
    if (!pointing_out_) {
        return;
    }
    pointing_out_ = false;
    pointed_out_.reset();
    pointed_out_item_.clear();
    refresh_focus_ring();
}

Control::Ptr SurfaceRoot::pointing_out() const noexcept {
    const Control::Ptr pointed = pointed_out_.lock();
    return pointed;
}

void SurfaceRoot::point_out_due(FrameTime now) {
    static_cast<void>(now);
    clear_pointed_out();
}

namespace {

// The bounds of the virtual node `stable_id` among `nodes` and below,
// bounded by the virtual depth the window admits. Borrows from `nodes`.
const SemanticNode* find_virtual_node(std::vector<SemanticNode>&& nodes, std::string_view stable_id,
                                      std::size_t depth) = delete;
[[nodiscard]] const SemanticNode* find_virtual_node(const std::vector<SemanticNode>& nodes, std::string_view stable_id,
                                                    std::size_t depth) {
    if (depth > maximum_virtual_semantic_depth) {
        return nullptr;
    }
    for (const SemanticNode& node : nodes) {
        if (node.stable_id == stable_id) {
            return &node;
        }
        const SemanticNode* const below = find_virtual_node(node.children, stable_id, depth + 1U);
        if (below != nullptr) {
            return below;
        }
    }
    return nullptr;
}

[[nodiscard]] stxlib::Optional<Rect> virtual_item_bounds(const Control& control, std::string_view stable_id) {
    const std::vector<SemanticNode> nodes = control.semantic_virtual_children();
    const SemanticNode* const node = find_virtual_node(nodes, stable_id, 0U);
    if (node == nullptr || (*node).bounds.empty() || !(*node).bounds.finite()) {
        return stxlib::Optional<Rect>::none();
    }
    return stxlib::Optional<Rect>::of((*node).bounds);
}

} // namespace

void SurfaceRoot::refresh_focus_ring() {
    FocusRingRecord next = focus_ring_;
    next.shown = false;
    // Show me lends the ring to its control while it lives here; else the
    // ring is focus's, shown only with the focus cue, around a control Tab
    // stops at whose show_focus_ring is true.
    const Control::Ptr pointed = pointed_out_.lock();
    const SurfaceRoot* const pointed_root =
        pointed ? static_cast<const SurfaceRoot*>((*pointed).attached_surface_root()) : nullptr;
    const bool pointing = pointed && (*pointed).is_alive() && pointed_root == this && (*pointed).effectively_visible();
    const Control::Ptr active = pointing ? pointed : active_control();
    // A composite's focus lies in its edit part, which is the Tab stop.
    const Control::Ptr focused = focused_.lock();
    const bool rings_focus = focus_cue_visible() && focused && (*focused).tab_stop.read() && active &&
                             (*active).show_focus_ring.read();
    const bool candidate = focus_ring_.enabled && (pointing || rings_focus) && theme_ != nullptr && active &&
                           (*active).is_alive() && (*active).effectively_visible();
    if (candidate) {
        ControlVisualContext context;
        context.high_contrast = presentation_settings().high_contrast;
        context.dark = presentation_settings().colour_scheme == ColourScheme::dark;
        context.focused = true;
        context.host_high_contrast = shown_host_high_contrast();
        // The house shape and the theme's say: a theme whose keys take no
        // focus outline (`outline-style: none`, focus width 0) draws no ring.
        const ControlVisualRecipe& recipe = (*theme_).resolve(ControlVisualRole::button, context);
        // Logical lengths, the stroke made a whole number of device pixels
        // (one at the least), one device pixel being 1 / the window's scale.
        const double scale = scale_ > 0.0 && std::isfinite(scale_) ? scale_ : 1.0;
        const ThemeGeometryTokens& geometry = (*theme_).structure().geometry;
        const double width = std::max(std::round(geometry.focus_ring_width * scale), 1.0) / scale;
        const double offset = geometry.focus_ring_offset;
        const stxlib::Optional<Rect> part = focus_part_bounds(*active);
        const Rect local = part.present() ? *part.value() : (*active).client_rectangle();
        // Show me's virtual item: its node's bounds, in window coordinates.
        const stxlib::Optional<Rect> item = pointing && !pointed_out_item_.empty()
                                                ? virtual_item_bounds(*active, pointed_out_item_)
                                                : stxlib::Optional<Rect>::none();
        const Rect placed = item.present()
                                ? *item.value()
                                : frame_to_outer(detail::ControlGeometryAccess::committed_window_frame(*active), local);
        const stxlib::Optional<Rect> seen = !placed.empty() && placed.finite()
                                                ? visible_through_ancestors(*active, placed)
                                                : stxlib::Optional<Rect>::none();
        if (recipe.focus_width > 0.0 && seen.present()) {
            const Rect shown = *seen.value();
            // The stroke's outer edge snapped to device pixels, so with its
            // whole-pixel width both its edges land on them; the centre line
            // lies half the width inside.
            const double outer = offset + width;
            const double half = width * 0.5;
            const double left = std::round((shown.x - outer) * scale) / scale + half;
            const double top = std::round((shown.y - outer) * scale) / scale + half;
            const double right = std::round((shown.x + shown.width + outer) * scale) / scale - half;
            const double bottom = std::round((shown.y + shown.height + outer) * scale) / scale - half;
            const double outset = offset + half;
            next.line = Rect{left, top, std::max(right - left, 0.0), std::max(bottom - top, 0.0)};
            const double limit = std::min(next.line.width, next.line.height) * 0.5;
            const double radius = focus_radius(*active, local, recipe.material.corner_radius);
            next.radius = std::clamp(radius + outset, 0.0, std::max(limit, 0.0));
            next.width = width;
            next.glint_width = width;
            next.solid = context.high_contrast;
            next.blue = context.high_contrast ? recipe.focus_ring : focus_ring_blue;
            next.gold = context.high_contrast ? recipe.focus_ring : focus_ring_gold;
            next.shown = !next.line.empty();
        }
    }
    next.pulsing = next.shown && !next.solid && !motion_clock_.ambient_suppressed();
    if (!next.pulsing) {
        next.gold_share = 1.0;
    }
    const bool moved = next.shown != focus_ring_.shown || !(next.line == focus_ring_.line) ||
                       next.radius != focus_ring_.radius || next.width != focus_ring_.width ||
                       next.glint_width != focus_ring_.glint_width ||
                       !(next.blue == focus_ring_.blue) || !(next.gold == focus_ring_.gold) ||
                       next.gold_share != focus_ring_.gold_share;
    if (moved) {
        // Where the ring was; where it is now follows once the record holds
        // it, below.
        note_focus_ring_changed();
    }
    const bool started = next.pulsing && !focus_ring_.pulsing;
    focus_ring_.shown = next.shown;
    focus_ring_.line = next.line;
    focus_ring_.radius = next.radius;
    focus_ring_.width = next.width;
    focus_ring_.glint_width = next.glint_width;
    focus_ring_.blue = next.blue;
    focus_ring_.gold = next.gold;
    focus_ring_.solid = next.solid;
    focus_ring_.pulsing = next.pulsing;
    focus_ring_.gold_share = next.gold_share;
    if (started) {
        // A breath starts at full gold where focus lands.
        focus_ring_.pulse_start = motion_clock_.now();
        focus_ring_.next_step = focus_ring_.pulse_start + focus_ring_step();
        focus_ring_.gold_share = 1.0;
    }
    if (moved) {
        note_focus_ring_changed();
    }
}

stxlib::Optional<FrameTime> SurfaceRoot::next_focus_ring_step() const noexcept {
    const bool breathes = focus_ring_.shown && focus_ring_.pulsing && !occluded_ && band_composed_at_present() &&
                          !motion_clock_.ambient_suppressed();
    if (!breathes) {
        return stxlib::Optional<FrameTime>::none();
    }
    return stxlib::Optional<FrameTime>::of(focus_ring_.next_step);
}

DamageRegion SurfaceRoot::step_focus_ring(const FrameTime now) {
    DamageRegion areas{};
    const stxlib::Optional<FrameTime> due = next_focus_ring_step();
    if (due.absent() || now < *due.value()) {
        return areas;
    }
    focus_ring_.next_step = focus_ring_step_after(focus_ring_.pulse_start, now);
    // A frame of the window comes first: it is asked for, prepared, handed
    // to the host or rendered and not yet shown. The breath goes on at the
    // next step.
    const bool frame_owed = paint_wake_.pending() || frame_.cycle.damage_awaiting_paint() ||
                            paint_lease_state() != PaintLeaseState::clean;
    if (frame_owed) {
        return areas;
    }
    const std::chrono::duration<double> elapsed = now - focus_ring_.pulse_start;
    const double breath = 0.5 + 0.5 * stxlib::math::cos(2.0 * std::numbers::pi * focus_ring_pulse_frequency * elapsed.count());
    focus_ring_.gold_share = focus_ring_gold_low + (1.0 - focus_ring_gold_low) * breath;
    ++focus_ring_.pulse_frames;
    // Only the glints changed: the blue's pieces are kept.
    ++focus_ring_gold_generation_;
    add_focus_ring_areas(true, areas);
    return areas;
}

void SurfaceRoot::paint_focus_ring(Painter& candidate, std::span<const Rect> painted, const Rect within) {
    if (!focus_ring_.shown) {
        return;
    }
    const Rect reach = Rect::intersection(ring_reach(focus_ring_.line, focus_ring_.width), within);
    RingOutline outline{};
    fill_ring_outline(focus_ring_.line, focus_ring_.radius, outline);
    StrokeStyle base{};
    base.width = focus_ring_.width;
    base.join = StrokeJoin::round;
    base.color = focus_ring_.blue;
    for (const Rect& rectangle : painted) {
        const Rect area = Rect::intersection(rectangle, reach);
        if (area.empty()) {
            continue;
        }
        candidate.save();
        candidate.clip_rect(area);
        candidate.stroke_path(outline.view(), base);
        if (!focus_ring_.solid) {
            StrokeStyle glint = base;
            glint.width = focus_ring_.glint_width;
            glint.cap = StrokeCap::round;
            for (const double& centre : detail::focus_ring_glint_centres.view()) {
                std::size_t layer = 0U;
                for (const double& share_of_length : glint_lengths.view()) {
                    const double length = detail::focus_ring_glint_fraction * share_of_length;
                    glint.color = with_share(focus_ring_.gold, glint_shares[layer] * focus_ring_.gold_share);
                    glint.trim = StrokeTrim{0.0, length, centre - length * 0.5};
                    candidate.stroke_path(outline.view(), glint);
                    ++layer;
                }
            }
        }
        candidate.restore();
    }
}

void SurfaceRoot::emit_focus_ring(Painter* const direct, const std::span<const Rect> painted) {
    if (!focus_ring_.shown) {
        return;
    }
    const Rect whole{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    if (direct != nullptr) {
        flush_frame_batch(*direct);
        paint_focus_ring(*direct, painted, whole);
        return;
    }
    // Recorded each frame it draws, as the veil is: strokes only, so no
    // raster is kept from one recording to the next.
    detail::RecordingPainter recorder(text_metrics_provider_, DeviceScale{window_recording_scale()});
    paint_focus_ring(recorder, painted, whole);
    const std::shared_ptr<const detail::DisplayChunk> recorded =
        recorder.finish(frame_.cycle.display_generation(), PaintPlane::overlay, whole);
    batch_window_chunk(recorded);
}

} // namespace gui_forms
