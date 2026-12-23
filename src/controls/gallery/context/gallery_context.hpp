#pragma once

#include "gallery_model.hpp"
#include "gallery_window.hpp"
#include "../program_part.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/event/subscription_token/subscription_token.hpp"
#include "gui_forms/rules/rule/rule.hpp"
#include "gui_forms/theme/theme/theme.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::gallery {

struct GalleryProgramPages;

// The Gallery's state beside its window: the model the window's form binds
// (demo/gallery.form, FD-6), the program shown and its part, and the window
// it serves. The shell's page context owns it (the window's root Tag), so it
// lives as long as the window's controls. attach() arms one window rule per
// interaction the shell answers, each a named action below that applies its
// interaction to the model and calls synchronize(), and has the part arm its
// own; the forms name no program code (FD-6 R6).
struct GalleryContext final {
public:
    // Declared first: the window's and the pages' bindings read it.
    GalleryModel model;
    // The program shown (its table is static data), and its part: the state
    // and rules of its own pages, bound to `model`.
    const GalleryProgramPages& program;
    std::unique_ptr<GalleryProgramPart> part;
    // Observes the Gallery window, which owns this context through its
    // root; set by attach().
    GalleryWindow* window{};
    // What the command strip's status says in place of its own text, while a
    // page has something to report; empty otherwise.
    std::string drop_status;

    explicit GalleryContext(const GalleryProgramPages& shown_program GUI_FORMS_LIFETIMEBOUND);

    // Observes `gallery_window`, completes what the form does not state and
    // arms the shell's rules and the program's on it. Call once, before the
    // shell builds a page. Throws std::logic_error when a rule is refused,
    // leaving the rules armed before it.
    void attach(GalleryWindow& gallery_window);

    // Brings what the bindings do not carry (the relief style, the
    // program's pages, the status text and the diagnostics) up to date with
    // the model after the interaction `cause` (a stable ID, or
    // "gallery.initial").
    void synchronize(std::string_view cause);

    // Shows `theme` in the Gallery window alone (Part K's per-window
    // override); null returns to the application's theme. The hook a
    // settings page uses to preview a theme. UI thread.
    void show_window_theme(std::shared_ptr<const Theme> theme);

    // Activates the model's control `stable_id` and synchronizes when the
    // model changed.
    void activate(std::string_view stable_id);

    // The rules' actions (attach() arms one each). Each reads what it needs
    // from the window's controls or the model: an interaction trigger
    // carries no payload.
    static void reset_clicked(GalleryContext& context, const RuleFiring& firing);
    static void diagnostics_clicked(GalleryContext& context, const RuleFiring& firing);
    static void invalidation_overlay_clicked(GalleryContext& context, const RuleFiring& firing);
    static void badge_pressed(GalleryContext& context, const RuleFiring& firing);
    static void help_clicked(GalleryContext& context, const RuleFiring& firing);

    // The controls the relief style and a reset reach: the command strip,
    // the program's own and the diagnostics.
    [[nodiscard]] std::vector<Control::Ptr> styled_controls() const;

private:
    void show_invalidation(bool enabled);
    void sync_invalidation();
    void window_help(HelpRequestEvent& request);

    // Ends before the model and the window's controls (declared last).
    SubscriptionToken help_request_;
    SubscriptionToken card_closed_;
};

} // namespace gui_forms::gallery
