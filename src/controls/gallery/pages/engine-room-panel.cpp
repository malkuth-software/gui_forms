#include "pages.hpp"
#include "bridge_panels.hpp"

#include "engine-room-panel_form.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/composites/composite_control/composite_control.hpp"

#include <array>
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

// The main engine's speed at a full order, in revolutions a minute.
constexpr double full_order_rpm = 140.0;

// One commanded unit's feedback texts: running or open, and stopped or shut.
struct UnitWords final {
    std::string_view on{};
    std::string_view off{};
};

constexpr std::array<UnitWords, 3> unit_words{UnitWords{"RUNNING", "STOPPED"}, UnitWords{"RUNNING", "STOPPED"},
                                              UnitWords{"OPEN", "SHUT"}};

} // namespace

// Owns the engine-room-panel page: the engine control room panel
// demo/pages/engine-room-panel.form describes, in the OpenBridge style (the
// bridge composites, demo/bridge/controls) and the ARINC 661 style (stock
// controls), under the Lodestar theme. The page answers the composites'
// declared events: the main engine lever's order sets its order text, its
// response and the engine speed gauge; a unit's command switch sets its
// feedback lamp and text, as the unit's limit switches would; each alert's
// acknowledge key puts its lamp out and lowers the top bar's count.
class EngineRoomPanelPage final : public gui_forms::Component {
public:
    explicit EngineRoomPanelPage(const std::shared_ptr<Surface>& body);

private:
    void on_lever(const CompositeEvent& event);
    void on_unit(std::size_t unit, const CompositeEvent& event);
    void on_alert(std::size_t alert, const CompositeEvent& event);
    [[nodiscard]] bridge::BridgeSwitchUnit& unit_control(std::size_t unit);

    EngineRoomPanelDocument<EngineRoomPanelPage> document_{};
    // The two alerts, active until acknowledged.
    std::array<bool, 2> active_alerts_{true, true};
};

EngineRoomPanelPage::EngineRoomPanelPage(const std::shared_ptr<Surface>& body) {
    document_.initialize_component(*this);
    mount_form_children(*document_.gallery_engine_room_document, *body);
    set_lodestar_theme(*document_.gallery_engine_room_panel);
    on((*document_.gallery_engine_room_ob_main_engine).raised(), *this, &EngineRoomPanelPage::on_lever);
    on((*document_.gallery_engine_room_ob_fuel_pump).raised(), *this, &EngineRoomPanelPage::on_unit, std::size_t{0});
    on((*document_.gallery_engine_room_ob_oil_pump).raised(), *this, &EngineRoomPanelPage::on_unit, std::size_t{1});
    on((*document_.gallery_engine_room_ob_seawater).raised(), *this, &EngineRoomPanelPage::on_unit, std::size_t{2});
    on((*document_.gallery_engine_room_ob_alert_valve).raised(), *this, &EngineRoomPanelPage::on_alert,
       std::size_t{0});
    on((*document_.gallery_engine_room_ob_alert_sump).raised(), *this, &EngineRoomPanelPage::on_alert,
       std::size_t{1});
}

bridge::BridgeSwitchUnit& EngineRoomPanelPage::unit_control(const std::size_t unit) {
    if (unit == 0U) {
        return *document_.gallery_engine_room_ob_fuel_pump;
    }
    if (unit == 1U) {
        return *document_.gallery_engine_room_ob_oil_pump;
    }
    return *document_.gallery_engine_room_ob_seawater;
}

// The response follows the order at once here; an engine's would lag it,
// written by the program as the governor answers.
void EngineRoomPanelPage::on_lever(const CompositeEvent& event) {
    const double* const order = std::get_if<double>(&event.payload);
    if (event.name != "order-changed" || order == nullptr) {
        return;
    }
    const double rpm = std::round(*order * full_order_rpm / 100.0);
    bridge::BridgeCommandLever& lever = *document_.gallery_engine_room_ob_main_engine;
    lever.write_order_text(fixed_text(*order, 0U, " %"));
    lever.write_response(*order);
    std::string response = fixed_text(*order, 0U, " % · ");
    response += fixed_text(rpm, 0U, " rpm");
    lever.write_response_text(std::move(response));
    bridge::BridgeRadialGauge& speed = *document_.gallery_engine_room_ob_speed;
    speed.write_value(*order);
    speed.write_value_text(fixed_text(rpm, 0U, {}));
}

void EngineRoomPanelPage::on_unit(const std::size_t unit, const CompositeEvent& event) {
    const bool* const commanded = std::get_if<bool>(&event.payload);
    if (event.name != "command-changed" || commanded == nullptr || unit >= unit_words.size()) {
        return;
    }
    bridge::BridgeSwitchUnit& control = unit_control(unit);
    write_lamp(control, "feedback", *commanded ? BridgeLamp::on : BridgeLamp::off);
    control.write_feedback_text(std::string(*commanded ? unit_words[unit].on : unit_words[unit].off));
}

void EngineRoomPanelPage::on_alert(const std::size_t alert, const CompositeEvent& event) {
    if (event.name != "acknowledged" || alert >= active_alerts_.size() || !active_alerts_[alert]) {
        return;
    }
    active_alerts_[alert] = false;
    bridge::BridgeAlertRow& row =
        alert == 0U ? *document_.gallery_engine_room_ob_alert_valve : *document_.gallery_engine_room_ob_alert_sump;
    write_lamp(row, "lamp_state", BridgeLamp::off);
    row.write_detail("Acknowledged");
    std::uint64_t remaining = 0U;
    for (const bool active : active_alerts_) {
        remaining += active ? 1U : 0U;
    }
    (*document_.gallery_engine_room_ob_top_bar).set_property_value("alert_count", BindingValue{remaining});
}

void add_engine_room_panel(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<EngineRoomPanelPage>(page));
}

}  // namespace gui_forms::gallery::pages
