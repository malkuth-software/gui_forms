// The graphics-stress page: up to 4000 small shapes moving at once, with a
// counter of what each frame cost: the engine's settle and draw time, the
// nodes drawn, the rectangles and pixels repaired, and the frames shown per
// second. The counter's text changes once a second, not per frame.

#include "graphics_exhibit.hpp"

#include "gui_forms/controls/label.hpp"
#include "gui_forms/controls/track_bar.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "stxlib/math.hpp"
#include "stxlib/rounding.hpp"
#include "gui_forms/diagnostics/fail_fast/fail_fast.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms::gallery::pages {
namespace {

constexpr std::size_t most_shapes = 4000U;

class StressContent final {
public:
    void build(std::uint32_t width, std::uint32_t height, double scale) {
        scene2d_.reset(width, height, scale);
        build_scene(scene2d_.logical);
    }

    [[nodiscard]] graphics::GraphicsPresented present(graphics::GraphicsPresenter& presenter) {
        return presenter.present(scene2d_.scene);
    }

    void set_counter(std::shared_ptr<Label> counter) { counter_ = std::move(counter); }

    void set_count(std::size_t count) {
        wanted_ = std::clamp<std::size_t>(count, 1U, most_shapes);
        fit_count();
        if (counter_) {
            set_motion(percent_);
        }
    }

    void set_motion(std::size_t percent) {
        percent_ = std::min<std::size_t>(percent, 100U);
        reset_counter();
        const std::string population = std::to_string(wanted_);
        (*counter_).text = population + (percent_ == 0U ? " shapes · stationary" : " shapes · measuring…");
    }

    [[nodiscard]] bool advance(double seconds) {
        const std::size_t moving = (shapes_.size() * percent_ + 99U) / 100U;
        for (std::size_t index = 0U; index < moving; ++index) {
            Shape& shape = shapes_[index];
            shape.x += shape.dx * seconds;
            shape.y += shape.dy * seconds;
            if (shape.x < 0.0 || shape.x > scene2d_.logical.width) {
                shape.dx = -shape.dx;
                shape.x = std::clamp(shape.x, 0.0, scene2d_.logical.width);
            }
            if (shape.y < 0.0 || shape.y > scene2d_.logical.height) {
                shape.dy = -shape.dy;
                shape.y = std::clamp(shape.y, 0.0, scene2d_.logical.height);
            }
            shape.angle += shape.spin * seconds;
            const graphics::GraphicsTransform pose = graphics::GraphicsTransform::rotation(shape.angle)
                                                         .then(graphics::GraphicsTransform::translation(shape.x, shape.y));
            static_cast<void>(scene2d_.scene.set_transform(shape.node, pose));
        }
        return moving != 0U;
    }

    void presented(const graphics::GraphicsPresented& frame, double now_seconds) {
        if (frame.outcome != graphics::GraphicsPresentOutcome::published) {
            return;
        }
        frames_ = frames_ + 1U;
        draw_microseconds_ = draw_microseconds_ + frame.draw_microseconds;
        nodes_ = nodes_ + frame.statistics.nodes_drawn;
        rectangles_ = rectangles_ + frame.statistics.rectangles_repaired;
        pixels_ = pixels_ + frame.statistics.pixels_repaired;
        if (window_start_ < 0.0) {
            window_start_ = now_seconds;
        }
        const double elapsed = now_seconds - window_start_;
        if (elapsed < 1.0) {
            return;
        }
        const double count = static_cast<double>(frames_);
        std::array<char, 200> text{};
        static_cast<void>(std::snprintf(text.data(), text.size(),
                      "%zu shapes · draw %.2f ms a frame · %.0f nodes · %.1f rectangles · %.0f px repaired · %.0f fps",
                      shapes_.size(), static_cast<double>(draw_microseconds_) / count / 1000.0,
                      static_cast<double>(nodes_) / count, static_cast<double>(rectangles_) / count,
                      static_cast<double>(pixels_) / count, count / elapsed));
        if (counter_) {
            (*counter_).text = std::string(text.data());
        }
        reset_counter();
        window_start_ = now_seconds;
    }

    void reset_counter() {
        frames_ = 0U;
        draw_microseconds_ = 0U;
        nodes_ = 0U;
        rectangles_ = 0U;
        pixels_ = 0U;
        window_start_ = -1.0;
    }

    [[nodiscard]] bool pointer(PointerAction, Point) { return false; }

private:
    struct Shape final {
        graphics::GraphicsNodeId node{};
        double x{};
        double y{};
        double dx{};
        double dy{};
        double angle{};
        double spin{};
    };

    void build_scene(Size) {
        shapes_.clear();
        seed_ = 0x9e3779b97f4a7c15U;
        scene2d_.scene.set_background(paper);
        for (std::size_t sides = 3U; sides < 3U + paths_.size(); ++sides) {
            // index: sides runs from 3 below 3 + paths_.size(), so sides - 3 < paths_.size().
            paths_[sides - 3U] = regular_polygon(sides, 5.0 + static_cast<double>(sides));
        }
        fit_count();
    }

