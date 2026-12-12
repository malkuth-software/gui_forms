#include "gui_forms/application.hpp"
#include <stxlib/casts.hpp>
#include <stxlib/files.hpp>
#include "gui_forms/capture/offscreen_raster/offscreen_raster.hpp"
#include "gui_forms/controls/button.hpp"
#include "gui_forms/engine/effect_registry/effect_registry.hpp"
#include "gui_forms/types/paint_marks/paint_marks.hpp"
#include "gui_forms/window.hpp"
#include "instrument_arc.hpp"
#include "faces.hpp"
#include "sheets.hpp"

#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bridge {
using Arc = gf::InstrumentArc;
using Point = gf::Point;
using Rect = gf::Rect;
using Color = gf::Color;
enum Index : unsigned { heading, speed, rudder, count };
constexpr std::array<std::string_view, count> titles{"Heading", "Speed", "Rudder"};
constexpr std::array<double, count> steps{1, 0.5, 1};
constexpr std::array<double, count> lower{0, -10, -35};
constexpr std::array<double, count> upper{360, 30, 35};
constexpr std::array<double, count> initial{326, 14.5, -12};

Arc scale_for(unsigned index) {
    gf::plots::Scale range{};
    range.domain.minimum = lower[index];
    range.domain.maximum = upper[index];
    const std::array<double, count> starts{0, -135, 270};
    const std::array<double, count> sweeps{360, 270, -180};
    return Arc::make(range, starts[index], sweeps[index], 0).value();
}

double quantize(unsigned index, double value) {
    const double rounded = std::round(value / steps[index]) * steps[index];
    if (index == heading) { return Arc::bearing(rounded); }
    return std::clamp(rounded, lower[index], upper[index]);
}

std::string reading(unsigned index, double value) {
    const Digits number(std::abs(value), index == speed ? 1 : 0, index == heading ? 3 : 0);
    std::string result(number.text());
    if (index == speed) {
        if (value < 0) { result.insert(0, "-"); }
        result += " kn";
    } else {
        result += "°";
        if (index == rudder && value != 0) { result += value < 0 ? " P" : " S"; }
    }
    return result;
}

// A local simulator only. Moving a target edits the proposed order.
// A distinct action copies the three pending values to the simulated
// instruments together. Nothing in this sample operates real equipment.
struct Settings final {
    bool night{true};
    bool turn_face{true};
    unsigned touches{};
    unsigned commits{};
    unsigned cancellations{};
    std::string_view last{"Drag a dial"};
    const Palette& palette() const noexcept { return night ? dark : day; }
};

struct Geometry final {
    Point center;
    double radius;
};
Geometry geometry(Rect box, unsigned index) {
    const double available = std::max(1.0, box.height - 106);
    const double r = std::max(1.0, std::min(box.width * 0.372, available * 0.412));
    const Point center{box.width * 0.5, 49 + available * 0.5 - (index == rudder ? r * 0.27 : 0)};
    return {center, r};
}

void arc(gf::Painter& painter, Point center, double radius, double start, double sweep, Color ink, double width) {
    if (sweep == 0) { return; }
    const Face f{painter,center,dark};
    f.band(start,start+sweep,radius-width/2,radius+width/2,ink);
    if (std::abs(sweep) < 360) {
        f.dot(Axis(start).at(center,radius),width/2,ink);
        f.dot(Axis(start+sweep).at(center,radius),width/2,ink);
    }
}

class Station;
class Instrument final : public gf::Control {
public:
    Instrument(gf::StableId id, unsigned which, const std::shared_ptr<Settings>& shared)
        : Control(std::move(id)), index(which), settings(shared), scale(scale_for(index)),
          actual(initial[index]), target(actual) {
        focusable = true;
        accessible_name = std::string(titles[index]) + " order";
    }

