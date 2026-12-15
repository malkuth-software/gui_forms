#include "pages.hpp"
#include "gui_forms/components/context_menu/context_menu.hpp"
#include "gui_forms/controls/choice_group.hpp"
#include "gui_forms/controls/drawing_surface.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/events/gesture_events/gesture_events.hpp"
#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/rules/rule_set/rule_set.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "stxlib/rounding.hpp"

#include "input-and-rules_form.hpp"
#include "stxlib/math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::gallery::pages {

namespace {

// The log keeps the newest lines only; the oldest leaves as a new one comes.
constexpr std::size_t maximum_log_lines = 200U;

std::string_view button_name(const PointerButton button) noexcept {
    switch (button) {
    case PointerButton::primary: return "primary";
    case PointerButton::secondary: return "secondary";
    case PointerButton::middle: return "middle";
    case PointerButton::none: return "no button";
    default: return "no button";
    }
}

// "(12, 30)": a position in the target's own coordinates, to whole pixels.
std::string position_text(const Point point) {
    const std::int64_t x = stxlib::round_to_i64_saturated(point.x);
    const std::int64_t y = stxlib::round_to_i64_saturated(point.y);
    std::string text = "(" + std::to_string(x) + ", " + std::to_string(y) + ")";
    return text;
}

std::string_view source_name(const PointerSource source) noexcept {
    switch (source) {
    case PointerSource::touch: return "touch";
    case PointerSource::pen: return "pen";
    case PointerSource::mouse: return "mouse";
    default: return "mouse";
    }
}

// "touch 3": the pointer's source and identity (a contact's platform
// identity, without the contact bits; the mouse is 1).
std::string pointer_text(const std::uint32_t pointer_id) {
    const PointerSource source = pointer_source(pointer_id);
    const std::uint32_t identity = source == PointerSource::mouse ? pointer_id : pointer_id & contact_identity_mask;
    std::string text(source_name(source));
    text += " " + std::to_string(identity);
    return text;
}

std::string_view gesture_kind_name(const GestureKind kind) noexcept {
    switch (kind) {
    case GestureKind::magnify: return "Pinch (magnify)";
    case GestureKind::rotate: return "Rotate";
    case GestureKind::smart_magnify: return "Smart zoom";
    case GestureKind::swipe: return "Swipe";
    default: return "Gesture";
    }
}

std::string_view gesture_phase_name(const GesturePhase phase) noexcept {
    switch (phase) {
    case GesturePhase::began: return "began";
    case GesturePhase::changed: return "changed";
    case GesturePhase::ended: return "ended";
    case GesturePhase::cancelled: return "cancelled";
    case GesturePhase::momentum: return "momentum";
    case GesturePhase::momentum_ended: return "momentum ended";
    default: return "changed";
    }
}

std::string_view wheel_phase_name(const WheelPhase phase) noexcept {
    switch (phase) {
    case WheelPhase::began: return "began";
    case WheelPhase::changed: return "changed";
    case WheelPhase::ended: return "ended";
    case WheelPhase::cancelled: return "cancelled";
    case WheelPhase::momentum: return "momentum";
    case WheelPhase::momentum_ended: return "momentum ended";
    case WheelPhase::none: return "";
    default: return "";
    }
}

// One mouse record as the log shows it: the event, its button, the host's
// click count, the position, the modifiers held, then the source and
// pointer (mouse, touch or pen; pressure and contact size are not
// reported). The time since the previous event is added by log_timed.
std::string mouse_line(const std::string_view event, const MouseEventArgs& args) {
    std::string line(event);
    line += " · ";
    line += button_name(args.button);
    line += " ×" + std::to_string(args.clicks);
    line += " at " + position_text(args.location);
    if (has_modifier(args.modifiers, Modifier::shift)) {
        line += " +Shift";
    }
    if (has_modifier(args.modifiers, Modifier::control)) {
        line += " +Ctrl";
    }
    if (has_modifier(args.modifiers, Modifier::alt)) {
        line += " +Alt";
    }
    if (has_modifier(args.modifiers, Modifier::meta)) {
        line += " +Meta";
    }
    line += " · " + pointer_text(args.pointer_id);
    return line;
}

// "(12.5, -3.0)" would be noise in a log: whole units, as position_text.
std::string velocity_text(const Point velocity) {
    std::string text = position_text(velocity) + " px/s";
    return text;
}

// A pan's travel, read from its precise wheels (a one- or two-finger pan's
// began / changed / ended, then the momentum of a fling or a snap's glide):
// the offset summed since the began, and the time of the last wheel, from
// which the momentum's first step gives its velocity.
struct PanTrack final {
    Point offset{};
    std::uint64_t last_nanoseconds{};
    bool momentum{};
};

// Adds one wheel to `track` and says what the log shows of it: the offset
// at a pan's edges, the velocity at the momentum's first step, and the
// offset with every step while `verbose`. Empty when there is nothing to
// show (a notched wheel has no phase).
std::string pan_track_text(PanTrack& track, const MouseEventArgs& args, const bool verbose) {
    std::string text{};
    const Point delta = args.wheel_delta;
    const std::uint64_t now = args.timestamp_nanoseconds;
    switch (args.wheel_phase) {
    case WheelPhase::began:
        track.offset = delta;
        track.momentum = false;
        text = "pan began · offset " + position_text(track.offset);
        break;
    case WheelPhase::changed:
        track.offset = Point{track.offset.x + delta.x, track.offset.y + delta.y};
        if (verbose) {
            text = "pan · offset " + position_text(track.offset);
        }
        break;
    case WheelPhase::ended:
        track.offset = Point{track.offset.x + delta.x, track.offset.y + delta.y};
        text = "pan ended · offset " + position_text(track.offset);
        break;
    case WheelPhase::cancelled:
        text = "pan cancelled · offset " + position_text(track.offset);
        break;
    case WheelPhase::momentum:
        if (!track.momentum) {
            // The first step covers the time since the pan's last wheel.
            track.momentum = true;
            const double seconds = now > track.last_nanoseconds && track.last_nanoseconds != 0U
                                       ? static_cast<double>(now - track.last_nanoseconds) / 1.0e9
                                       : 0.0;
            text = "momentum (fling or snap glide)";
            if (seconds > 0.0) {
                text += " · velocity " + velocity_text(Point{delta.x / seconds, delta.y / seconds});
            }
        } else if (verbose) {
            text = "momentum · offset " + position_text(track.offset);
        }
        track.offset = Point{track.offset.x + delta.x, track.offset.y + delta.y};
        break;
    case WheelPhase::momentum_ended:
        track.momentum = false;
        text = "momentum ended · offset " + position_text(track.offset);
        break;
    case WheelPhase::none:
    default:
        break;
    }
    if (now != 0U) {
        track.last_nanoseconds = now;
    }
    return text;
}

// The kinds the counters line counts, in its order.
enum class CountedKind : std::uint8_t {
    down,
    up,
    move,
    wheel,
    click,
    double_click,
    hover,
    context,
    pinch,
    rotate,
    smart_zoom,
    swipe,
};
constexpr std::size_t counted_kinds = 12U;
constexpr std::array<std::string_view, counted_kinds> counted_kind_names{
    "down", "up", "move", "wheel", "click", "double", "hover", "context", "pinch", "rotate", "smart zoom", "swipe"};
// The sources the counters line counts: mouse, touch, pen.
constexpr std::size_t counted_sources = 3U;

} // namespace

