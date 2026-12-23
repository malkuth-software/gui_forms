// The framebuffer panel: a small GUI.Forms program for a touch screen run
// straight on the framebuffer (docs/user/running-on-a-framebuffer.md). It
// shows what a first run on a new board checks:
// - three swatches, red, green and blue, each named: a swatch whose colour
//   does not match its name means the framebuffer's channel order is not
//   the one the host used (GUI_FORMS_FRAMEBUFFER_ORDER);
// - large buttons that count taps, and one small button: a tap just
//   outside the small one still presses it (the touch rule grows small
//   targets by the fixed finger size), a mouse click there does not;
// - a text box for the keyboard.
// The layout is a FlexPanel flow: it is laid out when the window's size
// or a text changes, never per event. Close it with the window's close
// control, or stop it with SIGTERM or Ctrl+C; the terminal comes back.

#include <gui_forms/application.hpp>
#include <gui_forms/controls/button.hpp>
#include <gui_forms/controls/flex_panel.hpp>
#include <gui_forms/controls/label.hpp>
#include <gui_forms/controls/text_box.hpp>
#include <gui_forms/window.hpp>

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace framebuffer_panel {

namespace gf = gui_forms;

// A flat colour with its name beside it: the channel-order check.
class Swatch final : public gf::Control {
public:
    Swatch(gf::StableId id, const gf::Color colour, std::string label)
        : Control(std::move(id)), colour_(colour), name_(std::move(label)) {
        accessible_name = name_;
    }
    void on_paint(gf::Painter& painter, gf::Rect local_damage) override {
        static_cast<void>(local_damage);
        const gf::Rect area = client_rectangle();
        painter.fill_rect(area, colour_);
    }

private:
    gf::Color colour_;
    std::string name_;
};

gf::LengthPercentage pixels(const double value) {
    gf::LengthPercentage length{};
    length.length = gf::LogicalLength{value};
    return length;
}

// A flex item that keeps the size it was given.
gf::FlexItemLayout as_authored() {
    gf::FlexItemLayout layout{};
    layout.flex.grow = gf::FlexFactor{0.0};
    layout.flex.shrink = gf::FlexFactor{0.0};
    return layout;
}

std::shared_ptr<gf::FlexPanel> row(const std::string& id) {
    std::shared_ptr<gf::FlexPanel> panel = gf::make_control<gf::FlexPanel>(gf::StableId(id));
    (*panel).flex_direction = gf::FlexDirection::row;
    (*panel).flex_wrap = gf::FlexWrap::wrap;
    (*panel).align_items = gf::LayoutAlignment::center;
    (*panel).column_gap = pixels(16.0);
    (*panel).row_gap = pixels(16.0);
    return panel;
}

// A child the flow gives a fixed width and height (its flex item's CSS
// width and height), not placed by coordinates.
void add_sized(gf::FlexPanel& parent, const std::shared_ptr<gf::Control>& child, const double width,
               const double height) {
    gf::FlexItemLayout layout = as_authored();
    layout.width = gf::SizeValue{gf::SizeKind::length_percentage, pixels(width)};
    layout.height = gf::SizeValue{gf::SizeKind::length_percentage, pixels(height)};
    parent.add_child(child);
    parent.set_item_layout(*child, layout);
}

// The taps counted, shown in the status label.
struct Counter final {
    std::shared_ptr<gf::Label> status;
    std::uint32_t taps{};
};

struct CountTap final {
    std::shared_ptr<Counter> counter;
    std::string name;
    void operator()(gf::ButtonBase& pressed) const {
        static_cast<void>(pressed);
        (*counter).taps += 1;
        (*(*counter).status).text = name + " pressed. Taps: " + std::to_string((*counter).taps);
    }
};

struct Panel final {
    std::unique_ptr<gf::Window> window;
    std::shared_ptr<Counter> counter;
    std::vector<gf::SubscriptionToken> tokens;
};

Panel make_panel() {
    Panel made{};
    const std::shared_ptr<gf::FlexPanel> root = gf::make_control<gf::FlexPanel>(gf::StableId("panel.root"));
    (*root).flex_direction = gf::FlexDirection::column;
    (*root).align_items = gf::LayoutAlignment::flex_start;
    (*root).row_gap = pixels(24.0);
    (*root).padding = gf::Insets{24.0, 24.0, 24.0, 24.0};

    const std::shared_ptr<gf::Label> title =
        gf::make_control<gf::Label>(gf::StableId("panel.title"), "GUI.Forms on the framebuffer");
    (*root).add_child(title);
    (*root).set_item_layout(*title, as_authored());

    const std::shared_ptr<gf::FlexPanel> swatches = row("panel.swatches");
    const gf::Color colours[3] = {gf::Color::rgba(220, 30, 30), gf::Color::rgba(30, 170, 60),
                                  gf::Color::rgba(30, 70, 220)};
    const char* const names[3] = {"red", "green", "blue"};
    for (std::size_t index = 0; index < 3; ++index) {
        const std::string id = std::string("panel.swatch.") + names[index];
        add_sized(*swatches, gf::make_control<Swatch>(gf::StableId(id), colours[index], names[index]), 96.0, 64.0);
        const std::shared_ptr<gf::Label> name = gf::make_control<gf::Label>(gf::StableId(id + ".name"), names[index]);
        (*swatches).add_child(name);
        (*swatches).set_item_layout(*name, as_authored());
    }
    (*root).add_child(swatches);
    (*root).set_item_layout(*swatches, as_authored());

    made.counter = std::make_shared<Counter>();
    (*made.counter).status = gf::make_control<gf::Label>(gf::StableId("panel.status"), "Tap a button.");

    const std::shared_ptr<gf::FlexPanel> buttons = row("panel.buttons");
    const char* const labels[3] = {"One", "Two", "Three"};
    // Stable IDs are lowercase segments (StableId's rule); the labels are not.
    const char* const ids[3] = {"one", "two", "three"};
    for (std::size_t index = 0; index < 3; ++index) {
        const std::shared_ptr<gf::Button> button =
            gf::make_control<gf::Button>(gf::StableId(std::string("panel.button.") + ids[index]), labels[index]);
        add_sized(*buttons, button, 160.0, 64.0);
        made.tokens.push_back((*button).clicked().subscribe(CountTap{made.counter, labels[index]}));
    }
    // A small target: the touch rule's grown size presses it from a
    // finger's width around it.
    const std::shared_ptr<gf::Button> small = gf::make_control<gf::Button>(gf::StableId("panel.button.small"), "s");
    add_sized(*buttons, small, 24.0, 20.0);
    made.tokens.push_back((*small).clicked().subscribe(CountTap{made.counter, "Small"}));
    (*root).add_child(buttons);
    (*root).set_item_layout(*buttons, as_authored());

    (*root).add_child((*made.counter).status);
    (*root).set_item_layout(*(*made.counter).status, as_authored());

    const std::shared_ptr<gf::TextBox> text = gf::make_control<gf::TextBox>(gf::StableId("panel.text"));
    (*text).accessible_name = "Type here";
    add_sized(*root, text, 360.0, 40.0);

    made.window = std::make_unique<gf::Window>(root, gf::Size{800.0, 480.0});
    return made;
}

} // namespace framebuffer_panel

int main() {
    namespace gf = gui_forms;
    gf::ApplicationCreateResult created = gf::Application::create(gf::ApplicationConfig{});
    if (!created) {
        std::cerr << "framebuffer panel: the application did not start\n";
        return 1;
    }
    gf::Application& application = *created.application;
    framebuffer_panel::Panel panel = framebuffer_panel::make_panel();
    gf::ApplicationWindowOptions options{};
    options.title = "Framebuffer panel";
    options.initial_size = {800.0, 480.0};
    const gf::ApplicationResult result = application.run(std::move(panel.window), std::move(options));
    const gf::ApplicationResult ended = gf::Application::shutdown();
    if (!result.accepted()) {
        // A framebuffer that did not open is named on the standard error by
        // the host; this is the run's own answer.
        std::cerr << "framebuffer panel: the run ended with host code " << result.native_exit_code << '\n';
    }
    return result.accepted() && ended.accepted() ? 0 : 1;
}