    unsigned which() const noexcept { return index; }
    double order() const noexcept { return target; }
    double measured() const noexcept { return actual; }
    bool editing() const noexcept { return drag.has_value(); }
    void set(double value, bool apply) {
        const double next = quantize(index, value);
        if (target == next && (!apply || actual == next)) { return; }
        target = next;
        if (apply) { actual = target; }
        invalidate(gf::Dirty::paint | gf::Dirty::semantics);
    }
    void adjust(int direction);
    void on_paint(gf::Painter& painter, Rect) override;
    void on_mouse_down(gf::MouseEventArgs& event) override;
    void on_mouse_move(gf::MouseEventArgs& event) override;
    void on_mouse_up(gf::MouseEventArgs& event) override;
    void on_mouse_capture_changed() override;
    void on_key_down(gf::KeyEventArgs& event) override;
    gf::SemanticDescriptor semantic_descriptor() const override {
        gf::SemanticDescriptor description{};
        description.name = accessible_name.read();
        description.role = gf::SemanticRole::slider;
        description.numeric_value.set(target);
        description.minimum_value.set(lower[index]);
        description.maximum_value.set(index == heading ? 359 : upper[index]);
        description.value = reading(index, target);
        description.description = "Simulated reading " + reading(index, actual);
        description.actions = {gf::SemanticAction::focus, gf::SemanticAction::increment,
                               gf::SemanticAction::decrement};
        description.exposed = true;
        return description;
    }
    bool on_semantic_action(gf::SemanticAction action, std::string_view text) override {
        if (action == gf::SemanticAction::increment || action == gf::SemanticAction::decrement) {
            adjust(action == gf::SemanticAction::increment ? 1 : -1);
            return true;
        }
        return Control::on_semantic_action(action, text);
    }

private:
    struct Gesture final {
        std::uint32_t pointer;
        double before;
        double grab;
    };
    bool rotating() const noexcept { return index == heading && (*settings).turn_face; }
    unsigned index;
    std::shared_ptr<Settings> settings;
    Arc scale;
    double actual;
    double target;
    std::optional<Gesture> drag{};
    std::optional<double> pick(Point local) const noexcept {
        const Geometry g = geometry(client_rectangle(), index);
        return scale.pick({local.x - g.center.x,local.y - g.center.y},g.radius * (rotating() ? 0.15 : 0.48),g.radius * 1.24);
    }
    void move_to(double reading) {
        if (rotating() && drag) {
            // The compass card follows the finger. Preserve the offset
            // at grab, so touching anywhere causes no jump in the order.
            set((*drag).before - Arc::shortest_turn((*drag).grab, reading), false);
        } else {
            set(reading,false);
        }
    }
    void finish(bool commit);
    void notify();
};

void Instrument::on_paint(gf::Painter& painter, Rect) {
    const Palette& c = (*settings).palette();
    const Rect box = client_rectangle();
    const Geometry g = geometry(box,index);
    const double r = g.radius;
    const double w = box.width;
    const Face f{painter,g.center,c};
    painter.fill_rounded_rect(box,16,c.panel);
    painter.stroke_rounded_rect({1,1,w-2,box.height-2},15,drag ? c.order : c.line,drag ? 2.5 : 1);
    f.text(titles[index],{w/2,27},20,c.text,600);
    const double rotation = rotating() ? -target : 0;
    const double start = scale.angle(lower[index]) + rotation;
    const double span = scale.angle(upper[index]) - scale.angle(lower[index]);
    const double needle = scale.angle(actual) + rotation;
    const double order_angle = scale.angle(target) + rotation;
    arc(painter,g.center,r,start,span,c.track,0.23*r);
    if (index == heading) {
        arc(painter,g.center,r,needle,Arc::shortest_turn(needle,order_angle),c.order,0.05*r);
    } else {
        const Arc::Band fill = scale.fill(actual);
        arc(painter,g.center,r,fill.start,fill.sweep,index == rudder ?
            (actual < 0 ? c.port : c.starboard) : c.actual,0.117*r);
    }
    const int marks = index == heading ? 72 : index == speed ? 40 : 14;
    for (int i = 0; i <= marks; ++i) {
        if (index == heading && i == marks) { break; }
        const bool major = i % (index == heading ? 6 : index == speed ? 5 : 2) == 0 || i == marks;
        const double angle = start + span * i / marks;
        f.tick(angle, r * (major ? 0.93 : 1.01), r * 1.095, c.quiet,major ? 1.8 : 1.0);
        if (index == heading && i % 18 == 0) {
            constexpr std::array<std::string_view,4> directions{"N","E","S","W"};
            f.text(directions[i/18],Axis(angle).at(g.center,0.76*r), 14, i ? c.text : c.actual,700);
        }
        if (index == heading && major && i%18 != 0 && r >= 100) {
            const Digits bearing(i*5,0,3);
            f.text(bearing.text(),Axis(angle).at(g.center,0.77*r),11,c.quiet);
        }
        if (index == speed && i % 10 == 0) {
            const Digits tick(i-10,0,0);
            f.text(tick.text(),Axis(angle).at(g.center,0.747*r),13,c.quiet,600);
        }
    }
    if (index == rudder) {
        f.text("PORT",{g.center.x-r*0.87,g.center.y-24},13,c.port,600);
        f.text("STBD",{g.center.x+r*0.87,g.center.y-24},13,c.starboard,600);
        f.tick(180,r*0.83,r*1.12,c.text,2);
    }
    f.pointer(needle,r*1.08,r*0.26,r*0.113,c.panel);
    f.pointer(needle,r*1.05,r*0.21,r*0.08,c.actual);
    const Axis order_axis(order_angle);
    const double bias = target == actual ? 0.05 : 0.0;
    const std::array<Point,3> marker{order_axis.at(g.center,r*(1.07+bias)),
                                    order_axis.at(g.center,r*1.23,-10),order_axis.at(g.center,r*1.23,10)};
    painter.fill_polygon(marker,c.order,gf::PolygonFillRule::nonzero);
    const double size = std::clamp(r*0.29,20.0,42.0);
    const Digits actual_digits(index == rudder ? std::abs(actual) : actual,index == speed ? 1 : 0,index == heading ? 3 : 0);
    f.text(actual_digits.text(),{g.center.x,g.center.y-8},size,c.actual,600);
    const std::string_view unit = index == heading ? "DEG" : index == speed ? "KNOTS" :
        actual == 0 ? "MIDSHIPS" : actual < 0 ? "DEG PORT" : "DEG STBD";
    f.text(unit,{g.center.x,g.center.y+size*0.66},12,c.quiet,600);
    const double y = box.height - 30;
    painter.draw_line({20,y-24},{w-20,y-24},c.line,1);
    f.text("ORDER",{w*0.26,y},13,c.quiet,600);
    f.text(reading(index,target),{w*0.68,y},23,c.order,600);
}