// Owns the input-and-rules page that demo/pages/input-and-rules.form
// describes. The target panel's WinForms mouse events and context requests
// are each logged as the window raises them (the log is the event order);
// a context request shows the page's ContextMenu, which has a submenu; and
// the page's window rules, armed through a bound check box, run before the
// target's and the button's subscribers:
//   1. a Shift+click on the button, while the consume box is checked, is
//      consumed: the button's Click subscribers and its command do not run;
//   2. H pressed while the pointer is over the target toggles `marked_`,
//      which the Marked check box shows (a built-in toggle action);
//   3. each MouseDoubleClick on the target is noted before its subscribers.
// Every handler runs on the UI thread. The rules name this page as their
// program actions' context, so the page's disposal disarms them.
class InputAndRulesPage final : public gui_forms::Component {
public:
    explicit InputAndRulesPage(const std::shared_ptr<Surface>& body);

private:
    // The document binds the Commands and the Values (FD-6).
    template <typename> friend class InputAndRulesDocument;
    class TouchZoneProbe;
    class PictureProbe;
    class SnapProbe;

    void mount_document(const std::shared_ptr<Surface>& body);
    void build_context_menu();
    void subscribe_target();
    void build_touch_zone();
    void build_snap_lists();
    void log(std::string line);
    void refresh_statistics();
    void arm_rules();
    void disarm_rules();

    void on_mouse_down(const MouseEventArgs& args);
    void on_mouse_up(const MouseEventArgs& args);
    void on_mouse_move(const MouseEventArgs& args);
    void on_mouse_wheel(const MouseEventArgs& args);
    void on_gesture(const GestureEventArgs& args);
    void on_mouse_click(const MouseEventArgs& args);
    void on_mouse_double_click(const MouseEventArgs& args);
    void on_click();
    void on_double_click();
    void on_mouse_enter();
    void on_mouse_hover();
    void on_mouse_leave();
    void on_capture_changed();
    void on_context_requested(ContextMenuRequest& request);
    void on_menu_invoked(const MenuItemInvocation& invocation);
    void on_press();
    void on_clear();
    void on_copy_log();
    // Logs a pointer or gesture line with the time since the previous
    // timed event, and counts it.
    void log_timed(std::string line, std::uint64_t timestamp_nanoseconds);
    void count(CountedKind kind, std::uint32_t pointer_id);
    void count_press(const MouseEventArgs& args, bool down);
    void refresh_counters();
    void on_rules_armed(bool armed);
    void on_marked(bool marked);

    // The rules' program actions (rule.hpp: `void (Context&, const
    // RuleFiring&)`).
    static void rule_consumed_click(InputAndRulesPage& page, const RuleFiring& firing);
    static void rule_toggled_mark(InputAndRulesPage& page, const RuleFiring& firing);
    static void rule_saw_double_click(InputAndRulesPage& page, const RuleFiring& firing);

    Command press_{"gallery.input.press.command", "Click me"};
    Command clear_{"gallery.input.clear.command", "Clear the log"};
    Command copy_log_{"gallery.input.copy.command", "Copy the log"};
    Value<bool> log_moves_{false};
    Value<bool> rules_armed_{false};
    Value<bool> consume_shift_clicks_{true};
    Value<bool> marked_{false};
    // The menu's commands, shared with the rows that show them.
    std::shared_ptr<Command> copy_{gui_forms::detail::make_library_shared<Command>("gallery.input.menu.copy", "Copy")};
    std::shared_ptr<Command> paste_{gui_forms::detail::make_library_shared<Command>("gallery.input.menu.paste", "Paste")};
    std::shared_ptr<Command> zoom_in_{gui_forms::detail::make_library_shared<Command>("gallery.input.menu.zoom-in", "Zoom in")};
    std::shared_ptr<Command> zoom_out_{gui_forms::detail::make_library_shared<Command>("gallery.input.menu.zoom-out", "Zoom out")};
    std::shared_ptr<Command> zoom_reset_{
        gui_forms::detail::make_library_shared<Command>("gallery.input.menu.zoom-reset", "Actual size")};
    // Declared after the Commands and Values its controls bind, so it is
    // released first.
    InputAndRulesDocument<InputAndRulesPage> document_{};
    ContextMenu context_menu_{"gallery.input.context"};
    std::shared_ptr<Panel> target_{};
    std::shared_ptr<ListBox> log_{};
    std::shared_ptr<Label> log_count_{};
    std::shared_ptr<Label> statistics_{};
    std::shared_ptr<Label> counters_{};
    // Events counted by kind and by source since the last Clear, the
    // previous timed event's host time (zero before the first), and the
    // touch and pen contacts pressed now (pressed and not yet released on
    // the target).
    std::array<std::uint64_t, counted_kinds> kind_counts_{};
    std::array<std::uint64_t, counted_sources> source_counts_{};
    std::uint64_t previous_timestamp_{};
    std::vector<std::uint32_t> pressed_contacts_{};
    // The armed rules' tokens; empty while the rules are not armed. The
    // rules belong to the window (RuleSet); the tokens only observe them.
    RuleToken click_rule_{};
    RuleToken mark_rule_{};
    RuleToken double_click_rule_{};
    // The window whose rules were armed, observed for the statistics line.
    Window* ruled_window_{};
    std::uint64_t lines_logged_{};
    std::uint64_t presses_{};
    // The target's pan, read from its precise wheels.
    PanTrack target_pan_{};
    // The touch-action zone and the scroll snap lists, each observing its
    // own control. Declared last, so they are released first.
    std::shared_ptr<TouchZoneProbe> touch_zone_{};
    std::shared_ptr<PictureProbe> picture_{};
    std::array<std::shared_ptr<SnapProbe>, 3U> snap_probes_{};
};

