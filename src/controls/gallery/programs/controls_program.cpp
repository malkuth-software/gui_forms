#include "../../../core/collections/array.hpp"
#include "controls_program.hpp"
#include "controls_fixtures.hpp"
#include "../context/gallery_context.hpp"
#include "../program_pages.hpp"
#include "gallery.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/binding/binding/binding.hpp"
#include "gui_forms/binding/binding_schema/binding_schema.hpp"
#include "gui_forms/binding/binding_table/binding_table.hpp"
#include "gui_forms/binding/control_bindings_collection/control_bindings_collection.hpp"
#include "gui_forms/binding/types/binding_contract_types.hpp"
#include "gui_forms/components/error_provider/error_provider_values/error_provider_values.hpp"
#include "gui_forms/controls/check_box_values.hpp"
#include "gui_forms/controls/link_label.hpp"
#include "gui_forms/controls/radio_button.hpp"
#include "gui_forms/controls/tool_strip.hpp"
#include "gui_forms/rules/rule_set/rule_set.hpp"
#include "stxlib/math.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <variant>

#include <stxlib/optional.hpp>

#include "gallery_controls_page_sources.inc"

namespace gui_forms::gallery {

using pages::PageContext;

namespace {

using namespace std::chrono_literals;

// The collection's rows, by item index: their stable IDs are the model's
// row identities.
constexpr stx::Array<std::string_view, 4> collection_row_ids{
    "gallery.collection.alpha", "gallery.collection.beta",
    "gallery.collection.gamma", "gallery.collection.delta"};

constexpr Color backplane_wash = Color::rgba(222, 235, 247);
// The same blue-grey wash for the dark scheme, under its light ink.
constexpr Color backplane_wash_dark = Color::rgba(34, 42, 50);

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

// Arms `rule_action` on `trigger` in `rules`; a refusal is a defect of the
// program's own wiring.
void arm(RuleSet& rules, const RuleTrigger& trigger, ControlsProgram& program,
         void (*rule_action)(ControlsProgram&, const RuleFiring&))
{
    const RuleAddResult added = on(rules, trigger, program, rule_action);
    if (added.refusal != RuleRefusal::none) {
        throw std::logic_error("a Gallery rule was refused: " + std::string(rule_refusal_name(added.refusal)));
    }
}

} // namespace

ControlsProgram::ControlsProgram(GalleryModel& model) {
    forms.initialize_component(model);
}

void ControlsProgram::synchronize(const std::string_view cause) {
    const GalleryState& state = (*gallery_).model.state();
    if (cause == "gallery.command.reset") {
        (*forms.gallery_collection).clear_dropped_rows();
        (*forms.gallery_checkbox_indeterminate).check_state = CheckState::indeterminate;
        (*forms.gallery_link).visited = false;
    }
    // The check box, the radio buttons, the slider and the progress bar
    // follow the model through their bindings. A text box binds a text only
    // to a BindingSource field (FD-6), not to a string the model keeps.
    if ((*forms.gallery_text_input).text.read() != state.text) {
        (*forms.gallery_text_input).text = state.text;
    }
    const stxlib::Optional<std::size_t> row = collection_row_index(state.selected_collection_row);
    if (row.present() && (*forms.gallery_collection).selected_index() != row) {
        (*forms.gallery_collection).select_index(*row.value());
    }
    (*forms.gallery_value_label).text = format_percent(state.progress_value);
}

void ControlsProgram::append_styled_controls(std::vector<Control::Ptr>& controls) const {
    controls.push_back(forms.gallery_backplane);
    controls.push_back(forms.gallery_values_group);
    controls.push_back(forms.gallery_collection_group);
}

// ---- Rule actions -------------------------------------------------------------

void ControlsProgram::apply_clicked(ControlsProgram& program, const RuleFiring&)
{
    (*program.gallery_).activate("gallery.default-button");
}

// The check box and the radio buttons write the model's Values through
// their bindings. Each action writes the control's state again (an equal
// write does nothing), so the model holds it whichever runs first, then
// counts the activation and brings the rest up to date.
void ControlsProgram::precise_updates_clicked(ControlsProgram& program, const RuleFiring&)
{
    (*program.gallery_).model.precise_updates.set((*program.forms.gallery_checkbox).checked.read());
    (*program.gallery_).model.note_activation();
    (*program.gallery_).synchronize("gallery.checkbox");
}

void ControlsProgram::classic_relief_clicked(ControlsProgram& program, const RuleFiring&)
{
    (*program.gallery_).model.classic_relief.set(true);
    (*program.gallery_).model.note_activation();
    (*program.gallery_).synchronize("gallery.radio.classic");
}

void ControlsProgram::quiet_relief_clicked(ControlsProgram& program, const RuleFiring&)
{
    (*program.gallery_).model.quiet_relief.set(true);
    (*program.gallery_).model.note_activation();
    (*program.gallery_).synchronize("gallery.radio.quiet");
}

void ControlsProgram::three_state_clicked(ControlsProgram& program, const RuleFiring&)
{
    const CheckState check_state = (*program.forms.gallery_checkbox_indeterminate).check_state.read();
    const char* state = "unchecked";
    if (check_state == CheckState::checked) {
        state = "checked";
    } else if (check_state == CheckState::indeterminate) {
        state = "indeterminate";
    }
    (*program.gallery_).drop_status = std::string("Three-state option · ") + state;
    (*program.gallery_).synchronize("gallery.checkbox.indeterminate");
}

void ControlsProgram::contract_link_clicked(ControlsProgram& program, const RuleFiring&)
{
    (*program.gallery_).drop_status = "Reusable LinkLabel · retained activation · no external navigation";
    (*program.gallery_).synchronize("gallery.link");
}

void ControlsProgram::text_changed(ControlsProgram& program, const RuleFiring&)
{
    const std::string text((*program.forms.gallery_text_input).text.read());
    if ((*program.gallery_).model.replace_text(text)) {
        (*program.gallery_).synchronize("gallery.text-input");
    }
}

// The track bar writes model.slider through its binding; the progress bar
// follows the model. The label and the instrument are brought up to date.
void ControlsProgram::slider_changed(ControlsProgram& program, const RuleFiring&)
{
    (*program.gallery_).synchronize("gallery.slider");
}

void ControlsProgram::collection_selection_changed(ControlsProgram& program, const RuleFiring&)
{
    // The collection selects one row at a time: its selected row is the
    // one the change made active.
    const stxlib::Optional<std::size_t> selected = (*program.forms.gallery_collection).selected_index();
    if (selected.absent() || *selected.value() >= collection_row_ids.size()) {
        return;
    }
    const std::string_view row_id = collection_row_ids[stx::Index<collection_row_ids.size()>::wrapped(*selected.value())];
    // synchronize() selecting the model's row is no activation.
    if ((*program.gallery_).model.state().selected_collection_row == row_id) {
        return;
    }
    (*program.gallery_).activate(row_id);
}

void ControlsProgram::collection_dropped(const std::string& summary)
{
    (*gallery_).drop_status = summary;
    (*gallery_).synchronize("gallery.command.status");
}

void ControlsProgram::follow_colour_scheme(const PresentationSettings& settings)
{
    // The subscription is the program's, not the page's: a disposed page
    // takes no wash.
    if (!(*forms.gallery_backplane).is_alive()) {
        return;
    }
    const bool dark = settings.colour_scheme == ColourScheme::dark;
    SurfaceMaterial backplane;
    backplane.fills = {MaterialFillLayer::solid(dark ? backplane_wash_dark : backplane_wash)};
    (*forms.gallery_backplane).material = std::move(backplane);
}

void ControlsProgram::attach(GalleryContext& gallery, GalleryWindow& window) {
    gallery_ = &gallery;

    // What the form language does not state yet.
    (*forms.gallery_default_button).default_button = true;
    (*forms.gallery_radio_classic).group_name = "gallery.style-mode";
    (*forms.gallery_radio_quiet).group_name = "gallery.style-mode";
    (*forms.gallery_slider).small_change = 1.0;
    (*forms.gallery_slider).large_change = 10.0;
    (*forms.gallery_text_input).placeholder_text = "Type here";
    std::vector<std::string> row_ids;
    row_ids.reserve(collection_row_ids.size());
    for (const std::string_view row_id : collection_row_ids.view()) {
        row_ids.emplace_back(row_id);
    }
    (*forms.gallery_collection).set_item_stable_ids(std::move(row_ids));
    (*forms.gallery_collection).select_index(0U);
    follow_colour_scheme(window.presentation_settings());
    presentation_changed_ = window.presentation_changed().subscribe(
        Delegate<const PresentationSettings&>::bind<ControlsProgram, &ControlsProgram::follow_colour_scheme>(*this));
    collection_drop_ = (*forms.gallery_collection).dropped().subscribe(
        Delegate<const std::string&>::bind<ControlsProgram, &ControlsProgram::collection_dropped>(*this));

    RuleSet& rules = window.rules();
    Button& apply = *forms.gallery_default_button;
    CheckBox& precise = *forms.gallery_checkbox;
    RadioButton& classic = *forms.gallery_radio_classic;
    RadioButton& quiet = *forms.gallery_radio_quiet;
    CheckBox& three_state = *forms.gallery_checkbox_indeterminate;
    LinkLabel& link = *forms.gallery_link;
    TextBox& text_input = *forms.gallery_text_input;
    CollectionList& collection = *forms.gallery_collection;
    // ButtonBase::clicked covers the pointer and the keyboard (Space,
    // Enter, mnemonics), which Control's mouse Click does not.
    arm(rules, trigger::interaction(text_input, text_input.text_changed()), *this, &ControlsProgram::text_changed);
    arm(rules, trigger::interaction(apply, apply.clicked()), *this, &ControlsProgram::apply_clicked);
    arm(rules, trigger::interaction(precise, precise.clicked()), *this, &ControlsProgram::precise_updates_clicked);
    arm(rules, trigger::interaction(classic, classic.clicked()), *this, &ControlsProgram::classic_relief_clicked);
    arm(rules, trigger::interaction(quiet, quiet.clicked()), *this, &ControlsProgram::quiet_relief_clicked);
    arm(rules, trigger::interaction(three_state, three_state.clicked()), *this,
        &ControlsProgram::three_state_clicked);
    arm(rules, trigger::interaction(link, link.clicked()), *this, &ControlsProgram::contract_link_clicked);
    arm(rules, trigger::interaction(collection, collection.selection_changed()), *this,
        &ControlsProgram::collection_selection_changed);
    // The track bar writes model.slider through its binding, and the
    // model's own writes (set_slider_value, Reset) reach the same Value: the
    // rule follows the Value, in its notification.
    arm(rules, trigger::value_changed(gallery.model.slider), *this, &ControlsProgram::slider_changed);
}

// ---- Components over the window -----------------------------------------------

namespace {

// The handlers of the components that need the window (the binding source,
// the providers, the tooltips and the timing page's UI Timer). The page
// context's ComponentContainer owns it, so disposing the context revokes
// every handler.
class RuntimeActions final : public Component {
public:
    explicit RuntimeActions(std::weak_ptr<PageContext> context) noexcept
        : context_(std::move(context)) {}

