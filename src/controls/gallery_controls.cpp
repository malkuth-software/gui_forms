#include "../core/collections/vector.hpp"
#include "gallery_controls.hpp"
#include "gui_forms/components/business_card/business_card.hpp"
#include "gui_forms/events/input_events/input_events.hpp"
#include "gui_forms/events/mouse_events/mouse_events.hpp"
#include "gui_forms/help/help_request/help_request.hpp"
#include "gui_forms/controls/button.hpp"
#include "gui_forms/controls/button_base.hpp"
#include "gui_forms/controls/check_box.hpp"
#include "gui_forms/controls/check_box_values.hpp"
#include "gui_forms/controls/label.hpp"
#include "gui_forms/controls/label_values.hpp"
#include "gui_forms/controls/link_label.hpp"
#include "gui_forms/controls/radio_button.hpp"
#include "gui_forms/controls/range_control.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/rules/rule_set/rule_set.hpp"

#include "gallery.hpp"
#include "gallery_catalog.hpp"
#include "gallery_page_specs.hpp"

#include <cinttypes>
#include <array>
#include <cstddef>
#include <cstdio>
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

// The collection's rows, by item index: their stable IDs are the model's
// row identities.
constexpr stx::Array<std::string_view, 4> collection_row_ids{
    "gallery.collection.alpha", "gallery.collection.beta",
    "gallery.collection.gamma", "gallery.collection.delta"};

constexpr Color backplane_wash = Color::rgba(222, 235, 247);
// The same blue-grey wash for the dark scheme, under its light ink.
constexpr Color backplane_wash_dark = Color::rgba(34, 42, 50);

[[nodiscard]] BasicControlStyle gallery_basic_style(bool quiet) noexcept
{
    BasicControlStyle style;
    if (quiet) {
        style.face = style.face_light;
        style.dark_border = style.border;
    }
    return style;
}

