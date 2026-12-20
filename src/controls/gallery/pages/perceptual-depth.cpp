#include "../../../core/collections/array.hpp"
#include "pages.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/theme/perception/perception.hpp"
#include "gui_forms/theme/perception/theme_depth.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"

#include "perceptual-depth_form.hpp"

#include <array>
#include <cstddef>
#include <cstdio>
#include <string>

namespace gui_forms::gallery::pages {

// Owns the perceptual-depth page that demo/pages/perceptual-depth.form
// describes: the window's theme read for depth (read_theme_depth), drawn
// as a ladder of its ground layers per scheme and its depth report. The
// page reads the theme when it opens, when the window's theme changes and
// when asked; never per frame.
class PerceptualDepthPage final : public gui_forms::Component {
public:
    explicit PerceptualDepthPage(const std::shared_ptr<Surface>& body);

private:
    void mount_document(const std::shared_ptr<Surface>& body);
    void on_measure();
    void on_theme_changed(const Theme& theme);
    void on_laid_out(Rect bounds);
    void show(const Theme& theme);
    void on_presentation_changed(const PresentationSettings& settings);
    void show_colours(const Theme& theme);
    void paint_swatch(Panel& plate, Label& swatch, const ThemeDepthLayerRow& row);

    Command measure_{};
    PerceptualDepthDocument<PerceptualDepthPage> document_{};
    ThemeDepthReading reading_{};
    // Whether the page follows its window's theme yet: it subscribes once
    // the page is attached, on its first layout there.
    bool following_{};
};

PerceptualDepthPage::PerceptualDepthPage(const std::shared_ptr<Surface>& body) {
    document_.initialize_component(*this);
    mount_document(body);
    measure_.set_text("Measure again");
    measure_.set_description("Read the window's theme for depth again");
    (*document_.gallery_depth_measure).bind(measure_);
    on(measure_.invoked(), *this, &PerceptualDepthPage::on_measure);
    // The page body is attached after the page is built: the theme is read
    // on the report's first layout in the window (laid out on change, never
    // per event).
    on((*document_.gallery_depth_report).arranged_bounds_changed(), *this, &PerceptualDepthPage::on_laid_out);
    // The report's tables line up in the bundled monospace face.
    static_cast<void>((*document_.gallery_depth_report).set_inline_style("font-family: monospace; font-size: 11px;"));
}

void PerceptualDepthPage::on_laid_out(Rect bounds) {
    static_cast<void>(bounds);
    if (following_) {
        return;
    }
    SurfaceRoot* const root = (*document_.gallery_depth_report).attached_surface_root();
    if (root == nullptr) {
        return;
    }
    following_ = true;
    on((*root).theme_changed(), *this, &PerceptualDepthPage::on_theme_changed);
    on((*root).presentation_changed(), *this, &PerceptualDepthPage::on_presentation_changed);
    show((*root).theme());
}

void PerceptualDepthPage::mount_document(const std::shared_ptr<Surface>& body) {
    // The document's root is a declared boundary only: its children move
    // into the shell's page body. The copy of the child list keeps the
    // iteration valid while the root shrinks.
    Control& root = *document_.gallery_depth_document;
    mount_form_children(root, *body);
}

void PerceptualDepthPage::on_measure() {
    SurfaceRoot* const root = (*document_.gallery_depth_report).attached_surface_root();
    if (root == nullptr) {
        (*document_.gallery_depth_summary).text = "The page needs an attached window to read its theme";
        return;
    }
    show((*root).theme());
}

void PerceptualDepthPage::on_theme_changed(const Theme& theme) {
    show(theme);
}

void PerceptualDepthPage::on_presentation_changed(const PresentationSettings&) {
    SurfaceRoot* const root = (*document_.gallery_depth_report).attached_surface_root();
    if (root != nullptr) {
        show_colours((*root).theme());
    }
}

// Read the package's actual roles. The swatches are colour samples.
// No copy of the hue chart or the sheets' lightness stops lives here.
void PerceptualDepthPage::show_colours(const Theme& theme) {
    SurfaceRoot* const root = (*document_.gallery_depth_report).attached_surface_root();
    if (root == nullptr) {
        return;
    }
    const MediaFacts facts = window_media_facts(*root);
    struct Slot final {
        Label& name;
        Panel& sample;
        Label& value;
    };
    struct Entry final {
        std::string_view role;
        std::string_view label;
    };
    constexpr std::array<Entry, 6> fixed{{
        {"accent-family", "Blue"}, {"choice-mark", "Mark"}, {"choice-shade", "Gold face"},
        {"rail-start", "Ribbon"}, {"worktop-end", "Work area"}, {"selected-body", "Row"}}};
    constexpr std::array<Entry, 6> accent{{
        {"accent-input", "Input"}, {"accent-family", "Chart colour"}, {"choice-mark", "Mark"},
        {"rail-start", "Ribbon"}, {"worktop-end", "Work area"}, {"choice-shade", "Selection"}}};
    constexpr std::array<Entry, 6> room{{
        {"accent-input", "Input"}, {"accent-family", "Chart colour"}, {"title-start", "Title"},
        {"rail-start", "Ribbon"}, {"worktop-end", "Work area"}, {"selected-body", "Selection"}}};
    constexpr std::array<Entry, 6> hint{{
        {"accent-input", "Input"}, {"accent-family", "Chart colour"}, {"selected-ink", "Selected text"},
        {"selected-edge", "Marker"}, {"selected-body", "Selection"}, {"editor-paper", "Paper"}}};
    const std::array<Slot, 6> slots{{
        {*document_.gallery_depth_accent_input_name, *document_.gallery_depth_accent_input_sample,
         *document_.gallery_depth_accent_input_value},
        {*document_.gallery_depth_accent_family_name, *document_.gallery_depth_accent_family_sample,
         *document_.gallery_depth_accent_family_value},
        {*document_.gallery_depth_accent_first_name, *document_.gallery_depth_accent_first_sample,
         *document_.gallery_depth_accent_first_value},
        {*document_.gallery_depth_accent_second_name, *document_.gallery_depth_accent_second_sample,
         *document_.gallery_depth_accent_second_value},
        {*document_.gallery_depth_accent_third_name, *document_.gallery_depth_accent_third_sample,
         *document_.gallery_depth_accent_third_value},
        {*document_.gallery_depth_accent_fourth_name, *document_.gallery_depth_accent_fourth_sample,
         *document_.gallery_depth_accent_fourth_value}}};
    FlexPanel& strip = *document_.gallery_depth_accents;
    const bool current = theme.definition().accent_seeding.derivation == ThemeAccentDerivation::gui_theme;
    const bool frame = theme.id() == "gui-professional" || current;
    if ((!frame && theme.id() != "gui-material") || facts.forced_colours) {
        strip.visible = false;
        return;
    }
    const bool color = theme.definition().accent_seeding.mode == GuiThemeMode::color;
    const std::array<Entry, 6>& merged = color ? accent : fixed;
    const std::array<Entry, 6>& legacy = frame ? room : hint;
    const std::array<Entry, 6>& entries = current ? merged : legacy;
    std::array<Color, 6> colours{};
    for (std::size_t index = 0U; index < slots.size(); ++index) {
        const stxlib::Optional<ThemeRoleColours> value = theme.application_role(entries[index].role, facts);
        if (value.absent()) {
            strip.visible = false;
            return;
        }
        colours[index] = (*value.value()).foreground;
    }
    for (std::size_t index = 0U; index < slots.size(); ++index) {
        const Color colour = colours[index];
        const Slot& slot = slots[index];
        stx::Array<char, 48> text{};
        const double light = perceived_lightness(colour);
        static_cast<void>(std::snprintf(text.data(), text.size(), "%s   L %.3f", colour_hex(colour).c_str(), light));
        slot.name.text = std::string(entries[index].label);
        slot.sample.set_background(colour);
        slot.value.text = std::string(text.data());
    }
    strip.visible = true;
}

// One swatch: the layer's ground behind its ink, the measures written on it.
void PerceptualDepthPage::paint_swatch(Panel& plate, Label& swatch, const ThemeDepthLayerRow& row) {
    stx::Array<char, 160> line{};
    // A swatch's caption: a cut one is harmless, so the count is not read.
    static_cast<void>(std::snprintf(line.data(), line.size(), "%s  %s  L %.3f  %s%.3f  ink %s  %.1f:1",
                                    std::string(sheet_depth_layer_name(row.layer)).c_str(),
                                    colour_hex(row.ground).c_str(), row.lightness, row.step >= 0.0 ? "+" : "",
                                    row.step, colour_hex(row.ink).c_str(), row.contrast));
    swatch.text = std::string(row.sampled ? line.data() : "not sampled");
    const std::string face = "background: " + colour_hex(row.ground) + "; border: 1px solid #00000033;";
    static_cast<void>(plate.set_inline_style(face));
    const std::string ink = "color: " + colour_hex(row.ink) + "; text-shadow: none;";
    static_cast<void>(swatch.set_inline_style(ink));
}

void PerceptualDepthPage::show(const Theme& theme) {
    read_theme_depth(theme, reading_);
    show_colours(theme);
    const std::array<std::shared_ptr<Label>, 4> light{document_.gallery_depth_light_back,
                                                      document_.gallery_depth_light_surface,
                                                      document_.gallery_depth_light_raised,
                                                      document_.gallery_depth_light_overlay};
    const std::array<std::shared_ptr<Panel>, 4> light_plates{
        document_.gallery_depth_light_back_plate, document_.gallery_depth_light_surface_plate,
        document_.gallery_depth_light_raised_plate, document_.gallery_depth_light_overlay_plate};
    const std::array<std::shared_ptr<Label>, 4> dark{document_.gallery_depth_dark_back,
                                                     document_.gallery_depth_dark_surface,
                                                     document_.gallery_depth_dark_raised,
                                                     document_.gallery_depth_dark_overlay};
    const std::array<std::shared_ptr<Panel>, 4> dark_plates{
        document_.gallery_depth_dark_back_plate, document_.gallery_depth_dark_surface_plate,
        document_.gallery_depth_dark_raised_plate, document_.gallery_depth_dark_overlay_plate};
    std::size_t light_index = 0U;
    std::size_t dark_index = 0U;
    for (const ThemeDepthLayerRow& row : reading_.layers) {
        if (!row.dark && light_index < light.size()) {
            paint_swatch(*light_plates[light_index], *light[light_index], row);
            light_index = light_index + 1U;
        }
        if (row.dark && dark_index < dark.size()) {
            paint_swatch(*dark_plates[dark_index], *dark[dark_index], row);
            dark_index = dark_index + 1U;
        }
    }
    for (std::size_t index = dark_index; index < dark.size(); ++index) {
        (*dark[index]).text = "the theme has no dark variant";
        static_cast<void>((*dark[index]).set_inline_style(""));
        static_cast<void>((*dark_plates[index]).set_inline_style(""));
    }
    std::size_t broken = 0U;
    std::size_t errors = 0U;
    for (const ThemeRelationRow& row : reading_.relations) {
        if (row.passed) {
            continue;
        }
        broken = broken + 1U;
        if (row.form == RelationForm::contrast) {
            errors = errors + 1U;
        }
    }
    const std::size_t count = reading_.relations.size();
    std::string summary = std::string(theme.id()) + " · " + std::to_string(count) +
                          " relation rows · " + std::to_string(broken) + " broken";
    if (errors != 0U) {
        summary.append(" (" + std::to_string(errors) + " contrast)");
    }
    if (count == 0U) {
        summary = std::string(theme.id()) + "   ·   Ground, ink and contrast by layer";
    }
    (*document_.gallery_depth_summary).text = summary;
    TextBox& report = *document_.gallery_depth_report;
    report.text = theme_depth_report(reading_);
    report.select(Utf8Offset{0U}, Utf8Offset{0U});
}

void add_perceptual_depth(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<PerceptualDepthPage>(page));
}

} // namespace gui_forms::gallery::pages