    // Adds or removes shapes to the wanted count; the rest keep moving.
    void fit_count() {
        while (shapes_.size() > wanted_) {
            static_cast<void>(scene2d_.scene.remove(shapes_.back().node));
            shapes_.pop_back();
        }
        while (shapes_.size() < wanted_) {
            const std::size_t index = shapes_.size();
            // A fixed sequence, so runs are comparable.
            seed_ = seed_ * 6364136223846793005U + 1442695040888963407U;
            const double a = static_cast<double>((seed_ >> 33U) & 0xffffU) / 65535.0;
            const double b = static_cast<double>((seed_ >> 17U) & 0xffffU) / 65535.0;
            Shape shape{};
            shape.x = a * scene2d_.logical.width;
            shape.y = b * scene2d_.logical.height;
            const double heading = 6.283185307179586 * a + 3.0 * b;
            const double speed = 40.0 + 120.0 * b;
            shape.dx = speed * stxlib::math::cos(heading);
            shape.dy = speed * stxlib::math::sin(heading);
            shape.spin = (a - 0.5) * 4.0;
            // The first four shapes own the source paths. Removing from
            // the back always retires their instances before their slots.
            const std::size_t kind = index % paths_.size();
            const graphics::GraphicsTransform start = graphics::GraphicsTransform::translation(shape.x, shape.y);
            const graphics::GraphicsPaint paint = graphics::GraphicsPaint::solid(exhibit_color(index));
            const graphics::GraphicsAdded added =
                index < paths_.size() ? scene2d_.scene.add_fill(paths_[kind].view(), PolygonFillRule::nonzero, paint)
                                      : scene2d_.scene.add_instance(shapes_[kind].node, start);
            if (added.check != graphics::GraphicsCheck::ok) {
                gui_forms::fail_fast("gallery.graphics.stress", "stress scene creation failed");
            }
            shape.node = added.id;
            if (index < paths_.size()) {
                static_cast<void>(scene2d_.scene.set_transform(shape.node, start));
            } else {
                static_cast<void>(scene2d_.scene.set_paint(shape.node, paint));
            }
            shapes_.push_back(shape);
        }
    }

    std::shared_ptr<Label> counter_{};
    std::array<PaintPath, 4> paths_{};
    std::vector<Shape> shapes_{};
    std::size_t wanted_{500U};
    std::size_t percent_{100U};
    std::uint64_t seed_{0x9e3779b97f4a7c15U};
    std::uint64_t frames_{};
    std::uint64_t draw_microseconds_{};
    std::uint64_t nodes_{};
    std::uint64_t rectangles_{};
    std::uint64_t pixels_{};
    double window_start_{-1.0};
    ExhibitScene2D scene2d_{};
};

class GraphicsStressPage final : public gui_forms::Component {
public:
    GraphicsStressPage(const std::shared_ptr<Surface>& body, PageContext& context) {
        Surface& page = *body;
        add_page_heading(page, "graphics-stress", "STRESS",
                         "Set the population and the percentage in motion. At zero the scene stops requesting frames.");
        count_ = make_control<TrackBar>(StableId("gallery.graphics-stress.count"));
        (*count_).accessible_name = "Shapes";
        (*count_).set_range(1.0, static_cast<double>(most_shapes));
        (*count_).value = 500.0;
        (*count_).show_ticks = false;
        page.add_at(label("gallery.graphics-stress.population", "Shapes", 11.0, 600, "ink"), {24.0, 95.0, 50.0, 22.0});
        page.add_at(count_, {74.0, 92.0, 144.0, 28.0});
        motion_ = make_control<TrackBar>(StableId("gallery.graphics-stress.motion"));
        (*motion_).accessible_name = "Percent moving";
        (*motion_).set_range(0.0, 100.0);
        (*motion_).value = 100.0;
        (*motion_).show_ticks = false;
        motion_text_ = label("gallery.graphics-stress.percent", "Move 100%", 11.0, 600, "ink");
        page.add_at(motion_text_, {236.0, 95.0, 76.0, 22.0});
        page.add_at(motion_, {312.0, 92.0, 132.0, 28.0});
        counter_ = label("gallery.graphics-stress.counter", "Measuring…", 11.0, 600, "ink");
        page.add_at(counter_, {460.0, 96.0, 504.0, 22.0});
        exhibit_ = add_exhibit<StressContent>(page, context, "gallery.graphics-stress.view", "Stress exhibit",
                                              Rect{24.0, 128.0, 940.0, 484.0});
        (*exhibit_).content().set_counter(counter_);
        on((*motion_).value_changed(), *this, &GraphicsStressPage::on_motion);
        on((*count_).value_changed(), *this, &GraphicsStressPage::on_count);
    }

private:
    void on_motion(double value) {
        const std::size_t percent = static_cast<std::size_t>(stxlib::round_to_i64_saturated(value));
        (*exhibit_).content().set_motion(percent);
        (*exhibit_).wake();
        (*motion_text_).text = "Move " + std::to_string(percent) + "%";
    }

    void on_count(double value) {
        (*exhibit_).content().set_count(static_cast<std::size_t>(stxlib::round_to_i64_saturated(value)));
        (*exhibit_).wake();
    }

    std::shared_ptr<TrackBar> motion_;
    std::shared_ptr<Label> motion_text_;
    std::shared_ptr<TrackBar> count_;
    std::shared_ptr<Label> counter_;
    std::shared_ptr<GraphicsExhibit<StressContent>> exhibit_;
};

} // namespace

void add_graphics_stress(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<GraphicsStressPage>(page, *context));
}

} // namespace gui_forms::gallery::pages
