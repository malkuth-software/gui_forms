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


// The ARINC 661 half's definition file (J661 XML form; gui_forms.a661).
constexpr std::string_view engine_room_definition =
    "<a661_df name=\"Engine room panel\" library_version=\"0\" supp_version=\"6\">\n"
    "<model><prop name=\"ApplicationId\" value=\"4\"/></model>\n"
    "<a661_layer name=\"main-engine\"><model><prop name=\"LayerId\" value=\"1\"/><prop name=\"ContextNumber\" value=\"0\"/><prop name=\"Width\" value=\"20000\"/><prop name=\"Height\" value=\"6000\"/></model>\n"
    "  <a661_widget name=\"frame\" type=\"A661_PANEL\"><model><prop name=\"WidgetIdent\" value=\"1\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"20000\"/><prop name=\"SizeY\" value=\"6000\"/><prop name=\"StyleSet\" value=\"1\"/></model>\n"
    "    <a661_widget name=\"row2\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"2\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"4500\"/></model>\n"
    "      <a661_widget name=\"label10\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"10\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"RPM\"/></model></a661_widget>\n"
    "      <a661_widget name=\"slider11\" type=\"A661_SLIDER\"><model><prop name=\"WidgetIdent\" value=\"11\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"6000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MinValue\" value=\"0\"/><prop name=\"MaxValue\" value=\"120\"/><prop name=\"Value\" value=\"84\"/><prop name=\"MajorTickInterval\" value=\"10\"/><prop name=\"Orientation\" value=\"A661_LEFT_TO_RIGHT\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label12\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"12\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"4\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"84 RPM\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "    <a661_widget name=\"row3\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"3\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"3000\"/></model>\n"
    "      <a661_widget name=\"label13\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"13\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"ORDER\"/></model></a661_widget>\n"
    "      <a661_widget name=\"combo14\" type=\"A661_COMBO_BOX\"><model><prop name=\"WidgetIdent\" value=\"14\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"4000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"SelectedEntry\" value=\"6\"/><arrayprop name=\"EntryList\"><entry value=\"FULL ASTERN\"/><entry value=\"HALF ASTERN\"/><entry value=\"STOP\"/><entry value=\"DEAD SLOW\"/><entry value=\"SLOW\"/><entry value=\"HALF\"/><entry value=\"FULL\"/></arrayprop></model></a661_widget>\n"
    "    </a661_widget>\n"
    "  </a661_widget>\n"
    "</a661_layer>\n"
    "<a661_layer name=\"auxiliaries\"><model><prop name=\"LayerId\" value=\"2\"/><prop name=\"ContextNumber\" value=\"0\"/><prop name=\"Width\" value=\"20000\"/><prop name=\"Height\" value=\"6000\"/></model>\n"
    "  <a661_widget name=\"frame\" type=\"A661_PANEL\"><model><prop name=\"WidgetIdent\" value=\"1\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"20000\"/><prop name=\"SizeY\" value=\"6000\"/><prop name=\"StyleSet\" value=\"1\"/></model>\n"
    "    <a661_widget name=\"row2\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"2\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"4500\"/></model>\n"
    "      <a661_widget name=\"check20\" type=\"A661_CHECK_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"20\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"CheckButtonState\" value=\"A661_SELECTED\"/><prop name=\"LabelString\" value=\"GEN 1\"/></model></a661_widget>\n"
    "      <a661_widget name=\"check21\" type=\"A661_CHECK_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"21\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"CheckButtonState\" value=\"A661_UNSELECTED\"/><prop name=\"LabelString\" value=\"GEN 2\"/></model></a661_widget>\n"
    "      <a661_widget name=\"check22\" type=\"A661_CHECK_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"22\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"CheckButtonState\" value=\"A661_UNSELECTED\"/><prop name=\"LabelString\" value=\"SHORE\"/></model></a661_widget>\n"
    "      <a661_widget name=\"toggle23\" type=\"A661_TOGGLE_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"23\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"InnerState\" value=\"A661_SELECTED\"/><prop name=\"String\" value=\"PREHEAT\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "    <a661_widget name=\"row3\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"3\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"3000\"/></model>\n"
    "      <a661_widget name=\"push24\" type=\"A661_PUSH_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"24\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"8\"/><prop name=\"MaxStringLength\" value=\"16\"/><prop name=\"Alignment\" value=\"A661_CENTER\"/><prop name=\"LabelString\" value=\"START GEN 2\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label25\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"25\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"3\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"BUS 440 V\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "  </a661_widget>\n"
    "</a661_layer>\n"
    "<a661_layer name=\"alarms\"><model><prop name=\"LayerId\" value=\"3\"/><prop name=\"ContextNumber\" value=\"0\"/><prop name=\"Width\" value=\"20000\"/><prop name=\"Height\" value=\"6000\"/></model>\n"
    "  <a661_widget name=\"frame\" type=\"A661_PANEL\"><model><prop name=\"WidgetIdent\" value=\"1\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"20000\"/><prop name=\"SizeY\" value=\"6000\"/><prop name=\"StyleSet\" value=\"1\"/></model>\n"
    "    <a661_widget name=\"row2\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"2\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"4500\"/></model>\n"
    "      <a661_widget name=\"list30\" type=\"A661_SCROLL_LIST\"><model><prop name=\"WidgetIdent\" value=\"30\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"8000\"/><prop name=\"SizeY\" value=\"2500\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"SelectedEntry\" value=\"0\"/><arrayprop name=\"LabelStringArray\"><entry value=\"LO LUBE OIL PRESS\"/><entry value=\"HI JACKET WATER TEMP\"/></arrayprop></model></a661_widget>\n"
    "    </a661_widget>\n"
    "    <a661_widget name=\"row3\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"3\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"3000\"/></model>\n"
    "      <a661_widget name=\"push31\" type=\"A661_PUSH_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"31\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"8\"/><prop name=\"MaxStringLength\" value=\"16\"/><prop name=\"Alignment\" value=\"A661_CENTER\"/><prop name=\"LabelString\" value=\"SILENCE\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label32\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"32\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"6\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"2 ALARMS\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "  </a661_widget>\n"
    "</a661_layer>\n"
    "</a661_df>\n";


