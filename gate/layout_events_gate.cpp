// Gate class: an event lays nothing out unless it changes structure.
//
// The retained-mode rule: a window lays out on change, never per event. A
// pointer move, a wheel turn or a key that changes no structure (hover, a
// focus move, a key a control ignores) runs no measure or arrange pass; a
// property that changes a control's size runs exactly one of each, however
// many writes went into it before the window settled. Pocket Reference hung
// from an imperative relayout on every event; a stock control that
// invalidates its layout from an input handler is the same fault inside
// GUI.Forms, and every app that pins this tree would inherit it.
//
// The scene is one panel of stock controls (Button, CheckBox, TextBox and an
// auto-sized Label). Each phase starts from a settled window with its
// activity metrics reset, and settles after every event (lay out, paint the
// damage), so a pass any event asked for is counted.
//
// The negative control is the same script over the same scene with one
// control added that invalidates its layout from its pointer and key
// handlers: the check must count passes for each kind of event.
//
// Gate class 2: a composite's rules hear every event they name, on itself
// and on its children. A `.control` rule's trigger names `self` or a
// `@child`; the checker admits every pointer and focus trigger on both,
// and `activated` on both. Each must fire: before the fix, a pointer or
// focus trigger on a child, and `activated(self)`, compiled and never
// fired, and a geometry function given a child read an empty box. The
// probe counts each trigger on itself and on child `go` in a property of
// its own, then presses, turns the wheel over and focuses each in turn.
// Its negative controls: child `idle` hears nothing and its counters stay
// 0, and a part boxed on the region is not the part boxed on `go`. The
// probe is also `tab-stop="no"`, which a self focus target once lost.
//
// Gate class 3: what a composite document declares runs. Each language
// limit fixed on 2026-12-29 was a feature the checker admitted and the
// run time left out; the probe exercises one of each kind: an expression
// function (`at-fraction`), an alias of the composite's own property, a
// write to a property of the base (`causes-validation`), a trigger on an
// interaction of a child's type (`committed(@field)`), roving focus
// (`roving="arrows"`) and the activation setting (`two-click`). Its
// negative controls: a rule on an interaction that never happens
// (`cancelled(@field)`) stays at 0, a single click does not activate a
// two-click composite, and a shifted arrow does not rove.
//
// Gate class 4: a composite's converters exist before its children. A
// child binding that names a converter writes the child through it from
// the first write; a make without that converter is refused, naming it.
// Its negative control: a binding that names none keeps the standard
// conversion. A composite made as a child of another is made with its
// parent's converters, so its bindings resolve the same way, and a parent
// made without the name the nested one needs is refused, naming it.

// Gate class 5: a handler that destroys or changes its caller (audit
// 2026-12-20, the CALLER group). Code after a call-out reaches its object
// only through the survival token (detail::Survival), and a position held
// across the call-out is an identity, looked up again. The token: a
// control dropped by the code it ran is unreachable through it, and one
// the code kept is reached (the kept call is the negative control: a token
// that never reached would fail it). The control: TreeView expands its
// active node from a key, and the expansion's handler either does
// nothing, replaces the model so the node moves to another row, or takes
// the view out of its window. The node keeps the selection wherever it
// moved; the old row's item is never selected in its place (the position a
// stale index would pick, checked first to differ). A key reaches the view
// through its window's route, which holds the view for the delivery, so
// through public calls a handler can detach the view but not destroy it
// under its own key: the view destroyed inside its own key, with the key
// given to it directly, is gui_forms_tests' (collection_controls_tests,
// test_tree_destroyed_by_its_expansion_handler). The same class
// is hunted over the other callers the audit found:
// - a window whose closing handler destroys it: the close ends there, is
//   reported refused, and no second close runs (the session refuses the
//   host's closed event as after shutdown); the control is a handler that
//   keeps the window, whose close is authorized;
// - a docked tool strip whose focus move runs a losing control that
//   reorders the strip or drops it: the strip focuses the item it was
//   asked for, never the one now at its old position (checked first to
//   differ);
// - a model changed mid-drag: a row-resize drag on a DataGridView whose
//   rows gain one above the dragged row resizes the dragged row, not the
//   row now at its old position (checked first to differ), which keeps
//   its height;
// - a window destroyed and another made, at the same address where the
//   allocator gives it back: the old window's lifetime observer (the key
//   the session, style and help caches now hold) reads it gone and never
//   names the new one, while its raw address may (the negative control,
//   reported when the address came back);
// - kept text: one label's text changed to another of the same length is
//   drawn as a fresh label draws that text, and two such texts draw
//   differently (the negative control for the comparison). Hash collisions
//   of std::hash cannot be made on demand, so the class is hunted through
//   the partial key the hash completed (font and length);
// - a kept clip mask: a control whose rounded clip is re-recorded in place
//   (the same payload slot, map and area) with another radius draws as a
//   fresh control with that radius; the two radii checked first to draw
//   differently, so a mask shared between them would be seen.

// Gate class 6: every stock control type answers its own anatomy name. A
// theme rule names a control type, and the subject and every ancestor
// compound are matched against anatomy().control_id. A class that does not
// override anatomy() publishes its base's record ("control", "panel",
// "range_control"), and no selector naming the type reaches it: GUI.Theme's
// `help-book-viewer help-book::part(paper)` never matched for that reason
// (2026-12-30), nor did any rule naming eight other types. The stock
// specimen catalog has one row per control type of the control schema, so
// its walk covers every type; each row's subject must answer the row's id.
// The negative control is a Panel subclass without an anatomy of its own:
// it answers "panel", and the check tells that apart from its own name.

#include <gui_forms/binding/form_binding/form_binding.hpp>
#include <gui_forms/composites/composite_control/composite_control.hpp>
#include <gui_forms/controls/button.hpp>
#include <gui_forms/controls/check_box.hpp>
#include <gui_forms/controls/label.hpp>
#include <gui_forms/controls/panel.hpp>
#include <gui_forms/controls/stock_specimens.hpp>
#include <gui_forms/controls/text_box.hpp>
#include <gui_forms/capture/offscreen_raster/offscreen_raster.hpp>
#include <gui_forms/controls/data_grid_view.hpp>
#include <gui_forms/controls/tool_strip.hpp>
#include <gui_forms/controls/tree_view.hpp>
#include <gui_forms/host/session/host_session.hpp>
#include <gui_forms/event/call_out/call_out.hpp>
#include <gui_forms/events/input_events/input_events.hpp>
#include <gui_forms/events/key_events/key_events.hpp>
#include <gui_forms/events/mouse_events/mouse_events.hpp>
#include <gui_forms/dirty.hpp>
#include <gui_forms/window.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace gui_forms;

void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

class NullPainter final : public Painter {
public:
    void save() override {}
    void restore() override {}
    void translate(Point) override {}
    void clip_rect(Rect) override {}
    void fill_rect(Rect, Color) override {}
    void stroke_rect(Rect, Color, double) override {}
    void draw_line(Point, Point, Color, double) override {}
    void draw_text_utf8(Point, std::string_view, FontSpec, Color) override {}
    void draw_image(ImageId, Rect, double) override {}
};

