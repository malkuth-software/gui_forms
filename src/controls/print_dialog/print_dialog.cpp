#include "../../core/collections/array.hpp"
#include "gui_forms/components/print_dialog/print_dialog.hpp"
#include "print_settings_panel.hpp"

#include "../dialog_presentation/provisional_child.hpp"

#include "gui_forms/controls/numeric_up_down.hpp"
#include "gui_forms/delegate.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/window.hpp"

#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace {

// Takes a just-shown panel down again, with nothing raised, when beginning
// its focus scope throws: the presentation is closed and its leases end.
class ShowGuard final {
public:
    ShowGuard(DialogPresentation& presentation, const Control& layer) noexcept
        : presentation_(presentation), layer_(layer) {}
    ~ShowGuard() {
        if (!committed_ && presentation_.shown_with(layer_)) {
            DialogPresentation closing = presentation_.take();
            closing.abandon();
        }
    }
    ShowGuard(const ShowGuard&) = delete;
    ShowGuard& operator=(const ShowGuard&) = delete;
    ShowGuard(ShowGuard&&) = delete;
    ShowGuard& operator=(ShowGuard&&) = delete;
    void commit() noexcept { committed_ = true; }

private:
    DialogPresentation& presentation_;
    const Control& layer_;
    bool committed_{};
};

} // namespace

PrintDialog::PrintDialog(StableId stable_id) : prefix_(stable_id.value()) {}

PrintDialog::~PrintDialog() {
    // The window ends the scope with the overlay.
    DialogPresentation closing = presentation_.take();
    closing.abandon();
}

HostServices* PrintDialog::services_of(const Control& owner) noexcept {
    const SurfaceRoot* const root = owner.attached_surface_root();
    HostServices* const services = root != nullptr ? (*root).host_services() : nullptr;
    return services;
}

bool PrintDialog::available(const Control& owner) noexcept {
    const HostServices* const services = services_of(owner);
    const bool prints = services != nullptr && (*services).supports(HostCapability::printing);
    return prints;
}

void PrintDialog::set_labels(PrintDialogLabels labels) {
    labels_ = std::move(labels);
}

std::shared_ptr<Control> PrintDialog::settings_panel() const noexcept {
    if (!presentation_.shown()) {
        return {};
    }
    std::shared_ptr<Control> panel = panel_;
    return panel;
}

HostPrintResult PrintDialog::send(HostServices& services, const HostPrintSettings& settings) {
    HostPrintRequest request{};
    request.title = title_;
    request.sheet = sheet_;
    request.source = source_.get();
    request.settings = settings;
    const HostPrintResult result = services.print_sheets(request);
    return result;
}

bool PrintDialog::print(const Control::Ptr& owner, std::string title, Size sheet,
                        std::shared_ptr<HostPrintSource> source) {
    if (!is_alive()) {
        throw std::logic_error("GUI.Forms cannot print through a disposed PrintDialog");
    }
    if (!owner || !source || presentation_.shown() || source_ || !available(*owner)) {
        return false;
    }
    HostServices& services = *services_of(*owner);
    title_ = std::move(title);
    sheet_ = sheet;
    source_ = std::move(source);
    owner_ = owner;
    page_setup_ = false;
    if (services.supports(HostCapability::print_dialog)) {
        // The host's dialog asks; the call returns once the job is handed
        // over or cancelled.
        const HostPrintResult printed = send(services, services.print_settings());
        PrintDialogResult result{};
        result.status = printed.status;
        result.outcome = !printed.status.accepted() ? PrintDialogOutcome::failed
                         : printed.completed       ? PrintDialogOutcome::accepted
                                                   : PrintDialogOutcome::cancelled;
        finish(result);
        return true;
    }
    if (!open_panel(owner, false)) {
        source_.reset();
        return false;
    }
    return true;
}

bool PrintDialog::page_setup(const Control::Ptr& owner) {
    if (!is_alive()) {
        throw std::logic_error("GUI.Forms cannot show a disposed PrintDialog");
    }
    if (!owner || presentation_.shown() || source_ || !available(*owner)) {
        return false;
    }
    HostServices& services = *services_of(*owner);
    owner_ = owner;
    page_setup_ = true;
    if (services.supports(HostCapability::print_dialog)) {
        const HostPrintResult accepted = services.show_page_setup();
        PrintDialogResult result{};
        result.page_setup = true;
        result.status = accepted.status;
        result.outcome = !accepted.status.accepted() ? PrintDialogOutcome::failed
                         : accepted.completed       ? PrintDialogOutcome::accepted
                                                    : PrintDialogOutcome::cancelled;
        finish(result);
        return true;
    }
    const bool opened = open_panel(owner, true);
    return opened;
}