    void set_persistent_tooltip_target(std::weak_ptr<Button> target) noexcept {
        persistent_ = std::move(target);
    }

    void validate_profile_name(BindingConvertEvent& event) {
        const std::string* text = std::get_if<std::string>(&event.value);
        if (text == nullptr || (*text).empty()) {
            throw std::invalid_argument("Profile name may not be empty");
        }
    }

    void update_binding_status() {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context) {
            return;
        }
        ControlsProgram& program = controls_program(*context);
        if (!program.binding.source || !program.binding.status) {
            return;
        }
        const BindingSourceSnapshot snapshot = (*program.binding.source).snapshot();
        (*program.binding.status).text = "Current " + std::to_string(snapshot.position + 1) + " / " +
            std::to_string(snapshot.count) + " · " + snapshot.current_stable_id +
            " · text commits on validation · revision " + std::to_string(snapshot.revision);
    }

    // Bound value: -1 moves to the previous record, +1 to the next.
    void navigate_binding(const std::int32_t direction) {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context) {
            return;
        }
        ControlsProgram& program = controls_program(*context);
        if (!program.binding.source) {
            return;
        }
        if (direction < 0) {
            static_cast<void>((*program.binding.source).move_previous());
        } else {
            static_cast<void>((*program.binding.source).move_next());
        }
    }