// The fault, on purpose: a control that asks for a layout from every
// pointer move, wheel turn and key it receives. It overrides the target
// phase (on_mouse_move, on_mouse_wheel, on_key_down, on_key_up), which is
// where the window delivers an event to the control under the pointer or
// holding the focus; the bubble route (on_pointer_bubble, on_key_bubble)
// runs on the target's ancestors only, so an offender there never hears
// its own events. It counts what it received, so the check can tell a
// missed delivery from a pass.
class RelayoutPerEvent final : public Control {
public:
    explicit RelayoutPerEvent(StableId stable_id) : Control(std::move(stable_id)) {
        focusable = true;
    }

    std::uint32_t moves_received{};
    std::uint32_t wheels_received{};
    std::uint32_t key_downs_received{};

protected:
    void on_mouse_move(MouseEventArgs& arguments) override {
        ++moves_received;
        invalidate(Dirty::measure | Dirty::arrange);
        Control::on_mouse_move(arguments);
    }

    void on_mouse_wheel(MouseEventArgs& arguments) override {
        ++wheels_received;
        invalidate(Dirty::measure | Dirty::arrange);
        Control::on_mouse_wheel(arguments);
    }

    void on_key_down(KeyEventArgs& arguments) override {
        Control::on_key_down(arguments);
        ++key_downs_received;
        invalidate(Dirty::measure | Dirty::arrange);
    }

    void on_key_up(KeyEventArgs& arguments) override {
        Control::on_key_up(arguments);
        invalidate(Dirty::measure | Dirty::arrange);
    }
};

struct Scene {
    std::shared_ptr<Panel> root{};
    std::shared_ptr<Button> button{};
    std::shared_ptr<CheckBox> check{};
    std::shared_ptr<TextBox> text{};
    std::shared_ptr<Label> label{};
    std::shared_ptr<RelayoutPerEvent> offender{};
    std::unique_ptr<Window> window{};
    std::vector<Control::Ptr> targets{};
};

// The passes one phase ran.
struct Passes {
    std::uint64_t measures{};
    std::uint64_t arranges{};
};

std::string passes_text(const Passes& passes) {
    return std::to_string(passes.measures) + " measure, " + std::to_string(passes.arranges) + " arrange";
}

bool laid_nothing_out(const Passes& passes) {
    return passes.measures == 0U && passes.arranges == 0U;
}

bool laid_out_once(const Passes& passes) {
    return passes.measures == 1U && passes.arranges == 1U;
}

bool laid_something_out(const Passes& passes) {
    return passes.measures > 0U || passes.arranges > 0U;
}

void settle(Window& window) {
    NullPainter painter{};
    window.perform_layout();
    const DamageRegion damage = window.take_damage();
    if (!damage.empty()) {
        static_cast<void>(window.paint(painter, damage.bounds()));
    }
}

Scene make_scene(const bool with_offender) {
    Scene scene{};
    scene.root = make_control<Panel>(StableId("gate.layout.root"));
    scene.button = make_control<Button>(StableId("gate.layout.button"), "Apply");
    (*scene.button).set_requested_bounds(Rect{10.0, 10.0, 100.0, 30.0});
    scene.check = make_control<CheckBox>(StableId("gate.layout.check"), "Keep");
    (*scene.check).set_requested_bounds(Rect{10.0, 50.0, 140.0, 24.0});
    scene.text = make_control<TextBox>(StableId("gate.layout.text"), "some text");
    (*scene.text).set_requested_bounds(Rect{10.0, 84.0, 200.0, 28.0});
    scene.label = make_control<Label>(StableId("gate.layout.label"), "Ready");
    (*scene.label).set_requested_bounds(Rect{10.0, 122.0, 120.0, 24.0});
    (*scene.label).auto_size = true;
    (*scene.root).add_child(scene.button);
    (*scene.root).add_child(scene.check);
    (*scene.root).add_child(scene.text);
    (*scene.root).add_child(scene.label);
    scene.targets.push_back(scene.button);
    scene.targets.push_back(scene.check);
    scene.targets.push_back(scene.text);
    scene.targets.push_back(scene.label);
    if (with_offender) {
        scene.offender = make_control<RelayoutPerEvent>(StableId("gate.layout.offender"));
        (*scene.offender).set_requested_bounds(Rect{10.0, 156.0, 120.0, 30.0});
        (*scene.root).add_child(scene.offender);
        scene.targets.push_back(scene.offender);
    }
    scene.window = std::make_unique<Window>(scene.root, Size{320.0, 200.0});
    settle(*scene.window);
    return scene;
}

Point centre_of(const Control& control) {
    const Rect bounds = control.absolute_bounds();
    return Point{bounds.x + bounds.width / 2.0, bounds.y + bounds.height / 2.0};
}

void begin_phase(Window& window) {
    settle(window);
    window.reset_activity_metrics();
}

Passes end_phase(Window& window) {
    const MetricsSnapshot metrics = window.metrics_snapshot();
    Passes passes{};
    passes.measures = metrics.measure_passes;
    passes.arranges = metrics.arrange_passes;
    return passes;
}

void send_pointer(Window& window, const PointerAction action, const Point position) {
    PointerEvent event{};
    event.action = action;
    event.position = position;
    event.pointer_id = 1U;
    if (action == PointerAction::wheel) {
        event.wheel_delta = Point{0.0, -1.0};
    }
    static_cast<void>(window.dispatch_pointer(event));
    settle(window);
}

void send_key(Window& window, const std::uint32_t key, const Modifier modifiers) {
    static_cast<void>(window.dispatch_key(KeyEvent{KeyAction::down, key, modifiers}));
    settle(window);
    static_cast<void>(window.dispatch_key(KeyEvent{KeyAction::up, key, modifiers}));
    settle(window);
}

// The pointer crosses every control and moves within each.
Passes pointer_phase(Scene& scene) {
    Window& window = *scene.window;
    begin_phase(window);
    for (const Control::Ptr& target : scene.targets) {
        const Point centre = centre_of(*target);
        send_pointer(window, PointerAction::move, centre);
        send_pointer(window, PointerAction::move, Point{centre.x + 3.0, centre.y + 1.0});
    }
    send_pointer(window, PointerAction::move, Point{300.0, 190.0});
    return end_phase(window);
}

// One wheel turn over every control; none of them has anything to scroll.
Passes wheel_phase(Scene& scene) {
    Window& window = *scene.window;
    begin_phase(window);
    for (const Control::Ptr& target : scene.targets) {
        send_pointer(window, PointerAction::wheel, centre_of(*target));
    }
    return end_phase(window);
}

// Keys that change no structure: a modifier alone, an arrow on a control
// that has no use for it, and Tab, which moves the focus (paint only).
Passes key_phase(Scene& scene) {
    Window& window = *scene.window;
    Control::Ptr first = scene.button;
    if (scene.offender) {
        first = scene.offender;
    }
    static_cast<void>(window.request_focus(first));
    begin_phase(window);
    send_key(window, PhysicalKey::left_shift, Modifier::none);
    send_key(window, PhysicalKey::down, Modifier::none);
    send_key(window, PhysicalKey::tab, Modifier::none);
    send_key(window, PhysicalKey::tab, Modifier::none);
    return end_phase(window);
}

