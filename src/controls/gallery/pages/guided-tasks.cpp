#include "pages.hpp"
#include "gui_forms/components/about_dialog/about_dialog.hpp"
#include "gui_forms/controls/callout.hpp"
#include "gui_forms/controls/lookup_combo_box.hpp"
#include "gui_forms/controls/month_calendar.hpp"
#include "gui_forms/controls/popup_container_box.hpp"
#include "gui_forms/controls/modal_layer.hpp"
#include "gui_forms/controls/step_indicator.hpp"
#include "gui_forms/controls/wizard.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "guided-tasks_form.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms::gallery::pages {

// Owns the guided-tasks page (roadmap row 2.5): the controls
// demo/pages/guided-tasks.form describes, and their behaviour. It gives the
// lookups their columns and rows, gates the wizard's first page on its
// check box and reports the wizard's outcome, advances the stand-alone step
// indicator with the wizard, and opens the callout, the modal layer and the
// About box from their buttons. The due date field's popup is a month
// calendar: a selected day closes it as accepted and becomes the field's
// text.
class GuidedTasksPage final : public gui_forms::Component {
public:
    explicit GuidedTasksPage(const std::shared_ptr<Surface>& body);

private:
    void mount_document(const std::shared_ptr<Surface>& body);
    void update_gate();
    void on_page_changed(std::uint32_t page);
    void revisit_step(std::size_t index);
    void on_finished();
    void on_cancelled();
    void on_show_callout(ButtonBase& button);
    void on_open_modal(ButtonBase& button);
    void on_modal_ok(ButtonBase& button);
    void on_modal_cancel(ButtonBase& button);
    void on_modal_closed(DialogResult result);
    void on_about(ButtonBase& button);
    void on_about_closed(DialogResult result);
    void on_due_date_selected(const CalendarDateRange& range);
    void on_due_date_closed(const PopupClosed& closed);

    // Owns the document's controls; the shell's page body holds them too
    // once mount_document() has moved them there.
    GuidedTasksDocument<GuidedTasksPage> document_{};
    std::shared_ptr<ModalLayer> modal_{};
    std::shared_ptr<AboutDialog> about_{};
};

