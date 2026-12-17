#pragma once

#include "gui_forms/basic_controls.hpp"
#include "gui_forms/components/context_menu/context_menu.hpp"
#include "gui_forms/text.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <unordered_set>

namespace gui_forms::menu_detail {

inline constexpr double command_row_height = 28.0;
inline constexpr double separator_row_height = 9.0;
inline constexpr double menu_border = 2.0;
// A row's columns, in logical units at text scale 1: the icon (or check
// mark) gutter, its 16-unit icon 7 units in; the label from 30 units; and,
// after the widest label, at least menu_shortcut_gap before the
// right-aligned shortcut column, which ends menu_trailing before the row's
// right edge (the submenu chevron's place).
inline constexpr double menu_icon_left = 7.0;
inline constexpr double menu_icon_size = 16.0;
inline constexpr double menu_label_left = 30.0;
inline constexpr double menu_shortcut_gap = 28.0;
inline constexpr double menu_trailing = 25.0;
// A drop-down row's face is the menu strip anatomy's `menu_item` part, so
// that `menu-strip::part(menu-item)` styles the menu bar's items and the
// rows of the menus they open alike, and the engine's built-in rule gives
// both the designed hover (built_in_rules.cpp).
inline constexpr std::string_view menu_item_control_type = "menu_strip";
inline constexpr std::string_view menu_item_part = "menu_item";
// A drop-down panel's icon gutter is the menu strip anatomy's `gutter`
// part: the band from the panel's border to menu_gutter_width, behind the
// rows' icons and check marks. It is a menu item part at rest (clear unless
// a theme styles `menu-strip::part(gutter)`), so themes without a rule for
// it are unchanged.
inline constexpr std::string_view menu_gutter_part = "gutter";
inline constexpr double menu_gutter_width = menu_label_left - 4.0;

[[nodiscard]] inline std::string menu_display_text(std::string_view text) {
    return parse_mnemonic_text(text).display_text;
}

struct MenuSnapshot final {
    std::string stable_id;
    MenuItemKind kind{MenuItemKind::command};
    std::shared_ptr<Command> command;
    CommandState command_state;
    std::string text;
    std::vector<MenuSnapshot> children;
    bool italic{};
    // The item's icon (MenuItemSpec::image), or none.
    ImageId image{};
};

// A row's label font at text scale 1 (the row scales it): the control face,
// bold for the default action.
[[nodiscard]] inline FontSpec menu_label_font(const MenuSnapshot& item) noexcept {
    const std::uint16_t weight = item.command_state.default_action ? 700U : 400U;
    const FontSpec font{FontRole::control, 11.0, weight, item.italic, 0.12};
    return font;
}

// A row's shortcut font at text scale 1.
[[nodiscard]] inline FontSpec menu_shortcut_font() noexcept {
    const FontSpec font{FontRole::content, 10.0, 400, false};
    return font;
}

// -- Submenus opening and closing by themselves (every menu surface) ------
//
// The rule every menu surface follows (owner, 2026-11-22): resting on a
// submenu row for the menu show delay (PointerSettings::menu_show_milliseconds,
// 300 ms on every host unless the program sets another) opens its
// submenu; resting on another row of the same panel for the delay closes
// a submenu that row's panel opened; a move from the open submenu's row
// toward the submenu across other rows (the safe triangle) leaves the rows
// as they are. ContextMenu (and so MenuStrip, ToolStrip and the ribbon's
// drop-down menus) and the ribbon's two-pane application menu share the
// geometry and the times below.

// A settle timer is one-shot: it is disconnected when it fires, so its
// interval is never reached.
inline constexpr std::chrono::hours menu_settle_interval{24};

// The least time a pointer resting inside the aim triangle waits before the
// row under it takes over, so that a zero menu show delay (open and close at
// once) still lets the pointer cross other rows to its open submenu.
inline constexpr std::chrono::milliseconds minimum_aim_rest{100};

// Which side of the line from `from` to `to` the point `at` lies on: the z
// component of the cross product of (to - from) and (at - from); 0 on the
// line.
[[nodiscard]] inline double side_of_line(const Point at, const Point from, const Point to) noexcept {
    const double side = (to.x - from.x) * (at.y - from.y) - (to.y - from.y) * (at.x - from.x);
    return side;
}

// Whether `at` lies in the triangle `a`, `b`, `c` or on its edges, whichever
// way round its corners run.
[[nodiscard]] inline bool triangle_holds(const Point at, const Point a, const Point b, const Point c) noexcept {
    const double ab = side_of_line(at, a, b);
    const double bc = side_of_line(at, b, c);
    const double ca = side_of_line(at, c, a);
    const bool negative = ab < 0.0 || bc < 0.0 || ca < 0.0;
    const bool positive = ab > 0.0 || bc > 0.0 || ca > 0.0;
    const bool inside = !(negative && positive);
    return inside;
}

// The safe triangle: whether a move from `from` to `to` heads for the
// submenu whose face is `child`, opened from the panel whose face is
// `parent` (all in one coordinate space): `to` lies in the triangle from
// `from` to the two corners of the child face's edge nearer the parent (its
// left edge when it opened rightward, else its right edge).
[[nodiscard]] inline bool aiming_at_submenu_face(const Rect parent, const Rect child, const Point from,
                                                 const Point to) noexcept {
    const bool rightward = child.x >= parent.x;
    const double edge = rightward ? child.x : child.x + child.width;
    const Point top{edge, child.y};
    const Point bottom{edge, child.y + child.height};
    const bool aiming = triangle_holds(to, from, top, bottom);
    return aiming;
}

struct ConsecutiveSeparators final {
    [[nodiscard]] bool operator()(const MenuSnapshot& left,
                                  const MenuSnapshot& right) const noexcept {
        return left.kind == MenuItemKind::separator &&
               right.kind == MenuItemKind::separator;
    }
};

inline double row_height(const MenuSnapshot& item,
                         double text_scale) noexcept {
    return (item.kind == MenuItemKind::separator ? separator_row_height
                                                 : command_row_height) *
           text_scale;
}

// A merge (merge_strips) may leave a submenu without items: with
// `allow_empty_submenus` such a submenu is valid, and shows only once it has
// items again (prune_empty_submenus).
// recursion-bound: maximum_menu_depth; stack 112 bytes per level
inline void validate_specs(const std::vector<MenuItemSpec>& items,
                           std::unordered_set<std::string>& identities,
                           std::size_t depth, std::size_t& count,
                           bool allow_empty_submenus = false) {
    if (depth > maximum_menu_depth) {
        throw std::invalid_argument(
            "ContextMenu nesting exceeds the bounded depth");
    }
    for (const MenuItemSpec& item : items) {
        ++count;
        if (count > maximum_menu_items) {
            throw std::invalid_argument(
                "ContextMenu exceeds the bounded item count");
        }
        // Each row's StableId ends in its item ID, so the ID follows the
        // StableId segment rule.
        if (!valid_stable_id(item.stable_id) || !validate_utf8(item.text).valid() ||
            !identities.insert(item.stable_id).second) {
            throw std::invalid_argument(
                "ContextMenu items require unique stable IDs of '.'-separated lowercase dash segments "
                "and valid UTF-8");
        }
        if (item.kind == MenuItemKind::separator) {
            if (item.command || !item.children.empty()) {
                throw std::invalid_argument(
                    "ContextMenu separator may not own a command or children");
            }
        } else if (item.kind == MenuItemKind::submenu) {
            if (item.command || item.text.empty() ||
                (item.children.empty() && !allow_empty_submenus)) {
                throw std::invalid_argument(
                    "ContextMenu submenu requires text and children but no command");
            }
        } else if (!item.children.empty() || (!item.command && item.text.empty())) {
            // A Command is optional (GAPS E9); without one the item needs
            // its own text.
            throw std::invalid_argument(
                "ContextMenu command/check/radio item takes no children and needs a command or text");
        }
        validate_specs(item.children, identities, depth + 1U, count,
                       allow_empty_submenus);
    }
}

// The menu to show: `items` without the submenus a merge left empty, at
// every depth (a submenu emptied by pruning goes too).
// recursion-bound: maximum_menu_depth; stack 272 bytes per level
[[nodiscard]] inline std::vector<MenuItemSpec> prune_empty_submenus(
    const std::vector<MenuItemSpec>& items) {
    std::vector<MenuItemSpec> shown;
    shown.reserve(items.size());
    for (const MenuItemSpec& item : items) {
        if (item.kind != MenuItemKind::submenu) {
            shown.push_back(item);
            continue;
        }
        MenuItemSpec kept = item;
        kept.children = prune_empty_submenus(item.children);
        if (!kept.children.empty()) {
            shown.push_back(std::move(kept));
        }
    }
    return shown;
}

// recursion-bound: maximum_menu_depth; stack 0 bytes per level (inlined into its caller at -O3)
inline std::vector<MenuSnapshot> snapshot_items(
    const std::span<const MenuItemSpec> specs) {
    std::vector<MenuSnapshot> result;
    result.reserve(specs.size());
    for (const MenuItemSpec& spec : specs) {
        MenuSnapshot snapshot;
        snapshot.stable_id = spec.stable_id;
        snapshot.kind = spec.kind;
        snapshot.command = spec.command;
        snapshot.text = spec.text;
        snapshot.italic = spec.italic;
        snapshot.image = spec.image;
        if (spec.command) {
            snapshot.command_state = (*spec.command).state();
            if (!snapshot.command_state.visible) {
                continue;
            }
            if (snapshot.text.empty()) {
                snapshot.text = snapshot.command_state.text;
            }
        } else {
            // An item without a Command (GAPS E9) carries its own state.
            snapshot.command_state.enabled = spec.enabled;
            snapshot.command_state.checked = spec.checked;
        }
        snapshot.children = snapshot_items(spec.children);
        if (snapshot.kind == MenuItemKind::submenu && snapshot.children.empty()) {
            continue;
        }
        result.push_back(std::move(snapshot));
    }
    while (!result.empty() && result.front().kind == MenuItemKind::separator) {
        result.erase(result.begin());
    }
    while (!result.empty() && result.back().kind == MenuItemKind::separator) {
        result.pop_back();
    }
    result.erase(std::unique(result.begin(), result.end(),
                             ConsecutiveSeparators{}),
                 result.end());
    return result;
}

[[nodiscard]] inline bool snapshot_enabled(
    const MenuSnapshot& item) noexcept;

struct EnabledSnapshot final {
    [[nodiscard]] bool operator()(const MenuSnapshot& child) const noexcept {
        return snapshot_enabled(child);
    }
};

[[nodiscard]] inline bool snapshot_enabled(
    const MenuSnapshot& item) noexcept {
    if (item.kind == MenuItemKind::separator) {
        return false;
    }
    if (item.kind != MenuItemKind::submenu) {
        return item.command_state.enabled;
    }
    return std::any_of(item.children.begin(), item.children.end(),
                       EnabledSnapshot{});
}

inline Color menu_ink(const MenuSnapshot& item,
                      const BasicControlStyle& style) noexcept {
    if (!snapshot_enabled(item)) {
        return style.disabled_text;
    }
    if (item.command_state.destructive) {
        return Color::rgba(145, 44, 42);
    }
    return style.text;
}

} // namespace gui_forms::menu_detail
