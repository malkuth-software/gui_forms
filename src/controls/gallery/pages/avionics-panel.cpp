#include "pages.hpp"
#include "bridge_panels.hpp"

#include "avionics-panel_form.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/composites/composite_control/composite_control.hpp"

#include <array>
#include <cstddef>
#include <utility>
#include <string_view>
#include <string>
#include <cstdint>
#include <memory>

namespace gui_forms::gallery::pages {

namespace {

// The ARINC 661 half's definition file (J661 XML form; gui_forms.a661).
constexpr std::string_view avionics_definition =
    "<a661_df name=\"Avionics panel\" library_version=\"0\" supp_version=\"6\">\n"
    "<model><prop name=\"ApplicationId\" value=\"1\"/></model>\n"
    "<a661_layer name=\"fcu\"><model><prop name=\"LayerId\" value=\"1\"/><prop name=\"ContextNumber\" value=\"0\"/><prop name=\"Width\" value=\"20000\"/><prop name=\"Height\" value=\"6000\"/></model>\n"
    "  <a661_widget name=\"frame\" type=\"A661_PANEL\"><model><prop name=\"WidgetIdent\" value=\"1\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"20000\"/><prop name=\"SizeY\" value=\"6000\"/><prop name=\"StyleSet\" value=\"1\"/></model>\n"
    "    <a661_widget name=\"row2\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"2\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"4500\"/></model>\n"
    "      <a661_widget name=\"label10\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"10\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"SPD\"/></model></a661_widget>\n"
    "      <a661_widget name=\"edit11\" type=\"A661_EDIT_BOX_NUMERIC\"><model><prop name=\"WidgetIdent\" value=\"11\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"4\"/><prop name=\"MinValue\" value=\"100\"/><prop name=\"MaxValue\" value=\"350\"/><prop name=\"Value\" value=\"285\"/><prop name=\"TicsFine\" value=\"1\"/><prop name=\"LegendRemoved\" value=\"A661_TRUE\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label12\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"12\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"HDG\"/></model></a661_widget>\n"
    "      <a661_widget name=\"edit13\" type=\"A661_EDIT_BOX_NUMERIC\"><model><prop name=\"WidgetIdent\" value=\"13\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"4\"/><prop name=\"MinValue\" value=\"0\"/><prop name=\"MaxValue\" value=\"359\"/><prop name=\"Value\" value=\"274\"/><prop name=\"TicsFine\" value=\"1\"/><prop name=\"LegendRemoved\" value=\"A661_TRUE\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "    <a661_widget name=\"row3\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"3\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"3000\"/></model>\n"
    "      <a661_widget name=\"push20\" type=\"A661_PUSH_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"20\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"8\"/><prop name=\"MaxStringLength\" value=\"16\"/><prop name=\"Alignment\" value=\"A661_CENTER\"/><prop name=\"LabelString\" value=\"HDG SEL\"/></model></a661_widget>\n"
    "      <a661_widget name=\"push21\" type=\"A661_PUSH_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"21\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"8\"/><prop name=\"MaxStringLength\" value=\"16\"/><prop name=\"Alignment\" value=\"A661_CENTER\"/><prop name=\"LabelString\" value=\"ALT HOLD\"/></model></a661_widget>\n"
    "      <a661_widget name=\"push22\" type=\"A661_PUSH_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"22\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"8\"/><prop name=\"MaxStringLength\" value=\"16\"/><prop name=\"Alignment\" value=\"A661_CENTER\"/><prop name=\"LabelString\" value=\"VNAV\"/></model></a661_widget>\n"
    "      <a661_widget name=\"toggle23\" type=\"A661_TOGGLE_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"23\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"InnerState\" value=\"A661_SELECTED\"/><prop name=\"String\" value=\"A/THR\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "  </a661_widget>\n"
    "</a661_layer>\n"
    "<a661_layer name=\"fma\"><model><prop name=\"LayerId\" value=\"2\"/><prop name=\"ContextNumber\" value=\"0\"/><prop name=\"Width\" value=\"20000\"/><prop name=\"Height\" value=\"6000\"/></model>\n"
    "  <a661_widget name=\"frame\" type=\"A661_PANEL\"><model><prop name=\"WidgetIdent\" value=\"1\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"20000\"/><prop name=\"SizeY\" value=\"6000\"/><prop name=\"StyleSet\" value=\"1\"/></model>\n"
    "    <a661_widget name=\"row2\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"2\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"4500\"/></model>\n"
    "      <a661_widget name=\"label30\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"30\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"3\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"SPEED\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label31\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"31\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"3\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"VNAV PTH\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label32\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"32\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"3\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"LNAV\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label33\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"33\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"2\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"APP\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "  </a661_widget>\n"
    "</a661_layer>\n"
    "<a661_layer name=\"messages\"><model><prop name=\"LayerId\" value=\"3\"/><prop name=\"ContextNumber\" value=\"0\"/><prop name=\"Width\" value=\"20000\"/><prop name=\"Height\" value=\"6000\"/></model>\n"
    "  <a661_widget name=\"frame\" type=\"A661_PANEL\"><model><prop name=\"WidgetIdent\" value=\"1\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"20000\"/><prop name=\"SizeY\" value=\"6000\"/><prop name=\"StyleSet\" value=\"1\"/></model>\n"
    "    <a661_widget name=\"row2\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"2\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"4500\"/></model>\n"
    "      <a661_widget name=\"label40\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"40\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"5\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"FUEL IMBAL\"/></model></a661_widget>\n"
    "      <a661_widget name=\"check41\" type=\"A661_CHECK_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"41\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"CheckButtonState\" value=\"A661_UNSELECTED\"/><prop name=\"LabelString\" value=\"ACK\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "    <a661_widget name=\"row3\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"3\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"3000\"/></model>\n"
    "      <a661_widget name=\"label42\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"42\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"DEST\"/></model></a661_widget>\n"
    "      <a661_widget name=\"edit43\" type=\"A661_EDIT_BOX_TEXT\"><model><prop name=\"WidgetIdent\" value=\"43\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"4000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"4\"/><prop name=\"MaxStringLength\" value=\"12\"/><prop name=\"ReportAllChanges\" value=\"A661_FALSE\"/><prop name=\"LabelString\" value=\"KJFK\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label44\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"44\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"FLAPS\"/></model></a661_widget>\n"
    "      <a661_widget name=\"combo45\" type=\"A661_COMBO_BOX\"><model><prop name=\"WidgetIdent\" value=\"45\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"4000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"SelectedEntry\" value=\"1\"/><arrayprop name=\"EntryList\"><entry value=\"UP\"/><entry value=\"CONF 1\"/><entry value=\"CONF 2\"/><entry value=\"CONF 3\"/><entry value=\"FULL\"/></arrayprop></model></a661_widget>\n"
    "    </a661_widget>\n"
    "  </a661_widget>\n"
    "</a661_layer>\n"
    "</a661_df>\n";

} // namespace

// Owns the avionics-panel page: the flight deck panel
// demo/pages/avionics-panel.form describes, in the OpenBridge style (the
// bridge composites, demo/bridge/controls) and ARINC 661 (imported, below),
// under the Lodestar theme. The page answers the composites'
// declared events: a mode key engages or releases its mode, and the alert's
// acknowledge key puts its lamp out and clears the top bar's count. Nothing
// here reaches a composite's own children.
// The ARINC 661 half is the page's definition file (avionics_definition,
// application 1: the FCU, FMA and message layers) imported by
// gui_forms.a661; the page answers its widget events as the user
// application: the mode keys and the autothrust write the FMA, and the
// message's ACK hides it.
class AvionicsPanelPage final : public gui_forms::Component {
public:
    explicit AvionicsPanelPage(const std::shared_ptr<Surface>& body);

private:
    static void a661_event(void* context, const a661::WidgetEvent& event);
    void on_a661(const a661::WidgetEvent& event);
    void on_mode(std::size_t mode, const CompositeEvent& event);
    void on_alert(const CompositeEvent& event);