// One write that changes the auto-sized label's size.
Passes property_phase(Scene& scene) {
    Window& window = *scene.window;
    begin_phase(window);
    (*scene.label).text = "Ready to apply every change";
    settle(window);
    return end_phase(window);
}

// Three such writes before the window settles: still one pass.
Passes writes_phase(Scene& scene) {
    Window& window = *scene.window;
    begin_phase(window);
    (*scene.label).text = "One";
    (*scene.label).text = "One and two";
    (*scene.label).text = "One, two and three writes";
    settle(window);
    return end_phase(window);
}

void test_events_lay_nothing_out() {
    Scene scene = make_scene(false);
    const Passes pointer = pointer_phase(scene);
    require(laid_nothing_out(pointer), "pointer moves over stock controls ran " + passes_text(pointer));
    const Passes wheel = wheel_phase(scene);
    require(laid_nothing_out(wheel), "wheel turns over stock controls ran " + passes_text(wheel));
    const Passes keys = key_phase(scene);
    require(laid_nothing_out(keys), "keys that change no structure ran " + passes_text(keys));
}

void test_a_change_lays_out_once() {
    Scene scene = make_scene(false);
    const Passes property = property_phase(scene);
    require(laid_out_once(property), "a size-changing property ran " + passes_text(property) + ", not 1 and 1");
    const Passes writes = writes_phase(scene);
    require(laid_out_once(writes), "three writes before one settle ran " + passes_text(writes) + ", not 1 and 1");
}

// The negative control: the same script must count the offender's passes.
// Each phase first checks that the offender received the events the
// script aims at it (two moves inside it, one wheel turn over it, and the
// Shift and Down keys while it holds the focus), so a missed delivery
// fails here and can never pass for a check that found nothing.
void test_the_check_finds_a_relayout_per_event() {
    Scene scene = make_scene(true);
    const RelayoutPerEvent& offender = *scene.offender;
    const Passes pointer = pointer_phase(scene);
    require(offender.moves_received == 2U,
            "the offender received " + std::to_string(offender.moves_received) + " pointer moves, not 2");
    require(laid_something_out(pointer), "the check missed a control that lays out per pointer move");
    const Passes wheel = wheel_phase(scene);
    require(offender.wheels_received == 1U,
            "the offender received " + std::to_string(offender.wheels_received) + " wheel turns, not 1");
    require(laid_something_out(wheel), "the check missed a control that lays out per wheel turn");
    const Passes keys = key_phase(scene);
    require(offender.key_downs_received >= 2U,
            "the offender received " + std::to_string(offender.key_downs_received) + " key downs, not 2 or more");
    require(laid_something_out(keys), "the check missed a control that lays out per key");
}

// --- Gate class 2: a composite's triggers ----------------------------------

// The triggers a rule may name, each counted on `self` and on `@go` (and
// on `@idle`, which no event reaches) in a property `<trigger><subject>`.
constexpr std::array<std::string_view, 7> probe_triggers{
    "click", "mouse-down", "mouse-up", "mouse-wheel", "activated", "focus-gained", "focus-lost",
};
constexpr std::array<std::string_view, 3> probe_subjects{"self", "go", "idle"};

// A property name for one trigger on one subject: letters only, so its
// registered spelling is the same.
std::string counter_name(const std::string_view trigger, const std::string_view subject) {
    std::string name{};
    for (const char character : trigger) {
        if (character != '-') {
            name.push_back(character);
        }
    }
    name.append(subject);
    return name;
}

std::string probe_document() {
    std::string text = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                       "<control xmlns=\"urn:gui-forms:control:1\" name=\"trigger-probe\" version=\"1.0\" "
                       "base=\"user-control\" family=\"panel\">\n";
    for (const std::string_view trigger : probe_triggers) {
        for (const std::string_view subject : probe_subjects) {
            text += "  <property name=\"" + counter_name(trigger, subject) + "\" kind=\"number\" default=\"0\"/>\n";
        }
    }
    text += "  <part name=\"over-go\" role=\"label\" box=\"inset(@go, 0)\"/>\n"
            "  <part name=\"whole\" role=\"label\" box=\"inset(region, 0)\"/>\n"
            "  <children>\n"
            "    <button id=\"@go\" text=\"Go\" bounds=\"100 10 80 30\"/>\n"
            "    <button id=\"@idle\" text=\"Idle\" bounds=\"100 50 80 30\"/>\n"
            "  </children>\n"
            "  <semantics role=\"group\" name=\"property(accessible-name)\" children=\"exposed\"/>\n"
            "  <focus target=\"self\" tab-stop=\"no\" visible-cue=\"part(whole)\"/>\n";
    for (const std::string_view trigger : probe_triggers) {
        for (const std::string_view subject : probe_subjects) {
            const std::string target = subject == "self" ? std::string("self") : "@" + std::string(subject);
            text += "  <on trigger=\"" + std::string(trigger) + "(" + target + ")\"><step property=\"" +
                    counter_name(trigger, subject) + "\" by=\"1\"/></on>\n";
        }
    }
    text += "</control>\n";
    return text;
}

double counter(const CompositeControl& probe, const std::string& name) {
    const std::optional<BindingValue> value = probe.property_value(name);
    if (!value) {
        throw std::runtime_error("the probe has no property " + name);
    }
    const double* const held = std::get_if<double>(&*value);
    if (held == nullptr) {
        throw std::runtime_error("the probe's property " + name + " is not a number");
    }
    return *held;
}

void press(Window& window, const Point position) {
    PointerEvent down{};
    down.action = PointerAction::down;
    down.button = PointerButton::primary;
    down.position = position;
    down.pointer_id = 1U;
    static_cast<void>(window.dispatch_pointer(down));
    PointerEvent up = down;
    up.action = PointerAction::up;
    static_cast<void>(window.dispatch_pointer(up));
    settle(window);
}