enum class Action : unsigned {
    heading_minus,heading_plus,speed_minus,speed_plus,rudder_minus,rudder_plus,
    palette,reset,turn,revert,apply,mode,total
};
constexpr unsigned commands = static_cast<unsigned>(Action::total);

struct Invoke final {
    std::weak_ptr<Station> station;
    Action action;
    void operator()(gf::ButtonBase&) const;
};

class Station final : public gf::Control {
public:
    explicit Station(gf::StableId id) : Control(std::move(id)) {}
    void install(const std::shared_ptr<Station>& self) {
        constexpr std::array<std::string_view,commands> labels{
            "- 1°","+ 1°","- 0.5","+ 0.5","Port  1°","Stbd  1°","Day mode","Reset","Turn preset","Revert","Apply orders","Tap ring"};
        for (unsigned i=0; i<count; ++i) {
            dials[i] = gf::make_control<Instrument>(gf::StableId("dial."+std::to_string(i)),i,settings);
            add_child(dials[i]);
        }
        for (unsigned i=0;i<commands;++i) {
            const Action a = static_cast<Action>(i);
            buttons[i] = gf::make_control<gf::Button>(gf::StableId("key."+std::to_string(i)),std::string(labels[i]));
            gf::Button& key = *buttons[i];
            if (a == Action::apply) { static_cast<void>(key.add_class("primary")); }
            if (i < 6) {
                key.accessible_name = std::string(titles[i/2]) + (i%2 ? " increase" : " decrease");
            }
            listeners[i] = key.clicked().subscribe(Invoke{self,a});
            add_child(buttons[i]);
        }
    }
    std::shared_ptr<Settings> settings = std::make_shared<Settings>();
    std::array<std::shared_ptr<Instrument>, count> dials{};
    std::array<std::shared_ptr<gf::Button>, commands> buttons{};
    std::array<gf::SubscriptionToken,commands> listeners{};
    bool themed{};
    void select_theme(bool night) {
        (*settings).night = night;
        themed = set_theme_sheet(night ? night_sheet : day_sheet);
        (*buttons[6]).text = night ? "Day mode" : "Dark mode";
        invalidate(gf::Dirty::paint);
        for (const std::shared_ptr<Instrument>& d : dials) { (*d).invalidate(gf::Dirty::paint); }
    }
    void command(Action action) {
        for (const std::shared_ptr<Instrument>& dial : dials) {
            if ((*dial).editing()) { return; }
        }
        if (action == Action::mode) {
            (*settings).turn_face = !(*settings).turn_face;
            (*buttons[11]).text = (*settings).turn_face ? "Tap ring" : "Turn dial";
            (*dials[0]).invalidate(gf::Dirty::paint);
            invalidate(gf::Dirty::paint);
            return;
        }
        const unsigned id = static_cast<unsigned>(action);
        if (id < 6) {
            (*dials[id/2]).adjust(id%2 ? 1 : -1);
            return;
        }
        if (action == Action::palette) { select_theme(!(*settings).night); return; }
        constexpr std::array<double,3> turn{12,8.5,24};
        for (unsigned i=0;i<count;++i) {
            Instrument& d = *dials[i];
            switch (action) {
            case Action::turn: d.set(turn[i],false); break;
            case Action::apply: d.set(d.order(),true); break;
            case Action::revert: d.set(d.measured(),false); break;
            case Action::reset: d.set(initial[i],true); break;
            default: break;
            }
        }
        invalidate(gf::Dirty::paint);
    }
    void arrange(Rect box) override {
        arrange_self(box);
        const double pad = box.width > 960 ? 22 : 12;
        const double gutter = box.width > 960 ? 16 : 10;
        const double width = (box.width - 2*pad - 2*gutter)/3;
        const double step_y = box.height - 154;
        for (unsigned i=0;i<count;++i) {
            const double x = pad+i*(width+gutter);
            set_child_layout(dials[i],{x,86,width,step_y-96});
            const double button = i == 0 ? (width-16)/3 : (width-8)/2;
            set_child_layout(buttons[2*i],{x,step_y,button,57});
            if (i == 0) { set_child_layout(buttons[11],{x+button+8,step_y,button,57}); }
            set_child_layout(buttons[2*i+1],{x+width-button,step_y,button,57});
        }
        set_child_layout(buttons[6],{box.width-pad-132,15,132,54});
        const double y = box.height - 73;
        const double bottom = (box.width-pad*2-3*gutter)/5;
        for (unsigned i=0;i<4;++i) {
            set_child_layout(buttons[7+i],{pad+i*(bottom+gutter),y,bottom*(i==3?2:1),56});
        }
    }
    void on_paint(gf::Painter& p, Rect) override {
        const Palette& c = (*settings).palette();
        const Rect box = client_rectangle();
        const double pad = box.width > 960 ? 22 : 12;
        p.fill_rect(box,c.ground);
        const Face f{p,{pad+21,42},c};
        arc(p,f.c,19,0,360,c.actual,2);
        f.pointer(24,15,27,7,c.actual);
        f.text("Helm",{pad+88,33},26,c.text,600);
        f.text("SIMULATOR",{pad+90,57},11,c.quiet,600);
        const double x = box.width-pad-233;
        const std::string touches = "Touch  " + std::to_string((*settings).touches);
        f.text(touches,{x,31},16,(*settings).touches ? c.actual : c.quiet,600);
        f.text((*settings).last,{x,54},13,c.quiet);
        const double mid = (pad+160+x-79)*0.5;
        const double y = 28;
        f.dot({mid-98,y},5,c.actual);
        f.text("Reading",{mid-57,y},14,c.actual,600);
        f.dot({mid+27,y},5,c.order);
        f.text("Order",{mid+62,y},14,c.order,600);
        bool dirty = false;
        for (const std::shared_ptr<Instrument>& d : dials) {
            dirty = dirty || (*d).measured() != (*d).order();
        }
        f.text(dirty ? "Orders pending  ·  Apply or revert" : ((*settings).turn_face ? "Turn compass or drag a ring" : "Tap or drag any ring"),
               {mid,54},14,dirty ? c.order : c.quiet);
        p.draw_line({pad,box.height-86},{box.width-pad,box.height-86},c.line,1);
    }
};

