// Gate class: a one-logical-pixel mark covers a device pixel at every scale.
//
// A text control's caret is drawn one logical pixel wide. At every scale
// from 1 to 2, and wherever the control sits within a logical pixel, it
// must cover at least one device pixel. That holds for a field that is
// empty or not, single-line or multiline, and for every text control:
// TextBox (single-line and multiline) and RichTextBox. Painting snaps
// each edge of a fill and of a rectangle clip to the nearest device-pixel
// boundary, halves upward (owner decision L-Q8). The painter below keeps
// the clip stack and measures each mark through it with that rule.
//
// The negative control measures through the rule the caret was drawn
// under before: the text's own clip. At the first boundary that clip
// leaves half a logical pixel, and at 1.5 it snaps to nothing for a
// quarter of the offsets. The check must see that loss, or it has stopped
// measuring.
//
// Ported from gui_forms_tests tests/input_controls_tests.cpp
// (test_caret_covers_a_device_pixel_at_every_scale, 56c72ed5) and widened
// to every text control. The original stays there.

#include <gui_forms/controls/rich_text_box.hpp>
#include <gui_forms/input_controls.hpp>
#include <gui_forms/window.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace gui_forms;

void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// A painter that draws nothing: the window's paint lays the control out.
class LayoutPainter final : public Painter {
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

// A painter that keeps the clip stack and records each fill with the
// clips it is drawn under, in the control's coordinates.
class MarkPainter final : public Painter {
public:
    struct Fill {
        Rect rect{};
        std::vector<Rect> clips{};
    };

    void save() override { stack_.push_back(state_); }
    void restore() override {
        if (!stack_.empty()) {
            state_ = stack_.back();
            stack_.pop_back();
        }
    }
    void translate(Point offset) override {
        state_.origin.x += offset.x;
        state_.origin.y += offset.y;
    }
    void clip_rect(Rect rect) override {
        const Rect placed{rect.x + state_.origin.x, rect.y + state_.origin.y, rect.width, rect.height};
        state_.clips.push_back(placed);
    }
    void clip_rounded_rect(Rect rect, double) override { clip_rect(rect); }
    void fill_rect(Rect rect, Color) override {
        const Rect placed{rect.x + state_.origin.x, rect.y + state_.origin.y, rect.width, rect.height};
        fills.push_back(Fill{placed, state_.clips});
    }
    void stroke_rect(Rect, Color, double) override {}
    void draw_line(Point, Point, Color, double) override {}
    void draw_text_utf8(Point, std::string_view, FontSpec, Color) override {}
    void draw_image(ImageId, Rect, double) override {}

