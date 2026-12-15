#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/panel.hpp"
#include "gui_forms/text/localizable/localizable_property.hpp"
#include "gui_forms/controls/tab_page_capabilities.hpp"
#include "gui_forms/pages/types/page_set_types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace gui_forms {

// One page of a TabControl: a panel with the text and image its tab shows.
class GUI_FORMS_API TabPage final : public Panel, public TabPageCapabilities<TabPage> {
public:
    explicit TabPage(StableId stable_id, std::string initial_text = {});

    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // The status hint the page's tab shows (gui-study item 30): the page's
    // content sets it, the tab only shows it and its node publishes it as
    // item status. Validated as PageSet::set_status validates it.
    void set_status(PageStatus status);
    [[nodiscard]] const PageStatus& status() const noexcept { return status_; }

private:
    void invalidate_tab();

    PageStatus status_{};
    std::string image_key_{};
    std::int32_t image_index_{-1};
    // property_codemod begin TabPage (tools/property_families/tab_page.json; generated, do not edit)
public:
    // TabPage's property table: Panel's entries, then its own.
    static constexpr std::size_t tab_page_property_count = Panel::panel_property_count + 1U;
    [[nodiscard]] static const std::array<PropertyEntry, tab_page_property_count>& tab_page_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

private:
    friend struct TextCapability<TabPage>;
    friend struct TabPageImageKeyCapability<TabPage>;
    friend struct TabPageImageIndexCapability<TabPage>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(text)& cell, std::string& incoming);
    void written(const decltype(text)& cell);
    void write_view(const decltype(image_key)& cell, std::string incoming);
    [[nodiscard]] std::string read_view(const decltype(image_key)& cell) const;
    void write_view(const decltype(image_index)& cell, std::int32_t incoming);
    [[nodiscard]] std::int32_t read_view(const decltype(image_index)& cell) const;
    // property_codemod end TabPage
};

} // namespace gui_forms
