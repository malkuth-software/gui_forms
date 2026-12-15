#include "pages.hpp"
#include "bridge_panels.hpp"

#include "naval-panel_form.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/composites/composite_control/composite_control.hpp"

#include <cmath>
#include <array>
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


// The ARINC 661 half's definition file (J661 XML form; gui_forms.a661).
constexpr std::string_view naval_definition =
    "<a661_df name=\"Naval panel\" library_version=\"0\" supp_version=\"6\">\n"
    "<model><prop name=\"ApplicationId\" value=\"2\"/></model>\n"
    "<a661_layer name=\"steering\"><model><prop name=\"LayerId\" value=\"1\"/><prop name=\"ContextNumber\" value=\"0\"/><prop name=\"Width\" value=\"20000\"/><prop name=\"Height\" value=\"6000\"/></model>\n"
    "  <a661_widget name=\"frame\" type=\"A661_PANEL\"><model><prop name=\"WidgetIdent\" value=\"1\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"20000\"/><prop name=\"SizeY\" value=\"6000\"/><prop name=\"StyleSet\" value=\"1\"/></model>\n"
    "    <a661_widget name=\"row2\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"2\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"4500\"/></model>\n"
    "      <a661_widget name=\"label10\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"10\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"RUDDER\"/></model></a661_widget>\n"
    "      <a661_widget name=\"slider11\" type=\"A661_SLIDER\"><model><prop name=\"WidgetIdent\" value=\"11\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"6000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MinValue\" value=\"-35\"/><prop name=\"MaxValue\" value=\"35\"/><prop name=\"Value\" value=\"0\"/><prop name=\"MajorTickInterval\" value=\"5\"/><prop name=\"Orientation\" value=\"A661_LEFT_TO_RIGHT\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label12\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"12\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"4\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"RUD 0\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "    <a661_widget name=\"row3\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"3\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"3000\"/></model>\n"
    "      <a661_widget name=\"label13\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"13\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"MODE\"/></model></a661_widget>\n"
    "      <a661_widget name=\"combo14\" type=\"A661_COMBO_BOX\"><model><prop name=\"WidgetIdent\" value=\"14\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"4000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"SelectedEntry\" value=\"2\"/><arrayprop name=\"EntryList\"><entry value=\"HAND\"/><entry value=\"AUTO\"/><entry value=\"TRACK\"/></arrayprop></model></a661_widget>\n"
    "      <a661_widget name=\"toggle15\" type=\"A661_TOGGLE_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"15\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"InnerState\" value=\"A661_UNSELECTED\"/><prop name=\"String\" value=\"FOLLOW UP\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "  </a661_widget>\n"
    "</a661_layer>\n"
    "<a661_layer name=\"propulsion\"><model><prop name=\"LayerId\" value=\"2\"/><prop name=\"ContextNumber\" value=\"0\"/><prop name=\"Width\" value=\"20000\"/><prop name=\"Height\" value=\"6000\"/></model>\n"
    "  <a661_widget name=\"frame\" type=\"A661_PANEL\"><model><prop name=\"WidgetIdent\" value=\"1\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"20000\"/><prop name=\"SizeY\" value=\"6000\"/><prop name=\"StyleSet\" value=\"1\"/></model>\n"
    "    <a661_widget name=\"row2\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"2\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"4500\"/></model>\n"
    "      <a661_widget name=\"label20\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"20\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"PORT\"/></model></a661_widget>\n"
    "      <a661_widget name=\"slider21\" type=\"A661_SLIDER\"><model><prop name=\"WidgetIdent\" value=\"21\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"6000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MinValue\" value=\"0\"/><prop name=\"MaxValue\" value=\"100\"/><prop name=\"Value\" value=\"60\"/><prop name=\"MajorTickInterval\" value=\"10\"/><prop name=\"Orientation\" value=\"A661_LEFT_TO_RIGHT\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label22\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"22\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"STBD\"/></model></a661_widget>\n"
    "      <a661_widget name=\"slider23\" type=\"A661_SLIDER\"><model><prop name=\"WidgetIdent\" value=\"23\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"6000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MinValue\" value=\"0\"/><prop name=\"MaxValue\" value=\"100\"/><prop name=\"Value\" value=\"60\"/><prop name=\"MajorTickInterval\" value=\"10\"/><prop name=\"Orientation\" value=\"A661_LEFT_TO_RIGHT\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "    <a661_widget name=\"row3\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"3\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"3000\"/></model>\n"
    "      <a661_widget name=\"check24\" type=\"A661_CHECK_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"24\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"CheckButtonState\" value=\"A661_SELECTED\"/><prop name=\"LabelString\" value=\"SYNC\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label25\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"25\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"4\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"60 %\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "  </a661_widget>\n"
    "</a661_layer>\n"
    "<a661_layer name=\"alarms\"><model><prop name=\"LayerId\" value=\"3\"/><prop name=\"ContextNumber\" value=\"0\"/><prop name=\"Width\" value=\"20000\"/><prop name=\"Height\" value=\"6000\"/></model>\n"
    "  <a661_widget name=\"frame\" type=\"A661_PANEL\"><model><prop name=\"WidgetIdent\" value=\"1\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"20000\"/><prop name=\"SizeY\" value=\"6000\"/><prop name=\"StyleSet\" value=\"1\"/></model>\n"
    "    <a661_widget name=\"row2\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"2\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"4500\"/></model>\n"
    "      <a661_widget name=\"list30\" type=\"A661_SCROLL_LIST\"><model><prop name=\"WidgetIdent\" value=\"30\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"8000\"/><prop name=\"SizeY\" value=\"2500\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"SelectedEntry\" value=\"0\"/><arrayprop name=\"LabelStringArray\"><entry value=\"STEERING PUMP 2 FAIL\"/><entry value=\"GYRO DIFFERENCE\"/><entry value=\"ECDIS BACKUP ON\"/></arrayprop></model></a661_widget>\n"
    "    </a661_widget>\n"
    "    <a661_widget name=\"row3\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"3\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"3000\"/></model>\n"
    "      <a661_widget name=\"push31\" type=\"A661_PUSH_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"31\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"8\"/><prop name=\"MaxStringLength\" value=\"16\"/><prop name=\"Alignment\" value=\"A661_CENTER\"/><prop name=\"LabelString\" value=\"ACK\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label32\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"32\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"5\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"3 ACTIVE\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "  </a661_widget>\n"
    "</a661_layer>\n"
    "</a661_df>\n";

} // namespace

