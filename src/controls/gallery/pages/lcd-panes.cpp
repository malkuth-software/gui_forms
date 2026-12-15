#include "../../../core/collections/array.hpp"
#include "demo_parts.hpp"
#include "gui_forms/controls/button.hpp"
#include "gui_forms/controls/lcd_gauge.hpp"
#include "gui_forms/controls/lcd_pane.hpp"
#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

// The lcd-panes page: the LCD pane and the LCD needle gauge (owner,
// 2026-11-29; theme-perception/LCD-PANE.md) in gui.material, whose base
// sets every number the two draw with. The page shows the pane with its
// lamp off and on, each lamp mode (timed, with a button that notes
// activity; slow blink; flash), the green lamp, and dots set under the
// text as a level bar and a battery icon; then the gauge at several values
// with its lamp off and on. Each LCD control takes gui.material as its
// theme override, so the page reads the same under any Gallery theme.
namespace gui_forms::gallery::pages {
namespace {

// The page's grid, in design units: three pane columns, a caption above
// each control.
constexpr std::array<double, 3> pane_columns{24.0, 344.0, 664.0};
constexpr double pane_width = 280.0;
constexpr double pane_height = 56.0;
constexpr double tall_pane_height = 96.0;
constexpr double caption_height = 18.0;
constexpr double caption_gap = 20.0;
constexpr double first_row = 96.0;
constexpr double row_step = 96.0;
constexpr std::array<double, 4> gauge_columns{24.0, 268.0, 512.0, 756.0};
constexpr double gauge_top = 446.0;
constexpr double gauge_width = 230.0;
constexpr double gauge_height = 136.0;

// One pane of the page: its id stem, caption, text and lamp.
struct PaneSample final {
    std::string_view stem{};
    std::string_view caption{};
    std::string_view text{};
    LcdBacklight backlight{LcdBacklight::off};
    bool green{};
};

constexpr stx::Array<PaneSample, 6> pane_samples{{
    {"off", "Lamp off: the room's light", "CALL 0412 7781", LcdBacklight::off, false},
    {"on", "Lamp on (aqua, the default)", "MSG 3 NEW", LcdBacklight::on, false},
    {"green", "Lamp on, green", "TEMP 21.5 C", LcdBacklight::on, true},
    {"timed", "Timed: lit on activity", "PAGE FROM DESK", LcdBacklight::timed, false},
    {"blink", "Slow blink", "STANDBY", LcdBacklight::slow_blink, false},
    {"flash", "Flash (under 3 Hz)", "ALERT  ALERT", LcdBacklight::flash, false},
}};

// One gauge of the page: its value and lamp.
struct GaugeSample final {
    std::string_view stem{};
    std::string_view caption{};
    double value{};
    LcdBacklight backlight{LcdBacklight::off};
};

constexpr stx::Array<GaugeSample, 4> gauge_samples{{
    {"low", "12 kPa, lamp off", 12.0, LcdBacklight::off},
    {"middle", "47 kPa, lamp off", 47.0, LcdBacklight::off},
    {"high", "63 kPa, lamp on", 63.0, LcdBacklight::on},
    {"full", "88 kPa, lamp on", 88.0, LcdBacklight::on},
}};

// A level bar of ten blocks, `lit` of them lit, and a battery icon at its
// right, on a grid of `columns` x `rows` dots: the dots the tall pane sets
// under its two lines of text.
engine_lcd::DotBuffer bar_and_battery(std::uint32_t columns, std::uint32_t rows, std::uint32_t lit) {
    engine_lcd::DotBuffer dots(columns, rows);
    constexpr std::uint32_t bar_row = 34U;
    constexpr std::uint32_t block = 6U;
    constexpr std::uint32_t gap = 2U;
    for (std::uint32_t index = 0U; index < 10U; ++index) {
        const std::uint32_t left = 2U + index * (block + gap);
        // An unlit block keeps its outline's foot, so the scale reads.
        dots.fill(left, bar_row + 4U, block, 1U, true);
        if (index < lit) {
            dots.fill(left, bar_row, block, 4U, true);
        }
    }
    constexpr std::uint32_t battery_left = 100U;
    constexpr std::uint32_t battery_width = 16U;
    constexpr std::uint32_t battery_height = 5U;
    dots.fill(battery_left, bar_row, battery_width, 1U, true);
    dots.fill(battery_left, bar_row + battery_height - 1U, battery_width, 1U, true);
    dots.fill(battery_left, bar_row, 1U, battery_height, true);
    dots.fill(battery_left + battery_width - 1U, bar_row, 1U, battery_height, true);
    dots.fill(battery_left + battery_width, bar_row + 1U, 2U, battery_height - 2U, true);
    dots.fill(battery_left + 2U, bar_row + 2U, 8U, 1U, true);
    return dots;
}

class LcdPanesPage final : public gui_forms::Component {
public:
    explicit LcdPanesPage(const std::shared_ptr<Surface>& body) : body_(body) {}