namespace {

// How the manipulation picture stands: its scale and turn (degrees,
// anticlockwise on screen) about its centre, then its move (logical
// units).
struct PictureView final {
    double scale{1.0};
    double turn_degrees{};
    Point offset{};
};

// The scales the picture keeps to, so a pinch never flattens or floods it.
constexpr double picture_minimum_scale = 0.25;
constexpr double picture_maximum_scale = 4.0;

// The manipulation picture's paint: a themed card (a well, a raised face
// inset in it and a caption on the face) on a public DrawingSurface that
// declares pinch_zoom itself, so the window settles a manipulation on it
// (SurfaceRoot::settle_touch_action): one finger presses and drags it (the
// grab), and two fingers move, scale and turn it as one magnify gesture,
// while the page around it is never panned. It draws the card under one
// transform group (the view the probe writes: scale and turn about its
// centre, then the move). A new view repaints the surface only; nothing is
// laid out.
class PicturePaint final {
public:
    // The surface is held weakly: the callback lives in the surface, so a
    // strong hold would keep the surface alive from inside itself.
    PicturePaint(std::weak_ptr<const DrawingSurface> surface, std::shared_ptr<const PictureView> view)
        : surface_(std::move(surface)), view_(std::move(view)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        const std::shared_ptr<const DrawingSurface> surface = surface_.lock();
        if (!surface) {
            return;
        }
        const PictureView& view = *view_;
        // The themed parts are painted for the surface, so they follow its
        // enabled state and the window's theme as the other cards do.
        const DrawingSurface& control = *surface;
        PartPaint ground{};
        ground.role = PartRole::well;
        ground.family = ControlVisualRole::panel;
        ground.bounds = bounds;
        paint_part(painter, control, ground);
        const Point centre{bounds.width / 2.0, bounds.height / 2.0};
        const double card_width = bounds.width * 0.6;
        const double card_height = bounds.height * 0.5;
        const Rect card{centre.x - card_width / 2.0, centre.y - card_height / 2.0, card_width, card_height};
        // p -> R(S(p - centre)) + centre + offset, R turning anticlockwise
        // on screen as paint_rotation_about does: (1, 0) goes to
        // (cos, -sin).
        constexpr double radians_per_degree = 0.017453292519943295;
        const double radians = view.turn_degrees * radians_per_degree;
        double turn_sine = 0.0;
        double turn_cosine = 1.0;
        stxlib::math::sincos(radians, turn_sine, turn_cosine);
        const double cosine = view.scale * turn_cosine;
        const double sine = view.scale * turn_sine;
        PaintTransformGroup group{};
        group.bounds = card;
        group.transform.xx = cosine;
        group.transform.xy = sine;
        group.transform.yx = -sine;
        group.transform.yy = cosine;
        group.transform.dx = centre.x + view.offset.x - (cosine * centre.x + sine * centre.y);
        group.transform.dy = centre.y + view.offset.y - (-sine * centre.x + cosine * centre.y);
        painter.begin_transform(group);
        PartPaint face{};
        face.role = PartRole::face;
        face.family = ControlVisualRole::button;
        face.bounds = card;
        paint_part(painter, control, face);
        PartPaint caption{};
        caption.role = PartRole::label;
        caption.family = ControlVisualRole::button;
        caption.bounds = card;
        caption.alignment = PartTextAlignment::center;
        caption.text = lend_paint_text(caption_text);
        caption.font = FontSpec{FontRole::control, 16.0, 600, false};
        paint_part(painter, control, caption);
        painter.end_transform();
    }

private:
    static constexpr std::string_view caption_text = "Pinch · turn · drag";
    std::weak_ptr<const DrawingSurface> surface_;
    std::shared_ptr<const PictureView> view_;
};

} // namespace

// The manipulation picture's view, from what its contacts do: a press and
// drag (one finger, or the mouse) moves it; a pinch moves, scales and
// turns it (the began carries the change since the fingers landed, each
// change the change since the last); a double tap puts it back. It shows
// the view under the picture and logs each grab and pinch as it ends, and
// a hold. Only the picture's paint and the result label's text change per
// event.
class InputAndRulesPage::PictureProbe final : public gui_forms::Component {
public:
    PictureProbe(InputAndRulesPage& page, const std::shared_ptr<DrawingSurface>& picture,
                 std::shared_ptr<PictureView> shown, const std::shared_ptr<Label>& result);

private:
    void on_mouse_down(const MouseEventArgs& args);
    void on_mouse_move(const MouseEventArgs& args);
    void on_mouse_up(const MouseEventArgs& args);
    void on_gesture(const GestureEventArgs& args);
    void on_context_requested(ContextMenuRequest& request);
    void show();

    InputAndRulesPage* page_{};
    std::shared_ptr<DrawingSurface> picture_{};
    // The view the picture's paint reads; show() writes view_ into it.
    std::shared_ptr<PictureView> shown_{};
    std::shared_ptr<Label> result_{};
    PictureView view_{};
    // The pointer grabbing the picture (zero for none), where it pressed
    // and the move the picture had then.
    std::uint32_t grab_pointer_{};
    Point grab_from_{};
    Point grab_offset_{};
};

// The touch-action zone: one Panel, large enough for two fingers, whose
// content is larger than it (so it scrolls both ways), declaring the
// TouchAction set its selector names. It counts what its contacts became
// (a pan on either axis, momentum, a pinch, a turn, a tap, a hold, or a
// drag, which is what a refused pan becomes), logs each with its values,
// and shows the counts and the set's refusals beneath it. A new set clears
// the counts. Only the result label's text changes per event; nothing is
// laid out.
class InputAndRulesPage::TouchZoneProbe final : public gui_forms::Component {
public:
    TouchZoneProbe(InputAndRulesPage& page, const std::shared_ptr<ChoiceGroup>& selector,
                   const std::shared_ptr<Panel>& zone, const std::shared_ptr<Label>& content,
                   const std::shared_ptr<Label>& result);
    void clear();

private:
    void on_set_chosen(std::int32_t index);
    // What the result label counts, in its order.
    enum class Took : std::uint8_t { pan_x, pan_y, momentum, pinch, turn, tap, hold, drag };
    static constexpr std::size_t took_kinds = 8U;

    void on_mouse_down(const MouseEventArgs& args);
    void on_mouse_move(const MouseEventArgs& args);
    void on_mouse_up(const MouseEventArgs& args);
    void on_mouse_wheel(const MouseEventArgs& args);
    void on_gesture(const GestureEventArgs& args);
    void on_context_requested(ContextMenuRequest& request);
    void took(Took kind);
    void refresh();
    void log(const std::string& text, std::uint32_t pointer_id, std::uint64_t timestamp_nanoseconds);

    InputAndRulesPage* page_{};
    std::shared_ptr<Panel> zone_{};
    std::string name_{"auto"};
    TouchAction declared_{TouchAction::automatic};
    std::shared_ptr<Label> result_{};
    std::array<std::uint64_t, took_kinds> counts_{};
    PanTrack pan_{};
    // The touch contact pressed on the zone now (zero for none), and
    // whether it moved while pressed (a drag, not a tap).
    std::uint32_t pressed_pointer_{};
    bool dragged_{};
    // The pinch's last change, which its ended (an identity transform)
    // does not repeat.
    double pinch_scale_{1.0};
    double pinch_turn_degrees_{};
    Point pinch_travel_{};
};

// One scroll snap list: a ListBox of cards under one ScrollSnap. At each
// rest of a precise scroll (a pan's ended, a momentum's end, the snap's
// glide included) it shows and logs where the list stands: the top card
// and the scroll offset in pixels, which under mandatory is always a whole
// card.
class InputAndRulesPage::SnapProbe final : public gui_forms::Component {
public:
    SnapProbe(InputAndRulesPage& page, std::string_view name, ScrollSnap snap, const std::shared_ptr<ListBox>& list,
              const std::shared_ptr<Label>& result);

private:
    void on_mouse_wheel(const MouseEventArgs& args);

    InputAndRulesPage* page_{};
    std::string name_{};
    std::shared_ptr<ListBox> list_{};
    std::shared_ptr<Label> result_{};
};