// Owns the naval-panel page: the conning panel
// demo/pages/naval-panel.form describes, in the OpenBridge style (the
// bridge composites, demo/bridge/controls) and ARINC 661 (imported, below),
// under the Lodestar theme. The page answers the composites'
// declared events: a propeller lever's order sets its order text and its
// response, the brilliance keys and dimmer set the brilliance readout, and
// the alert's acknowledge key puts its lamp out and clears the top bar's
// count.
// The ARINC 661 half is the page's definition file (naval_definition,
// application 2: steering, propulsion and alarm layers) imported by
// gui_forms.a661; the page answers its widget events as the user
// application: the rudder slider writes its readout, the port slider its
// readout and, while SYNC is checked, the starboard slider, and ACK clears
// the alarm count.
class NavalPanelPage final : public gui_forms::Component {
public:
    explicit NavalPanelPage(const std::shared_ptr<Surface>& body);

private:
    static void a661_event(void* context, const a661::WidgetEvent& event);
    void on_a661(const a661::WidgetEvent& event);
    void on_lever(std::size_t lever, const CompositeEvent& event);
    void on_brilliance(const CompositeEvent& event);
    void on_alert(const CompositeEvent& event);
    void show_brilliance();

    NavalPanelDocument<NavalPanelPage> document_{};
    // The palette the brilliance keys last asked for, and the dimmer level.
    std::string_view palette_{"DAY"};
    double level_{80.0};
    // The ARINC 661 half, declared after the document whose panel holds it.
    ImportedA661 a661_{};
    // Whether the starboard lever follows the port one (the SYNC check).
    bool synchronized_{true};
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
    a661_ = import_a661(naval_definition, *document_.gallery_naval_a661);
    if (a661_.display) {
        (*a661_.display).set_event_sink(&NavalPanelPage::a661_event, this);
    }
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

void NavalPanelPage::a661_event(void* const context, const a661::WidgetEvent& event) {
    (*static_cast<NavalPanelPage*>(context)).on_a661(event);
}

void NavalPanelPage::on_a661(const a661::WidgetEvent& event) {
    (*document_.gallery_naval_a661_event).text = a661_event_text(event);
    a661::Display& display = *a661_.display;
    const a661::Address& at = event.address;
    const double* const value = event.payload.number();
    const bool* const selected = event.payload.selected();
    if (at.layer == 1U && at.widget == 11U && value != nullptr) {
        set_a661_parameter(display, a661_address(2U, 1U, 12U), "LabelString",
                           a661::ParameterValue::text(std::string("RUD ") + fixed_text(*value, 0U, "")));
        return;
    }
    if (at.layer == 2U && at.widget == 21U && value != nullptr) {
        set_a661_parameter(display, a661_address(2U, 2U, 25U), "LabelString",
                           a661::ParameterValue::text(fixed_text(*value, 0U, " %")));
        if (synchronized_) {
            set_a661_parameter(display, a661_address(2U, 2U, 23U), "Value", a661::ParameterValue::number(*value));
        }
        return;
    }
    if (at.layer == 2U && at.widget == 24U && selected != nullptr) {
        synchronized_ = *selected;
        return;
    }
    if (at.layer == 3U && at.widget == 31U && event.event == a661::EventId::selection) {
        set_a661_parameter(display, a661_address(2U, 3U, 32U), "LabelString", a661::ParameterValue::text("0 ACTIVE"));
    }
}

void add_naval_panel(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<NavalPanelPage>(page));
}

}  // namespace gui_forms::gallery::pages