GuidedTasksPage::GuidedTasksPage(const std::shared_ptr<Surface>& body) {
    document_.initialize_component(*this);
    mount_document(body);

    const std::vector<LookupColumn> country_columns{{"Code", 60.0}, {"Country", 180.0}};
    LookupComboBox& country = *document_.gallery_guided_wizard_country;
    country.set_columns(country_columns);
    country.set_rows({{"de", {"DE", "Germany"}},
                      {"fr", {"FR", "France"}},
                      {"gb", {"GB", "United Kingdom"}},
                      {"jp", {"JP", "Japan"}},
                      {"nz", {"NZ", "New Zealand"}},
                      {"us", {"US", "United States"}}});
    country.selected_key = std::string{"nz"};
    LookupComboBox& currency = *document_.gallery_guided_lookup;
    currency.set_columns({{"Code", 60.0}, {"Currency", 150.0}, {"Symbol", 60.0}});
    currency.set_rows({{"eur", {"EUR", "Euro", "€"}},
                       {"gbp", {"GBP", "Pound sterling", "£"}},
                       {"jpy", {"JPY", "Yen", "¥"}},
                       {"nzd", {"NZD", "New Zealand dollar", "$"}},
                       {"usd", {"USD", "US dollar", "$"}}});
    currency.selected_key = std::string{"nzd"};
    (*document_.gallery_guided_steps).set_steps({"Draft", "Details", "Review", "Done"});
    on((*document_.gallery_guided_steps).step_clicked(), *this, &GuidedTasksPage::revisit_step);

    on((*document_.gallery_guided_wizard_name).text_changed(), *this, &GuidedTasksPage::update_gate);
    on((*document_.gallery_guided_wizard_agree).checked_changed(), *this, &GuidedTasksPage::update_gate);
    update_gate();
    Wizard& wizard = *document_.gallery_guided_wizard;
    on(wizard.page_changed(), *this, &GuidedTasksPage::on_page_changed);
    on(wizard.finished(), *this, &GuidedTasksPage::on_finished);
    on(wizard.cancelled(), *this, &GuidedTasksPage::on_cancelled);

    on((*document_.gallery_guided_callout_target).clicked(), *this, &GuidedTasksPage::on_show_callout);
    on((*document_.gallery_guided_open_modal).clicked(), *this, &GuidedTasksPage::on_open_modal);
    on((*document_.gallery_guided_modal_ok).clicked(), *this, &GuidedTasksPage::on_modal_ok);
    on((*document_.gallery_guided_modal_cancel).clicked(), *this, &GuidedTasksPage::on_modal_cancel);
    on((*document_.gallery_guided_about).clicked(), *this, &GuidedTasksPage::on_about);

    modal_ = make_control<ModalLayer>(StableId("gallery.guided.modal"));
    (*modal_).accessible_name = std::string{"Modal layer"};
    on((*modal_).closed(), *this, &GuidedTasksPage::on_modal_closed);
    about_ = gui_forms::detail::make_library_shared<AboutDialog>(
        StableId("gallery.guided.about-dialog"),
        AboutInfo{.product = "GUI.Forms Gallery",
                  .version = "2.5",
                  .description = "The control gallery of GUI.Forms, a retained, CPU-rendered user interface library.",
                  .copyright = "Copyright the GUI.Forms authors. MIT license.",
                  .credits = "Portsmouth Rapids typeface, MIT. STXlib text. Skia CPU rendering."});
    on((*about_).closed(), *this, &GuidedTasksPage::on_about_closed);

    PopupContainerBox& due = *document_.gallery_guided_popup;
    due.set_popup_content(document_.gallery_guided_popup_calendar);
    on((*document_.gallery_guided_popup_calendar).date_selected(), *this, &GuidedTasksPage::on_due_date_selected);
    on(due.popup_closed(), *this, &GuidedTasksPage::on_due_date_closed);
}

void GuidedTasksPage::mount_document(const std::shared_ptr<Surface>& body) {
    // The document's root is a declared boundary only: its one child, the
    // flow, moves into the shell's page body and takes its place. The modal
    // layer's content, the due date's calendar and the callout are kept out
    // of the flow: they are shown only on request.
    Control& root = *document_.gallery_guided_tasks_document;
    Control& flow = *document_.gallery_guided_tasks_flow;
    static_cast<void>(flow.remove_child((*document_.gallery_guided_modal_content).runtime_id()));
    static_cast<void>(flow.remove_child((*document_.gallery_guided_popup_calendar).runtime_id()));
    Control& side = *document_.gallery_guided_side_content;
    static_cast<void>(side.remove_child((*document_.gallery_guided_callout).runtime_id()));
    // The modal card keeps its fixed size for the layer that centres it.
    // placement: absolute
    (*document_.gallery_guided_modal_content).set_requested_bounds(Rect{0.0, 0.0, 320.0, 160.0});
    mount_form_children(root, *body);
}

void GuidedTasksPage::update_gate() {
    const std::string& name = (*document_.gallery_guided_wizard_name).text.read();
    const bool named = name.find_first_not_of(" \t") != std::string::npos;
    const bool agreed = (*document_.gallery_guided_wizard_agree).checked.read();
    (*document_.gallery_guided_wizard_account).can_advance = named && agreed;
    if (!named) {
        (*document_.gallery_guided_wizard_outcome).text = "Enter a workspace name.";
    } else {
        (*document_.gallery_guided_wizard_outcome).text =
            agreed ? "Ready to choose the account details." : "Accept the sample terms to continue.";
    }
}

