#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/panel.hpp"
#include "gui_forms/controls/scaled_panel_capabilities.hpp"

#include <cstddef>
#include <cstdint>
#include <unordered_map>

#include <stxlib/optional.hpp>

namespace gui_forms {

class GUI_FORMS_API ScaledPanel : public Panel, public ScaledPanelCapabilities<ScaledPanel> {
public:
    explicit ScaledPanel(StableId stable_id, Size initial_design_size = {1.0, 1.0});

    void add_at(Control::Ptr child, Rect design_bounds);
    void set_design_bounds(const Control& child, Rect design_bounds);
    [[nodiscard]] stxlib::Optional<Rect> design_bounds(const Control& child) const;
    void arrange(Rect final_bounds) override;
    // Min- and max-content: the design space at the least scale that keeps
    // each child its own answer within its design bounds (at least scale 1
    // for max-content); scaled_layout_detail::design_content_extent.
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // Its children are mapped from its design space (Control::design_size,
    // 1 x 1 while that is zero) to its arranged size, so its design content
    // always fills its viewport: an explicit stretch, recorded (stage VA,
    // decision 10). `aspect` chooses a stretch per axis (the default) or a
    // uniform scale that keeps the design's proportions, aligned by
    // viewport_fit's alignment. Reports the smaller axis ratio; none while
    // design_size is zero or it has no extent.
    [[nodiscard]] stxlib::Optional<double> applied_viewport_scale() const noexcept override;
    // True: the stretch above is this control's own mapping.
    [[nodiscard]] bool scales_design_space() const noexcept override;

private:
    using SlotMap = std::unordered_map<std::uint64_t, Rect>;
    void reconcile_slots();
    SlotMap slots_;
    // property_codemod begin ScaledPanel (tools/property_families/scaled_panel.json; generated, do not edit)
public:
    // ScaledPanel's property table: Panel's entries, then its own.
    static constexpr std::size_t scaled_panel_property_count = Panel::panel_property_count + 1U;
    [[nodiscard]] static const std::array<PropertyEntry, scaled_panel_property_count>& scaled_panel_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

private:
    friend struct ScaledPanelAspectCapability<ScaledPanel>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(aspect)& cell, ScaledAspect& incoming);
    void written(const decltype(aspect)& cell);
    // property_codemod end ScaledPanel
};

} // namespace gui_forms