void Invoke::operator()(gf::ButtonBase&) const {
    const std::shared_ptr<Station> host = station.lock();
    if (host && (*host).is_alive()) { (*host).command(action); }
}

void Instrument::notify() {
    const gf::Control::Ptr owner = parent();
    if (owner && (*owner).is_alive()) { (*owner).invalidate(gf::Dirty::paint); }
}
void Instrument::adjust(int direction) {
    if (drag) { return; }
    set(target+steps[index]*direction,false);
    ++(*settings).commits;
    notify();
}
void Instrument::finish(bool commit) {
    if (!drag) { return; }
    const double before = (*drag).before;
    drag.reset();
    if (commit) {
        ++(*settings).commits;
    } else {
        ++(*settings).cancellations;
        if (is_alive()) { set(before,false); }
    }
    if (is_alive()) {
        invalidate(gf::Dirty::paint);
        notify();
    }
}
void Instrument::on_mouse_down(gf::MouseEventArgs& event) {
    if (!drag && event.button == gf::PointerButton::primary) {
        const gf::PointerSource source = gf::pointer_source(event.pointer_id);
        if (source == gf::PointerSource::touch) { ++(*settings).touches; }
        (*settings).last = source == gf::PointerSource::touch ? "Touch contact" :
                           source == gf::PointerSource::pen ? "Pen" : "Mouse";
        const std::optional<double> next = pick(event.location);
        if (next) {
            drag.emplace(Gesture{event.pointer_id,target,*next});
            move_to(*next);
            invalidate(gf::Dirty::paint);
            event.handled = true;
        }
        notify();
    }
    Control::on_mouse_down(event);
}
void Instrument::on_mouse_move(gf::MouseEventArgs& event) {
    if (drag && (*drag).pointer == event.pointer_id) {
        const std::optional<double> next = pick(event.location);
        if (next) { move_to(*next); }
        event.handled = true;
    }
    Control::on_mouse_move(event);
}
void Instrument::on_mouse_up(gf::MouseEventArgs& event) {
    if (drag && (*drag).pointer == event.pointer_id && event.button == gf::PointerButton::primary) {
        const std::optional<double> next = pick(event.location);
        if (next) { move_to(*next); }
        finish(true);
        event.handled = true;
    }
    Control::on_mouse_up(event);
}
void Instrument::on_mouse_capture_changed() {
    if (drag && !has_pointer_capture()) { finish(false); }
    Control::on_mouse_capture_changed();
}
void Instrument::on_key_down(gf::KeyEventArgs& event) {
    switch (event.physical_key) {
    case gf::PhysicalKey::left: case gf::PhysicalKey::down: adjust(-1); break;
    case gf::PhysicalKey::right: case gf::PhysicalKey::up: adjust(1); break;
    case gf::PhysicalKey::escape: finish(false); break;
    default: Control::on_key_down(event); return;
    }
    event.handled = true;
}

