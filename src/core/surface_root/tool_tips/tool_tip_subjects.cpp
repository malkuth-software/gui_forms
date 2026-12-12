#include "tool_tip_subjects.hpp"
#include "../access/surface_tree_access.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gui_forms {
namespace detail {

namespace {

// The deepest node under `point` among `nodes` and their children, or null.
// The pointer is borrowed from `nodes`.
// Recurses once per semantic level: at most the control nesting limit
// (64) plus maximum_virtual_semantic_depth (16) levels, both enforced
// before a snapshot is published (semantic_types.hpp).
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 32 bytes per level
[[nodiscard]] const SemanticNode* node_at(const std::vector<SemanticNode>& nodes, Point point) {
    for (const SemanticNode& node : nodes) {
        if (!contains_point(node.bounds, point)) {
            continue;
        }
        const SemanticNode* deeper = node_at(node.children, point);
        if (deeper != nullptr) {
            return deeper;
        }
        return &node;
    }
    return nullptr;
}

const SemanticNode* node_at(std::vector<SemanticNode>&& nodes, Point point) = delete;

// `control`'s bounds in window coordinates as the last layout pass left
// them. The pointer's subject is found from the kept layout and never
// flushes one: a pointer move reads geometry, it does not compute it
// (docs/user/layout.md, "Retained layout"). Detached, the control's own
// chain (Control::absolute_bounds, which then flushes nothing either).
[[nodiscard]] Rect kept_window_bounds(const Control& control) {
    const BorrowedPointer<SurfaceRoot> root = control.attached_surface_root();
    if (root == nullptr) {
        return control.absolute_bounds();
    }
    const Rect bounds = SurfaceTreeAccess::absolute_bounds_of(*root, control);
    return bounds;
}

// The first node among `nodes` and their children whose states hold `state`,
// or null. The pointer is borrowed from `nodes`.
// Recurses once per semantic level: at most the control nesting limit
// (64) plus maximum_virtual_semantic_depth (16) levels, both enforced
// before a snapshot is published (semantic_types.hpp).
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 48 bytes per level
[[nodiscard]] const SemanticNode* node_with_state(const std::vector<SemanticNode>& nodes,
                                                  SemanticState state) {
    for (const SemanticNode& node : nodes) {
        if (has_semantic_state(node.states, state)) {
            return &node;
        }
        const SemanticNode* deeper = node_with_state(node.children, state);
        if (deeper != nullptr) {
            return deeper;
        }
    }
    return nullptr;
}

const SemanticNode* node_with_state(std::vector<SemanticNode>&& nodes, SemanticState state) = delete;

[[nodiscard]] ToolTipSubject nothing_over(Rect region) {
    ToolTipSubject subject{};
    subject.anchor = region;
    return subject;
}

} // namespace

} // namespace detail

bool tool_tip_text_shows(std::string_view text) noexcept {
    std::size_t index = 0U;
    while (index < text.size()) {
        const unsigned char lead = static_cast<unsigned char>(text[index]);
        const bool ascii_space = lead == 0x20U || (lead >= 0x09U && lead <= 0x0DU);
        if (ascii_space) {
            ++index;
            continue;
        }
        // U+00A0 is C2 A0; U+3000 is E3 80 80.
        const bool no_break = lead == 0xC2U && index + 1U < text.size() &&
                              static_cast<unsigned char>(text[index + 1U]) == 0xA0U;
        if (no_break) {
            index += 2U;
            continue;
        }
        const bool ideographic = lead == 0xE3U && index + 2U < text.size() &&
                                 static_cast<unsigned char>(text[index + 1U]) == 0x80U &&
                                 static_cast<unsigned char>(text[index + 2U]) == 0x80U;
        if (ideographic) {
            index += 3U;
            continue;
        }
        return true;
    }
    return false;
}

