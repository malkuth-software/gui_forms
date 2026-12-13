#include "pages.hpp"
#include "bridge_panels.hpp"

#include "naval-panel_form.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/composites/composite_control/composite_control.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace gui_forms::gallery::pages {

namespace {

// The propellers' shaft speed at a full order, in revolutions a minute.
constexpr double full_order_rpm = 190.0;

} // namespace

// Owns the naval-panel page: the conning panel
// demo/pages/naval-panel.form describes, in the OpenBridge style (the
// bridge composites, demo/bridge/controls) and the ARINC 661 style (stock
// controls), under the Lodestar theme. The page answers the composites'
// declared events: a propeller lever's order sets its order text and its
// response, the brilliance keys and dimmer set the brilliance readout, and
// the alert's acknowledge key puts its lamp out and clears the top bar's
// count.
class NavalPanelPage final : public gui_forms::Component {
public:
    explicit NavalPanelPage(const std::shared_ptr<Surface>& body);

private:
    void on_lever(std::size_t lever, const CompositeEvent& event);
    void on_brilliance(const CompositeEvent& event);
    void on_alert(const CompositeEvent& event);
    void show_brilliance();

    NavalPanelDocument<NavalPanelPage> document_{};
    // The palette the brilliance keys last asked for, and the dimmer level.
    std::string_view palette_{"DAY"};
    double level_{80.0};
};

NavalPanelPage::NavalPanelPage(const std::shared_ptr<Surface>& body) {
    document_.initialize_component(*this);
    mount_form_children(*document_.gallery_naval_document, *body);
    set_lodestar_theme(*document_.gallery_naval_panel);
    on((*document_.gallery_naval_ob_port).raised(), *this, &NavalPanelPage::on_lever, std::size_t{0});
    on((*document_.gallery_naval_ob_starboard).raised(), *this, &NavalPanelPage::on_lever, std::size_t{1});
    on((*document_.gallery_naval_ob_brilliance).raised(), *this, &NavalPanelPage::on_brilliance);
    on((*document_.gallery_naval_ob_alert).raised(), *this, &NavalPanelPage::on_alert);
    show_brilliance();
}

// The lever's response follows its order at once here; a ship's would lag
// it, written by the program as the shaft answers.
void NavalPanelPage::on_lever(const std::size_t lever, const CompositeEvent& event) {
    const double* const order = std::get_if<double>(&event.payload);
    if (event.name != "order-changed" || order == nullptr) {
        return;
    }
    bridge::BridgeCommandLever& target =
        lever == 0U ? *document_.gallery_naval_ob_port : *document_.gallery_naval_ob_starboard;
    target.write_order_text(fixed_text(*order, 0U, " %"));
    target.write_response(*order);
    std::string response = fixed_text(*order, 0U, " % · ");
    response += fixed_text(std::round(*order * full_order_rpm / 100.0), 0U, " rpm");
    target.write_response_text(std::move(response));
}

void NavalPanelPage::on_brilliance(const CompositeEvent& event) {
    if (event.name == "level-changed") {
        const double* const level = std::get_if<double>(&event.payload);
        if (level != nullptr) {
            level_ = *level;
        }
    } else if (event.name == "day-chosen") {
        palette_ = "DAY";
    } else if (event.name == "dusk-chosen") {
        palette_ = "DUSK";
    } else if (event.name == "night-chosen") {
        palette_ = "NIGHT";
    } else {
        return;
    }
    show_brilliance();
}

void NavalPanelPage::show_brilliance() {
    std::string text(palette_);
    text += " · ";
    text += fixed_text(level_, 0U, " %");
    (*document_.gallery_naval_ob_brilliance).write_level_text(std::move(text));
}

void NavalPanelPage::on_alert(const CompositeEvent& event) {
    if (event.name != "acknowledged") {
        return;
    }
    write_lamp(*document_.gallery_naval_ob_alert, "lamp_state", BridgeLamp::off);
    (*document_.gallery_naval_ob_alert).write_detail("Acknowledged");
    (*document_.gallery_naval_ob_top_bar).set_property_value("alert_count", BindingValue{std::uint64_t{0}});
}

void add_naval_panel(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<NavalPanelPage>(page));
}

}  // namespace gui_forms::gallery::pages