bool capture(gf::OffscreenAttachment& attached, const std::string& file) {
    gf::OffscreenCaptureOptions options{};
    options.scale = 2.0;
    options.colour_scheme.set(gf::ColourScheme::light);
    const std::optional<gf::WindowCapture> image = attached.capture_window(options);
    std::vector<std::byte> bytes;
    if (!image || !gf::encode_window_capture_png(*image, bytes)) {
        return false;
    }
    const stxlib::OperationResult<stxlib::Path> path = stxlib::Path::parse_bytes(file.data(), file.size());
    if (path.failed()) {
        return false;
    }
    const stxlib::View<stxlib::Byte> content(stxlib::byte_view<const stxlib::Byte>(bytes.data()), bytes.size());
    return stxlib::write_file(*path.value(), content, stxlib::Durability::none).succeeded();
}


// Exercise the same routed input as the live controls. Tagged events
// check the toolkit route, never physical digitizer availability.
void point(gf::Window& window, Instrument& dial, double angle, gf::PointerAction action) {
    const Rect box = dial.arranged_bounds();
    const Geometry g = geometry(box,dial.which());
    gf::PointerEvent event{};
    event.action = action;
    if (action != gf::PointerAction::move) { event.button = gf::PointerButton::primary; }
    event.position = Axis(angle).at({box.x+g.center.x,box.y+g.center.y},g.radius);
    event.pointer_id = gf::contact_pointer_id(7U,false);
    static_cast<void>(window.dispatch_pointer(event));
}
int verify(Station& host, gf::Window& window) {
    using A = gf::PointerAction;
    Instrument& compass = *host.dials[heading];
    Instrument& log = *host.dials[speed];
    Instrument& tiller = *host.dials[rudder];
    Settings& state = *host.settings;
    point(window,compass,355,A::down);
    if (!compass.editing() || compass.order()!=326) { return 24; }
    point(window,compass,15,A::move);
    point(window,compass,15,A::up);
    if (compass.order()!=306 || state.commits!=1) { return 25; }
    if (!(*host.buttons[11]).perform_click() || state.turn_face) { return 26; }
    state.commits=0;
    state.touches=0;
    point(window,compass,359,A::down);
    if (!compass.editing() || compass.order()!=359) { return 10; }
    point(window,compass,1,A::move);
    point(window,compass,1,A::up);
    if (compass.order()!=1 || state.commits!=1 || state.touches!=1 || compass.measured()!=326) { return 11; }
    point(window,compass,1,A::down);
    point(window,compass,1,A::up);
    if (state.commits!=2) { return 12; }
    point(window,log,-135,A::down);
    if (log.order()!=-10) { return 13; }
    point(window,log,135,A::up);
    if (log.order()!=30) { return 14; }
    point(window,tiller,270,A::down);
    if (tiller.order()!=-35) { return 15; }
    point(window,tiller,90,A::move);
    if (tiller.order()!=35) { return 16; }
    window.release_pointer();
    if (tiller.order()!=-12 || state.cancellations!=1 || tiller.editing()) { return 17; }
    point(window,tiller,180,A::down);
    point(window,tiller,180,A::up);
    if (tiller.order()!=0 || state.touches!=5) { return 18; }
    if (!(*host.buttons[10]).perform_click() || tiller.measured()!=0 || compass.measured()!=1 || log.measured()!=30) { return 19; }
    if (!(*host.buttons[4]).perform_click() || tiller.order()!=-1) { return 20; }
    if (!(*host.buttons[9]).perform_click() || tiller.order()!=0) { return 21; }
    if (!(*host.buttons[7]).perform_click() || compass.measured()!=326) { return 22; }
    std::puts("Routed contact test passed. Six synthetic contacts, including capture loss and an unchanged release.");
    return 0;
}