    void help_requested(HelpRequestEvent& request) {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context) {
            return;
        }
        (*(*context).status).text = "Help · " + request.help_string;
        request.handled = true;
    }

    void ribbon_help_requested(const RibbonToolTipHelpRequest& request) {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context) {
            return;
        }
        (*(*context).status).text = "Help topic · " + request.help_topic;
    }

    void toggle_provider_error() {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context) {
            return;
        }
        ControlsProgram& program = controls_program(*context);
        if ((*program.timing.error_provider).error(*program.timing.error_target).empty()) {
            (*program.timing.error_provider).set_error(
                program.timing.error_target,
                "Endpoint is intentionally marked invalid for provider dogfood.");
            (*program.timing.error_toggle).text = "Clear";
        } else {
            (*program.timing.error_provider).set_error(program.timing.error_target, {});
            (*program.timing.error_toggle).text = "Restore";
        }
    }

    void timer_tick() {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context) {
            return;
        }
        ControlsProgram& program = controls_program(*context);
        ++program.timing.ticks;
        const double cycle = static_cast<double>(program.timing.ticks % 20U) / 19.0;
        (*program.timing.progress).value = cycle * 100.0;
        constexpr double travel = 98.0;
        const double eased = 0.5 - stxlib::math::cos(cycle * 6.283185307179586) * 0.5;
        (*program.timing.motion).set_design_bounds(
            *program.timing.motion_target, {14.0 + travel * eased, 39.0, 168.0, 34.0});
        (*program.timing.status).text = "Running · tick " + std::to_string(program.timing.ticks) + " · " +
            std::to_string(static_cast<std::int32_t>((*program.timing.ui_timer).interval().count())) +
            " ms · UI thread";
    }

    void show_persistent_tooltip() {
        const std::shared_ptr<PageContext> context = context_.lock();
        const std::shared_ptr<Button> target = persistent_.lock();
        if (!context || !target) {
            return;
        }
        const ControlsProgram& program = controls_program(*context);
        (*program.timing.tooltips).show(target, 0ms);
    }

    void show_disabled_tooltip() {
        if (const std::shared_ptr<PageContext> context = context_.lock()) {
            const ControlsProgram& program = controls_program(*context);
            (*program.timing.tooltips).show(program.timing.disabled_target, 0ms);
        }
    }

    // The timing page's Timer runs while the page is shown.
    void page_shown(const std::string_view page_id) {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context) {
            return;
        }
        const ControlsProgram& program = controls_program(*context);
        if (page_id == "timing-and-tooltips") {
            (*program.timing.ui_timer).start();
        } else if ((*program.timing.ui_timer).enabled()) {
            (*program.timing.ui_timer).stop();
        }
    }