    // Owns the document's controls; the shell's page body holds them too
    // once the constructor has moved them there.
    AvionicsPanelDocument<AvionicsPanelPage> document_{};
    // HDG, NAV and ALT, engaged or not, as the form starts them.
    std::array<bool, 3> engaged_{true, false, true};
    // The ARINC 661 half, declared after the document whose panel holds it.
    ImportedA661 a661_{};
};

AvionicsPanelPage::AvionicsPanelPage(const std::shared_ptr<Surface>& body) {
    document_.initialize_component(*this);
    mount_form_children(*document_.gallery_avionics_document, *body);
    set_lodestar_theme(*document_.gallery_avionics_panel);
    on((*document_.gallery_avionics_ob_mode_hdg).raised(), *this, &AvionicsPanelPage::on_mode, std::size_t{0});
    on((*document_.gallery_avionics_ob_mode_nav).raised(), *this, &AvionicsPanelPage::on_mode, std::size_t{1});
    on((*document_.gallery_avionics_ob_mode_alt).raised(), *this, &AvionicsPanelPage::on_mode, std::size_t{2});
    on((*document_.gallery_avionics_ob_alert).raised(), *this, &AvionicsPanelPage::on_alert);
    a661_ = import_a661(avionics_definition, *document_.gallery_avionics_a661);
    if (a661_.display) {
        (*a661_.display).set_event_sink(&AvionicsPanelPage::a661_event, this);
    }
}

void AvionicsPanelPage::on_mode(const std::size_t mode, const CompositeEvent& event) {
    if (event.name != "invoked" || mode >= engaged_.size()) {
        return;
    }
    engaged_[mode] = !engaged_[mode];
    const std::array<CompositeControl*, 3> keys{document_.gallery_avionics_ob_mode_hdg.get(),
                                                document_.gallery_avionics_ob_mode_nav.get(),
                                                document_.gallery_avionics_ob_mode_alt.get()};
    write_lamp(*keys[mode], "lamp_state", engaged_[mode] ? BridgeLamp::on : BridgeLamp::off);
}

void AvionicsPanelPage::on_alert(const CompositeEvent& event) {
    if (event.name != "acknowledged") {
        return;
    }
    write_lamp(*document_.gallery_avionics_ob_alert, "lamp_state", BridgeLamp::off);
    (*document_.gallery_avionics_ob_alert).write_detail("Acknowledged");
    (*document_.gallery_avionics_ob_top_bar).set_property_value("alert_count", BindingValue{std::uint64_t{0}});
}

void AvionicsPanelPage::a661_event(void* const context, const a661::WidgetEvent& event) {
    (*static_cast<AvionicsPanelPage*>(context)).on_a661(event);
}

void AvionicsPanelPage::on_a661(const a661::WidgetEvent& event) {
    (*document_.gallery_avionics_a661_event).text = a661_event_text(event);
    a661::Display& display = *a661_.display;
    const a661::Address& at = event.address;
    const bool* const selected = event.payload.selected();
    // The mode keys and the autothrust write the FMA (layer 2).
    if (at.layer == 1U && event.event == a661::EventId::selection) {
        if (at.widget == 20U) {
            set_a661_parameter(display, a661_address(1U, 2U, 32U), "LabelString", a661::ParameterValue::text("HDG"));
        } else if (at.widget == 21U) {
            set_a661_parameter(display, a661_address(1U, 2U, 31U), "LabelString", a661::ParameterValue::text("ALT"));
        } else if (at.widget == 22U) {
            set_a661_parameter(display, a661_address(1U, 2U, 31U), "LabelString",
                               a661::ParameterValue::text("VNAV PTH"));
        }
        return;
    }
    if (at.layer == 1U && at.widget == 23U && selected != nullptr) {
        set_a661_parameter(display, a661_address(1U, 2U, 30U), "LabelString",
                           a661::ParameterValue::text(*selected ? "SPEED" : "MAN THR"));
        return;
    }
    // Acknowledging the message takes it off the display.
    if (at.layer == 3U && at.widget == 41U && selected != nullptr) {
        set_a661_parameter(display, a661_address(1U, 3U, 40U), "Visible", a661::ParameterValue::flag(!*selected));
    }
}

void add_avionics_panel(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<AvionicsPanelPage>(page));
}

}  // namespace gui_forms::gallery::pages
