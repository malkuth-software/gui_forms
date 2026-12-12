#include "gui_forms/controls/instrument_arc.hpp"
#include "gui_forms/controls/radial_gauge.hpp"
#include "gui_forms/controls/linear_gauge.hpp"
#include "gui_forms/control/product/resolved_product.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "gui_forms/window.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>

namespace {
using namespace gui_forms;

void check(bool passed, const char* reason) {
    if (!passed) { std::fprintf(stderr,"FAIL %s\n",reason); std::abort(); }
}

template<typename Gauge>
void caption(std::string_view sheet) {
    const std::shared_ptr<Gauge> gauge = make_control<Gauge>(StableId("example.gauge"));
    (*gauge).set_range(-20,100);
    (*gauge).value = 0;
    (*gauge).show_value = true;
    Window window(gauge, {320,320}, std::make_shared<ApplicationResources>());
    window.perform_layout();
    const Rect baseline = (*gauge).parts().caption.bounds;
    check((*gauge).set_theme_sheet(sheet), "caption style");
    window.perform_layout();
    const Rect bigger = (*gauge).parts().caption.bounds;
    std::fprintf(stderr,"caption %.1fx%.1f -> %.1fx%.1f\n",baseline.width,baseline.height,bigger.width,bigger.height);
    check(bigger.height > baseline.height && bigger.width > baseline.width, "measured named caption");
    static_cast<void>((*gauge).set_theme_sheet(""));
    window.perform_layout();
    check((*gauge).parts().caption.bounds == baseline, "caption restored");
    (*gauge).show_value = false;
    check((*gauge).parts().caption.bounds.empty(), "hidden");
    for (double step : {0.001, 10.0, 17.0, 120.0, 121.0}) {
        (*gauge).tick_frequency = step;
        const std::vector<double> ticks = (*gauge).tick_ratios();
        check(ticks.size() <= 101 && ticks.size() >= 2 && ticks.front() == 0 && ticks.back() == 1, "tick limits");
    }
}
}
int main() {
    caption<RadialGauge>("radial-gauge::part(caption) { font-size: 38px; }");
    caption<LinearGauge>("linear-gauge::part(caption) { font-size: 38px; }");
    plots::Scale domain{};
    domain.domain.minimum = -20;
    domain.domain.maximum = 100;
    for (double sweep : {-270.0,270.0}) {
        const InstrumentArc scale = InstrumentArc::make(domain, -135, sweep, 0).value();
        check(scale.fill(0).sweep == 0, "neutral");
        check(scale.fill(-20).sweep == -sweep/6, "signed origin");
        for (int i=-20; i<=100; ++i) {
            double sine{},cosine{};
            stxlib::math::sincos(scale.angle(i)*0.017453292519943295,sine,cosine);
            const double value = scale.pick({sine*120,-cosine*120},70,140).value();
            check(std::abs(value-i)<1e-7, "angular inverse");
        }
    }
    check(InstrumentArc::shortest_turn(359,1) == 2, "north");
    std::puts("gauge checks passed");
}