void test_composite_triggers_fire_on_self_and_children() {
    constexpr std::array<CompositeChildType, 1> child_types{composite_child_type<Button>("button")};
    const std::string document = probe_document();
    const CompositeLoadResult loaded = load_composite_definition("trigger-probe.control", document, child_types);
    std::string refusals{};
    for (const std::string& line : loaded.diagnostics) {
        refusals += "\n  " + line;
    }
    require(static_cast<bool>(loaded), "the trigger probe loads" + refusals);
    const std::shared_ptr<CompositeControl> probe =
        make_control<CompositeControl>(StableId("gate.trigger-probe"), loaded.definition);
    (*probe).set_requested_bounds(Rect{0.0, 0.0, 200.0, 100.0});
    Window window(probe, Size{200.0, 100.0});
    settle(window);
    const Control::Ptr go = (*probe).child("go");
    require(go != nullptr, "the probe has its child go");
    // `tab-stop="no"` on a self focus target: focusable, skipped by Tab.
    require((*probe).focusable.read() && !(*probe).tab_stop.read(), "the probe is focusable and no tab stop");

    const Point on_self{20.0, 20.0};
    const Point on_go = centre_of(*go);
    press(window, on_self);
    press(window, on_go);
    send_pointer(window, PointerAction::wheel, on_self);
    send_pointer(window, PointerAction::wheel, on_go);
    static_cast<void>(window.request_focus(probe));
    settle(window);
    static_cast<void>(window.request_focus(go));
    settle(window);
    static_cast<void>(window.request_focus(probe));
    settle(window);

    std::string silent{};
    std::string heard_idle{};
    for (const std::string_view trigger : probe_triggers) {
        for (const std::string_view subject : probe_subjects) {
            const std::string name = counter_name(trigger, subject);
            const double count = counter(*probe, name);
            const bool idle = subject == "idle";
            if (!idle && count < 1.0) {
                silent += " " + std::string(trigger) + "(" + std::string(subject) + ")";
            }
            if (idle && count != 0.0) {
                heard_idle += " " + std::string(trigger) + "(@idle)";
            }
        }
    }
    require(silent.empty(), "rules that never fired:" + silent);
    // Negative control: the counters count only what happened.
    require(heard_idle.empty(), "rules fired for a child no event reached:" + heard_idle);

    // A geometry function over a child reads the child's box, in the
    // composite's coordinates.
    const Rect over_go = (*probe).part_bounds("over-go");
    const Rect go_box = (*go).arranged_bounds();
    require(over_go.width > 0.0 && over_go == go_box, "a part boxed on @go has go's box");
    // Negative control: a part boxed on the region is another box.
    require(!((*probe).part_bounds("whole") == go_box), "the part check tells the region from the child");
}

// --- Gate class 3: a composite's declared features run ---------------------

std::string language_probe_document() {
    std::string text = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                       "<control xmlns=\"urn:gui-forms:control:1\" name=\"language-probe\" version=\"1.0\" "
                       "base=\"user-control\" family=\"panel\">\n"
                       "  <property name=\"low\" kind=\"number\" default=\"0\"/>\n"
                       "  <property name=\"high\" kind=\"number\" default=\"200\"/>\n"
                       "  <property name=\"level\" kind=\"number\" default=\"50\" range=\"low high\"/>\n"
                       "  <property name=\"echo\" alias=\"level\"/>\n"
                       "  <property name=\"share\" kind=\"number\" default=\"0\"/>\n"
                       "  <property name=\"commits\" kind=\"number\" default=\"0\"/>\n"
                       "  <property name=\"cancels\" kind=\"number\" default=\"0\"/>\n"
                       "  <property name=\"activations\" kind=\"number\" default=\"0\"/>\n"
                       "  <children>\n"
                       "    <text-box id=\"@field\" text=\"x\" bounds=\"100 10 80 24\"/>\n"
                       "    <button id=\"@go\" text=\"Go\" bounds=\"100 40 80 30\"/>\n"
                       "    <button id=\"@next\" text=\"Next\" bounds=\"100 74 80 30\"/>\n"
                       "  </children>\n"
                       "  <semantics from=\"child(@go)\"/>\n"
                       "  <focus target=\"child(@go)\" roving=\"arrows\" activation=\"two-click\"/>\n"
                       "  <on trigger=\"click(@go)\"><set property=\"share\" to=\"at-fraction(level)\"/>"
                       "<toggle property=\"causes-validation\"/></on>\n"
                       "  <on trigger=\"committed(@field)\"><step property=\"commits\" by=\"1\"/></on>\n"
                       "  <on trigger=\"cancelled(@field)\"><step property=\"cancels\" by=\"1\"/></on>\n"
                       "  <on trigger=\"activated(self)\"><step property=\"activations\" by=\"1\"/></on>\n"
                       "</control>\n";
    return text;
}

void click_count_press(Window& window, const Point position, const std::uint32_t clicks) {
    PointerEvent down{};
    down.action = PointerAction::down;
    down.button = PointerButton::primary;
    down.position = position;
    down.pointer_id = 1U;
    down.click_count = clicks;
    static_cast<void>(window.dispatch_pointer(down));
    PointerEvent up = down;
    up.action = PointerAction::up;
    static_cast<void>(window.dispatch_pointer(up));
    settle(window);
}

void test_composite_declared_features_run() {
    constexpr std::array<CompositeChildType, 2> child_types{composite_child_type<Button>("button"),
                                                            composite_child_type<TextBox>("text_box")};
    const CompositeLoadResult loaded =
        load_composite_definition("language-probe.control", language_probe_document(), child_types);
    std::string refusals{};
    for (const std::string& line : loaded.diagnostics) {
        refusals += "\n  " + line;
    }
    require(static_cast<bool>(loaded), "the language probe loads" + refusals);
    const std::shared_ptr<CompositeControl> probe =
        make_control<CompositeControl>(StableId("gate.language-probe"), loaded.definition);
    (*probe).set_requested_bounds(Rect{0.0, 0.0, 200.0, 110.0});
    Window window(probe, Size{200.0, 110.0});
    settle(window);
    const Control::Ptr field = (*probe).child("field");
    const Control::Ptr go = (*probe).child("go");
    const Control::Ptr next = (*probe).child("next");
    require(field != nullptr && go != nullptr && next != nullptr, "the language probe has its children");
    // accepts_enter is a capability the control language does not write:
    // @field is the definition's text-box, a TextBox.
    (*std::static_pointer_cast<TextBox>(field)).accepts_enter = true;

    // A self alias is its target: the same value both ways.
    require(counter(*probe, "echo") == 50.0, "the alias echo reads level");
    (*probe).set_property_value("echo", BindingValue{80.0});
    require(counter(*probe, "level") == 80.0, "a write to the alias echo is a write to level");
    (*probe).set_property_value("level", BindingValue{50.0});

    // at-fraction and a base write, from one click on @go.
    require(counter(*probe, "share") == 0.0, "share starts at 0");
    const bool validating = (*probe).causes_validation.read();
    press(window, centre_of(*go));
    require(counter(*probe, "share") == 0.25, "at-fraction(level) is level's fraction of low to high");
    require((*probe).causes_validation.read() != validating, "toggle reaches the base's causes-validation");

    // A typed interaction of a child: Enter commits the field.
    static_cast<void>(window.request_focus(field));
    settle(window);
    send_key(window, PhysicalKey::enter, Modifier::none);
    require(counter(*probe, "commits") == 1.0, "committed(@field) fired once");
    // Negative control: an interaction that did not happen fired nothing.
    require(counter(*probe, "cancels") == 0.0, "cancelled(@field) fired for nothing");

    // Roving focus: Down from @go reaches @next; a shifted Down does not move.
    static_cast<void>(window.request_focus(go));
    settle(window);
    send_key(window, PhysicalKey::down, Modifier::none);
    require(window.focused_control() == next, "Down roves from go to next");
    send_key(window, PhysicalKey::up, Modifier::shift);
    require(window.focused_control() == next, "a shifted arrow does not rove");

    // two-click: a single click does not activate; a double click does.
    const Point on_self{20.0, 80.0};
    click_count_press(window, on_self, 1U);
    require(counter(*probe, "activations") == 0.0, "a single click activates a two-click composite");
    click_count_press(window, on_self, 2U);
    require(counter(*probe, "activations") == 1.0, "a double click activates a two-click composite once");
}

// --- Gate class 4: a composite's converters exist before its children ------