namespace {

// The names of the three flags a declaration can allow, for the refusals.
std::string refused_text(const TouchAction declared) {
    if (declared == TouchAction::automatic) {
        return "Refuses nothing of its own";
    }
    std::string text{};
    const std::array<TouchAction, 3U> flags{TouchAction::pan_x, TouchAction::pan_y, TouchAction::pinch_zoom};
    const std::array<std::string_view, 3U> names{"pan-x", "pan-y", "pinch-zoom"};
    for (std::size_t index = 0U; index < flags.size(); ++index) {
        if (has_touch_action(declared, flags[index])) {
            continue;
        }
        text += text.empty() ? "Refuses " : ", ";
        text += names[index];
    }
    if (text.empty()) {
        text = "Refuses nothing";
    }
    return text;
}

} // namespace

namespace {

// The zone's six sets, in the selector's order (manipulation: both pans
// and the pinch, as CSS's manipulation).
struct TouchSetChoice final {
    std::string_view name{};
    TouchAction set{TouchAction::automatic};
};
constexpr std::array<TouchSetChoice, 6U> touch_set_choices{{
    {"auto", TouchAction::automatic},
    {"none", TouchAction::none},
    {"pan-x", TouchAction::pan_x},
    {"pan-y", TouchAction::pan_y},
    {"pinch-zoom", TouchAction::pinch_zoom},
    {"manipulation", touch_action_all},
}};

} // namespace

InputAndRulesPage::TouchZoneProbe::TouchZoneProbe(InputAndRulesPage& page,
                                                  const std::shared_ptr<ChoiceGroup>& selector,
                                                  const std::shared_ptr<Panel>& zone,
                                                  const std::shared_ptr<Label>& content,
                                                  const std::shared_ptr<Label>& result)
    : page_(&page), zone_(zone), result_(result) {
    Panel& panel = *zone;
    // The content (a label larger than the zone) scrolls, so the zone pans
    // each axis its set allows. Pointer routing passes through the label,
    // so every contact lands on the zone itself.
    panel.auto_scroll = true;
    (*content).hit_test_transparent = true;
    panel.set_touch_action(declared_);
    std::vector<ChoiceItem> items{};
    for (std::size_t index = 0U; index < touch_set_choices.size(); ++index) {
        ChoiceItem item{};
        item.id = static_cast<std::int32_t>(index);
        item.label = std::string(touch_set_choices[index].name);
        item.accessible_name = "touch-action " + std::string(touch_set_choices[index].name);
        items.push_back(std::move(item));
    }
    ChoiceGroup& choices = *selector;
    choices.set_items(std::move(items));
    choices.selected_index = 0;
    on(choices.changed(), *this, &TouchZoneProbe::on_set_chosen);
    // Subscribing to gesture() asks the window for gestures, so a pinch
    // arrives as magnify (with its turn), not as Ctrl+wheel lines.
    on(panel.mouse_down(), *this, &TouchZoneProbe::on_mouse_down);
    on(panel.mouse_move(), *this, &TouchZoneProbe::on_mouse_move);
    on(panel.mouse_up(), *this, &TouchZoneProbe::on_mouse_up);
    on(panel.mouse_wheel(), *this, &TouchZoneProbe::on_mouse_wheel);
    on(panel.gesture(), *this, &TouchZoneProbe::on_gesture);
    on(panel.context_menu_requested(), *this, &TouchZoneProbe::on_context_requested);
    refresh();
}

// A declared property, read by the window when the next first finger
// lands: nothing is laid out for it.
void InputAndRulesPage::TouchZoneProbe::on_set_chosen(const std::int32_t index) {
    if (index < 0 || static_cast<std::size_t>(index) >= touch_set_choices.size()) {
        return;
    }
    const TouchSetChoice& choice = touch_set_choices[static_cast<std::size_t>(index)];
    name_ = std::string(choice.name);
    declared_ = choice.set;
    (*zone_).set_touch_action(declared_);
    clear();
    (*page_).log("touch-action zone now declares " + name_);
}

void InputAndRulesPage::TouchZoneProbe::clear() {
    counts_.fill(0U);
    pan_ = PanTrack{};
    pressed_pointer_ = 0U;
    dragged_ = false;
    refresh();
}

void InputAndRulesPage::TouchZoneProbe::log(const std::string& text, const std::uint32_t pointer_id,
                                              const std::uint64_t timestamp_nanoseconds) {
    std::string line = "zone (" + name_ + ") · " + text + " · " + pointer_text(pointer_id);
    (*page_).log_timed(std::move(line), timestamp_nanoseconds);
}

void InputAndRulesPage::TouchZoneProbe::on_mouse_down(const MouseEventArgs& args) {
    if (pointer_source(args.pointer_id) == PointerSource::mouse || pressed_pointer_ != 0U) {
        return;
    }
    // The touch rules press only once a contact moved, lifted or was held,
    // so a press that is not followed by an up at once is a drag.
    pressed_pointer_ = args.pointer_id;
    dragged_ = false;
    log("pressed at " + position_text(args.location), args.pointer_id, args.timestamp_nanoseconds);
}

void InputAndRulesPage::TouchZoneProbe::on_mouse_move(const MouseEventArgs& args) {
    if (args.pointer_id == pressed_pointer_ && pressed_pointer_ != 0U) {
        dragged_ = true;
    }
}

void InputAndRulesPage::TouchZoneProbe::on_mouse_up(const MouseEventArgs& args) {
    if (args.pointer_id != pressed_pointer_ || pressed_pointer_ == 0U) {
        return;
    }
    pressed_pointer_ = 0U;
    took(dragged_ ? Took::drag : Took::tap);
    log(dragged_ ? "dragged (no pan allowed here) to " + position_text(args.location)
                 : "tap ×" + std::to_string(args.clicks) + " at " + position_text(args.location),
        args.pointer_id, args.timestamp_nanoseconds);
}

void InputAndRulesPage::TouchZoneProbe::on_mouse_wheel(const MouseEventArgs& args) {
    if (args.wheel_phase == WheelPhase::none) {
        return;
    }
    const bool first_momentum = args.wheel_phase == WheelPhase::momentum && !pan_.momentum;
    const std::string text = pan_track_text(pan_, args, (*page_).log_moves_.get());
    if (args.wheel_phase == WheelPhase::ended) {
        const bool sideways = std::fabs(pan_.offset.x) > std::fabs(pan_.offset.y);
        took(sideways ? Took::pan_x : Took::pan_y);
    }
    if (first_momentum) {
        took(Took::momentum);
    }
    if (!text.empty()) {
        log(text, args.pointer_id, args.timestamp_nanoseconds);
    }
}

