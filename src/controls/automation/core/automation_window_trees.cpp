// A window's semantic trees as a model reads them: the window's own, and
// the one each of its Popup slots shows (a menu, its submenus, a drop-down,
// a picker), which live in Popup windows of their own.

#include "../../../core/collections/vector.hpp"
#include "automation_internal.hpp"

#include "gui_forms/window.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>
#include <vector>

namespace gui_forms::automation::detail {
namespace {

// Appends every node of `roots` to `found` (an explicit work list: no
// recursion). Borrowed from `roots`.
void collect_nodes(std::vector<SemanticNode>& roots, stx::Vector<SemanticNode*>& found) {
    stx::Vector<SemanticNode*> work{};
    for (SemanticNode& root : roots) {
        work.append_or_throw(&root);
    }
    while (!work.empty()) {
        SemanticNode* const node = work.take_last();
        found.append_or_throw(node);
        for (SemanticNode& child : (*node).children) {
            work.append_or_throw(&child);
        }
    }
}

void drop_focus(std::vector<SemanticNode>& roots) {
    using Bits = std::underlying_type_t<SemanticState>;
    stx::Vector<SemanticNode*> nodes{};
    collect_nodes(roots, nodes);
    for (SemanticNode* const node : nodes.view()) {
        const Bits kept = static_cast<Bits>(static_cast<Bits>((*node).states) &
                                            static_cast<Bits>(~static_cast<Bits>(SemanticState::focused)));
        (*node).states = static_cast<SemanticState>(kept);
    }
}

// Moves the nodes of `roots` by `origin`; whether one of them is focused.
bool place_nodes(std::vector<SemanticNode>& roots, Point origin) {
    stx::Vector<SemanticNode*> nodes{};
    collect_nodes(roots, nodes);
    bool focused = false;
    for (SemanticNode* const node : nodes.view()) {
        (*node).bounds.x += origin.x;
        (*node).bounds.y += origin.y;
        focused = focused || has_semantic_state((*node).states, SemanticState::focused);
    }
    return focused;
}

} // namespace

void read_window_trees(Window& window, std::vector<WindowTree>& trees) {
    trees.clear();
    WindowTree own{};
    own.snapshot = window.semantic_snapshot();
    own.interaction = window.interaction_snapshot();
    trees.push_back(std::move(own));
    // The slots below maximum_popup_windows only: the index after them is
    // the tooltip's.
    for (std::size_t slot = 0U; slot < Window::maximum_popup_windows; ++slot) {
        const ShownPopupWindow shown = window.shown_popup_window(slot);
        if (shown.model == nullptr) {
            continue;
        }
        WindowTree popup{};
        popup.popup_slot = slot;
        popup.origin = Point{shown.bounds.x, shown.bounds.y};
        popup.snapshot = (*shown.model).semantic_snapshot();
        popup.interaction = (*shown.model).interaction_snapshot();
        popup.interaction.pointer_position.x += popup.origin.x;
        popup.interaction.pointer_position.y += popup.origin.y;
        // Each Popup window keeps a focused control of its own (a submenu's
        // row, and its parent's below it): the user's keys go to the
        // deepest, so only that one reads as focused.
        if (place_nodes(popup.snapshot.roots, popup.origin)) {
            for (WindowTree& below : trees) {
                drop_focus(below.snapshot.roots);
            }
        }
        trees.push_back(std::move(popup));
    }
}

SemanticSnapshot whole_window_snapshot(Window& window) {
    std::vector<WindowTree> trees{};
    read_window_trees(window, trees);
    SemanticSnapshot whole{};
    bool first = true;
    for (WindowTree& tree : trees) {
        if (first) {
            whole = std::move(tree.snapshot);
            first = false;
            continue;
        }
        whole.node_count += tree.snapshot.node_count;
        for (SemanticNode& root : tree.snapshot.roots) {
            whole.roots.push_back(std::move(root));
        }
    }
    return whole;
}

Window* window_of_slot(Window& window, const std::size_t popup_slot) {
    if (popup_slot == no_popup_slot) {
        return &window;
    }
    Window* const popup = window.popup_window_model(popup_slot);
    return popup;
}

std::size_t popup_slot_at(Window& window, const Point point, Point& origin) {
    for (std::size_t above = Window::maximum_popup_windows; above > 0U; --above) {
        // index: above runs from maximum_popup_windows down to 1.
        const std::size_t slot = above - 1U;
        const ShownPopupWindow shown = window.shown_popup_window(slot);
        if (shown.model == nullptr || !shown.bounds.contains(point)) {
            continue;
        }
        // A point the popup's content does not take reaches what lies
        // beneath.
        const Point local{point.x - shown.bounds.x, point.y - shown.bounds.y};
        if ((*shown.model).hit_test(local) == nullptr) {
            continue;
        }
        origin = Point{shown.bounds.x, shown.bounds.y};
        return slot;
    }
    origin = Point{};
    return no_popup_slot;
}

std::size_t popup_slot_pressed(Window& window, Point& origin) {
    for (std::size_t slot = 0U; slot < Window::maximum_popup_windows; ++slot) {
        const ShownPopupWindow shown = window.shown_popup_window(slot);
        if (shown.model == nullptr) {
            continue;
        }
        const InteractionSnapshot interaction = (*shown.model).interaction_snapshot();
        if (interaction.primary_down || interaction.secondary_down || interaction.middle_down) {
            origin = Point{shown.bounds.x, shown.bounds.y};
            return slot;
        }
    }
    origin = Point{};
    return no_popup_slot;
}

} // namespace gui_forms::automation::detail