// The ARINC 661 half's telegraph: each order's shaft speed (FULL ASTERN to
// FULL), in revolutions a minute, astern as a magnitude.
constexpr std::array<double, 7> order_rpm{60.0, 40.0, 0.0, 30.0, 50.0, 70.0, 84.0};

} // namespace

// Owns the engine-room-panel page: the engine control room panel
// demo/pages/engine-room-panel.form describes, in the OpenBridge style (the
// bridge composites, demo/bridge/controls) and ARINC 661 (imported, below),
// under the Lodestar theme. The page answers the composites'
// declared events: the main engine lever's order sets its order text, its
// response and the engine speed gauge; a unit's command switch sets its
// feedback lamp and text, as the unit's limit switches would; each alert's
// acknowledge key puts its lamp out and lowers the top bar's count.
// The ARINC 661 half is the page's definition file (engine_room_definition,
// application 4: main engine, auxiliary and alarm layers) imported by
// gui_forms.a661; the page answers its widget events as the user
// application: the RPM slider writes its readout, a telegraph order sets
// the slider and readout, START GEN 2 checks GEN 2, and SILENCE marks the
// alarms silenced.
class EngineRoomPanelPage final : public gui_forms::Component {
public:
    explicit EngineRoomPanelPage(const std::shared_ptr<Surface>& body);

private:
    static void a661_event(void* context, const a661::WidgetEvent& event);
    void on_a661(const a661::WidgetEvent& event);
    void on_lever(const CompositeEvent& event);
    void on_unit(std::size_t unit, const CompositeEvent& event);
    void on_alert(std::size_t alert, const CompositeEvent& event);
    [[nodiscard]] bridge::BridgeSwitchUnit& unit_control(std::size_t unit);

    EngineRoomPanelDocument<EngineRoomPanelPage> document_{};
    // The two alerts, active until acknowledged.
    std::array<bool, 2> active_alerts_{true, true};
    // The ARINC 661 half, declared after the document whose panel holds it.
    ImportedA661 a661_{};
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
    a661_ = import_a661(engine_room_definition, *document_.gallery_engine_room_a661);
    if (a661_.display) {
        (*a661_.display).set_event_sink(&EngineRoomPanelPage::a661_event, this);
    }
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

void EngineRoomPanelPage::a661_event(void* const context, const a661::WidgetEvent& event) {
    (*static_cast<EngineRoomPanelPage*>(context)).on_a661(event);
}

void EngineRoomPanelPage::on_a661(const a661::WidgetEvent& event) {
    (*document_.gallery_engine_room_a661_event).text = a661_event_text(event);
    a661::Display& display = *a661_.display;
    const a661::Address& at = event.address;
    const double* const value = event.payload.number();
    const std::uint32_t* const entry = event.payload.entry();
    if (at.layer == 1U && at.widget == 11U && value != nullptr) {
        set_a661_parameter(display, a661_address(4U, 1U, 12U), "LabelString",
                           a661::ParameterValue::text(fixed_text(*value, 0U, " RPM")));
        return;
    }
    // A telegraph order (entries count from 1) sets the shaft speed: the
    // application's write raises no event, so it writes the readout too.
    if (at.layer == 1U && at.widget == 14U && entry != nullptr && *entry >= 1U && *entry <= order_rpm.size()) {
        const std::size_t order = *entry - 1U;
        const double rpm = order_rpm[order];
        set_a661_parameter(display, a661_address(4U, 1U, 11U), "Value", a661::ParameterValue::number(rpm));
        set_a661_parameter(display, a661_address(4U, 1U, 12U), "LabelString",
                           a661::ParameterValue::text(fixed_text(rpm, 0U, order < 2U ? " RPM ASTERN" : " RPM")));
        return;
    }
    if (at.layer == 2U && at.widget == 24U && event.event == a661::EventId::selection) {
        set_a661_parameter(display, a661_address(4U, 2U, 21U), "CheckButtonState", a661::ParameterValue::flag(true));
        set_a661_parameter(display, a661_address(4U, 2U, 25U), "LabelString",
                           a661::ParameterValue::text("BUS 440 V, 2 GEN"));
        return;
    }
    if (at.layer == 3U && at.widget == 31U && event.event == a661::EventId::selection) {
        set_a661_parameter(display, a661_address(4U, 3U, 32U), "LabelString", a661::ParameterValue::text("SILENCED"));
    }
}

void add_engine_room_panel(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<EngineRoomPanelPage>(page));
}

}  // namespace gui_forms::gallery::pages
