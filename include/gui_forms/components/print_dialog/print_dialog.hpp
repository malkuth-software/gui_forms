#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/component.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/controls/dialog_presentation.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/host/printing/host_printing.hpp"
#include "gui_forms/host/types/host_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace gui_forms {

class HostServices;

namespace detail {
class PrintSettingsPanel;
} // namespace detail

// What the print settings panel says, in the program's language. English by
// default.
struct GUI_FORMS_API PrintDialogLabels final {
    std::string print_caption{"Print"};
    std::string page_setup_caption{"Page Setup"};
    std::string paper_hint{"Paper size and margins in millimetres. Each sheet is centred to fit."};
    std::string width{"Width"};
    std::string height{"Height"};
    std::string margin{"Margin"};
    std::string a4{"A4"};
    std::string letter{"Letter"};
    std::string swap_orientation{"Swap orientation"};
    std::string printer{"Printer"};
    std::string default_printer{"Default printer"};
    std::string copies{"Copies"};
    std::string ok{"OK"};
    std::string print{"Print"};
    std::string cancel{"Cancel"};
    std::string margins_too_large{"The margins must leave room for the sheet."};
};

enum class PrintDialogOutcome : std::uint8_t {
    // The job went to the host's print facility, or page setup was accepted.
    accepted,
    // The user cancelled (the host's dialog, the panel, Escape), or the
    // owner's window went away while the panel was open.
    cancelled,
    // The host's facility refused or failed: `status` says why.
    failed,
};

struct GUI_FORMS_API PrintDialogResult final {
    PrintDialogOutcome outcome{PrintDialogOutcome::cancelled};
    HostServiceStatus status{};
    // Whether it closed a page setup (page_setup) rather than a print.
    bool page_setup{};
};

// Printing for every program (Windows Forms' PrintDialog and
// PageSetupDialog in one): prints a program's sheets through the host's
// print facility (HostServices::print_sheets). Where the facility asks its
// own questions (HostCapability::print_dialog: macOS, Windows) its native
// dialog is shown and the call returns when the job is handed over. Where it
// does not (`lp` on Linux and FreeBSD) the dialog asks them in GUI.Forms'
// print settings panel, an owned in-window overlay over the owner's window
// (paper size and margins, A4, Letter and orientation, the printer `lpstat`
// names, copies), and prints when it is accepted; the answers are kept by
// the host services for the next job. There is no modal loop on the panel:
// print() returns at once and closed reports the result.
//
// A program offers Print only where available() says the host prints; the
// control is absent elsewhere, never dead. UI thread of the owner's window.
class GUI_FORMS_API PrintDialog final : public Component {
public:
    explicit PrintDialog(StableId stable_id);
    ~PrintDialog() override;
    PrintDialog(const PrintDialog&) = delete;
    PrintDialog& operator=(const PrintDialog&) = delete;
    PrintDialog(PrintDialog&&) = delete;
    PrintDialog& operator=(PrintDialog&&) = delete;

    // Whether `owner`'s window prints (its host services report printing).
    [[nodiscard]] static bool available(const Control& owner) noexcept;

    [[nodiscard]] const PrintDialogLabels& labels() const noexcept { return labels_; }
    // Takes effect at the next print() or page_setup().
    void set_labels(PrintDialogLabels labels);

    // Prints `source`'s sheets, each `sheet` logical units (96 an inch),
    // as job `title`. False, doing nothing, when the owner's window does not
    // print (available), the dialog is already open, or `source` is null;
    // true when the job was handed over, refused or cancelled (closed has
    // reported it) or the panel is open (closed reports it later). The
    // dialog holds `source` until the job ends.
    bool print(const Control::Ptr& owner, std::string title, Size sheet, std::shared_ptr<HostPrintSource> source);
    // The page setup: the host's (show_page_setup) where it has a dialog,
    // else the panel without the printer and copies, whose answers become
    // the host services' print settings. False as print() is.
    bool page_setup(const Control::Ptr& owner);
    // Whether the panel is open.
    [[nodiscard]] bool is_open() const noexcept { return presentation_.shown(); }
    // Closes an open panel as Cancel does.
    void close();

    // Raised once for each print() or page_setup() that returned true.
    [[nodiscard]] Event<const PrintDialogResult&>& closed() noexcept { return closed_; }

    // The open panel, for automation and tests; null while closed.
    [[nodiscard]] std::shared_ptr<Control> settings_panel() const noexcept;

protected:
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void on_dispose() noexcept override;

private:
    [[nodiscard]] static HostServices* services_of(const Control& owner) noexcept;
    bool open_panel(const Control::Ptr& owner, bool page_setup);
    void on_panel_answered(bool accepted);
    void on_overlay_revoked();
    void release_panel(FocusScopeCloseReason reason);
    void finish(PrintDialogResult result);
    [[nodiscard]] HostPrintResult send(HostServices& services, const HostPrintSettings& settings);

    // The panel's and its layer's stable IDs are made under the dialog's.
    std::string prefix_{};
    PrintDialogLabels labels_{};
    std::string title_{};
    Size sheet_{};
    std::shared_ptr<HostPrintSource> source_{};
    std::weak_ptr<Control> owner_{};
    bool page_setup_{};
    std::shared_ptr<detail::PrintSettingsPanel> panel_{};
    DialogPresentation presentation_{};
    Event<const PrintDialogResult&> closed_{};
};

} // namespace gui_forms
