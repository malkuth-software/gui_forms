#include "pages.hpp"
#include "bridge_panels.hpp"

#include "radio-panel_form.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/composites/composite_control/composite_control.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>
#include <string>
#include <cstdint>
#include <memory>
#include <utility>

namespace gui_forms::gallery::pages {

namespace {

// One channel's band: its lowest and highest frequency and its tuning step,
// in megahertz, as the form's frequencies are written.
struct Band final {
    double lowest{};
    double highest{};
    double step{};
};

// VHF 1 and VHF 2 tune the airband in 25 kHz steps; HF in 1 kHz steps.
constexpr std::array<Band, 3> bands{Band{118.0, 136.975, 0.025}, Band{118.0, 136.975, 0.025},
                                    Band{2.0, 29.999, 0.001}};


// The ARINC 661 half's definition file (J661 XML form; gui_forms.a661).
constexpr std::string_view radio_definition =
    "<a661_df name=\"Radio panel\" library_version=\"0\" supp_version=\"6\">\n"
    "<model><prop name=\"ApplicationId\" value=\"3\"/></model>\n"
    "<a661_layer name=\"vhf\"><model><prop name=\"LayerId\" value=\"1\"/><prop name=\"ContextNumber\" value=\"0\"/><prop name=\"Width\" value=\"20000\"/><prop name=\"Height\" value=\"6000\"/></model>\n"
    "  <a661_widget name=\"frame\" type=\"A661_PANEL\"><model><prop name=\"WidgetIdent\" value=\"1\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"20000\"/><prop name=\"SizeY\" value=\"6000\"/><prop name=\"StyleSet\" value=\"1\"/></model>\n"
    "    <a661_widget name=\"row2\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"2\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"4500\"/></model>\n"
    "      <a661_widget name=\"label10\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"10\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"VHF1\"/></model></a661_widget>\n"
    "      <a661_widget name=\"edit11\" type=\"A661_EDIT_BOX_TEXT\"><model><prop name=\"WidgetIdent\" value=\"11\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"4000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"4\"/><prop name=\"MaxStringLength\" value=\"12\"/><prop name=\"ReportAllChanges\" value=\"A661_FALSE\"/><prop name=\"LabelString\" value=\"121.500\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label12\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"12\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"STBY\"/></model></a661_widget>\n"
    "      <a661_widget name=\"edit13\" type=\"A661_EDIT_BOX_TEXT\"><model><prop name=\"WidgetIdent\" value=\"13\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"4000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"4\"/><prop name=\"MaxStringLength\" value=\"12\"/><prop name=\"ReportAllChanges\" value=\"A661_FALSE\"/><prop name=\"LabelString\" value=\"118.100\"/></model></a661_widget>\n"
    "      <a661_widget name=\"push14\" type=\"A661_PUSH_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"14\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"8\"/><prop name=\"MaxStringLength\" value=\"16\"/><prop name=\"Alignment\" value=\"A661_CENTER\"/><prop name=\"LabelString\" value=\"SWAP\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "  </a661_widget>\n"
    "</a661_layer>\n"
    "<a661_layer name=\"presets\"><model><prop name=\"LayerId\" value=\"2\"/><prop name=\"ContextNumber\" value=\"0\"/><prop name=\"Width\" value=\"20000\"/><prop name=\"Height\" value=\"6000\"/></model>\n"
    "  <a661_widget name=\"frame\" type=\"A661_PANEL\"><model><prop name=\"WidgetIdent\" value=\"1\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"20000\"/><prop name=\"SizeY\" value=\"6000\"/><prop name=\"StyleSet\" value=\"1\"/></model>\n"
    "    <a661_widget name=\"row2\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"2\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"4500\"/></model>\n"
    "      <a661_widget name=\"list20\" type=\"A661_SCROLL_LIST\"><model><prop name=\"WidgetIdent\" value=\"20\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"8000\"/><prop name=\"SizeY\" value=\"2500\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"SelectedEntry\" value=\"0\"/><arrayprop name=\"LabelStringArray\"><entry value=\"TWR 118.100\"/><entry value=\"GND 121.900\"/><entry value=\"ATIS 127.850\"/><entry value=\"APP 124.350\"/></arrayprop></model></a661_widget>\n"
    "    </a661_widget>\n"
    "    <a661_widget name=\"row3\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"3\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"3000\"/></model>\n"
    "      <a661_widget name=\"label21\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"21\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"RADIO\"/></model></a661_widget>\n"
    "      <a661_widget name=\"combo22\" type=\"A661_COMBO_BOX\"><model><prop name=\"WidgetIdent\" value=\"22\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"4000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"SelectedEntry\" value=\"1\"/><arrayprop name=\"EntryList\"><entry value=\"VHF1\"/><entry value=\"VHF2\"/><entry value=\"HF1\"/></arrayprop></model></a661_widget>\n"
    "    </a661_widget>\n"
    "  </a661_widget>\n"
    "</a661_layer>\n"
    "<a661_layer name=\"audio\"><model><prop name=\"LayerId\" value=\"3\"/><prop name=\"ContextNumber\" value=\"0\"/><prop name=\"Width\" value=\"20000\"/><prop name=\"Height\" value=\"6000\"/></model>\n"
    "  <a661_widget name=\"frame\" type=\"A661_PANEL\"><model><prop name=\"WidgetIdent\" value=\"1\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"20000\"/><prop name=\"SizeY\" value=\"6000\"/><prop name=\"StyleSet\" value=\"1\"/></model>\n"
    "    <a661_widget name=\"row2\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"2\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"4500\"/></model>\n"
    "      <a661_widget name=\"check30\" type=\"A661_CHECK_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"30\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"CheckButtonState\" value=\"A661_UNSELECTED\"/><prop name=\"LabelString\" value=\"MIC\"/></model></a661_widget>\n"
    "      <a661_widget name=\"toggle31\" type=\"A661_TOGGLE_BUTTON\"><model><prop name=\"WidgetIdent\" value=\"31\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"InnerState\" value=\"A661_SELECTED\"/><prop name=\"String\" value=\"SQL\"/></model></a661_widget>\n"
    "      <a661_widget name=\"label32\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"32\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"VOL\"/></model></a661_widget>\n"
    "      <a661_widget name=\"slider33\" type=\"A661_SLIDER\"><model><prop name=\"WidgetIdent\" value=\"33\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"6000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MinValue\" value=\"0\"/><prop name=\"MaxValue\" value=\"10\"/><prop name=\"Value\" value=\"6\"/><prop name=\"MajorTickInterval\" value=\"1\"/><prop name=\"Orientation\" value=\"A661_LEFT_TO_RIGHT\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "    <a661_widget name=\"row3\" type=\"A661_BASIC_CONTAINER\"><model><prop name=\"WidgetIdent\" value=\"3\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"500\"/><prop name=\"PosY\" value=\"3000\"/></model>\n"
    "      <a661_widget name=\"label34\" type=\"A661_LABEL\"><model><prop name=\"WidgetIdent\" value=\"34\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"3000\"/><prop name=\"SizeY\" value=\"800\"/><prop name=\"StyleSet\" value=\"1\"/><prop name=\"MaxStringLength\" value=\"32\"/><prop name=\"Alignment\" value=\"A661_LEFT\"/><prop name=\"LabelString\" value=\"CALLSIGN\"/></model></a661_widget>\n"
    "      <a661_widget name=\"edit35\" type=\"A661_EDIT_BOX_TEXT\"><model><prop name=\"WidgetIdent\" value=\"35\"/><prop name=\"Enable\" value=\"A661_TRUE\"/><prop name=\"Visible\" value=\"A661_TRUE\"/><prop name=\"PosX\" value=\"0\"/><prop name=\"PosY\" value=\"0\"/><prop name=\"SizeX\" value=\"4000\"/><prop name=\"SizeY\" value=\"900\"/><prop name=\"StyleSet\" value=\"4\"/><prop name=\"MaxStringLength\" value=\"12\"/><prop name=\"ReportAllChanges\" value=\"A661_FALSE\"/><prop name=\"LabelString\" value=\"GF661\"/></model></a661_widget>\n"
    "    </a661_widget>\n"
    "  </a661_widget>\n"
    "</a661_layer>\n"
    "</a661_df>\n";


// The ARINC 661 half's presets (list entries 1 to 4) and radios (combo
// entries 1 to 3), in the definition's order.
constexpr std::array<std::string_view, 4> a661_presets{"118.100", "121.900", "127.850", "124.350"};
constexpr std::array<std::string_view, 3> a661_radios{"VHF1", "VHF2", "HF1"};

} // namespace

// Owns the radio-panel page: the radio management panel
// demo/pages/radio-panel.form describes, in the OpenBridge style (the
// bridge composites, demo/bridge/controls) and ARINC 661 (imported, below),
// under the Lodestar theme. The page keeps each channel's active
// and standby frequencies and answers the composites' declared events: a
// channel's swap key exchanges them and its tuning keys step the standby
// frequency within the band; a receive key selects or releases its channel;
// the alert's acknowledge key puts its lamp out.
// The ARINC 661 half is the page's definition file (radio_definition,
// application 3: VHF, preset and audio layers) imported by gui_forms.a661;
// the page answers its widget events as the user application: a validated
// frequency is kept, SWAP exchanges active and standby, a preset tunes the
// standby frequency and the radio choice names the channel.
class RadioPanelPage final : public gui_forms::Component {
public:
    explicit RadioPanelPage(const std::shared_ptr<Surface>& body);

private:
    static void a661_event(void* context, const a661::WidgetEvent& event);
    void on_a661(const a661::WidgetEvent& event);
    void on_channel(std::size_t channel, const CompositeEvent& event);
    void on_receive(std::size_t channel, const CompositeEvent& event);
    void on_alert(const CompositeEvent& event);
    void show_channel(std::size_t channel);
    [[nodiscard]] bridge::BridgeFrequency& channel_control(std::size_t channel);