void InputAndRulesPage::TouchZoneProbe::on_gesture(const GestureEventArgs& args) {
    if (args.kind != GestureKind::magnify && args.kind != GestureKind::rotate) {
        return;
    }
    const bool changing = args.gesture_phase == GesturePhase::changed || args.gesture_phase == GesturePhase::momentum;
    // The began carries the whole change since the fingers landed; each
    // change after it, the change since the one before. The totals are
    // what the log shows.
    if (args.gesture_phase == GesturePhase::began) {
        pinch_scale_ = args.scale;
        pinch_turn_degrees_ = args.rotation_degrees;
        pinch_travel_ = args.translation;
    } else if (changing) {
        pinch_scale_ *= args.scale;
        pinch_turn_degrees_ += args.rotation_degrees;
        pinch_travel_ = Point{pinch_travel_.x + args.translation.x, pinch_travel_.y + args.translation.y};
    }
    std::string text = std::string(args.kind == GestureKind::rotate ? "turn " : "pinch ") +
                       std::string(gesture_phase_name(args.gesture_phase));
    const std::int64_t scale_percent = stxlib::round_to_i64_saturated(pinch_scale_ * 100.0);
    const std::int64_t turn_degrees = stxlib::round_to_i64_saturated(pinch_turn_degrees_);
    text += " · scale " + std::to_string(scale_percent) + "%";
    text += " · turn " + std::to_string(turn_degrees) + "°";
    text += " · travel " + position_text(pinch_travel_);
    if (args.gesture_phase == GesturePhase::ended || args.gesture_phase == GesturePhase::cancelled) {
        took(Took::pinch);
        if (std::fabs(pinch_turn_degrees_) >= 1.0) {
            took(Took::turn);
        }
        pinch_scale_ = 1.0;
        pinch_turn_degrees_ = 0.0;
        pinch_travel_ = Point{};
    } else if (changing && !(*page_).log_moves_.get()) {
        return;
    }
    (*page_).log_timed("zone (" + name_ + ") · " + text, args.timestamp_nanoseconds);
}

// A hold is the touch right click: counted and logged, and handled here so
// no ancestor shows a menu for it.
void InputAndRulesPage::TouchZoneProbe::on_context_requested(ContextMenuRequest& request) {
    if (request.origin == ContextRequestOrigin::keyboard) {
        return;
    }
    took(Took::hold);
    (*page_).log("zone (" + name_ + ") · hold (context request) at " + position_text(request.location));
    request.handled = true;
}

void InputAndRulesPage::TouchZoneProbe::took(const Took kind) {
    ++counts_[static_cast<std::size_t>(kind)];
    refresh();
}

// "Took pan-x 2 · pan-y 0 · momentum 1 · pinch 1 · turn 0 · tap 3 · hold 0
// · drag 0" then the set's refusals.
void InputAndRulesPage::TouchZoneProbe::refresh() {
    constexpr std::array<std::string_view, took_kinds> names{"pan-x", "pan-y", "momentum", "pinch",
                                                             "turn",  "tap",   "hold",     "drag"};
    std::string text = "Declares " + name_ + " · took";
    for (std::size_t index = 0U; index < took_kinds; ++index) {
        text += index == 0U ? " " : " · ";
        text += names[index];
        text += " " + std::to_string(counts_[index]);
    }
    text += "\n" + refused_text(declared_);
    (*result_).text = std::move(text);
}

InputAndRulesPage::PictureProbe::PictureProbe(InputAndRulesPage& page,
                                              const std::shared_ptr<DrawingSurface>& picture,
                                              std::shared_ptr<PictureView> shown,
                                              const std::shared_ptr<Label>& result)
    : page_(&page), picture_(picture), shown_(std::move(shown)), result_(result) {
    DrawingSurface& target = *picture;
    on(target.mouse_down(), *this, &PictureProbe::on_mouse_down);
    on(target.mouse_move(), *this, &PictureProbe::on_mouse_move);
    on(target.mouse_up(), *this, &PictureProbe::on_mouse_up);
    // Subscribing to gesture() asks the window for gestures, so two
    // fingers on the picture arrive as one magnify.
    on(target.gesture(), *this, &PictureProbe::on_gesture);
    on(target.context_menu_requested(), *this, &PictureProbe::on_context_requested);
    show();
}

void InputAndRulesPage::PictureProbe::on_mouse_down(const MouseEventArgs& args) {
    if (args.button != PointerButton::primary || grab_pointer_ != 0U) {
        return;
    }
    if (args.clicks >= 2U) {
        view_ = PictureView{};
        show();
        (*page_).log("picture · double tap put it back · " + pointer_text(args.pointer_id));
        return;
    }
    grab_pointer_ = args.pointer_id;
    grab_from_ = args.location;
    grab_offset_ = view_.offset;
}

void InputAndRulesPage::PictureProbe::on_mouse_move(const MouseEventArgs& args) {
    if (grab_pointer_ == 0U || args.pointer_id != grab_pointer_) {
        return;
    }
    view_.offset = Point{grab_offset_.x + args.location.x - grab_from_.x,
                         grab_offset_.y + args.location.y - grab_from_.y};
    show();
}

void InputAndRulesPage::PictureProbe::on_mouse_up(const MouseEventArgs& args) {
    if (grab_pointer_ == 0U || args.pointer_id != grab_pointer_) {
        return;
    }
    grab_pointer_ = 0U;
    const Point moved{view_.offset.x - grab_offset_.x, view_.offset.y - grab_offset_.y};
    if (moved.x != 0.0 || moved.y != 0.0) {
        (*page_).log("picture · grabbed and moved " + position_text(moved) + " · " + pointer_text(args.pointer_id));
    }
}

void InputAndRulesPage::PictureProbe::on_gesture(const GestureEventArgs& args) {
    if (args.kind != GestureKind::magnify) {
        return;
    }
    const bool moving = args.gesture_phase == GesturePhase::began || args.gesture_phase == GesturePhase::changed ||
                        args.gesture_phase == GesturePhase::momentum;
    if (moving) {
        view_.scale = std::clamp(view_.scale * args.scale, picture_minimum_scale, picture_maximum_scale);
        view_.turn_degrees += args.rotation_degrees;
        view_.offset = Point{view_.offset.x + args.translation.x, view_.offset.y + args.translation.y};
        show();
        return;
    }
    if (args.gesture_phase == GesturePhase::ended || args.gesture_phase == GesturePhase::cancelled) {
        (*page_).log_timed("picture · pinch " + std::string(gesture_phase_name(args.gesture_phase)) + " · " +
                               (*result_).text.read(),
                           args.timestamp_nanoseconds);
    }
}

// A hold on the picture is logged and handled here, so no ancestor shows a
// menu for it.
void InputAndRulesPage::PictureProbe::on_context_requested(ContextMenuRequest& request) {
    if (request.origin == ContextRequestOrigin::keyboard) {
        return;
    }
    (*page_).log("picture · hold (context request) at " + position_text(request.location));
    request.handled = true;
}

// "At 135% · turned 12° · moved 40, -8", and the picture drawn so.
void InputAndRulesPage::PictureProbe::show() {
    // The new view is state for the next paint: one repaint, no layout.
    *shown_ = view_;
    (*picture_).invalidate(Dirty::paint);
    const std::int64_t percent = stxlib::round_to_i64_saturated(view_.scale * 100.0);
    const std::int64_t degrees = stxlib::round_to_i64_saturated(view_.turn_degrees);
    std::string text = "At " + std::to_string(percent) + "% · turned " + std::to_string(degrees) + "° · moved " +
                       position_text(view_.offset);
    (*result_).text = std::move(text);
}

InputAndRulesPage::SnapProbe::SnapProbe(InputAndRulesPage& page, const std::string_view name, const ScrollSnap snap,
                                        const std::shared_ptr<ListBox>& list, const std::shared_ptr<Label>& result)
    : page_(&page), name_(name), list_(list), result_(result) {
    ListBox& cards = *list;
    for (std::size_t index = 1U; index <= 40U; ++index) {
        cards.items.insert(index - 1U, "Card " + std::to_string(index));
    }
    cards.scroll_snap = snap;
    on(cards.mouse_wheel(), *this, &SnapProbe::on_mouse_wheel);
}

