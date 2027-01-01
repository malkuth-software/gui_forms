#pragma once

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../program_part.hpp"
#include "../pages/page_context.hpp"

#include "gallery_form_pages_form.hpp"
#include "gallery_model.hpp"
#include "gui_forms/binding/binding_source/binding_source.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/components/error_provider/error_provider.hpp"
#include "gui_forms/components/help_provider/help_provider.hpp"
#include "gui_forms/components/ribbon_tool_tip/ribbon_tool_tip.hpp"
#include "gui_forms/components/tool_tip/tool_tip.hpp"
#include "gui_forms/controls/binding_navigator.hpp"
#include "gui_forms/controls/button.hpp"
#include "gui_forms/controls/check_box.hpp"
#include "gui_forms/controls/label.hpp"
#include "gui_forms/controls/progress_bar.hpp"
#include "gui_forms/controls/scaled_panel.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/controls/track_bar.hpp"
#include "gui_forms/event/subscription_token/subscription_token.hpp"
#include "gui_forms/rules/rule/rule.hpp"
#include "gui_forms/timer/timer/timer.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::gallery {

// The timing-and-tooltips page's controls, which the page hands over while
// it is built, and the components that act on them, which need the window
// (ControlsProgram::start; null before it).
struct TimingParts final {
    std::shared_ptr<Timer> ui_timer;
    std::shared_ptr<ToolTip> tooltips;
    std::shared_ptr<RibbonToolTip> ribbon_tooltips;
    std::shared_ptr<ErrorProvider> error_provider;
    std::shared_ptr<HelpProvider> help_provider;
    std::shared_ptr<Label> status;
    std::shared_ptr<ProgressBar> progress;
    std::shared_ptr<ScaledPanel> motion;
    std::shared_ptr<Button> motion_target;
    std::shared_ptr<Button> show_disabled;
    std::shared_ptr<Button> disabled_target;
    std::shared_ptr<TextBox> error_target;
    std::shared_ptr<Button> error_toggle;
    std::uint64_t ticks{};
};

// The values-and-spinners page's binding specimen, handed over the same
// way, and the source it is bound to (null before ControlsProgram::start).
struct BindingParts final {
    std::shared_ptr<BindingSource> source;
    std::shared_ptr<TextBox> editor;
    std::shared_ptr<CheckBox> enabled;
    std::shared_ptr<TrackBar> gain;
    std::shared_ptr<Button> previous;
    std::shared_ptr<Button> next;
    std::shared_ptr<Label> status;
    std::shared_ptr<BindingNavigator> navigator;
};

// GUI.Forms Controls' part of the Gallery: the document its three model
// pages are declared in (demo/gallery_form_pages.form) with the rules that
// act on them, and what the timing and values pages need the window for.
struct ControlsProgram final : public GalleryProgramPart, public gui_forms::LibraryAllocated {
public:
    explicit ControlsProgram(GalleryModel& model);

    void attach(GalleryContext& gallery, GalleryWindow& window) override;
    void synchronize(std::string_view cause) override;
    void append_styled_controls(std::vector<Control::Ptr>& controls) const override;
    void start(Window& window, const std::shared_ptr<pages::PageContext>& pages) override;

    // The basics, values and retained-rows pages, bound to the model. Each
    // builder takes its group out of the document's boundary into its page
    // body, so each control is attached once.
    GalleryFormPagesDocument<GalleryModel> forms;
    TimingParts timing;
    BindingParts binding;

private:
    // The rules' actions (attach() arms one each). Each reads what it needs
    // from the controls or the model: an interaction trigger carries no
    // payload.
    static void apply_clicked(ControlsProgram& program, const RuleFiring& firing);
    static void precise_updates_clicked(ControlsProgram& program, const RuleFiring& firing);
    static void classic_relief_clicked(ControlsProgram& program, const RuleFiring& firing);
    static void quiet_relief_clicked(ControlsProgram& program, const RuleFiring& firing);
    static void three_state_clicked(ControlsProgram& program, const RuleFiring& firing);
    static void contract_link_clicked(ControlsProgram& program, const RuleFiring& firing);
    static void text_changed(ControlsProgram& program, const RuleFiring& firing);
    static void slider_changed(ControlsProgram& program, const RuleFiring& firing);
    static void collection_selection_changed(ControlsProgram& program, const RuleFiring& firing);
    // Not a rule: CollectionList::dropped() is outside the rule vocabulary
    // and carries its summary, so it stays a subscription.
    void collection_dropped(const std::string& summary);
    // The basics page's backplane wash in the window's colour scheme: a
    // light wash under the dark scheme's light ink is unreadable.
    void follow_colour_scheme(const PresentationSettings& settings);

    // The context that owns this part; set by attach().
    GalleryContext* gallery_{};
    // End before the document (declared last).
    SubscriptionToken collection_drop_;
    SubscriptionToken presentation_changed_;
};

// The part of the Gallery that builds the page `context` belongs to. Only
// for the Controls program's own page builders and components: their
// library is linked by that program alone, whose part is a ControlsProgram.
[[nodiscard]] inline ControlsProgram& controls_program(pages::PageContext& context GUI_FORMS_LIFETIMEBOUND) {
    ControlsProgram& program = static_cast<ControlsProgram&>(*(*context.compiled).part);
    return program;
}

} // namespace gui_forms::gallery