    RadioPanelDocument<RadioPanelPage> document_{};
    // VHF 1, VHF 2 and HF, as the form starts them.
    std::array<double, 3> active_{118.1, 131.725, 8.891};
    std::array<double, 3> standby_{121.5, 123.45, 11.279};
    std::array<bool, 3> receiving_{true, false, false};
    // The ARINC 661 half, declared after the document whose panel holds it.
    ImportedA661 a661_{};
    // The ARINC 661 half's VHF1 active and standby frequencies, as written.
    std::string a661_active_{"121.500"};
    std::string a661_standby_{"118.100"};
};

RadioPanelPage::RadioPanelPage(const std::shared_ptr<Surface>& body) {
    document_.initialize_component(*this);
    mount_form_children(*document_.gallery_radio_document, *body);
    set_lodestar_theme(*document_.gallery_radio_panel);
    on((*document_.gallery_radio_ob_vhf1).raised(), *this, &RadioPanelPage::on_channel, std::size_t{0});
    on((*document_.gallery_radio_ob_vhf2).raised(), *this, &RadioPanelPage::on_channel, std::size_t{1});
    on((*document_.gallery_radio_ob_hf).raised(), *this, &RadioPanelPage::on_channel, std::size_t{2});
    on((*document_.gallery_radio_ob_receive_vhf1).raised(), *this, &RadioPanelPage::on_receive, std::size_t{0});
    on((*document_.gallery_radio_ob_receive_vhf2).raised(), *this, &RadioPanelPage::on_receive, std::size_t{1});
    on((*document_.gallery_radio_ob_receive_hf).raised(), *this, &RadioPanelPage::on_receive, std::size_t{2});
    on((*document_.gallery_radio_ob_alert).raised(), *this, &RadioPanelPage::on_alert);
    a661_ = import_a661(radio_definition, *document_.gallery_radio_a661);
    if (a661_.display) {
        (*a661_.display).set_event_sink(&RadioPanelPage::a661_event, this);
        // The preset list has no label widget in the definition; the panel
        // names it for assistive technology.
        const std::shared_ptr<Control> presets = (*a661_.display).control_at(a661_address(3U, 2U, 20U));
        if (presets) {
            (*presets).accessible_name = "Presets";
        }
    }
}

bridge::BridgeFrequency& RadioPanelPage::channel_control(const std::size_t channel) {
    if (channel == 0U) {
        return *document_.gallery_radio_ob_vhf1;
    }
    if (channel == 1U) {
        return *document_.gallery_radio_ob_vhf2;
    }
    return *document_.gallery_radio_ob_hf;
}

void RadioPanelPage::on_channel(const std::size_t channel, const CompositeEvent& event) {
    if (channel >= bands.size()) {
        return;
    }
    const Band band = bands[channel];
    if (event.name == "swapped") {
        std::swap(active_[channel], standby_[channel]);
    } else if (event.name == "tuned-up") {
        standby_[channel] = std::min(band.highest, standby_[channel] + band.step);
    } else if (event.name == "tuned-down") {
        standby_[channel] = std::max(band.lowest, standby_[channel] - band.step);
    } else {
        return;
    }
    show_channel(channel);
}

void RadioPanelPage::show_channel(const std::size_t channel) {
    bridge::BridgeFrequency& control = channel_control(channel);
    control.write_active_text(fixed_text(active_[channel], 3U, {}));
    control.write_standby_text(fixed_text(standby_[channel], 3U, {}));
}

void RadioPanelPage::on_receive(const std::size_t channel, const CompositeEvent& event) {
    if (event.name != "invoked" || channel >= receiving_.size()) {
        return;
    }
    receiving_[channel] = !receiving_[channel];
    const std::array<CompositeControl*, 3> keys{document_.gallery_radio_ob_receive_vhf1.get(),
                                                document_.gallery_radio_ob_receive_vhf2.get(),
                                                document_.gallery_radio_ob_receive_hf.get()};
    write_lamp(*keys[channel], "lamp_state", receiving_[channel] ? BridgeLamp::on : BridgeLamp::off);
}

void RadioPanelPage::on_alert(const CompositeEvent& event) {
    if (event.name != "acknowledged") {
        return;
    }
    write_lamp(*document_.gallery_radio_ob_alert, "lamp_state", BridgeLamp::off);
    (*document_.gallery_radio_ob_alert).write_detail("Acknowledged");
}

void RadioPanelPage::a661_event(void* const context, const a661::WidgetEvent& event) {
    (*static_cast<RadioPanelPage*>(context)).on_a661(event);
}

void RadioPanelPage::on_a661(const a661::WidgetEvent& event) {
    (*document_.gallery_radio_a661_event).text = a661_event_text(event);
    a661::Display& display = *a661_.display;
    const a661::Address& at = event.address;
    const std::string* const text = event.payload.string();
    const std::uint32_t* const entry = event.payload.entry();
    // A validated frequency is the application's from then on.
    if (at.layer == 1U && event.event == a661::EventId::string_change && text != nullptr) {
        if (at.widget == 11U) {
            a661_active_ = *text;
        } else if (at.widget == 13U) {
            a661_standby_ = *text;
        }
        return;
    }
    if (at.layer == 1U && at.widget == 14U && event.event == a661::EventId::selection) {
        std::swap(a661_active_, a661_standby_);
        set_a661_parameter(display, a661_address(3U, 1U, 11U), "LabelString", a661::ParameterValue::text(a661_active_));
        set_a661_parameter(display, a661_address(3U, 1U, 13U), "LabelString",
                           a661::ParameterValue::text(a661_standby_));
        return;
    }
    // A preset (entries count from 1) tunes the standby frequency.
    if (at.layer == 2U && at.widget == 20U && event.event == a661::EventId::selected_entry_change &&
        entry != nullptr && *entry >= 1U && *entry <= a661_presets.size()) {
        // index: *entry is 1 to a661_presets.size(), checked above (entries count from 1).
        a661_standby_ = std::string(a661_presets[*entry - 1U]);
        set_a661_parameter(display, a661_address(3U, 1U, 13U), "LabelString",
                           a661::ParameterValue::text(a661_standby_));
        return;
    }
    if (at.layer == 2U && at.widget == 22U && entry != nullptr && *entry >= 1U && *entry <= a661_radios.size()) {
        set_a661_parameter(display, a661_address(3U, 1U, 10U), "LabelString",
                           // index: *entry is 1 to a661_radios.size(), checked above (entries count from 1).
                           a661::ParameterValue::text(std::string(a661_radios[*entry - 1U])));
    }
}

void add_radio_panel(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<RadioPanelPage>(page));
}

}  // namespace gui_forms::gallery::pages
