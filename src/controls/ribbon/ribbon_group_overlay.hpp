#pragma once

#include "gui_forms/controls/ribbon.hpp"
#include <cstdint>

namespace gui_forms {

// The content of a collapsed group's overlay (stage RB, phase 2b; owner
// decision 27): the group at its largest layout on a panel that casts the
// overlay shadow (decision 37). Private to the ribbon, which owns it, makes
// it on the first overlay and disposes it with itself; `ribbon` observes the
// owner (house style §4: the back link does not extend its lifetime, and the
// ribbon closes the overlay before it goes).
//
// An AnchoredOverlayLayer places the content below the ribbon, its left edge
// at the ribbon's (near alignment), as wide as the ribbon's left edge to the
// panel's right edge; the panel sits at the group button's left within it,
// moved left only to stay inside the window. Outside the panel the content
// is transparent to input, so a click there reaches the layer and dismisses
// the overlay. Interaction state lives in the ribbon: a command shows in the
// plane or in the overlay, never both.
//
// The plane kind is the minimized ribbon's popup: the selected tab's whole
// plane, as wide as the ribbon, placed below its tab row; its layout,
// painting and pointer input are the ribbon's popup_* functions, and the
// selected tab's hosted controls sit in it.
enum class RibbonOverlayKind : std::uint8_t {
    group,
    plane,
};

class RibbonGroupOverlay final : public Control {
public:
    RibbonGroupOverlay(StableId stable_id, Ribbon& ribbon, RibbonOverlayKind kind = RibbonOverlayKind::group);

    // The panel's left edge in window coordinates, as the ribbon asks.
    void set_anchor_x(double x);
    // The ribbon is going: stop forwarding to it.
    void detach() noexcept { ribbon_ = nullptr; }
    // The group's rectangle in local coordinates, from the last arrange.
    [[nodiscard]] Rect panel() const noexcept { return panel_; }

    [[nodiscard]] Size measure(Size available) override;

protected:
    // Takes the area it is given (measure echoes it), so it has no content
    // minimum: asked for min-content on an axis its measure leaves
    // unbounded, it answers 0 there (min_content_within), and a
    // content-sized track or line holding it does not grow without bound.
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;

public:
    void arrange(Rect final_bounds) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    void on_focus_changed(bool focused) override;
    [[nodiscard]] bool hit_test_local(Point local_point) const override;
    [[nodiscard]] Insets visual_outsets() const noexcept override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] std::vector<SemanticNode> semantic_virtual_children() const override;
    // The opened group's commands as tooltip parts, as on the ribbon.
    [[nodiscard]] std::vector<SemanticNode> tool_tip_items() const override;
    bool on_semantic_child_action(std::string_view stable_id, SemanticAction action,
                                  std::string_view value) override;

protected:
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_wheel(MouseEventArgs& arguments) override;
    void on_mouse_leave() override;
    void on_key_down(KeyEventArgs& arguments) override;
    void on_key_up(KeyEventArgs& arguments) override;

private:
    void arrange_plane(Rect final_bounds);
    // The ribbon's handling of the overlay's mouse and keys.
    void forward_mouse(MouseEventArgs& arguments);
    void forward_key(KeyEventArgs& arguments, KeyAction action);
    [[nodiscard]] bool ribbon_alive() const noexcept;

    Ribbon* ribbon_{};
    RibbonOverlayKind kind_{RibbonOverlayKind::group};
    double anchor_x_{};
    Rect panel_{};
};

} // namespace gui_forms
