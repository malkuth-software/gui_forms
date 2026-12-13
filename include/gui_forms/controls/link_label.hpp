#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/button_base.hpp"
#include "gui_forms/controls/link_label_capabilities.hpp"

namespace gui_forms {

class GUI_FORMS_API LinkLabel : public ButtonBase, public LinkLabelCapabilities<LinkLabel> {
public:
    explicit LinkLabel(StableId stable_id, std::string text = {});

    void on_paint(Painter& painter, Rect local_damage) override;
    void on_activate() override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // The parts it publishes, as dot members (see Control::Parts).
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry label;
        PartGeometry underline;
        PartGeometry focus;
    };
    struct GUI_FORMS_API States final {
        bool normal{};
        bool hot{};
        bool pressed{};
        bool enabled{};
        bool disabled{};
        bool focused{};
        bool focus_visible{};
        bool open{};
        bool closed{};
        bool visited{};
    };
    [[nodiscard]] Parts parts() const;
    [[nodiscard]] States states() const;
    [[nodiscard]] AnatomyStateSet anatomy_states() const override;
    // The one line's baseline as paint places it (text_baseline), at the
    // height the label measures at `width`; none without text.
    [[nodiscard]] stxlib::Optional<double> first_baseline(double width) override;
    [[nodiscard]] stxlib::Optional<double> last_baseline(double width) override;

protected:
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;

private:
    [[nodiscard]] double text_baseline() const noexcept;
    [[nodiscard]] double underline_width() const;

    // property_codemod begin LinkLabel (tools/property_families/link_label.json; generated, do not edit)
private:
    friend struct LinkLabelVisitedCapability<LinkLabel>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(visited)& cell, bool& incoming);
    void written(const decltype(visited)& cell);
    // property_codemod end LinkLabel
};

} // namespace gui_forms