    std::vector<Fill> fills{};

private:
    struct State {
        Point origin{};
        std::vector<Rect> clips{};
    };
    State state_{};
    std::vector<State> stack_{};
};

// The device edge a logical edge at `x` snaps to when the control's
// origin sits at `origin` logical pixels and the scale is `scale` (L-Q8).
double snapped_device_edge(const double x, const double origin, const double scale) {
    const double device = std::floor((x + origin) * scale + 0.5);
    return device;
}

// The device pixels a fill covers across, through its clips, each edge
// snapped on its own. `narrow_innermost` measures through the innermost
// clip less one logical pixel on each side: the text's own clip, the
// negative control.
double covered_device_width(const MarkPainter::Fill& fill, const double origin, const double scale,
                            const bool narrow_innermost) {
    double left = snapped_device_edge(fill.rect.x, origin, scale);
    double right = snapped_device_edge(fill.rect.right(), origin, scale);
    for (std::size_t index = 0U; index < fill.clips.size(); ++index) {
        Rect clip = fill.clips[index];
        if (narrow_innermost && index + 1U == fill.clips.size()) {
            clip = Rect{clip.x + 1.0, clip.y, std::max(0.0, clip.width - 2.0), clip.height};
        }
        left = std::max(left, snapped_device_edge(clip.x, origin, scale));
        right = std::min(right, snapped_device_edge(clip.right(), origin, scale));
    }
    const double covered = std::max(0.0, right - left);
    return covered;
}

// One text control, focused with its caret at the end of its text.
struct MarkCase {
    std::string name{};
    Control::Ptr control{};
    Size size{};
    bool empty{};
};

struct MarkResult {
    // A placement where the old rule (the text's own clip) left nothing.
    bool old_rule_lost_a_mark{};
};

// Paints `control` at every scale and every placement within a logical
// pixel, and checks that its caret's fill covers a device pixel. `Field`
// is the control's type, for its parts().
template <typename Field>
MarkResult check_caret(const MarkCase& mark) {
    const std::shared_ptr<Field> field = std::static_pointer_cast<Field>(mark.control);
    const double scales[] = {1.0, 1.25, 1.5, 1.75, 2.0};
    MarkResult result{};
    (*field).set_requested_bounds({0.0, 0.0, mark.size.width, mark.size.height});
    Window window(mark.control, mark.size);
    require(window.request_focus(mark.control), mark.name + ": the fixture focuses the field");
    const Utf8Offset end((*field).text.read().size());
    (*field).select(end, end);
    const Rect area{0.0, 0.0, mark.size.width, mark.size.height};
    for (const double scale : scales) {
        window.set_scale(scale);
        LayoutPainter layout;
        static_cast<void>(window.paint(layout, area));
        const PartGeometry caret = (*field).parts().caret;
        require(caret.present, mark.name + ": a focused field with no selection declares its caret");
        MarkPainter painter;
        (*field).on_paint(painter, area);
        const MarkPainter::Fill* drawn = nullptr;
        for (const MarkPainter::Fill& fill : painter.fills) {
            if (fill.rect.width == 1.0 && fill.rect.y == caret.bounds.y && fill.rect.height == caret.bounds.height) {
                drawn = &fill;
            }
        }
        require(drawn != nullptr, mark.name + ": the focused field paints its caret one logical pixel wide");
        // 64 steps within a logical pixel reach every device fraction at
        // these scales.
        for (int step = 0; step < 64; ++step) {
            const double origin = 10.0 + static_cast<double>(step) / 64.0;
            if (covered_device_width(*drawn, origin, scale, false) < 1.0) {
                const std::string message = mark.name + ": the caret covers no device pixel at scale " +
                                            std::to_string(scale) + ", offset " + std::to_string(step) + "/64";
                throw std::runtime_error(message);
            }
            if (mark.empty && covered_device_width(*drawn, origin, scale, true) < 1.0) {
                result.old_rule_lost_a_mark = true;
            }
        }
    }
    return result;
}

std::shared_ptr<TextBox> text_box(const StableIdLiteral id, const char* text, const bool multiline) {
    std::shared_ptr<TextBox> box = make_control<TextBox>(StableId(id), std::string(text));
    (*box).multiline = multiline;
    return box;
}

void test_every_text_control_caret_covers_a_device_pixel() {
    std::vector<MarkCase> text_boxes;
    text_boxes.push_back(MarkCase{"single-line TextBox, empty", text_box("gate.caret.single.empty", "", false),
                                  Size{180.0, 30.0}, true});
    text_boxes.push_back(MarkCase{"single-line TextBox, with text", text_box("gate.caret.single.text", "ab", false),
                                  Size{180.0, 30.0}, false});
    text_boxes.push_back(MarkCase{"multiline TextBox, empty", text_box("gate.caret.multi.empty", "", true),
                                  Size{180.0, 60.0}, true});
    text_boxes.push_back(MarkCase{"multiline TextBox, with text", text_box("gate.caret.multi.text", "ab", true),
                                  Size{180.0, 60.0}, false});
    bool old_rule_lost_a_mark = false;
    for (const MarkCase& mark : text_boxes) {
        const MarkResult result = check_caret<TextBox>(mark);
        old_rule_lost_a_mark = old_rule_lost_a_mark || result.old_rule_lost_a_mark;
    }
    const MarkCase rich{"RichTextBox, empty", make_control<RichTextBox>(StableId("gate.caret.rich.empty")),
                        Size{180.0, 60.0}, true};
    const MarkResult rich_result = check_caret<RichTextBox>(rich);
    old_rule_lost_a_mark = old_rule_lost_a_mark || rich_result.old_rule_lost_a_mark;
    require(old_rule_lost_a_mark,
            "the negative control: under the text's own clip an empty field's caret snaps to nothing somewhere");
}

} // namespace

int main() {
    try {
        test_every_text_control_caret_covers_a_device_pixel();
    } catch (const std::exception& error) {
        std::cerr << "thin_marks_gate: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    std::cout << "thin_marks_gate: passed\n";
    return EXIT_SUCCESS;
}
