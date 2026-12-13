#include "pages.hpp"
#include "gui_forms/components/context_menu/context_menu.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/events/gesture_events/gesture_events.hpp"
#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/rules/rule_set/rule_set.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "input-and-rules_form.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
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
    const long x = std::lround(point.x);
    const long y = std::lround(point.y);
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

    void mount_document(const std::shared_ptr<Surface>& body);
    void build_context_menu();
    void subscribe_target();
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
};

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
                           std::to_string((*log_).items.read().size()) + " shown";
    refresh_statistics();
}

// "+12.3 ms" after the line: the host time since the previous timed event
// (an event's timestamp_nanoseconds, the host's input clock).
void InputAndRulesPage::log_timed(std::string line, const std::uint64_t timestamp_nanoseconds) {
    if (previous_timestamp_ != 0U && timestamp_nanoseconds >= previous_timestamp_) {
        const double milliseconds = static_cast<double>(timestamp_nanoseconds - previous_timestamp_) / 1.0e6;
        const long tenths = std::lround(milliseconds * 10.0);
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
    text += " | contacts pressed now " + std::to_string(pressed_contacts_.size());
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
    const bool edge = args.wheel_phase == WheelPhase::began || args.wheel_phase == WheelPhase::ended ||
                      args.wheel_phase == WheelPhase::cancelled || args.wheel_phase == WheelPhase::momentum_ended;
    if (!log_moves_.get() && !edge) {
        return;
    }
    std::string line = mouse_line("MouseWheel", args);
    line += " · delta " + position_text(args.wheel_delta);
    line += args.wheel_unit == WheelDeltaUnit::pixels ? " px" : " lines";
    const std::string_view phase = wheel_phase_name(args.wheel_phase);
    if (!phase.empty()) {
        line += " · ";
        line += phase;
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
    const long percent = std::lround(args.scale * 100.0);
    line += " · scale " + std::to_string(percent) + "%";
    if (args.rotation_degrees != 0.0) {
        line += " · turn " + std::to_string(std::lround(args.rotation_degrees)) + "°";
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