void GuidedTasksPage::on_page_changed(std::uint32_t page) {
    StepIndicator& steps = *document_.gallery_guided_steps;
    const std::uint32_t last = static_cast<std::uint32_t>(steps.steps().size() - 1U);
    steps.current_step = page < last ? page : last;
    if (page == 0U) {
        update_gate();
    } else if (page == 1U) {
        (*document_.gallery_guided_wizard_outcome).text = "Both lists show the code beside each name.";
    } else {
        (*document_.gallery_guided_wizard_summary).text = (*document_.gallery_guided_wizard_name).text.read();
        const std::string country((*document_.gallery_guided_wizard_country).shown_text());
        const std::string currency((*document_.gallery_guided_lookup).shown_text());
        (*document_.gallery_guided_wizard_region).text = country + "    ·    " + currency;
        (*document_.gallery_guided_wizard_outcome).text = "Use Back to change a setting.";
    }
}

// Both indicators can take the user back. Done is the result of
// Finish, above the last wizard page, so reopening Review from Done
// only needs to restore the page's status.
void GuidedTasksPage::revisit_step(std::size_t index) {
    Wizard& wizard = *document_.gallery_guided_wizard;
    if (index >= wizard.page_count() || index > wizard.current_page.read()) {
        return;
    }
    const std::uint32_t page = static_cast<std::uint32_t>(index);
    if (page == wizard.current_page.read()) {
        on_page_changed(page);
        return;
    }
    static_cast<void>(wizard.go_to(page));
}

void GuidedTasksPage::on_finished() {
    (*document_.gallery_guided_wizard_outcome).text = "Sample account created.";
    StepIndicator& steps = *document_.gallery_guided_steps;
    steps.current_step = static_cast<std::uint32_t>(steps.steps().size() - 1U);
}

void GuidedTasksPage::on_cancelled() {
    (*document_.gallery_guided_wizard).current_page = std::uint32_t{0U};
    (*document_.gallery_guided_wizard_outcome).text = "Cancelled.";
}

void GuidedTasksPage::on_show_callout(ButtonBase&) {
    Callout& callout = *document_.gallery_guided_callout;
    if (callout.is_shown()) {
        return;
    }
    static_cast<void>(callout.show(document_.gallery_guided_callout_target));
}

void GuidedTasksPage::on_open_modal(ButtonBase&) {
    if ((*modal_).is_shown()) {
        return;
    }
    static_cast<void>((*modal_).show(document_.gallery_guided_open_modal, document_.gallery_guided_modal_content));
}

void GuidedTasksPage::on_modal_ok(ButtonBase&) {
    static_cast<void>((*modal_).close(DialogResult::ok));
}

void GuidedTasksPage::on_modal_cancel(ButtonBase&) {
    static_cast<void>((*modal_).close(DialogResult::cancel));
}

void GuidedTasksPage::on_modal_closed(DialogResult result) {
    (*document_.gallery_guided_result).text =
        result == DialogResult::ok ? "The modal layer closed with OK." : "The modal layer was cancelled.";
}

void GuidedTasksPage::on_about(ButtonBase&) {
    if ((*about_).shown()) {
        return;
    }
    static_cast<void>((*about_).show(document_.gallery_guided_about));
}

void GuidedTasksPage::on_about_closed(DialogResult) {
    (*document_.gallery_guided_result).text = "The About box closed.";
}

// A day chosen in the calendar becomes the due date, written as
// year-month-day.
void GuidedTasksPage::on_due_date_selected(const CalendarDateRange& range) {
    const DateTimeValue day = range.start;
    std::string text = std::to_string(day.year);
    text += day.month < 10U ? "-0" : "-";
    text += std::to_string(day.month);
    text += day.day < 10U ? "-0" : "-";
    text += std::to_string(day.day);
    PopupContainerBox& due = *document_.gallery_guided_popup;
    due.text = text;
    static_cast<void>(due.close_popup(PopupCloseReason::accepted));
}

void GuidedTasksPage::on_due_date_closed(const PopupClosed& closed) {
    std::string report = closed.accepted() ? "Due date chosen: " : "Due date unchanged: ";
    report += (*document_.gallery_guided_popup).text.read();
    (*document_.gallery_guided_result).text = report;
}

void add_guided_tasks(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<GuidedTasksPage>(page));
}

}  // namespace gui_forms::gallery::pages
