#include "../../../core/binding/property_table/local_entries.hpp"
#include "gui_forms/controls/wizard_page.hpp"

#include "gui_forms/controls/wizard.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"

#include <stdexcept>
#include <utility>

namespace gui_forms {

// Panel's record under "wizard_page": a type that published its base's
// record matched no `wizard-page` selector, as subject or ancestor.
const ControlAnatomy& WizardPage::anatomy() const noexcept {
    static const ControlAnatomy own{
        .control_id = "wizard_page",
        .parts = Panel::anatomy().parts,
        .states = Panel::anatomy().states,
        .custom_states = Panel::anatomy().custom_states,
        .item_systems = Panel::anatomy().item_systems,
        .style_properties = Panel::anatomy().style_properties,
    };
    return own;
}

WizardPage::WizardPage(StableId stable_id) : Panel(std::move(stable_id)) {}

void WizardPage::notify_wizard() {
    const Control::Ptr owner = parent();
    Wizard* const wizard = dynamic_cast<Wizard*>(owner.get());
    if (wizard != nullptr) {
        (*wizard).on_page_updated(*this);
    }
}

void WizardPage::prepare_write(const decltype(title)&, std::string& incoming) {
    require_mutable();
    if (!validate_utf8(incoming).valid()) {
        throw std::invalid_argument("WizardPage title must be valid UTF-8");
    }
}

void WizardPage::written(const decltype(title)&) {
    invalidate(Dirty::paint | Dirty::semantics);
    notify_wizard();
}

void WizardPage::prepare_write(const decltype(description)&, std::string& incoming) {
    require_mutable();
    if (!validate_utf8(incoming).valid()) {
        throw std::invalid_argument("WizardPage description must be valid UTF-8");
    }
}

void WizardPage::written(const decltype(description)&) {
    invalidate(Dirty::paint | Dirty::semantics);
    notify_wizard();
}

void WizardPage::prepare_write(const decltype(can_advance)&, bool&) {
    require_mutable();
}

void WizardPage::written(const decltype(can_advance)&) {
    invalidate(Dirty::semantics);
    notify_wizard();
}

// property_codemod begin WizardPage (tools/property_families/wizard_page.json; generated, do not edit)

namespace {

constexpr PropertySpec wizard_page_title_spec{
    .name = "title",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The page's title.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec wizard_page_description_spec{
    .name = "description",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The line under the title.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec wizard_page_can_advance_spec{
    .name = "can_advance",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether Next or Finish is available on this page.",
    .default_value = PropertyDefault::boolean(true),
    .effects = Dirty::semantics,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, WizardPage::wizard_page_property_count>& WizardPage::wizard_page_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 3U> own{{
        {"title", &describe_property<wizard_page_title_spec>,
         &read_cell_entry<WizardPage, decltype(&WizardPage::title), &WizardPage::title>,
         &write_cell_entry<WizardPage, decltype(&WizardPage::title), &WizardPage::title>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"description", &describe_property<wizard_page_description_spec>,
         &read_cell_entry<WizardPage, decltype(&WizardPage::description), &WizardPage::description>,
         &write_cell_entry<WizardPage, decltype(&WizardPage::description), &WizardPage::description>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"can_advance", &describe_property<wizard_page_can_advance_spec>,
         &read_cell_entry<WizardPage, decltype(&WizardPage::can_advance), &WizardPage::can_advance>,
         &write_cell_entry<WizardPage, decltype(&WizardPage::can_advance), &WizardPage::can_advance>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "WizardPage's property table names a property twice");
    static const std::array<PropertyEntry, wizard_page_property_count> entries =
        join_property_tables(Panel::panel_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> WizardPage::property_table() const noexcept {
    const std::array<PropertyEntry, wizard_page_property_count>& entries = wizard_page_property_entries();
    return std::span<const PropertyEntry>(entries);
}

// property_codemod end WizardPage

} // namespace gui_forms