std::string converter_probe_document() {
    std::string text = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                       "<control xmlns=\"urn:gui-forms:control:1\" name=\"converter-probe\" version=\"1.0\" "
                       "base=\"user-control\" family=\"panel\">\n"
                       "  <property name=\"caption\" kind=\"text\" default=\"plain\"/>\n"
                       "  <children>\n"
                       "    <text-box id=\"@shown\" bounds=\"0 0 100 24\">\n"
                       "      <bind property=\"text\" to=\"self.caption\" mode=\"one-way\" converter=\"marked\"/>\n"
                       "    </text-box>\n"
                       "    <text-box id=\"@plain\" bounds=\"0 30 100 24\">\n"
                       "      <bind property=\"text\" to=\"self.caption\" mode=\"one-way\"/>\n"
                       "    </text-box>\n"
                       "  </children>\n"
                       "</control>\n";
    return text;
}

// Marks the text it formats, so the gate can tell it ran.
class MarkingConverter final : public FormConverter {
public:
    void format(BindingConvertEvent& event) override {
        const std::string* const text = std::get_if<std::string>(&event.value);
        if (text != nullptr) {
            event.value = BindingValue{"[" + *text + "]"};
            event.handled = true;
        }
    }
};

// A typed composite, as gui_forms_add_control generates one: its document
// is converter_probe_document, and it names its definition, so a composite
// among whose children it is makes it with its own converters.
class NestedConverterProbe final : public CompositeControl {
public:
    explicit NestedConverterProbe(StableId stable_id) : CompositeControl(std::move(stable_id), shared_definition()) {}
    NestedConverterProbe(StableId stable_id, const FormConverters& converters)
        : CompositeControl(std::move(stable_id), shared_definition(), converters) {}

    [[nodiscard]] static std::shared_ptr<const CompositeDefinition> shared_definition() {
        constexpr std::array<CompositeChildType, 1> child_types{composite_child_type<TextBox>("text_box")};
        const CompositeLoadResult loaded =
            load_composite_definition("converter-probe.control", converter_probe_document(), child_types);
        if (!loaded) {
            throw std::logic_error("the nested converter probe is refused");
        }
        return loaded.definition;
    }
};

std::string outer_probe_document() {
    std::string text = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                       "<control xmlns=\"urn:gui-forms:control:1\" name=\"outer-probe\" version=\"1.0\" "
                       "base=\"user-control\" family=\"panel\">\n"
                       "  <children>\n"
                       "    <converter-probe id=\"@inner\" bounds=\"0 0 120 60\"/>\n"
                       "  </children>\n"
                       "</control>\n";
    return text;
}

std::string child_text(const CompositeControl& probe, const std::string_view local_id) {
    const Control::Ptr shown = probe.child(local_id);
    require(shown != nullptr, "the converter probe has its child " + std::string(local_id));
    const std::optional<BindingValue> value = (*shown).property_value("text");
    const std::string* const text = value ? std::get_if<std::string>(&*value) : nullptr;
    require(text != nullptr, "the child " + std::string(local_id) + " has a text");
    return *text;
}

void test_composite_converters_precede_children() {
    constexpr std::array<CompositeChildType, 1> child_types{composite_child_type<TextBox>("text_box")};
    const CompositeLoadResult loaded =
        load_composite_definition("converter-probe.control", converter_probe_document(), child_types);
    std::string refusals{};
    for (const std::string& line : loaded.diagnostics) {
        refusals += "\n  " + line;
    }
    require(static_cast<bool>(loaded), "the converter probe loads" + refusals);

    MarkingConverter marking{};
    FormConverters converters{};
    converters.add("marked", marking);
    const std::shared_ptr<CompositeControl> probe =
        make_control<CompositeControl>(StableId("gate.converter-probe"), loaded.definition, converters);
    require(child_text(*probe, "shown") == "[plain]", "the first write goes through the converter");
    (*probe).set_property_value("caption", BindingValue{std::string("next")});
    require(child_text(*probe, "shown") == "[next]", "a later write goes through the converter");
    // Negative control: a binding that names no converter is not marked.
    require(child_text(*probe, "plain") == "next", "a binding without a converter is converted");

    bool refused = false;
    try {
        static_cast<void>(make_control<CompositeControl>(StableId("gate.converter-refused"), loaded.definition));
    } catch (const std::invalid_argument& refusal) {
        refused = std::string_view(refusal.what()).find("no converter named marked") != std::string_view::npos;
    }
    require(refused, "a make without the converter its binding names is refused, naming it");

    // Nested: the outer composite names no converter of its own; its child
    // composite takes the outer one's table.
    constexpr std::array<CompositeChildType, 1> outer_types{
        composite_child_type<NestedConverterProbe>("converter_probe")};
    const CompositeLoadResult outer =
        load_composite_definition("outer-probe.control", outer_probe_document(), outer_types);
    std::string outer_refusals{};
    for (const std::string& line : outer.diagnostics) {
        outer_refusals += "\n  " + line;
    }
    require(static_cast<bool>(outer), "the outer probe loads" + outer_refusals);
    const std::shared_ptr<CompositeControl> nesting =
        make_control<CompositeControl>(StableId("gate.outer-probe"), outer.definition, converters);
    const std::shared_ptr<CompositeControl> inner =
        std::dynamic_pointer_cast<CompositeControl>((*nesting).child("inner"));
    require(inner != nullptr, "the outer probe has its composite child inner");
    require(child_text(*inner, "shown") == "[plain]", "a nested composite's binding takes its parent's converter");
    require(child_text(*inner, "plain") == "plain", "a nested binding without a converter is converted");
    // Negative control: an outer composite made without the name its
    // nested one needs is refused, naming it.
    bool nested_refused = false;
    try {
        static_cast<void>(make_control<CompositeControl>(StableId("gate.outer-refused"), outer.definition));
    } catch (const std::invalid_argument& refusal) {
        nested_refused = std::string_view(refusal.what()).find("no converter named marked") != std::string_view::npos;
    }
    require(nested_refused, "an outer make without its nested composite's converter is refused, naming it");
}

} // namespace

// --- Gate class 5: a handler that destroys or changes its caller ----------

void drop_control(std::shared_ptr<Button>& held) {
    held.reset();
}

void keep_control(std::shared_ptr<Button>& held) {
    static_cast<void>(held);
}

void test_the_token_sees_a_destroyed_caller() {
    std::shared_ptr<Button> held = make_control<Button>(StableId("gate.caller.button"), "Go");
    Button* const raw = held.get();
    const detail::Survival<Button> kept = detail::survival_of(*held);
    require(detail::call_out_to(kept.caller(), &keep_control, held), "a call that kept the control reads as lost");
    require(kept.reach() == raw, "the token does not reach a control that survived");
    const detail::Survival<Button> token = detail::survival_of(*held);
    require(!detail::call_out_to(token.caller(), &drop_control, held), "a call that dropped the control reads as survived");
    require(token.reach() == nullptr && !token.survived(), "the token reaches a control that was destroyed");
}

enum class ExpansionReply : std::uint8_t {
    none,
    replace_model,
    drop_view,
};