    void build() {
        Surface& body = *body_;
        add_page_heading(body, "lcd", "LCD PANES",
                         "A reflective dot-matrix pane and a needle gauge on the same pearly film, in gui.material: "
                         "the lamp off and on, each lamp mode, and the gauge at several values.");
        const std::shared_ptr<const Theme> material = familiar_theme(FamiliarTheme::gui_material);
        std::size_t next_pane_samples_position = 0;
        for (const PaneSample& pane_samples_item : pane_samples.view()) {
            const std::size_t index = next_pane_samples_position;
            ++next_pane_samples_position;
            const PaneSample& sample = pane_samples_item;
            const double x = pane_columns[index % pane_columns.size()];
            const double y = first_row + row_step * static_cast<double>(index / pane_columns.size());
            caption(body, sample.stem, sample.caption, x, y);
            const std::string id = std::string("gallery.lcd.pane.") + std::string(sample.stem);
            std::shared_ptr<LcdPane> pane = make_control<LcdPane>(StableId(id));
            (*pane).text = std::string(sample.text);
            (*pane).backlight = sample.backlight;
            if (sample.green) {
                (*pane).lamp_color = stxlib::Optional<Color>::of(engine_lcd::green_lamp);
            }
            (*pane).set_theme_override(material);
            body.add_at(pane, {x, y + caption_gap, pane_width, pane_height});
            if (sample.backlight == LcdBacklight::timed) {
                timed_ = pane;
            }
        }
        const double tall_y = first_row + row_step * 2.0;
        caption(body, "bar", "Dots under the text: a level bar and a battery", pane_columns[0], tall_y);
        std::shared_ptr<LcdPane> tall = make_control<LcdPane>(StableId("gallery.lcd.pane.bar"));
        (*tall).text = "LINK  GOOD\nCH 14  -62 dBm";
        (*tall).backlight = LcdBacklight::on;
        (*tall).set_theme_override(material);
        // The grid of a 280 x 96 pane under gui.material's default ink: 133
        // columns by 41 rows (the pane less its glass margin, at the pitch).
        (*tall).set_icon_dots(bar_and_battery(133U, 41U, 7U));
        body.add_at(tall, {pane_columns[0], tall_y + caption_gap, pane_width, tall_pane_height});
        caption(body, "activity", "Wake the timed lamp", pane_columns[1], tall_y);
        activity_ = make_control<Button>(StableId("gallery.lcd.activity"), "Activity");
        body.add_at(activity_, {pane_columns[1], tall_y + caption_gap, 120.0, 30.0});

        std::size_t next_gauge_samples_position = 0;
        for (const GaugeSample& gauge_samples_item : gauge_samples.view()) {
            const std::size_t index = next_gauge_samples_position;
            ++next_gauge_samples_position;
            const GaugeSample& sample = gauge_samples_item;
            const double x = gauge_columns[index];
            caption(body, sample.stem, sample.caption, x, gauge_top);
            const std::string id = std::string("gallery.lcd.gauge.") + std::string(sample.stem);
            std::shared_ptr<LcdGauge> gauge = make_control<LcdGauge>(StableId(id));
            (*gauge).maximum = 100.0;
            (*gauge).tick_frequency = 2.0;
            (*gauge).units = "kPa";
            (*gauge).accessible_name = std::string(sample.caption);
            (*gauge).value = sample.value;
            (*gauge).backlight = sample.backlight;
            (*gauge).set_theme_override(material);
            body.add_at(gauge, {x, gauge_top + caption_gap, gauge_width, gauge_height});
        }
    }

    void connect() { on((*activity_).clicked(), *this, &LcdPanesPage::on_activity); }

private:
    static void caption(Surface& body, std::string_view stem, std::string_view text, double x, double y) {
        const std::string id = std::string("gallery.lcd.caption.") + std::string(stem);
        body.add_at(label(id, std::string(text), 11.0, 600, "muted"), {x, y, pane_width, caption_height});
    }

    void on_activity() {
        if (timed_) {
            (*timed_).note_activity();
        }
    }

    std::shared_ptr<Surface> body_;
    std::shared_ptr<LcdPane> timed_;
    std::shared_ptr<Button> activity_;
};

} // namespace

void add_lcd_panes(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    const std::shared_ptr<LcdPanesPage> owner = gui_forms::detail::make_library_shared<LcdPanesPage>(page);
    (*owner).build();
    (*context).components.add(owner);
    (*owner).connect();
}

} // namespace gui_forms::gallery::pages