private:
    std::weak_ptr<PageContext> context_;
    std::weak_ptr<Button> persistent_;
};

} // namespace

void ControlsProgram::start(Window& window, const std::shared_ptr<PageContext>& pages) {
    const std::shared_ptr<RuntimeActions> actions = gui_forms::detail::make_library_shared<RuntimeActions>(pages);
    (*pages).components.add(actions);

    timing.ui_timer = gui_forms::detail::make_library_shared<Timer>(window, 250ms);
    timing.tooltips = gui_forms::detail::make_library_shared<ToolTip>(window);
    timing.ribbon_tooltips = gui_forms::detail::make_library_shared<RibbonToolTip>(window);
    timing.error_provider = gui_forms::detail::make_library_shared<ErrorProvider>(window);
    timing.help_provider = gui_forms::detail::make_library_shared<HelpProvider>(window);
    binding.source = gui_forms::detail::make_library_shared<BindingSource>(window);
    (*pages).components.add(timing.ui_timer);
    (*pages).components.add(timing.tooltips);
    (*pages).components.add(timing.ribbon_tooltips);
    (*pages).components.add(timing.error_provider);
    (*pages).components.add(timing.help_provider);
    (*pages).components.add(binding.source);
    // Three profiles: name is text; enabled and gain take what their
    // check box and track bar write back, so they are untyped.
    const std::shared_ptr<BindingTable> profiles = gui_forms::detail::make_library_shared<BindingTable>(BindingSchema(std::vector<BindingColumn>{
        BindingColumn{"name", BindingValueKind::text},
        BindingColumn{"enabled"},
        BindingColumn{"gain"},
    }));
    (*profiles).assign(std::vector<BindingRow>{
        BindingRow{"profile.local", {std::string("Local index"), true, 28.0}},
        BindingRow{"profile.archive", {std::string("Archive review"), false, 61.0}},
        BindingRow{"profile.plugins", {std::string("Plugin surfaces"), true, 84.0}},
    });
    (*binding.source).set_provider(profiles);
    if (binding.navigator) {
        (*binding.navigator).binding_source = binding.source;
    }
    BindingOptions validated_binding;
    validated_binding.formatting_enabled = true;
    validated_binding.data_source_update_mode =
        DataSourceUpdateMode::on_validation;
    const std::shared_ptr<Binding> name_binding = (*binding.editor).data_bindings().add(
        "text", binding.source, "name", validated_binding);
    on((*name_binding).parse(), *actions, &RuntimeActions::validate_profile_name);
    BindingOptions immediate_binding;
    immediate_binding.data_source_update_mode =
        DataSourceUpdateMode::on_property_changed;
    static_cast<void>((*binding.enabled).data_bindings().add(
        "checked", binding.source, "enabled", immediate_binding));
    static_cast<void>((*binding.gain).data_bindings().add(
        "value", binding.source, "gain", immediate_binding));
    (*timing.tooltips).initial_delay = 420ms;
    (*timing.tooltips).reshow_delay = 90ms;
    (*timing.tooltips).auto_pop_delay = 4000ms;
    (*timing.tooltips).show_always = true;
    (*timing.error_provider).blink_style = ErrorBlinkStyle::never_blink;
    (*timing.error_provider).bind_to_data_and_errors(binding.source);
    (*timing.error_provider).set_error(
        timing.error_target,
        "Endpoint is intentionally marked invalid for provider dogfood.");
    (*timing.help_provider).set_help_string(
        timing.error_target,
        "Enter a host and port, then clear validation after the endpoint is accepted.");
    (*timing.help_provider).set_help_keyword(
        timing.error_target, "network.endpoint");

    const Control::Ptr hover = window.find("gallery.timing.tooltip.hover");
    const Control::Ptr keyboard = window.find("gallery.timing.tooltip.focus");
    const std::shared_ptr<gui_forms::Button> persistent = std::dynamic_pointer_cast<Button>(
        window.find("gallery.timing.tooltip.persistent"));
    (*timing.tooltips).set_tool_tip(
        hover, "Retained hover help is delayed, cancellable, clipped to the client, and input-transparent.");
    // Tooltip text belongs to the control; the ToolTip provider is only the
    // Windows Forms way to set it.
    (*keyboard).tool_tip_text = "Keyboard focus shows the same text, below the control, without changing its accessible name.";
    (*timing.tooltips).set_tool_tip(
        persistent, "Click to hold this tooltip open until another interaction dismisses it.");
    (*timing.tooltips).set_tool_tip(
        timing.disabled_target,
        "This action is disabled because no compatible device is selected.");
    (*timing.tooltips).set_tool_tip(
        timing.motion_target,
        "The overlay re-anchors when this retained target moves on UI Timer ticks.");
    if ((*pages).navigation) {
        (*timing.tooltips).set_tool_tip((*pages).navigation, "Open a Gallery page: click it, or press Enter.");
    }

    // Enhanced tooltips on the commands page's ToolStrip items: title,
    // description and shortcut come from each item's Command; Save shows
    // its availability reason while the document is clean.
    const std::shared_ptr<ToolStrip> document_tools =
        std::dynamic_pointer_cast<ToolStrip>(window.find("gallery.commands.tool-strip"));
    if (document_tools) {
        (*timing.ribbon_tooltips).set_item_tool_tip(document_tools, "strip.new",
                                                        {.help_topic = "gallery.commands.new"});
        (*timing.ribbon_tooltips).set_item_tool_tip(
            document_tools, "strip.save",
            {.disabled_reason = "Nothing to save: the document has no changes.",
             .help_topic = "gallery.commands.save"});
        (*timing.ribbon_tooltips).set_item_tool_tip(document_tools, "strip.wrap", {});
    }
    (*actions).set_persistent_tooltip_target(persistent);
    on((*binding.source).current_changed(), *actions, &RuntimeActions::update_binding_status);
    on((*binding.source).current_item_changed(), *actions,
       &RuntimeActions::update_binding_status);
    on((*binding.previous).clicked(), *actions, &RuntimeActions::navigate_binding, -1);
    on((*binding.next).clicked(), *actions, &RuntimeActions::navigate_binding, 1);
    (*actions).update_binding_status();
    on((*timing.help_provider).help_requested(), *actions, &RuntimeActions::help_requested);
    on((*timing.ribbon_tooltips).help_requested(), *actions, &RuntimeActions::ribbon_help_requested);
    on((*timing.error_toggle).clicked(), *actions, &RuntimeActions::toggle_provider_error);
    // The timing page's own Commands and Value drive start, stop and
    // interval; the tick is here, since the Timer needs the window.
    on((*timing.ui_timer).tick(), *actions, &RuntimeActions::timer_tick);
    on((*persistent).clicked(), *actions, &RuntimeActions::show_persistent_tooltip);
    on((*timing.show_disabled).clicked(), *actions, &RuntimeActions::show_disabled_tooltip);
    on((*pages).page_shown, *actions, &RuntimeActions::page_shown);
    install_page_fixtures(window);
}

