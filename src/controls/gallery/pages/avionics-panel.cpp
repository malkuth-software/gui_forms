#include "pages.hpp"
#include "bridge_panels.hpp"

#include "avionics-panel_form.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/composites/composite_control/composite_control.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace gui_forms::gallery::pages {

// Owns the avionics-panel page: the flight deck panel
// demo/pages/avionics-panel.form describes, in the OpenBridge style (the
// bridge composites, demo/bridge/controls) and the ARINC 661 style (stock
// controls), under the Lodestar theme. The page answers the composites'
// declared events: a mode key engages or releases its mode, and the alert's
// acknowledge key puts its lamp out and clears the top bar's count. Nothing
// here reaches a composite's own children.
class AvionicsPanelPage final : public gui_forms::Component {
public:
    explicit AvionicsPanelPage(const std::shared_ptr<Surface>& body);

private:
    void on_mode(std::size_t mode, const CompositeEvent& event);
    void on_alert(const CompositeEvent& event);

    // Owns the document's controls; the shell's page body holds them too
    // once the constructor has moved them there.
    AvionicsPanelDocument<AvionicsPanelPage> document_{};
    // HDG, NAV and ALT, engaged or not, as the form starts them.
    std::array<bool, 3> engaged_{true, false, true};
};

AvionicsPanelPage::AvionicsPanelPage(const std::shared_ptr<Surface>& body) {
    document_.initialize_component(*this);
    mount_form_children(*document_.gallery_avionics_document, *body);
    set_lodestar_theme(*document_.gallery_avionics_panel);
    on((*document_.gallery_avionics_ob_mode_hdg).raised(), *this, &AvionicsPanelPage::on_mode, std::size_t{0});
    on((*document_.gallery_avionics_ob_mode_nav).raised(), *this, &AvionicsPanelPage::on_mode, std::size_t{1});
    on((*document_.gallery_avionics_ob_mode_alt).raised(), *this, &AvionicsPanelPage::on_mode, std::size_t{2});
    on((*document_.gallery_avionics_ob_alert).raised(), *this, &AvionicsPanelPage::on_alert);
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

void add_avionics_panel(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<AvionicsPanelPage>(page));
}

}  // namespace gui_forms::gallery::pages