// A precise scroll rests at its ended (with nothing after it) or its
// momentum's end (a fling's, or the snap's glide's). The label shows the
// last of them, which is where the list settled.
void InputAndRulesPage::SnapProbe::on_mouse_wheel(const MouseEventArgs& args) {
    const bool rest = args.wheel_phase == WheelPhase::ended || args.wheel_phase == WheelPhase::momentum_ended;
    if (!rest) {
        return;
    }
    ListBox& cards = *list_;
    const std::size_t top = cards.top_index.read();
    // The list's own scroll position (TouchDeclaration::pan_position): its
    // top row's start plus the part of a row it is scrolled past it.
    const double position = cards.touch_declaration(Point{}).pan_position.y;
    const std::int64_t scrolled = stxlib::round_to_i64_saturated(position);
    std::string text = "At rest on card " + std::to_string(top + 1U) + " · scrolled " + std::to_string(scrolled) +
                       " px";
    text += args.wheel_phase == WheelPhase::ended ? " (pan ended)" : " (momentum ended)";
    (*result_).text = text;
    (*page_).log_timed("scroll-snap " + name_ + " · " + text, args.timestamp_nanoseconds);
}

InputAndRulesPage::InputAndRulesPage(const std::shared_ptr<Surface>& body) {
    document_.initialize_component(*this);
    mount_document(body);
    target_ = document_.gallery_input_target;
    log_ = document_.gallery_input_log;
    log_count_ = document_.gallery_input_log_count;
    statistics_ = document_.gallery_input_rules_statistics;
    counters_ = document_.gallery_input_counters;
    build_context_menu();
    subscribe_target();
    build_touch_zone();
    build_snap_lists();
    on(press_.invoked(), *this, &InputAndRulesPage::on_press);
    on(clear_.invoked(), *this, &InputAndRulesPage::on_clear);
    on(copy_log_.invoked(), *this, &InputAndRulesPage::on_copy_log);
    on(rules_armed_.changed(), *this, &InputAndRulesPage::on_rules_armed);
    on(marked_.changed(), *this, &InputAndRulesPage::on_marked);
}

void InputAndRulesPage::mount_document(const std::shared_ptr<Surface>& body) {
    // The document's root is a declared boundary only: its children move
    // into the shell's page body, a design surface of the same 1000 x 660
    // size. The copy of the child list keeps the iteration valid while the
    // root shrinks.
    Control& root = *document_.gallery_input_and_rules_document;
    mount_form_children(root, *body);
}

// Copy and Paste, a separator, then Zoom, a submenu of three rows.
void InputAndRulesPage::build_context_menu() {
    std::vector<MenuItemSpec> zoom{};
    zoom.push_back(MenuItemSpec("zoom.in", MenuItemKind::command, zoom_in_));
    zoom.push_back(MenuItemSpec("zoom.out", MenuItemKind::command, zoom_out_));
    zoom.push_back(MenuItemSpec("zoom.reset", MenuItemKind::command, zoom_reset_));
    std::vector<MenuItemSpec> items{};
    items.push_back(MenuItemSpec("copy", MenuItemKind::command, copy_));
    items.push_back(MenuItemSpec("paste", MenuItemKind::command, paste_));
    items.push_back(MenuItemSpec("separator.zoom", MenuItemKind::separator));
    items.push_back(MenuItemSpec("zoom", MenuItemKind::submenu, {}, "Zoom", std::move(zoom)));
    context_menu_.set_items(std::move(items));
    on(context_menu_.item_invoked(), *this, &InputAndRulesPage::on_menu_invoked);
}

void InputAndRulesPage::subscribe_target() {
    Panel& target = *target_;
    on(target.mouse_down(), *this, &InputAndRulesPage::on_mouse_down);
    on(target.mouse_up(), *this, &InputAndRulesPage::on_mouse_up);
    on(target.mouse_move(), *this, &InputAndRulesPage::on_mouse_move);
    on(target.mouse_wheel(), *this, &InputAndRulesPage::on_mouse_wheel);
    // Subscribing to gestures makes the window ask its host for them
    // (Control::set_gesture_input): a touch pinch then arrives as magnify.
    on(target.gesture(), *this, &InputAndRulesPage::on_gesture);
    // The target's touch-action (TouchAction): a finger on it presses and
    // drags as the mouse does, so every contact shows in the log, and two
    // fingers pinch and turn it. The log beside it declares nothing: a
    // finger pans its rows and, lifted moving, flings them (the wheel's
    // momentum phases), and a tap still selects.
    target.set_touch_action(TouchAction::pinch_zoom);
    on(target.click(), *this, &InputAndRulesPage::on_click);
    on(target.mouse_click(), *this, &InputAndRulesPage::on_mouse_click);
    on(target.double_click(), *this, &InputAndRulesPage::on_double_click);
    on(target.mouse_double_click(), *this, &InputAndRulesPage::on_mouse_double_click);
    on(target.mouse_enter(), *this, &InputAndRulesPage::on_mouse_enter);
    on(target.mouse_hover(), *this, &InputAndRulesPage::on_mouse_hover);
    on(target.mouse_leave(), *this, &InputAndRulesPage::on_mouse_leave);
    on(target.mouse_capture_changed(), *this, &InputAndRulesPage::on_capture_changed);
    on(target.context_menu_requested(), *this, &InputAndRulesPage::on_context_requested);
}

void InputAndRulesPage::build_touch_zone() {
    InputAndRulesDocument<InputAndRulesPage>& document = document_;
    touch_zone_ = gui_forms::detail::make_library_shared<TouchZoneProbe>(
        *this, document.gallery_input_touch_set, document.gallery_input_touch_zone,
        document.gallery_input_touch_zone_content, document.gallery_input_touch_result);
    // The picture fills its frame, made once with the page.
    std::shared_ptr<DrawingSurface> picture = make_control<DrawingSurface>(StableId("gallery.input.touch.picture"));
    // A drawing surface passes input through and takes every contact as its
    // own pointer by default; the picture is hit and settles a manipulation.
    (*picture).hit_test_visible = true;
    (*picture).set_touch_action(TouchAction::pinch_zoom);
    (*picture).focusable = false;
    (*picture).accessible_name = "Picture to pinch, turn and drag";
    std::shared_ptr<PictureView> shown = gui_forms::detail::make_library_shared<PictureView>();
    (*picture).set_paint_callback(PicturePaint(picture, shown));
    (*picture).dock = DockStyle::fill;
    (*document.gallery_input_touch_picture_frame).add_child(picture);
    picture_ = gui_forms::detail::make_library_shared<PictureProbe>(
        *this, picture, std::move(shown), document.gallery_input_touch_picture_result);
}