std::vector<TreeViewItem> caller_tree_items(const std::vector<std::string>& ids, std::string_view expandable) {
    std::vector<TreeViewItem> items;
    for (const std::string& id : ids) {
        TreeViewItem item{};
        item.stable_id = id;
        item.text = id;
        item.expandable = id == expandable;
        items.push_back(item);
    }
    return items;
}

class ExpansionHandler final : public Component {
public:
    void expanded(const TreeExpansionChange&) {
        ++heard;
        if (reply == ExpansionReply::replace_model) {
            // "c" moves from the last row to the first; "y" takes its row.
            (*tree).set_items(caller_tree_items({"c", "x", "y"}, "c"));
        } else if (reply == ExpansionReply::drop_view) {
            static_cast<void>((*root).remove_child((*tree).runtime_id()));
        }
    }
    ExpansionReply reply{ExpansionReply::none};
    std::shared_ptr<Panel> root{};
    TreeView* tree{};
    int heard{};
};

// Expands "c", the active node on the last row, with the Right key.
// Returns the selection after, or "(dropped)" when the handler dropped
// the view.
std::string expand_from_key(const ExpansionReply reply, int& heard) {
    const std::shared_ptr<Panel> root = make_control<Panel>(StableId("gate.caller.root"));
    std::shared_ptr<TreeView> made = make_control<TreeView>(StableId("gate.caller.tree"));
    (*made).set_requested_bounds(Rect{0.0, 0.0, 200.0, 120.0});
    (*root).add_child(made);
    TreeView* const tree = made.get();
    made.reset();
    Window window(root, Size{240.0, 160.0});
    settle(window);
    (*tree).set_items(caller_tree_items({"a", "b", "c"}, "c"));
    (*tree).selected_id = std::string("c");
    static_cast<void>(window.request_focus((*root).child_at(0U)));
    settle(window);
    ExpansionHandler handler;
    handler.reply = reply;
    handler.root = root;
    handler.tree = tree;
    on((*tree).expansion_changed(), handler, &ExpansionHandler::expanded);
    static_cast<void>(window.dispatch_key(KeyEvent{KeyAction::down, PhysicalKey::right, Modifier::none}));
    heard = handler.heard;
    if (reply == ExpansionReply::drop_view) {
        settle(window);
        return "(dropped)";
    }
    settle(window);
    const std::string selected = (*tree).selected_id.read();
    return selected;
}

void test_a_handler_that_changes_its_caller() {
    int heard = 0;
    // The path runs: the key expands "c" and the handler hears it once.
    const std::string unchanged = expand_from_key(ExpansionReply::none, heard);
    require(heard == 1, "the expansion handler ran " + std::to_string(heard) + " times, not once");
    require(unchanged == "c", "an expansion with no handler change selects \"" + unchanged + "\", not \"c\"");
    // The model replaced under the key: the node keeps the selection; the
    // item now on its old row ("y") would be what a stale row selects.
    const std::string replaced = expand_from_key(ExpansionReply::replace_model, heard);
    require(heard == 1, "the replacing handler ran " + std::to_string(heard) + " times, not once");
    require(replaced != "y", "the key selected the old row's new item: the row was kept across the handler");
    require(replaced == "c", "after the model moved \"c\", the key selects \"" + replaced + "\"");
    // The view taken out of its window by the handler: the route still holds
    // it, so its key goes on, and the window lets it go after the delivery
    // (an address sanitizer build sees any touch after that).
    const std::string dropped = expand_from_key(ExpansionReply::drop_view, heard);
    require(heard == 1 && dropped == "(dropped)", "the detaching handler did not run once");
}

// A window close whose handler destroys the window.
class CloseHandler final : public Component {
public:
    void closing(HostCloseRequest&) {
        ++heard;
        if (destroy) {
            held.reset();
        }
    }
    std::unique_ptr<Window> held{};
    bool destroy{};
    int heard{};
};

struct CloseOutcome final {
    bool close_allowed{};
    bool closed_refused{};
    HostLifecyclePhase phase{HostLifecyclePhase::constructed};
    int heard{};
    bool window_gone{};
};

CloseOutcome close_with(const bool destroy) {
    CloseHandler handler;
    handler.destroy = destroy;
    const std::shared_ptr<Panel> root = make_control<Panel>(StableId("gate.close.root"));
    handler.held = std::make_unique<Window>(root, Size{200.0, 120.0});
    HostSession session(*handler.held, HostCapabilities{});
    on(session.closing(), handler, &CloseHandler::closing);
    HostEvent attach{};
    attach.sequence = 1U;
    attach.payload = HostAttachEvent{Size{200.0, 120.0}, 1.0};
    require(session.dispatch(attach).accepted(), "the window close test's attach was refused");
    HostEvent request{};
    request.sequence = 2U;
    request.payload = HostCloseRequest{};
    const HostDispatchResult asked = session.dispatch(request);
    CloseOutcome outcome{};
    outcome.close_allowed = asked.close_allowed;
    outcome.heard = handler.heard;
    outcome.window_gone = handler.held == nullptr;
    outcome.phase = session.snapshot().phase;
    HostEvent closed{};
    closed.sequence = 3U;
    closed.payload = HostClosedEvent{};
    const HostDispatchResult second = session.dispatch(closed);
    outcome.closed_refused = second.error == HostDispatchError::after_shutdown;
    return outcome;
}

void test_a_closing_handler_that_destroys_its_window() {
    const CloseOutcome kept = close_with(false);
    require(kept.heard == 1 && !kept.window_gone, "the keeping close handler did not run once");
    require(kept.close_allowed && kept.phase == HostLifecyclePhase::close_authorized,
            "a close whose handler kept the window was not authorized: the control sees nothing");
    const CloseOutcome destroyed = close_with(true);
    require(destroyed.heard == 1 && destroyed.window_gone, "the destroying close handler did not run once");
    require(!destroyed.close_allowed, "a close whose handler destroyed the window was reported allowed");
    require(destroyed.phase != HostLifecyclePhase::close_authorized,
            "a close whose handler destroyed the window left the session close_authorized");
    require(destroyed.closed_refused, "the host's closed event after the destroyed window was not refused");
}

// A focusable control whose loss of focus reorders a tool strip or drops it.
enum class FocusReply : std::uint8_t {
    none,
    reorder,
    drop,
};

std::vector<ToolStripItemSpec> strip_items(const std::vector<std::string>& ids) {
    std::vector<ToolStripItemSpec> items;
    for (const std::string& id : ids) {
        ToolStripItemSpec item{};
        item.stable_id = id;
        item.text = id;
        items.push_back(item);
    }
    return items;
}

class LosingFocus final : public Control {
public:
    explicit LosingFocus(StableId id) : Control(std::move(id)) { focusable = true; }
    void on_lost_focus() override {
        Control::on_lost_focus();
        if (strip == nullptr) {
            return;
        }
        ToolStrip* const acted = strip;
        strip = nullptr;
        if (reply == FocusReply::reorder) {
            // "c" moves from the last place to the first; "b" takes its place.
            (*acted).set_items(strip_items({"gate.strip.c", "gate.strip.a", "gate.strip.b"}));
        } else if (reply == FocusReply::drop) {
            static_cast<void>((*root).remove_child((*acted).runtime_id()));
        }
    }
    FocusReply reply{FocusReply::none};
    std::shared_ptr<Panel> root{};
    ToolStrip* strip{};
};