namespace detail {

bool contains_point(Rect bounds, Point point) noexcept {
    const bool inside = !bounds.empty() && point.x >= bounds.x && point.y >= bounds.y &&
                        point.x < bounds.x + bounds.width && point.y < bounds.y + bounds.height;
    return inside;
}

ToolTipSubject tool_tip_subject_of(const Control::Ptr& control, std::string item_id, std::string text,
                                        Rect anchor) {
    ToolTipSubject subject{};
    subject.control = control;
    subject.item_id = std::move(item_id);
    subject.text = std::move(text);
    subject.anchor = anchor;
    return subject;
}

// A cover of the control itself covers every part of it too.
bool covered(const ToolTipCovers& covers, const Control& control, std::string_view item_id) {
    const std::pair<std::uint64_t, std::string> whole{control.runtime_id().value, std::string{}};
    if (covers.find(whole) != covers.end()) {
        return true;
    }
    if (item_id.empty()) {
        return false;
    }
    const std::pair<std::uint64_t, std::string> part{control.runtime_id().value, std::string(item_id)};
    const bool found = covers.find(part) != covers.end();
    return found;
}

bool available(const ToolTipSettings& settings, const Control& control) noexcept {
    if (!control.effectively_visible()) {
        return false;
    }
    const bool shown = settings.show_when_disabled || control.effectively_enabled();
    return shown;
}

// The thing under the pointer: from the control under it outwards, a part
// of a control that publishes part tooltips, else the control's own text
// (a control whose tooltip shows only over its owner's item is passed
// over). A part's tooltip only overrides where it exists: over a part
// without one, the control's own text shows, as anywhere else on it
// (coordinator decision, 2026-11-02). A disabled control, unless disabled
// tooltips show, and a disabled or covered part end the search with
// nothing.
ToolTipSubject resolve_pointer_subject(const Control::Ptr& hovered, Point position,
                                       const ToolTipSettings& settings, const ToolTipCovers& covers) {
    for (Control::Ptr current = hovered; current; current = (*current).parent()) {
        const Rect bounds = kept_window_bounds(*current);
        if (!available(settings, *current)) {
            return nothing_over(bounds);
        }
        if ((*current).publishes_item_tool_tips()) {
            const std::vector<SemanticNode> nodes = (*current).tool_tip_items();
            const SemanticNode* node = node_at(nodes, position);
            if (node != nullptr) {
                const bool enabled = settings.show_when_disabled ||
                                     has_semantic_state((*node).states, SemanticState::enabled);
                if (tool_tip_text_shows((*node).tool_tip)) {
                    if (!enabled || covered(covers, *current, (*node).stable_id)) {
                        return nothing_over((*node).bounds);
                    }
                    return tool_tip_subject_of(current, (*node).stable_id, (*node).tool_tip, (*node).bounds);
                }
            }
        }
        if ((*current).tool_tip_presentation() != ToolTipPresentation::owner_item &&
            tool_tip_text_shows((*current).tool_tip_text.read())) {
            if (covered(covers, *current, {})) {
                return nothing_over(bounds);
            }
            return tool_tip_subject_of(current, {}, (*current).tool_tip_text.read(), bounds);
        }
    }
    const Rect region = hovered ? kept_window_bounds(*hovered) : Rect{};
    return nothing_over(region);
}

// The thing under keyboard focus: from the focused control outwards, the
// part the keyboard is on (the focused part, or the selected one of the
// focused control) of a control that publishes part tooltips, else the
// control's own text. A typed-text field shows its tooltip as a hint inside
// itself, so it ends the search with nothing.
ToolTipSubject resolve_focus_subject(const Control::Ptr& focused, const ToolTipSettings& settings,
                                     const ToolTipCovers& covers) {
    for (Control::Ptr current = focused; current; current = (*current).parent()) {
        const Rect bounds = (*current).absolute_bounds();
        if ((*current).tool_tip_presentation() == ToolTipPresentation::field_hint ||
            !available(settings, *current)) {
            return nothing_over(bounds);
        }
        if ((*current).publishes_item_tool_tips()) {
            const std::vector<SemanticNode> nodes = (*current).tool_tip_items();
            const SemanticNode* node = node_with_state(nodes, SemanticState::focused);
            if (node == nullptr && current == focused) {
                node = node_with_state(nodes, SemanticState::selected);
            }
            if (node != nullptr && tool_tip_text_shows((*node).tool_tip) && !(*node).bounds.empty()) {
                if (covered(covers, *current, (*node).stable_id)) {
                    return nothing_over((*node).bounds);
                }
                return tool_tip_subject_of(current, (*node).stable_id, (*node).tool_tip, (*node).bounds);
            }
        }
        if ((*current).tool_tip_presentation() != ToolTipPresentation::owner_item &&
            tool_tip_text_shows((*current).tool_tip_text.read())) {
            if (covered(covers, *current, {})) {
                return nothing_over(bounds);
            }
            return tool_tip_subject_of(current, {}, (*current).tool_tip_text.read(), bounds);
        }
    }
    return nothing_over({});
}

bool same_tool_tip_thing(const ToolTipSubject& left, const ToolTipSubject& right) noexcept {
    const bool same = left.control.lock() == right.control.lock() && left.item_id == right.item_id &&
                      left.text.empty() == right.text.empty();
    return same;
}

} // namespace detail
} // namespace gui_forms