bool PrintDialog::open_panel(const Control::Ptr& owner, bool page_setup) {
    Window* const window = (*owner).attached_window();
    if (window == nullptr) {
        return false;
    }
    Window& host = *window;
    HostServices& services = *services_of(*owner);
    std::vector<std::string> printers;
    if (!page_setup) {
        HostPrintersResult listed = services.list_printers();
        printers = std::move(listed.printers);
    }
    std::shared_ptr<detail::PrintSettingsPanel> panel = make_control<detail::PrintSettingsPanel>(
        StableId(prefix_ + ".panel"), labels_, page_setup, services.print_settings(), std::move(printers));
    on((*panel).answered(), *this, &PrintDialog::on_panel_answered);
    std::shared_ptr<detail::PrintSettingsLayer> layer =
        make_control<detail::PrintSettingsLayer>(StableId(prefix_ + ".layer"));
    const Size client = host.client_size();
    (*layer).set_requested_bounds({0.0, 0.0, client.width, client.height});
    (*panel).set_paint_plane(PaintPlane::overlay);
    // Until the presentation is installed, an exception undoes every step.
    ProvisionalChild in_layer(layer, panel);
    PresentationLayer owner_half{};
    owner_half.overlay = host.open_overlay(owner, layer, OverlayOptions{.transient = false});
    owner_half.layer = layer;
    if (Event<>* closed = owner_half.overlay.closed_event()) {
        owner_half.overlay_closed =
            (*closed).subscribe(*this, Delegate<>::bind<PrintDialog, &PrintDialog::on_overlay_revoked>(*this));
    }
    in_layer.commit();
    panel_ = panel;
    presentation_ = DialogPresentation::overlay(std::move(owner_half));
    // Beginning the scope runs the previous control's focus handlers, which
    // may close the panel again (as FontDialog::show).
    Control::Ptr preferred = (*panel).first_field();
    ShowGuard guard(presentation_, *layer);
    const FocusScopeId started = host.begin_focus_scope(layer, preferred);
    guard.commit();
    if (!presentation_.adopt_scope(*layer, started)) {
        if (started) {
            static_cast<void>(host.end_focus_scope(started));
        }
    }
    return true;
}

void PrintDialog::release_panel(FocusScopeCloseReason reason) {
    const std::shared_ptr<detail::PrintSettingsPanel> panel = panel_;
    DialogPresentation closing = presentation_.take();
    if (panel) {
        closing.dismantle(*panel, reason);
    } else {
        closing.abandon();
    }
    panel_.reset();
}

void PrintDialog::on_panel_answered(bool accepted) {
    if (!presentation_.shown() || !panel_) {
        return;
    }
    const HostPrintSettings chosen = (*panel_).settings();
    release_panel(FocusScopeCloseReason::explicit_close);
    PrintDialogResult result{};
    result.page_setup = page_setup_;
    if (!accepted) {
        finish(result);
        return;
    }
    const Control::Ptr owner = owner_.lock();
    HostServices* const services = owner ? services_of(*owner) : nullptr;
    if (services == nullptr) {
        result.outcome = PrintDialogOutcome::failed;
        result.status.error = HostServiceError::after_shutdown;
        finish(result);
        return;
    }
    if (page_setup_) {
        const bool kept = (*services).remember_print_settings(chosen);
        result.outcome = kept ? PrintDialogOutcome::accepted : PrintDialogOutcome::failed;
        if (!kept) {
            result.status.error = HostServiceError::invalid_argument;
        }
        finish(result);
        return;
    }
    const HostPrintResult printed = send(*services, chosen);
    result.status = printed.status;
    result.outcome = !printed.status.accepted() ? PrintDialogOutcome::failed
                     : printed.completed       ? PrintDialogOutcome::accepted
                                               : PrintDialogOutcome::cancelled;
    finish(result);
}

void PrintDialog::on_overlay_revoked() {
    if (!presentation_.shown()) {
        return;
    }
    release_panel(FocusScopeCloseReason::owner_unavailable);
    PrintDialogResult result{};
    result.page_setup = page_setup_;
    finish(result);
}

void PrintDialog::close() {
    if (!presentation_.shown()) {
        return;
    }
    on_panel_answered(false);
}

void PrintDialog::finish(PrintDialogResult result) {
    // The job is over: the source goes back to the program.
    source_.reset();
    owner_.reset();
    gui_forms::detail::call_out_last(closed_, result);
}

void PrintDialog::on_dispose() noexcept {
    DialogPresentation closing = presentation_.take();
    closing.dismantle_on_dispose();
    panel_.reset();
    source_.reset();
}

namespace {

// The events PrintDialog adds to those of Component.
constexpr stx::Array<InteractionDeclaration, 1> print_dialog_interactions{{
    {.name = "closed", .payload = "PrintDialogResult", .mutable_payload = false},
}};

} // namespace

void PrintDialog::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Component::append_interactions(interactions);
    interactions.insert(interactions.end(), print_dialog_interactions.begin(), print_dialog_interactions.end());
}

} // namespace gui_forms