void InputAndRulesPage::build_snap_lists() {
    InputAndRulesDocument<InputAndRulesPage>& document = document_;
    snap_probes_[0] = gui_forms::detail::make_library_shared<SnapProbe>(
        *this, "none", ScrollSnap::none, document.gallery_input_snap_none, document.gallery_input_snap_none_result);
    snap_probes_[1] = gui_forms::detail::make_library_shared<SnapProbe>(
        *this, "proximity", ScrollSnap::proximity, document.gallery_input_snap_proximity,
        document.gallery_input_snap_proximity_result);
    snap_probes_[2] = gui_forms::detail::make_library_shared<SnapProbe>(
        *this, "mandatory", ScrollSnap::mandatory, document.gallery_input_snap_mandatory,
        document.gallery_input_snap_mandatory_result);
}

// Puts one line at the top (newest first), drops the oldest past
// maximum_log_lines, keeps the view at the top and refreshes the count and
// the rules' statistics. Only the log's rows and the labels' text change:
// the page is never laid out again for an event.
void InputAndRulesPage::log(std::string line) {
    ++lines_logged_;
    (*log_).items.insert(0U, std::move(line));
    const std::size_t held = (*log_).items.read().size();
    if (held > maximum_log_lines) {
        (*log_).items.erase(held - 1U, 1U);
    }
    (*log_).top_index = 0U;
    (*log_count_).text = std::to_string(lines_logged_) + " events logged · " +
                           std::to_string(static_cast<std::size_t>((*log_).items.read().size())) + " shown";
    refresh_statistics();
}

// "+12.3 ms" after the line: the host time since the previous timed event
// (an event's timestamp_nanoseconds, the host's input clock).
void InputAndRulesPage::log_timed(std::string line, const std::uint64_t timestamp_nanoseconds) {
    if (previous_timestamp_ != 0U && timestamp_nanoseconds >= previous_timestamp_) {
        const double milliseconds = static_cast<double>(timestamp_nanoseconds - previous_timestamp_) / 1.0e6;
        const std::int64_t tenths = stxlib::round_to_i64_saturated(milliseconds * 10.0);
        line += " · +" + std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " ms";
    }
    if (timestamp_nanoseconds != 0U) {
        previous_timestamp_ = timestamp_nanoseconds;
    }
    log(std::move(line));
}

void InputAndRulesPage::count(const CountedKind kind, const std::uint32_t pointer_id) {
    ++kind_counts_[static_cast<std::size_t>(kind)];
    ++source_counts_[static_cast<std::size_t>(pointer_source(pointer_id))];
    refresh_counters();
}

// Keeps the touch and pen contacts pressed now: a contact's press adds it,
// its release removes it.
void InputAndRulesPage::count_press(const MouseEventArgs& args, const bool down) {
    count(down ? CountedKind::down : CountedKind::up, args.pointer_id);
    if (pointer_source(args.pointer_id) == PointerSource::mouse) {
        return;
    }
    const std::vector<std::uint32_t>::iterator found =
        std::find(pressed_contacts_.begin(), pressed_contacts_.end(), args.pointer_id);
    if (down && found == pressed_contacts_.end()) {
        pressed_contacts_.push_back(args.pointer_id);
    }
    if (!down && found != pressed_contacts_.end()) {
        pressed_contacts_.erase(found);
    }
    refresh_counters();
}

// "mouse 4 · touch 2 · pen 0 | down 2 · up 2 ... | contacts pressed now 1".
void InputAndRulesPage::refresh_counters() {
    std::string text = "mouse " + std::to_string(source_counts_[0]) + " · touch " +
                       std::to_string(source_counts_[1]) + " · pen " + std::to_string(source_counts_[2]) + " |";
    for (std::size_t index = 0U; index < counted_kinds; ++index) {
        text += " ";
        text += counted_kind_names[index];
        text += " " + std::to_string(kind_counts_[index]);
        if (index + 1U < counted_kinds) {
            text += " ·";
        }
    }
    text += " | contacts pressed now " + std::to_string(static_cast<std::size_t>(pressed_contacts_.size()));
    (*counters_).text = std::move(text);
}

void InputAndRulesPage::refresh_statistics() {
    if (ruled_window_ == nullptr || click_rule_.state() != RuleTokenState::armed) {
        (*statistics_).text = "Rules not armed";
        return;
    }
    const RuleSetStatistics statistics = (*ruled_window_).rules().statistics();
    (*statistics_).text = "Occurrences " + std::to_string(statistics.occurrences) + " · fired " +
                            std::to_string(statistics.fired) + " · consumed " +
                            std::to_string(statistics.consumed);
}

// The rules need the window, which the page reaches through its target
// once the Gallery is shown. Unattached, nothing is armed and the log
// says so; the box is left as the user set it (writing the Value from its
// own change would re-enter its subscribers), so clearing and checking it
// again arms the rules.
void InputAndRulesPage::arm_rules() {
    Window* const window = (*target_).attached_window();
    if (window == nullptr) {
        log("Rules not armed: the page is not in a window");
        return;
    }
    RuleSet& rules = (*window).rules();

    Rule consume_click{};
    consume_click.trigger = trigger::click(*document_.gallery_input_press);
    consume_click.conditions.push_back(condition::modifiers(Modifier::shift));
    consume_click.conditions.push_back(condition::is_true(consume_shift_clicks_));
    consume_click.actions.push_back(action(*this, &InputAndRulesPage::rule_consumed_click));
    consume_click.consume = true;
    const RuleAddResult click_added = rules.add(consume_click);

    Rule mark{};
    mark.trigger = trigger::key_pressed(PhysicalKey::h);
    mark.conditions.push_back(condition::hovering(*target_));
    mark.actions.push_back(builtin::toggle(marked_));
    mark.actions.push_back(action(*this, &InputAndRulesPage::rule_toggled_mark));
    mark.consume = true;
    const RuleAddResult mark_added = rules.add(mark);

    Rule double_click{};
    double_click.trigger = trigger::mouse_double_click(*target_);
    double_click.actions.push_back(action(*this, &InputAndRulesPage::rule_saw_double_click));
    const RuleAddResult double_click_added = rules.add(double_click);

    click_rule_ = click_added.token;
    mark_rule_ = mark_added.token;
    double_click_rule_ = double_click_added.token;
    ruled_window_ = window;
    log("Rules armed: Shift+click consumed, H over the target, double-click noted");
}

void InputAndRulesPage::disarm_rules() {
    click_rule_.revoke();
    mark_rule_.revoke();
    double_click_rule_.revoke();
    ruled_window_ = nullptr;
    log("Rules revoked");
}

void InputAndRulesPage::on_mouse_down(const MouseEventArgs& args) {
    count_press(args, true);
    log_timed(mouse_line("MouseDown", args), args.timestamp_nanoseconds);
}

void InputAndRulesPage::on_mouse_up(const MouseEventArgs& args) {
    count_press(args, false);
    log_timed(mouse_line("MouseUp", args), args.timestamp_nanoseconds);
}

void InputAndRulesPage::on_mouse_move(const MouseEventArgs& args) {
    count(CountedKind::move, args.pointer_id);
    if (log_moves_.get()) {
        log_timed(mouse_line("MouseMove", args), args.timestamp_nanoseconds);
    }
}

