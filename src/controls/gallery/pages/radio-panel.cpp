#include "pages.hpp"
#include "bridge_panels.hpp"

#include "radio-panel_form.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/composites/composite_control/composite_control.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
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

} // namespace

// Owns the radio-panel page: the radio management panel
// demo/pages/radio-panel.form describes, in the OpenBridge style (the
// bridge composites, demo/bridge/controls) and the ARINC 661 style (stock
// controls), under the Lodestar theme. The page keeps each channel's active
// and standby frequencies and answers the composites' declared events: a
// channel's swap key exchanges them and its tuning keys step the standby
// frequency within the band; a receive key selects or releases its channel;
// the alert's acknowledge key puts its lamp out.
class RadioPanelPage final : public gui_forms::Component {
public:
    explicit RadioPanelPage(const std::shared_ptr<Surface>& body);

private:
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

void add_radio_panel(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<RadioPanelPage>(page));
}

}  // namespace gui_forms::gallery::pages