std::string focus_strip_item(const FocusReply reply) {
    const std::shared_ptr<Panel> root = make_control<Panel>(StableId("gate.strip.root"));
    std::shared_ptr<ToolStrip> made = make_control<ToolStrip>(StableId("gate.strip"));
    (*made).set_requested_bounds(Rect{0.0, 0.0, 300.0, 32.0});
    (*made).set_items(strip_items({"gate.strip.a", "gate.strip.b", "gate.strip.c"}));
    const std::shared_ptr<LosingFocus> loser = make_control<LosingFocus>(StableId("gate.strip.loser"));
    (*loser).set_requested_bounds(Rect{0.0, 40.0, 100.0, 24.0});
    (*root).add_child(made);
    (*root).add_child(loser);
    ToolStrip* const strip = made.get();
    made.reset();
    Window window(root, Size{320.0, 80.0});
    settle(window);
    static_cast<void>(window.request_focus(loser));
    settle(window);
    (*loser).reply = reply;
    (*loser).root = root;
    (*loser).strip = strip;
    static_cast<void>((*strip).on_semantic_child_action("gate.strip.c", SemanticAction::focus, ""));
    if (reply == FocusReply::drop) {
        settle(window);
        return "(dropped)";
    }
    settle(window);
    const std::string focused = (*strip).focused_item_id();
    return focused;
}

void test_a_focus_move_that_changes_the_docked_strip() {
    const std::string kept = focus_strip_item(FocusReply::none);
    require(kept == "gate.strip.c", "the strip focused \"" + kept + "\", not the item asked for");
    const std::string reordered = focus_strip_item(FocusReply::reorder);
    require(reordered != "gate.strip.b", "the strip focused the item now at the old place: a position was kept");
    require(reordered == "gate.strip.c", "after the reorder the strip focused \"" + reordered + "\"");
    const std::string dropped = focus_strip_item(FocusReply::drop);
    require(dropped == "(dropped)", "the dropping focus move did not end the action");
}

// A row-resize drag on a DataGridView whose rows change under it.
DataGridViewRow grid_row(const std::string& id) {
    DataGridViewRow row{};
    row.stable_id.value = id;
    return row;
}

std::size_t position_of_row(const DataGridView& grid, const std::string& id) {
    for (std::size_t position = 0U; position < grid.row_count(); ++position) {
        if (grid.row_id(DataGridViewRowPosition{position}).value == id) {
            return position;
        }
    }
    throw std::runtime_error("the grid lost row " + id);
}

void test_a_model_changed_mid_drag() {
    const std::shared_ptr<Panel> root = make_control<Panel>(StableId("gate.grid.root"));
    const std::shared_ptr<DataGridView> grid = make_control<DataGridView>(StableId("gate.grid"));
    (*grid).set_requested_bounds(Rect{0.0, 0.0, 300.0, 240.0});
    DataGridViewColumn column{};
    column.name = "value";
    column.header_text = "Value";
    (*grid).set_columns({column});
    (*grid).rows = std::vector<DataGridViewRow>{grid_row("r1"), grid_row("r2"), grid_row("r3"), grid_row("r4")};
    (*root).add_child(grid);
    Window window(root, Size{320.0, 260.0});
    settle(window);
    // The divider under row "r2" (position 1), found through the grid's own
    // hit test, in its row header band.
    std::optional<Point> divider{};
    for (double y = 0.0; y < 240.0 && !divider.has_value(); y += 0.5) {
        for (double x = 1.0; x < 40.0 && !divider.has_value(); x += 1.0) {
            const DataGridViewHitTestInfo hit = (*grid).hit_test_at(Point{x, y});
            if (hit.type == DataGridViewHitTestType::row_divider && hit.row.present() && (*hit.row.value()).value == 1U) {
                divider = Point{x, y};
            }
        }
    }
    require(divider.has_value(), "no row divider under the second row was found to drag");
    const double before = (*grid).row_height_at(DataGridViewRowPosition{1U});
    PointerEvent down{};
    down.action = PointerAction::down;
    down.button = PointerButton::primary;
    down.position = *divider;
    down.pointer_id = 1U;
    static_cast<void>(window.dispatch_pointer(down));
    PointerEvent move = down;
    move.action = PointerAction::move;
    move.position = Point{(*divider).x, (*divider).y + 8.0};
    static_cast<void>(window.dispatch_pointer(move));
    // The model changes mid-drag: a row above the dragged one.
    (*grid).rows.insert(0U, grid_row("r0"));
    require((*grid).row_id(DataGridViewRowPosition{1U}).value != "r2",
            "the insert did not move the dragged row: the check would see nothing");
    move.position = Point{(*divider).x, (*divider).y + 20.0};
    static_cast<void>(window.dispatch_pointer(move));
    PointerEvent up = move;
    up.action = PointerAction::up;
    static_cast<void>(window.dispatch_pointer(up));
    settle(window);
    const double dragged = (*grid).row_height_at(DataGridViewRowPosition{position_of_row(*grid, "r2")});
    const double displaced = (*grid).row_height_at(DataGridViewRowPosition{1U});
    require(dragged > before, "the dragged row kept its height: the drag lost its row");
    require(displaced == before, "the row now at the dragged row's old position was resized");
}

// A window destroyed and another made where the allocator may give back its
// block.
void test_a_lifetime_observer_never_names_a_new_window() {
    const std::shared_ptr<Panel> first_root = make_control<Panel>(StableId("gate.reuse.first"));
    std::unique_ptr<Window> first = std::make_unique<Window>(first_root, Size{100.0, 60.0});
    const WindowRef observed = (*first).window_ref();
    const Window* const address = first.get();
    require(observed.get() == address, "a live window's observer does not name it");
    first.reset();
    require(observed.get() == nullptr, "a destroyed window's observer still names it");
    const std::shared_ptr<Panel> second_root = make_control<Panel>(StableId("gate.reuse.second"));
    const std::unique_ptr<Window> second = std::make_unique<Window>(second_root, Size{100.0, 60.0});
    require(observed.get() == nullptr, "the destroyed window's observer names the new window");
    require((*second).window_ref().get() == second.get(), "the new window's own observer does not name it");
    if (second.get() == address) {
        std::cout << "layout_events_gate: the new window took the old one's address; an address key would match it\n";
    }
}

// Kept text: one label's text replaced by another of the same length.
std::vector<std::byte> label_pixels(OffscreenRaster& raster, const std::string& first,
                                    const std::optional<std::string>& then) {
    const std::shared_ptr<Panel> root = make_control<Panel>(StableId("gate.text.root"));
    const std::shared_ptr<Label> label = make_control<Label>(StableId("gate.text.label"), first);
    (*label).set_requested_bounds(Rect{0.0, 0.0, 160.0, 28.0});
    (*root).add_child(label);
    Window window(root, Size{180.0, 40.0});
    OffscreenAttachment attached(raster, window);
    OffscreenCaptureOptions options{};
    options.scale = 2.0;
    std::optional<WindowCapture> picture = attached.capture_control(label, options);
    require(picture.has_value(), "the label could not be captured");
    if (then.has_value()) {
        (*label).text = *then;
        settle(window);
        picture = attached.capture_control(label, options);
        require(picture.has_value(), "the relabelled label could not be captured");
    }
    return (*picture).bgra;
}