[[nodiscard]] std::string metric_text(std::string_view id, const MetricsSnapshot& m)
{
    std::array<char, 256> buffer{};
    if (id == "gallery.diagnostics.about") {
        static_cast<void>(std::snprintf(buffer.data(), buffer.size(),
                                        "%s %s · %zu pages · %zu registry records",
                                        std::string(gallery_program_name).c_str(), GUI_FORMS_VERSION_STRING,
                                        gallery_pages.size(), control_catalog.size()));
    } else if (id == "gallery.diagnostics.renderer") {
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

[[nodiscard]] stxlib::Optional<std::size_t> collection_row_index(std::string_view row_id) noexcept
{
    std::size_t index = 0;
    for (const std::string_view candidate : collection_row_ids.view()) {
        if (candidate == row_id) {
            return stxlib::Optional<std::size_t>::of(index);
        }
        ++index;
    }
    return stxlib::Optional<std::size_t>::none();
}

} // namespace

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
        (*pages.gallery_collection).clear_dropped_rows();
        invalidate_subtrees(styled_controls());
        (*pages.gallery_checkbox_indeterminate).check_state = CheckState::indeterminate;
        (*pages.gallery_link).visited = false;
    }
    // The check box, the radio buttons, the slider, the progress bar and the
    // diagnostics' visibility follow the model through their bindings.
    const bool quiet = state.style_mode == StyleMode::quiet_relief;
    const BasicControlStyle style = gallery_basic_style(quiet);
    apply_relief_style(styled_controls(), style, quiet);
    // A text box binds a text only to a BindingSource field (FD-6), not to a
    // string the model keeps.
    if ((*pages.gallery_text_input).text.read() != state.text) {
        (*pages.gallery_text_input).text = state.text;
    }
    (*pages.gallery_instrument).set_value(state.instrument_value);
    const stxlib::Optional<std::size_t> row = collection_row_index(state.selected_collection_row);
    if (row.present() && (*pages.gallery_collection).selected_index() != row) {
        (*pages.gallery_collection).select_index(*row.value());
    }

    (*gallery.gallery_command_status).text =
        drop_status.empty() ? "Portable core · reusable controls" : drop_status;
    (*pages.gallery_value_label).text = format_percent(state.progress_value);
    sync_invalidation();
    // Diagnostics are live instrumentation, not a snapshot captured when the
    // panel opens: every retained interaction is observable on the next frame.
    const MetricsSnapshot metrics = gallery.metrics_snapshot();
    for (const Control::Ptr& child : (*gallery.gallery_diagnostics_flow).children()) {
        const std::shared_ptr<Label> label = std::dynamic_pointer_cast<Label>(child);
        if (!label) {
            continue;
        }
        const std::string metric = metric_text((*label).stable_id().value(), metrics);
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
    controls = {gallery.gallery_command_strip,    pages.gallery_backplane,
                pages.gallery_values_group,     pages.gallery_collection_group,
                pages.gallery_instrument_group, gallery.gallery_diagnostics};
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

void GalleryContext::apply_clicked(GalleryContext& context, const RuleFiring&)
{
    context.activate("gallery.default-button");
}

// The check box and the radio buttons write the model's Values through
// their bindings. Each action writes the control's state again (an equal
// write does nothing), so the model holds it whichever runs first, then
// counts the activation and brings the rest up to date.
void GalleryContext::precise_updates_clicked(GalleryContext& context, const RuleFiring&)
{
    context.model.precise_updates.set((*context.pages.gallery_checkbox).checked.read());
    context.model.note_activation();
    context.synchronize("gallery.checkbox");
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

void GalleryContext::classic_relief_clicked(GalleryContext& context, const RuleFiring&)
{
    context.model.classic_relief.set(true);
    context.model.note_activation();
    context.synchronize("gallery.radio.classic");
}

void GalleryContext::quiet_relief_clicked(GalleryContext& context, const RuleFiring&)
{
    context.model.quiet_relief.set(true);
    context.model.note_activation();
    context.synchronize("gallery.radio.quiet");
}

void GalleryContext::three_state_clicked(GalleryContext& context, const RuleFiring&)
{
    const CheckState check_state = (*context.pages.gallery_checkbox_indeterminate).check_state.read();
    const char* state = "unchecked";
    if (check_state == CheckState::checked) {
        state = "checked";
    } else if (check_state == CheckState::indeterminate) {
        state = "indeterminate";
    }
    context.drop_status = std::string("Three-state option · ") + state;
    context.synchronize("gallery.checkbox.indeterminate");
}

void GalleryContext::contract_link_clicked(GalleryContext& context, const RuleFiring&)
{
    context.drop_status = "Reusable LinkLabel · retained activation · no external navigation";
    context.synchronize("gallery.link");
}

void GalleryContext::text_changed(GalleryContext& context, const RuleFiring&)
{
    const std::string text((*context.pages.gallery_text_input).text.read());
    if (context.model.replace_text(text)) {
        context.synchronize("gallery.text-input");
    }
}

// The track bar writes model.slider through its binding; the progress bar
// follows the model. The label and the instrument are brought up to date.
void GalleryContext::slider_changed(GalleryContext& context, const RuleFiring&)
{
    context.synchronize("gallery.slider");
}

void GalleryContext::collection_selection_changed(GalleryContext& context, const RuleFiring&)
{
    // The collection selects one row at a time: its selected row is the
    // one the change made active.
    const stxlib::Optional<std::size_t> selected = (*context.pages.gallery_collection).selected_index();
    if (selected.absent() || *selected.value() >= collection_row_ids.size()) {
        return;
    }
    const std::string_view row_id = *(collection_row_ids.begin() + static_cast<std::ptrdiff_t>(*selected.value()));
    // synchronize() selecting the model's row is no activation.
    if (context.model.state().selected_collection_row == row_id) {
        return;
    }
    context.activate(row_id);
}

void GalleryContext::collection_dropped(const std::string& summary)
{
    drop_status = summary;
    synchronize("gallery.command.status");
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

void GalleryContext::follow_colour_scheme(const PresentationSettings& settings)
{
    // The subscription is the context's, not the page's: a disposed page
    // takes no wash.
    if (!(*pages.gallery_backplane).is_alive()) {
        return;
    }
    const bool dark = settings.colour_scheme == ColourScheme::dark;
    SurfaceMaterial backplane;
    backplane.fills = {MaterialFillLayer::solid(dark ? backplane_wash_dark : backplane_wash)};
    (*pages.gallery_backplane).material = std::move(backplane);
}

void GalleryContext::attach(GalleryWindow& gallery_window)
{
    window = &gallery_window;
    GalleryWindow& gallery = gallery_window;

    // What the form language does not state yet.
    (*pages.gallery_default_button).default_button = true;
    (*pages.gallery_radio_classic).group_name = "gallery.style-mode";
    (*pages.gallery_radio_quiet).group_name = "gallery.style-mode";
    (*pages.gallery_slider).small_change = 1.0;
    (*pages.gallery_slider).large_change = 10.0;
    (*pages.gallery_text_input).placeholder_text = "Type here";
    std::vector<std::string> row_ids;
    row_ids.reserve(collection_row_ids.size());
    for (const std::string_view row_id : collection_row_ids.view()) {
        row_ids.emplace_back(row_id);
    }
    (*pages.gallery_collection).set_item_stable_ids(std::move(row_ids));
    (*pages.gallery_collection).select_index(0U);
    follow_colour_scheme(gallery.presentation_settings());
    presentation_changed_ = gallery.presentation_changed().subscribe(
        Delegate<const PresentationSettings&>::bind<GalleryContext, &GalleryContext::follow_colour_scheme>(*this));
    collection_drop_ = (*pages.gallery_collection).dropped().subscribe(
        Delegate<const std::string&>::bind<GalleryContext, &GalleryContext::collection_dropped>(*this));

    help_request_ = gallery.help_requested().subscribe(
        Delegate<HelpRequestEvent&>::bind<GalleryContext, &GalleryContext::window_help>(*this));
    RuleSet& rules = gallery.rules();
    Button& badge = *gallery.gallery_command_status_badge;
    badge.content_padding = Insets{4.0, 4.0, 4.0, 4.0};
    Button& help = *gallery.gallery_diagnostics_help;
    Button& reset = *gallery.gallery_command_reset;
    Button& diagnostics = *gallery.gallery_command_diagnostics;
    Button& apply = *pages.gallery_default_button;
    CheckBox& precise = *pages.gallery_checkbox;
    CheckBox& invalidation = *gallery.gallery_diagnostics_invalidation;
    RadioButton& classic = *pages.gallery_radio_classic;
    RadioButton& quiet = *pages.gallery_radio_quiet;
    CheckBox& three_state = *pages.gallery_checkbox_indeterminate;
    LinkLabel& link = *pages.gallery_link;
    TextBox& text_input = *pages.gallery_text_input;
    CollectionList& collection = *pages.gallery_collection;
    // ButtonBase::clicked covers the pointer and the keyboard (Space,
    // Enter, mnemonics), which Control's mouse Click does not.
    arm(rules, trigger::interaction(badge, badge.clicked()), *this, &GalleryContext::help_clicked);
    arm(rules, trigger::interaction(help, help.clicked()), *this, &GalleryContext::help_clicked);
    arm(rules, trigger::mouse_down(badge), *this, &GalleryContext::badge_pressed);
    arm(rules, trigger::interaction(reset, reset.clicked()), *this, &GalleryContext::reset_clicked);
    arm(rules, trigger::interaction(diagnostics, diagnostics.clicked()), *this,
        &GalleryContext::diagnostics_clicked);
    arm(rules, trigger::interaction(text_input, text_input.text_changed()), *this, &GalleryContext::text_changed);
    arm(rules, trigger::interaction(apply, apply.clicked()), *this, &GalleryContext::apply_clicked);
    arm(rules, trigger::interaction(precise, precise.clicked()), *this, &GalleryContext::precise_updates_clicked);
    arm(rules, trigger::interaction(invalidation, invalidation.clicked()), *this,
        &GalleryContext::invalidation_overlay_clicked);
    arm(rules, trigger::interaction(classic, classic.clicked()), *this, &GalleryContext::classic_relief_clicked);
    arm(rules, trigger::interaction(quiet, quiet.clicked()), *this, &GalleryContext::quiet_relief_clicked);
    arm(rules, trigger::interaction(three_state, three_state.clicked()), *this,
        &GalleryContext::three_state_clicked);
    arm(rules, trigger::interaction(link, link.clicked()), *this, &GalleryContext::contract_link_clicked);
    arm(rules, trigger::interaction(collection, collection.selection_changed()), *this,
        &GalleryContext::collection_selection_changed);
    // The track bar writes model.slider through its binding, and the
    // model's own writes (set_slider_value, Reset) reach the same Value: the
    // rule follows the Value, in its notification.
    arm(rules, trigger::value_changed(model.slider), *this, &GalleryContext::slider_changed);
}

} // namespace gui_forms::gallery