// A wheel with a phase (a precise device's or two fingers' pan) logs its
// began, ended and momentum's end (a fling's included) always; the rest
// only while moves are logged.
void InputAndRulesPage::on_mouse_wheel(const MouseEventArgs& args) {
    count(CountedKind::wheel, args.pointer_id);
    const bool first_momentum = args.wheel_phase == WheelPhase::momentum && !target_pan_.momentum;
    const std::string pan = pan_track_text(target_pan_, args, log_moves_.get());
    const bool edge = args.wheel_phase == WheelPhase::began || args.wheel_phase == WheelPhase::ended ||
                      args.wheel_phase == WheelPhase::cancelled || args.wheel_phase == WheelPhase::momentum_ended ||
                      first_momentum;
    if (!log_moves_.get() && !edge) {
        return;
    }
    std::string line = mouse_line("MouseWheel", args);
    line += " · delta " + position_text(args.wheel_delta);
    line += args.wheel_unit == WheelDeltaUnit::pixels ? " px" : " lines";
    if (!pan.empty()) {
        line += " · ";
        line += pan;
    } else {
        const std::string_view phase = wheel_phase_name(args.wheel_phase);
        if (!phase.empty()) {
            line += " · ";
            line += phase;
        }
    }
    log_timed(std::move(line), args.timestamp_nanoseconds);
}

// A gesture (a touchpad's or two fingers' pinch, a trackpad's rotate,
// smart zoom or swipe): its began and ended always, its changes while
// moves are logged.
void InputAndRulesPage::on_gesture(const GestureEventArgs& args) {
    CountedKind kind = CountedKind::pinch;
    switch (args.kind) {
    case GestureKind::rotate: kind = CountedKind::rotate; break;
    case GestureKind::smart_magnify: kind = CountedKind::smart_zoom; break;
    case GestureKind::swipe: kind = CountedKind::swipe; break;
    case GestureKind::magnify: kind = CountedKind::pinch; break;
    default: kind = CountedKind::pinch; break;
    }
    count(kind, 1U);
    const bool changing = args.gesture_phase == GesturePhase::changed || args.gesture_phase == GesturePhase::momentum;
    if (changing && !log_moves_.get()) {
        return;
    }
    std::string line(gesture_kind_name(args.kind));
    line += " · ";
    line += gesture_phase_name(args.gesture_phase);
    line += " at " + position_text(args.location);
    const std::int64_t percent = stxlib::round_to_i64_saturated(args.scale * 100.0);
    line += " · scale " + std::to_string(percent) + "%";
    if (args.rotation_degrees != 0.0) {
        const std::int64_t turn_degrees = stxlib::round_to_i64_saturated(args.rotation_degrees);
        line += " · turn " + std::to_string(turn_degrees) + "°";
    }
    line += " · travel " + position_text(args.translation);
    log_timed(std::move(line), args.timestamp_nanoseconds);
}

void InputAndRulesPage::on_mouse_click(const MouseEventArgs& args) {
    count(CountedKind::click, args.pointer_id);
    log_timed(mouse_line("MouseClick", args), args.timestamp_nanoseconds);
}

void InputAndRulesPage::on_mouse_double_click(const MouseEventArgs& args) {
    count(CountedKind::double_click, args.pointer_id);
    log_timed(mouse_line("MouseDoubleClick", args), args.timestamp_nanoseconds);
}

void InputAndRulesPage::on_click() { log("Click"); }
void InputAndRulesPage::on_double_click() { log("DoubleClick"); }
void InputAndRulesPage::on_mouse_enter() { log("MouseEnter"); }

void InputAndRulesPage::on_mouse_hover() {
    count(CountedKind::hover, 1U);
    log("MouseHover");
}
void InputAndRulesPage::on_mouse_leave() { log("MouseLeave"); }
void InputAndRulesPage::on_capture_changed() { log("MouseCaptureChanged"); }

// Shows the page's menu where the request asks: at the pointer for a
// pointer request, at the target's top left for a keyboard one (the
// request's own window position). The request is handled, so the target's
// ancestors are not offered it.
void InputAndRulesPage::on_context_requested(ContextMenuRequest& request) {
    const bool keyboard = request.origin == ContextRequestOrigin::keyboard;
    count(CountedKind::context, 1U);
    std::string line = keyboard ? "ContextMenuRequested · keyboard" : "ContextMenuRequested · pointer";
    line += " at " + position_text(request.location);
    log(std::move(line));
    const MenuOpenMode mode = keyboard ? MenuOpenMode::keyboard : MenuOpenMode::pointer;
    context_menu_.show(target_, request.window_position, mode);
    request.handled = true;
}

void InputAndRulesPage::on_menu_invoked(const MenuItemInvocation& invocation) {
    log("Menu row " + invocation.item_id + " invoked");
}

void InputAndRulesPage::on_press() {
    ++presses_;
    log("The button's command ran (" + std::to_string(presses_) + ")");
}

void InputAndRulesPage::on_clear() {
    (*log_).items.clear();
    lines_logged_ = 0U;
    kind_counts_.fill(0U);
    source_counts_.fill(0U);
    previous_timestamp_ = 0U;
    pressed_contacts_.clear();
    target_pan_ = PanTrack{};
    (*touch_zone_).clear();
    (*log_count_).text = "No events yet";
    (*counters_).text = "No events yet";
    refresh_statistics();
}

// The log as text, newest first, then the counters, on the clipboard, so
// a hand test's results are sent back without retyping.
void InputAndRulesPage::on_copy_log() {
    Window* const window = (*target_).attached_window();
    HostServices* const services = window != nullptr ? (*window).host_services() : nullptr;
    if (services == nullptr) {
        log("Copy: no host clipboard here");
        return;
    }
    std::string text = (*counters_).text.read() + "\n";
    for (const std::string& line : (*log_).items.read()) {
        text += line;
        text += "\n";
    }
    const HostServiceStatus status = (*services).write_clipboard_text(text);
    log(status.accepted() ? "Copied the log to the clipboard"
                          : std::string("Copy failed · ") + host_service_error_name(status.error));
}

void InputAndRulesPage::on_rules_armed(const bool armed) {
    const bool already = click_rule_.state() == RuleTokenState::armed;
    if (armed && !already) {
        arm_rules();
    } else if (!armed && already) {
        disarm_rules();
    }
}

void InputAndRulesPage::on_marked(const bool marked) {
    log(marked ? "Marked is now checked" : "Marked is now cleared");
}

void InputAndRulesPage::rule_consumed_click(InputAndRulesPage& page, const RuleFiring& firing) {
    static_cast<void>(firing);
    page.log("Rule 1 consumed a Shift+click: the button's command did not run");
}

void InputAndRulesPage::rule_toggled_mark(InputAndRulesPage& page, const RuleFiring& firing) {
    static_cast<void>(firing);
    page.log("Rule 2: H over the target toggled Marked");
}

void InputAndRulesPage::rule_saw_double_click(InputAndRulesPage& page, const RuleFiring& firing) {
    std::string line = "Rule 3 saw MouseDoubleClick before the subscribers";
    if (firing.mouse != nullptr) {
        line += " ×" + std::to_string((*firing.mouse).clicks);
    }
    page.log(std::move(line));
}

void add_input_and_rules(const std::shared_ptr<Surface>& page,
                         const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<InputAndRulesPage>(page));
}

} // namespace gui_forms::gallery::pages