// ---- The program's pages ------------------------------------------------------

namespace pages {
namespace {

// Moves `group`, one of the model pages' groups, from the document's
// boundary, which is never attached, into the page body at its design size.
void mount_model_page(const ControlsProgram& program, const std::shared_ptr<Surface>& body, Control::Ptr group,
                      const Size size) {
    static_cast<void>((*program.forms.gallery_form_pages).remove_child((*group).runtime_id()));
    (*body).add_at(std::move(group), {0.0, 0.0, size.width, size.height});
}

} // namespace

void add_basics(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    const ControlsProgram& program = controls_program(*context);
    mount_model_page(program, page, program.forms.gallery_backplane, {660.0, 200.0});
}

void add_value_group(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    const ControlsProgram& program = controls_program(*context);
    mount_model_page(program, page, program.forms.gallery_values_group, {660.0, 116.0});
}

void add_retained_rows(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    const ControlsProgram& program = controls_program(*context);
    mount_model_page(program, page, program.forms.gallery_collection_group, {660.0, 144.0});
}

} // namespace pages

namespace {

constexpr std::array<pages::PageBuilderEntry, gallery_controls_pages.size()> controls_builders{{
    {"basics", &pages::add_basics},
    {"values", &pages::add_value_group},
    {"retained-rows", &pages::add_retained_rows},
    {"control-spectrum", &pages::add_control_spectrum},
    {"ranges-and-progress", &pages::add_ranges},
    {"containers-and-focus", &pages::add_containers},
    {"states-and-diagnostics", &pages::add_states},
    {"text-and-input", &pages::add_text_input},
    {"collections-and-overlays", &pages::add_collections},
    {"values-and-spinners", &pages::add_values},
    {"images-and-drawing", &pages::add_images_and_drawing},
    {"tabs-and-pages", &pages::add_tabs_and_pages},
    {"checked-collections", &pages::add_checked_collections},
    {"timing-and-tooltips", &pages::add_timing_and_tooltips},
    {"dates-and-calendar", &pages::add_dates_and_calendar},
    {"dialogs-and-host-services", &pages::add_dialogs_and_host_services},
    {"css-layout-panels", &pages::add_css_layout_panels},
    {"retained-layout-panels", &pages::add_layout_panels},
    {"dock-and-anchor", &pages::add_dock_and_anchor},
    {"docking-workspace", &pages::add_docking_workspace},
    {"docking-panels", &pages::add_docking_panels},
    {"commands-and-menus", &pages::add_commands_and_menus},
    {"tree-and-object-views", &pages::add_tree_and_object_views},
    {"choices-and-sections", &pages::add_choices_and_sections},
    {"value-editors", &pages::add_value_editors},
    {"responsive-layouts", &pages::add_responsive_layouts},
    {"anchored-overlays", &pages::add_anchored_overlays},
    {"typography-and-inspection", &pages::add_typography_and_inspection},
    {"semantic-feedback", &pages::add_semantic_feedback},
    {"notices-and-badges", &pages::add_notices_and_badges},
    {"input-and-rules", &pages::add_input_and_rules},
    {"theme-settings", &pages::add_theme_settings},
    {"perceptual-depth", &pages::add_perceptual_depth},
    {"spinners-and-rings", &pages::add_spinners_and_rings},
    {"guided-tasks", &pages::add_guided_tasks},
    {"help-book", &pages::add_help_book},
    {"composite-controls", &pages::add_composite_controls},
    {"controls-inspection", &pages::add_controls_inspection},
    {"hit-areas", &pages::add_hit_areas},
}};

static_assert(builders_cover_pages(gallery_controls_pages, controls_builders));

[[nodiscard]] std::unique_ptr<GalleryProgramPart> make_controls_part(GalleryModel& model) {
    std::unique_ptr<GalleryProgramPart> part = std::make_unique<ControlsProgram>(model);
    return part;
}

constexpr GalleryProgramPages controls_pages{
    .name = "GUI.Forms Controls",
    .pages = gallery_controls_pages,
    .builders = controls_builders,
    .sources = page_sources::embedded,
    .make_part = &make_controls_part,
};

} // namespace

constinit const GalleryProgram GalleryProgram::controls{controls_pages};

} // namespace gui_forms::gallery
