#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/resources/vector_drawing/vector_drawing.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <algorithm>
#include <utility>

namespace gui_forms {

// A retained SVG picture. Share a VectorDrawing across any number of items,
// each with its own slot colours. A named subtree keeps the original viewBox
// so separate items arranged into the same rectangle stay registered.
class GUI_FORMS_API SvgItem final : public Control {
public:
    explicit SvgItem(StableId id, std::shared_ptr<const VectorDrawing> drawing = {})
        : Control(std::move(id)), drawing_(std::move(drawing)) {}

    // Replace the drawing, or pass null to clear the item. A change in natural size requests layout.
    void set_drawing(std::shared_ptr<const VectorDrawing> drawing) {
        require_mutable();
        if (drawing_ == drawing) { return; }
        const Size old = intrinsic_size();
        drawing_ = std::move(drawing);
        const Size next = intrinsic_size();
        const Dirty sizing = old.width == next.width && old.height == next.height ? Dirty::none : Dirty::layout;
        invalidate(sizing | Dirty::paint | Dirty::semantics);
    }

    // Supply the slot colours for this item without changing the shared drawing.
    void set_colours(VectorColours colours) {
        require_mutable();
        colours_ = std::move(colours);
        invalidate(Dirty::paint);
    }

    // Region and focus geometry are inherited from Control. The catalog
    // needs a distinct type id even when no drawing is attached.
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override {
        static const ControlAnatomy item{
            .control_id = "svg_item",
            .parts = base_control_anatomy().parts,
            .states = base_control_anatomy().states,
            .custom_states = {},
            .item_systems = {},
        };
        return item;
    }

    [[nodiscard]] Size intrinsic_size() const noexcept {
        if (!drawing_) { return {}; }
        return (*drawing_).intrinsic_size();
    }

    [[nodiscard]] Size measure(Size available) override {
        const Rect requested = requested_bounds();
        const Size natural = intrinsic_size();
        const double width = requested.width > 0 ? requested.width : natural.width;
        const double height = requested.height > 0 ? requested.height : natural.height;
        return {std::min(width, std::max(0.0, available.width)), std::min(height, std::max(0.0, available.height))};
    }

    void on_paint(Painter& painter, Rect) override {
        const Rect bounds = client_rectangle();
        if (!drawing_ || bounds.empty()) { return; }
        static_cast<void>((*drawing_).paint(painter, bounds, colours_));
    }

    [[nodiscard]] bool shows_media_content() const noexcept override { return drawing_ != nullptr; }
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override {
        SemanticDescriptor result{};
        result.role = SemanticRole::image;
        result.name = accessible_name.read();
        result.description = accessible_description.read();
        result.exposed = drawing_ != nullptr || !result.name.empty() || !result.description.empty();
        return result;
    }
private:
    std::shared_ptr<const VectorDrawing> drawing_{};
    VectorColours colours_{};
};

} // namespace gui_forms