#if defined(HELM_WAVESHARE)
int run_touch(gf::Application&, std::unique_ptr<gf::Window>, gf::ApplicationWindowOptions, std::string_view&);
#endif
int run(const bool interactive) {
    gf::install_built_in_effect_registry();
    gf::ApplicationConfig config{};
    config.theme.base = gf::ThemeBase::windows_professional;
    config.theme.effects = &gf::built_in_effect_registry();
    gf::ApplicationCreateResult created = gf::Application::create(std::move(config));
    if (!created) {
        return 1;
    }
    gf::Application& app = *created.application;
    const std::shared_ptr<Station> host = gf::make_control<Station>(gf::StableId("helm"));
    (*host).install(host);
    const gf::Size size{1120,668};
    std::unique_ptr<gf::Window> window = std::make_unique<gf::Window>(app,host,size);
    (*host).select_theme(true);
    if (!(*host).themed) { return 2; }
    if (interactive) {
        gf::ApplicationWindowOptions options{};
        options.title = "Helm   /   Bridge simulator";
        options.initial_size = size;
        options.minimum_size = {800,520};
#if defined(HELM_WAVESHARE)
        return run_touch(app,std::move(window),std::move(options),(*(*host).settings).last);
#else
        const gf::ApplicationResult result = app.run(std::move(window),std::move(options));
        return result.accepted() ? 0 : 3;
#endif
    }
    gf::OffscreenRasterCreateResult made = gf::OffscreenRaster::create();
    if (!made.succeeded()) { return 4; }
    const std::unique_ptr<gf::OffscreenRaster> raster = made.take_raster();
    gf::OffscreenAttachment attached(*raster,*window);
    (*window).perform_layout();
    if (!capture(attached,"helm.png")) { return 5; }
    if (!(*(*host).buttons[8]).perform_click() || (*(*host).dials[0]).order()!=12) { return 6; }
    if (!capture(attached,"turn.png")) { return 7; }
    if (!(*(*host).buttons[6]).perform_click() || (*(*host).settings).night) { return 8; }
    if (!capture(attached,"day.png")) { return 9; }
    if (!(*(*host).buttons[7]).perform_click()) { return 23; }
    const int tested = verify(*host,*window);
    if (tested) { return tested; }
    std::puts("Helm checks passed");
    return 0;
}
} // namespace bridge
int main(int argc, char** argv) {
    const bool check = argc == 2 && std::string_view(argv[1]) == "--check";
    const int result = bridge::run(!check);
    std::printf("Helm exit %d\n",result);
    return result;
}