void test_kept_text_is_matched_by_its_text() {
    OffscreenRasterCreateResult made = OffscreenRaster::create();
    std::unique_ptr<OffscreenRaster> raster = made.take_raster();
    require(raster != nullptr, "no offscreen raster for the kept text test");
    const std::vector<std::byte> first = label_pixels(*raster, "Apply", std::nullopt);
    const std::vector<std::byte> fresh = label_pixels(*raster, "Reset", std::nullopt);
    require(first != fresh, "two texts of one length draw alike: the comparison would see nothing");
    const std::vector<std::byte> changed = label_pixels(*raster, "Apply", std::optional<std::string>("Reset"));
    require(changed == fresh, "a label's text changed to one of the same length drew the kept text");
}

// A control that fills itself through a rounded clip of `radius`: twice,
// the whole of it and an inner band, so the second fill is drawn through
// the mask the first one built.
class ClipProbe final : public Control {
public:
    explicit ClipProbe(StableId id) : Control(std::move(id)) {}
    void on_paint(Painter& painter, Rect) override {
        const Rect own{0.0, 0.0, 80.0, 40.0};
        painter.save();
        painter.clip_rounded_rect(own, radius);
        painter.fill_rect(own, Color::rgba(30U, 90U, 200U, 255U));
        painter.fill_rect(Rect{0.0, 10.0, 80.0, 20.0}, Color::rgba(200U, 60U, 40U, 255U));
        painter.restore();
    }
    void set_radius(const double value) {
        radius = value;
        invalidate(Dirty::paint);
    }
    double radius{2.0};
};

// A probe's last capture, and what the raster's kept clip mask did while
// it was drawn.
struct ClipCapture final {
    std::vector<std::byte> pixels{};
    KeptClipMaskCounts during{};
};

ClipCapture clip_pixels(OffscreenRaster& raster, const double first, const std::optional<double> then) {
    const std::shared_ptr<Panel> root = make_control<Panel>(StableId("gate.clip.root"));
    const std::shared_ptr<ClipProbe> probe = make_control<ClipProbe>(StableId("gate.clip.probe"));
    (*probe).set_requested_bounds(Rect{0.0, 0.0, 80.0, 40.0});
    (*probe).radius = first;
    (*root).add_child(probe);
    Window window(root, Size{100.0, 60.0});
    OffscreenAttachment attached(raster, window);
    OffscreenCaptureOptions options{};
    options.scale = 2.0;
    KeptClipMaskCounts before = raster.kept_clip_masks();
    std::optional<WindowCapture> picture = attached.capture_control(probe, options);
    require(picture.has_value(), "the clip probe could not be captured");
    if (then.has_value()) {
        (*probe).set_radius(*then);
        settle(window);
        before = raster.kept_clip_masks();
        picture = attached.capture_control(probe, options);
        require(picture.has_value(), "the re-clipped probe could not be captured");
    }
    const KeptClipMaskCounts after = raster.kept_clip_masks();
    ClipCapture captured{};
    captured.pixels = (*picture).bgra;
    captured.during.built = after.built - before.built;
    captured.during.reused = after.reused - before.reused;
    return captured;
}

void test_a_kept_clip_mask_is_matched_by_its_outline() {
    OffscreenRasterCreateResult made = OffscreenRaster::create();
    std::unique_ptr<OffscreenRaster> raster = made.take_raster();
    require(raster != nullptr, "no offscreen raster for the clip mask test");
    const ClipCapture square = clip_pixels(*raster, 2.0, std::nullopt);
    const ClipCapture round = clip_pixels(*raster, 18.0, std::nullopt);
    require(square.pixels != round.pixels, "two clip radii draw alike: a shared mask would not be seen");
    const ClipCapture changed = clip_pixels(*raster, 2.0, std::optional<double>(18.0));
    // The redraw went through the kept mask: it built one for the clip and
    // drew the second fill through it. Without both, the comparison below
    // would pass whatever the kept mask is matched by.
    require(changed.during.built != 0U, "the redraw built no clip mask: the kept-mask path did not run");
    require(changed.during.reused != 0U, "the redraw drew nothing through a kept clip mask");
    require(changed.pixels == round.pixels, "a clip re-recorded with another outline drew through the kept mask");
}

// --- Gate class 6: every stock control type answers its own anatomy name ---

namespace {

// Whether `control` answers `name` as its anatomy's type.
bool answers_name(const Control& control, const std::string_view name) {
    return control.anatomy().control_id == name;
}

void test_every_stock_type_answers_its_anatomy_name() {
    std::string wrong;
    std::size_t rows = 0;
    for (const StockSpecimen& specimen : stock_specimens()) {
        const std::string id = "gate.anatomy." + std::to_string(rows);
        ++rows;
        const StockSpecimenInstance instance = make_stock_specimen(specimen, StableId(id));
        require(instance.subject != nullptr, std::string(specimen.control_id) + "'s specimen has no subject");
        if (!answers_name(*instance.subject, specimen.control_id)) {
            wrong += " " + std::string(specimen.control_id) + " (answers \"" +
                     std::string((*instance.subject).anatomy().control_id) + "\")";
        }
    }
    require(rows > 100U, "the specimen catalog holds " + std::to_string(rows) + " rows, fewer than the schema's types");
    require(wrong.empty(), "stock types that answer another type's anatomy name:" + wrong);
}

// A Panel with nothing of its own: the base's record, as the eight types had.
class UnnamedPanel final : public Panel {
public:
    explicit UnnamedPanel(StableId stable_id) : Panel(std::move(stable_id)) {}
};

void test_the_check_finds_a_type_answering_its_base() {
    const std::shared_ptr<UnnamedPanel> control = make_control<UnnamedPanel>(StableId("gate.anatomy.unnamed"));
    require(answers_name(*control, "panel"), "a type without an anatomy of its own does not answer its base's name");
    require(!answers_name(*control, "unnamed_panel"), "the check does not tell a type from its base");
}

} // namespace

int main() {
    try {
        test_events_lay_nothing_out();
        test_a_change_lays_out_once();
        test_the_check_finds_a_relayout_per_event();
        test_composite_triggers_fire_on_self_and_children();
        test_composite_declared_features_run();
        test_composite_converters_precede_children();
        test_the_token_sees_a_destroyed_caller();
        test_a_handler_that_changes_its_caller();
        test_a_closing_handler_that_destroys_its_window();
        test_a_focus_move_that_changes_the_docked_strip();
        test_a_model_changed_mid_drag();
        test_a_lifetime_observer_never_names_a_new_window();
        test_kept_text_is_matched_by_its_text();
        test_a_kept_clip_mask_is_matched_by_its_outline();
        test_every_stock_type_answers_its_anatomy_name();
        test_the_check_finds_a_type_answering_its_base();
    } catch (const std::exception& error) {
        std::cerr << "layout_events_gate: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    std::cout << "layout_events_gate: passed\n";
    return EXIT_SUCCESS;
}
