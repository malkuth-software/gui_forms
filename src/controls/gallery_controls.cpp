#include "../core/collections/vector.hpp"
#include "gallery_controls.hpp"
#include "gui_forms/components/business_card/business_card.hpp"
#include "gui_forms/events/input_events/input_events.hpp"
#include "gui_forms/events/mouse_events/mouse_events.hpp"
#include "gui_forms/help/help_request/help_request.hpp"
#include "gui_forms/controls/button.hpp"
#include "gui_forms/controls/button_base.hpp"
#include "gui_forms/controls/check_box.hpp"
#include "gui_forms/controls/label.hpp"
#include "gui_forms/controls/range_control.hpp"
#include "gui_forms/rules/rule_set/rule_set.hpp"

#include "gallery/program_pages.hpp"
#include "gallery_catalog.hpp"

#include <cinttypes>
#include <array>
#include <cstdio>
#include <memory>
#include <new>
#include <stdexcept>
#include <utility>
#include <stxlib/optional.hpp>

#ifndef GUI_FORMS_VERSION_STRING
// CMake defines this from project(GUIForms VERSION ...); a bare syntax check
// or an out-of-tree consumer still gets an honest label.
#define GUI_FORMS_VERSION_STRING "unversioned"
#endif

namespace gui_forms::gallery {
namespace {

[[nodiscard]] BasicControlStyle gallery_basic_style(bool quiet) noexcept
{
    BasicControlStyle style;
    if (quiet) {
        style.face = style.face_light;
        style.dark_border = style.border;
    }
    return style;
}

// The diagnostics panel's first line: which program and build this is, and
// how much it shows.
[[nodiscard]] std::string about_text(const GalleryProgramPages& program)
{
    const std::size_t pages = program.pages.size();
    const std::size_t records = control_catalog.size();
    const std::string text = std::string(program.name) + " " + GUI_FORMS_VERSION_STRING + " · " +
                             std::to_string(pages) + " pages · " + std::to_string(records) + " registry records";
    return text;
}

[[nodiscard]] std::string metric_text(std::string_view id, const MetricsSnapshot& m,
                                      const GalleryProgramPages& program)
{
    std::array<char, 256> buffer{};
    if (id == "gallery.diagnostics.about") {
        return about_text(program);
    }
    if (id == "gallery.diagnostics.renderer") {
        static_cast<void>(std::snprintf(buffer.data(), buffer.size(), "%s", m.renderer_name.c_str()));
    } else if (id == "gallery.diagnostics.controls") {
        static_cast<void>(std::snprintf(buffer.data(), buffer.size(),
                                        "controls %" PRIu64 " / IDs %" PRIu64 " / cache %" PRIu64,
                                        static_cast<std::uint64_t>(m.control_count),
                                        static_cast<std::uint64_t>(m.stable_id_count),
                                        static_cast<std::uint64_t>(m.display_cache_entries)));
    } else if (id == "gallery.diagnostics.layout") {
        static_cast<void>(std::snprintf(buffer.data(), buffer.size(), "measure %" PRIu64 " / arrange %" PRIu64,
                                        static_cast<std::uint64_t>(m.measure_passes),
                                        static_cast<std::uint64_t>(m.arrange_passes)));
    } else if (id == "gallery.diagnostics.paint") {
        static_cast<void>(std::snprintf(buffer.data(), buffer.size(),
                                        "paint %" PRIu64 " / chunks %" PRIu64 " new, %" PRIu64 " reused",
                                        static_cast<std::uint64_t>(m.paint_passes),
                                        static_cast<std::uint64_t>(m.display_chunks_rebuilt),
                                        static_cast<std::uint64_t>(m.display_chunks_reused)));
    } else if (id == "gallery.diagnostics.input") {
        static_cast<void>(std::snprintf(buffer.data(), buffer.size(),
                                        "input %" PRIu64 " / focus %" PRIu64 " / activate %" PRIu64,
                                        static_cast<std::uint64_t>(m.input_events),
                                        static_cast<std::uint64_t>(m.focus_transitions),
                                        static_cast<std::uint64_t>(m.activations)));
    } else if (id == "gallery.diagnostics.flush") {
        static_cast<void>(std::snprintf(buffer.data(), buffer.size(),
                                        "wake %" PRIu64 " / deadlines %" PRIu64 " / motion %" PRIu64,
                                        static_cast<std::uint64_t>(m.scheduler_wakes),
                                        static_cast<std::uint64_t>(m.frame_deadlines_fired),
                                        static_cast<std::uint64_t>(m.motion_clock_ticks)));
    } else if (id == "gallery.diagnostics.present") {
        static_cast<void>(std::snprintf(buffer.data(), buffer.size(), "present %" PRIu64 " / worst %.3f ms",
                                        static_cast<std::uint64_t>(m.frames_presented),
                                        static_cast<double>(m.worst_present_duration_nanoseconds) / 1'000'000.0));
    } else {
        return {};
    }
    const std::string text(buffer.data());
    return text;
}

// Applies the relief style to every button and range control in the
// subtrees under `roots`. The classic relief is the window's theme: a
// button's own style is cleared, so the theme draws it in either colour
// scheme; the quiet relief writes `style` onto each button. Range controls
// always take `style`. Walks with an explicit stack; the document is at
// most four levels deep.
void apply_relief_style(const std::vector<Control::Ptr>& roots, const BasicControlStyle& style, bool quiet)
{
    stx::Vector<Control::Ptr> pending{};
    if (pending.append(roots).failed()) {
        throw std::bad_alloc();
    }
    while (!pending.empty()) {
        const Control::Ptr control = pending.take_last();
        if (const std::shared_ptr<ButtonBase> button = std::dynamic_pointer_cast<ButtonBase>(control)) {
            if (quiet) {
                (*button).set_style(style);
            } else {
                (*button).clear_style();
            }
        } else if (const std::shared_ptr<RangeControl> range =
                       std::dynamic_pointer_cast<RangeControl>(control)) {
            (*range).set_style(style);
        }
        for (const Control::Ptr& child : (*control).children()) {
            pending.append_or_throw(child);
        }
    }
}

// Invalidates the paint and semantics of every control under `roots`.
void invalidate_subtrees(const std::vector<Control::Ptr>& roots)
{
    stx::Vector<Control::Ptr> pending{};
    if (pending.append(roots).failed()) {
        throw std::bad_alloc();
    }
    while (!pending.empty()) {
        const Control::Ptr control = pending.take_last();
        (*control).invalidate(Dirty::paint | Dirty::semantics);
        for (const Control::Ptr& child : (*control).children()) {
            pending.append_or_throw(child);
        }
    }
}

} // namespace

GalleryContext::GalleryContext(const GalleryProgramPages& shown_program)
    : program(shown_program), part(shown_program.make_part(model)) {}

// ---- Synchronization ----------------------------------------------------------

void GalleryContext::synchronize(std::string_view cause)
{
    if (window == nullptr) {
        return;
    }
    GalleryWindow& gallery = *window;
    UpdateScope scope = gallery.begin_update();
    const GalleryState& state = model.state();

    if (cause == "gallery.command.reset") {
        drop_status.clear();
        invalidate_subtrees(styled_controls());
    }
    // The diagnostics' visibility follows the model through its binding.
    const bool quiet = state.style_mode == StyleMode::quiet_relief;
    const BasicControlStyle style = gallery_basic_style(quiet);
    apply_relief_style(styled_controls(), style, quiet);
    (*part).synchronize(cause);

    (*gallery.gallery_command_status).text =
        drop_status.empty() ? "Portable core · reusable controls" : drop_status;
    sync_invalidation();
    // Diagnostics are live instrumentation, not a snapshot captured when the
    // panel opens: every retained interaction is observable on the next frame.
    const MetricsSnapshot metrics = gallery.metrics_snapshot();
    for (const Control::Ptr& child : (*gallery.gallery_diagnostics_flow).children()) {
        const std::shared_ptr<Label> label = std::dynamic_pointer_cast<Label>(child);
        if (!label) {
            continue;
        }
        const std::string metric = metric_text((*label).stable_id().value(), metrics, program);
        if (!metric.empty()) {
            (*label).text = metric;
        }
    }
}

void GalleryContext::show_window_theme(std::shared_ptr<const Theme> theme)
{
    if (window == nullptr) {
        return;
    }
    (*window).set_theme_override(std::move(theme));
}

std::vector<Control::Ptr> GalleryContext::styled_controls() const
{
    std::vector<Control::Ptr> controls;
    if (window == nullptr) {
        return controls;
    }
    const GalleryWindow& gallery = *window;
    controls.push_back(gallery.gallery_command_strip);
    (*part).append_styled_controls(controls);
    controls.push_back(gallery.gallery_diagnostics);
    return controls;
}

// ---- Rule actions -------------------------------------------------------------

void GalleryContext::activate(std::string_view stable_id)
{
    if (model.activate(stable_id)) {
        synchronize(stable_id);
    }
}

void GalleryContext::reset_clicked(GalleryContext& context, const RuleFiring&)
{
    context.activate("gallery.command.reset");
}

void GalleryContext::diagnostics_clicked(GalleryContext& context, const RuleFiring&)
{
    context.activate("gallery.command.diagnostics");
}

// The badge, the panel and the business card all use the program's
// live diagnostic switch. A host may still pin the Gallery window to its
// own setting. Preserve that scope if it did.
void GalleryContext::show_invalidation(bool enabled)
{
    if (window == nullptr) {
        return;
    }
    GalleryWindow& gallery = *window;
    if (gallery.invalidation_overlay_setting().present()) {
        gallery.set_invalidation_overlay(stxlib::Optional<bool>::of(enabled));
    } else {
        set_diagnostic_overlay(enabled);
    }
    // The overlay is a presentation pass. A static page needs one
    // present to put the counters up or to clear their old footprint.
    (*gallery.root()).invalidate(Dirty::paint);
    sync_invalidation();
}

void GalleryContext::sync_invalidation()
{
    if (window != nullptr) {
        GalleryWindow& gallery = *window;
        (*gallery.gallery_diagnostics_invalidation).checked = gallery.invalidation_overlay_enabled();
    }
}

void GalleryContext::invalidation_overlay_clicked(GalleryContext& context, const RuleFiring&)
{
    if (context.window != nullptr) {
        const bool shown = (*(*context.window).gallery_diagnostics_invalidation).checked.read();
        context.show_invalidation(shown);
    }
}

// A button raises Click for its primary action only. Use the host's
// secondary press count and the same physical key the card reads. No
// global character accelerator or timer is needed.
void GalleryContext::badge_pressed(GalleryContext& context, const RuleFiring& firing)
{
    if (context.window == nullptr || firing.mouse == nullptr) {
        return;
    }
    const MouseEventArgs& press = *firing.mouse;
    if (press.button != PointerButton::secondary || press.clicks != 2U ||
        !(*context.window).is_key_down(PhysicalKey::d)) {
        return;
    }
    const bool next = !(*context.window).invalidation_overlay_enabled();
    context.show_invalidation(next);
}

void GalleryContext::help_clicked(GalleryContext& context, const RuleFiring&)
{
    if (context.window != nullptr) {
        static_cast<void>((*context.window).request_help(false));
    }
}

void GalleryContext::window_help(HelpRequestEvent& request)
{
    if (window == nullptr || request.handled) {
        return;
    }
    request.handled = true;
    const Control::Ptr badge = (*window).gallery_command_status_badge;
    // Moving focus into the modal can run application code. The badge
    // keeps its control alive, not the window that owns the context.
    if (!show_business_card(*window) || (*badge).attached_window() == nullptr) {
        return;
    }
    const std::shared_ptr<BusinessCard> card = shown_business_card(*(*badge).attached_window());
    if (card) {
        card_closed_ = (*card).put_away().subscribe(
            Delegate<>::bind<GalleryContext, &GalleryContext::sync_invalidation>(*this));
    }
}

// ---- Attachment ---------------------------------------------------------------

namespace {

// Arms `rule_action` on `trigger` in `rules`; a refusal is a defect of the
// Gallery's own wiring.
void arm(RuleSet& rules, const RuleTrigger& trigger, GalleryContext& context,
         void (*rule_action)(GalleryContext&, const RuleFiring&))
{
    const RuleAddResult added = on(rules, trigger, context, rule_action);
    if (added.refusal != RuleRefusal::none) {
        throw std::logic_error("a Gallery rule was refused: " + std::string(rule_refusal_name(added.refusal)));
    }
}

} // namespace

void GalleryContext::attach(GalleryWindow& gallery_window)
{
    window = &gallery_window;
    GalleryWindow& gallery = gallery_window;

    help_request_ = gallery.help_requested().subscribe(
        Delegate<HelpRequestEvent&>::bind<GalleryContext, &GalleryContext::window_help>(*this));
    RuleSet& rules = gallery.rules();
    Button& badge = *gallery.gallery_command_status_badge;
    badge.content_padding = Insets{4.0, 4.0, 4.0, 4.0};
    Button& help = *gallery.gallery_diagnostics_help;
    Button& reset = *gallery.gallery_command_reset;
    Button& diagnostics = *gallery.gallery_command_diagnostics;
    CheckBox& invalidation = *gallery.gallery_diagnostics_invalidation;
    // ButtonBase::clicked covers the pointer and the keyboard (Space,
    // Enter, mnemonics), which Control's mouse Click does not.
    arm(rules, trigger::interaction(badge, badge.clicked()), *this, &GalleryContext::help_clicked);
    arm(rules, trigger::interaction(help, help.clicked()), *this, &GalleryContext::help_clicked);
    arm(rules, trigger::mouse_down(badge), *this, &GalleryContext::badge_pressed);
    arm(rules, trigger::interaction(reset, reset.clicked()), *this, &GalleryContext::reset_clicked);
    arm(rules, trigger::interaction(diagnostics, diagnostics.clicked()), *this,
        &GalleryContext::diagnostics_clicked);
    arm(rules, trigger::interaction(invalidation, invalidation.clicked()), *this,
        &GalleryContext::invalidation_overlay_clicked);
    (*part).attach(*this, gallery);
}

} // namespace gui_forms::gallery
