#include "gui_forms/controls/layout_audit.hpp"

#include "gui_forms/controls/container_control.hpp"
#include "gui_forms/controls/flex_panel.hpp"
#include "gui_forms/layout/geometry/geometry_facts.hpp"

#include "../basic/number_text.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {

namespace {

// A keyline is one logical pixel wide: edges this close share its line.
constexpr double hairline_width = 1.0;
constexpr double contact = 0.01;
// Beyond this many siblings, an edge is compared with its neighbours in
// child order only.
constexpr std::size_t paired_siblings = 256U;

[[nodiscard]] BoundarySide facing(BoundarySide side) noexcept {
    switch (side) {
    case BoundarySide::top: return BoundarySide::bottom;
    case BoundarySide::bottom: return BoundarySide::top;
    case BoundarySide::left: return BoundarySide::right;
    case BoundarySide::right: return BoundarySide::left;
    }
    return side;
}

[[nodiscard]] bool vertical_side(BoundarySide side) noexcept {
    return side == BoundarySide::left || side == BoundarySide::right;
}

// How far `other` lies beyond `mine`'s `side`: zero when touching, negative
// when they overlap.
[[nodiscard]] double distance_beyond(const Rect& mine, const Rect& other, BoundarySide side) noexcept {
    switch (side) {
    case BoundarySide::top: return mine.y - (other.y + other.height);
    case BoundarySide::bottom: return other.y - (mine.y + mine.height);
    case BoundarySide::left: return mine.x - (other.x + other.width);
    case BoundarySide::right: return other.x - (mine.x + mine.width);
    }
    return 0.0;
}

// The overlap of two boxes along the side's own direction.
[[nodiscard]] double overlap_along(const Rect& mine, const Rect& other, BoundarySide side) noexcept {
    if (vertical_side(side)) {
        return std::min(mine.y + mine.height, other.y + other.height) - std::max(mine.y, other.y);
    }
    return std::min(mine.x + mine.width, other.x + other.width) - std::max(mine.x, other.x);
}

// Whether `mine`'s `side` lies on its parent's line on the same side: on
// the strip of one keyline inside the parent's box.
[[nodiscard]] bool on_parent_line(const Rect& mine, Size parent, BoundarySide side) noexcept {
    switch (side) {
    case BoundarySide::top: return mine.y <= hairline_width + contact;
    case BoundarySide::bottom: return mine.y + mine.height >= parent.height - hairline_width - contact;
    case BoundarySide::left: return mine.x <= hairline_width + contact;
    case BoundarySide::right: return mine.x + mine.width >= parent.width - hairline_width - contact;
    }
    return false;
}

// Two edges share a line when they lie within one keyline of each other
// and overlap along the edge by more than a keyline: corners that meet
// across a collapsed (overlapping) border share no line.
[[nodiscard]] bool touches(const Rect& mine, const Rect& other, BoundarySide side) noexcept {
    const double gap = distance_beyond(mine, other, side);
    return gap <= contact && gap >= -hairline_width - contact &&
           overlap_along(mine, other, side) > hairline_width + contact;
}

[[nodiscard]] std::string id_of(const Control& control) {
    std::string id(control.stable_id().value());
    return id;
}

class Audit final {
public:
    Audit(const LayoutAuditOptions& options, std::vector<LayoutFinding>& findings) noexcept
        : options_(options), findings_(findings) {}

    void visit(const Control& container);

private:
    [[nodiscard]] bool full() const noexcept { return findings_.size() >= options_.maximum_findings; }
    // One device pixel, in logical pixels.
    [[nodiscard]] double pixel() const noexcept { return options_.scale > 0.0 ? 1.0 / options_.scale : 1.0; }
    void add(LayoutFindingKind kind, const Control& first, const Control& second, const Control& owner,
             std::string detail, double difference);
    void pair_edges(const ContainerControl& container, const std::vector<Control::Ptr>& children);
    void column_edges(const FlexPanel& panel, const std::vector<Control::Ptr>& children);
    void line_gaps(const FlexPanel& panel, const std::vector<Control::Ptr>& children);
    void insets(const Control& container, const std::vector<Control::Ptr>& children);
    void lines(const Control& container, const std::vector<Control::Ptr>& children);

    const LayoutAuditOptions& options_;
    std::vector<LayoutFinding>& findings_;
};

void Audit::add(LayoutFindingKind kind, const Control& first, const Control& second, const Control& owner,
                std::string detail, double difference) {
    if (full()) {
        return;
    }
    LayoutFinding finding{};
    finding.kind = kind;
    finding.first = id_of(first);
    finding.second = id_of(second);
    finding.owner = id_of(owner);
    finding.detail = std::move(detail);
    finding.difference = difference;
    findings_.push_back(std::move(finding));
}

[[nodiscard]] double start_edge(const Rect& bounds, bool right_to_left) noexcept {
    return right_to_left ? bounds.x + bounds.width : bounds.x;
}

[[nodiscard]] double start_margin(const Insets& margin, bool right_to_left) noexcept {
    return right_to_left ? margin.right : margin.left;
}

// The leads of one container share their inline-start edge, and so do its
// subjects; the owner of a difference is the member whose margin differs,
// else the container that places them.
void Audit::pair_edges(const ContainerControl& container, const std::vector<Control::Ptr>& children) {
    const bool right_to_left = container.effective_layout_direction() == LayoutDirection::right_to_left;
    const Control* first_lead = nullptr;
    const Control* first_subject = nullptr;
    for (const Control::Ptr& child : children) {
        if (full()) {
            return;
        }
        if (read_operator_facts(*child).pair != PairRole::lead) {
            continue;
        }
        const Control::Ptr subject = container.pair_subject(*child);
        if (!subject) {
            continue;
        }
        const std::array<const Control*, 2U> members{{child.get(), subject.get()}};
        for (std::size_t index = 0U; index < members.size(); ++index) {
            const Control& member = *members[index];
            const Control*& first = index == 0U ? first_lead : first_subject;
            if (first == nullptr) {
                first = &member;
                continue;
            }
            const double difference = std::abs(start_edge(member.committed_arranged_bounds(), right_to_left) -
                                               start_edge((*first).committed_arranged_bounds(), right_to_left));
            if (difference < pixel()) {
                continue;
            }
            const bool margin_differs = std::abs(start_margin(member.margin.read(), right_to_left) -
                                                 start_margin((*first).margin.read(), right_to_left)) >= pixel();
            const Control& owner = margin_differs ? member : static_cast<const Control&>(container);
            add(LayoutFindingKind::edge_misaligned, *first, member,
                owner, index == 0U ? "lead start edges" : "subject start edges", difference);
        }
    }
}

[[nodiscard]] bool column_axis(FlexDirection direction) noexcept {
    return direction == FlexDirection::column || direction == FlexDirection::column_reverse;
}

[[nodiscard]] bool aligned_to_start(LayoutAlignment alignment) noexcept {
    return alignment == LayoutAlignment::normal || alignment == LayoutAlignment::stretch ||
           alignment == LayoutAlignment::start || alignment == LayoutAlignment::flex_start ||
           alignment == LayoutAlignment::automatic;
}

[[nodiscard]] bool in_flow(const FlexPanel& panel, const Control& child) {
    const FlexItemLayout item = panel.item_layout(child);
    return item.positioning.position != PositionKind::absolute;
}

// A FlexPanel column's items aligned to its cross start share that edge.
void Audit::column_edges(const FlexPanel& panel, const std::vector<Control::Ptr>& children) {
    if (!column_axis(panel.flex_direction.read()) || panel.flex_wrap.read() != FlexWrap::nowrap) {
        return;
    }
    const bool right_to_left = panel.effective_layout_direction() == LayoutDirection::right_to_left;
    const LayoutAlignment items = panel.align_items.read();
    const Control* first = nullptr;
    for (const Control::Ptr& child : children) {
        if (full()) {
            return;
        }
        const FlexItemLayout item = panel.item_layout(*child);
        const LayoutAlignment alignment = item.align_self == LayoutAlignment::automatic ? items : item.align_self;
        const bool start_auto = right_to_left ? item.auto_margin.right : item.auto_margin.left;
        if (item.positioning.position == PositionKind::absolute || !aligned_to_start(alignment) || start_auto) {
            continue;
        }
        if (read_operator_facts(*child).pair == PairRole::subject) {
            // A subject stands after its lead's column: pair_edges checks it.
            continue;
        }
        if (first == nullptr) {
            first = child.get();
            continue;
        }
        const double difference = std::abs(start_edge((*child).committed_arranged_bounds(), right_to_left) -
                                           start_edge((*first).committed_arranged_bounds(), right_to_left));
        if (difference >= pixel()) {
            add(LayoutFindingKind::edge_misaligned, *first, *child, *child, "cross-start edges", difference);
        }
    }
}

// One gap declaration resolves to one spacing between packed items.
void Audit::line_gaps(const FlexPanel& panel, const std::vector<Control::Ptr>& children) {
    const LayoutAlignment justify = panel.justify_content.read();
    const bool packed = justify == LayoutAlignment::normal || justify == LayoutAlignment::start ||
                        justify == LayoutAlignment::flex_start || justify == LayoutAlignment::end ||
                        justify == LayoutAlignment::flex_end || justify == LayoutAlignment::center;
    if (!packed) {
        return;
    }
    const bool column = column_axis(panel.flex_direction.read());
    std::vector<const Control*> line{};
    for (const Control::Ptr& child : children) {
        const FlexItemLayout item = panel.item_layout(*child);
        const bool auto_main = column ? (item.auto_margin.top || item.auto_margin.bottom)
                                      : (item.auto_margin.left || item.auto_margin.right);
        if (item.positioning.position == PositionKind::absolute || auto_main ||
            read_operator_facts(*child).run_size != 0U) {
            line.clear();
            continue;
        }
        line.push_back(child.get());
    }
    // Consecutive items on one line (overlapping across the main axis).
    // A gap's margins are the facing sides' of the two items: the one with
    // the lower edge's end side and the other's start side.
    double reference = -1.0;
    double reference_margins = 0.0;
    for (std::size_t index = 1U; index < line.size(); ++index) {
        if (full()) {
            return;
        }
        // index: index runs from 1 below line.size(), so index - 1 is the item before.
        const Rect before = (*line[index - 1U]).committed_arranged_bounds();
        const Rect after = (*line[index]).committed_arranged_bounds();
        const double across = column ? std::min(before.x + before.width, after.x + after.width) -
                                           std::max(before.x, after.x)
                                     : std::min(before.y + before.height, after.y + after.height) -
                                           std::max(before.y, after.y);
        if (across <= contact) {
            reference = -1.0;
            continue;
        }
        const double low_end = column ? std::min(before.y + before.height, after.y + after.height)
                                      : std::min(before.x + before.width, after.x + after.width);
        const double high_start = column ? std::max(before.y, after.y) : std::max(before.x, after.x);
        const double gap = high_start - low_end;
        const bool before_low = column ? before.y <= after.y : before.x <= after.x;
        // index: index runs from 1 below line.size(), so index - 1 is the item before.
        const Control& low = before_low ? *line[index - 1U] : *line[index];
        // index: as the line above.
        const Control& high = before_low ? *line[index] : *line[index - 1U];
        const double low_margin = column ? low.margin.read().bottom : low.margin.read().right;
        const double high_margin = column ? high.margin.read().top : high.margin.read().left;
        const double margins = low_margin + high_margin;
        if (reference < 0.0) {
            reference = gap;
            reference_margins = margins;
            continue;
        }
        const double difference = std::abs(gap - reference);
        if (difference < pixel()) {
            continue;
        }
        // The owner: the item whose facing margin widens or narrows this
        // gap against the first, else the panel.
        const Control* owner = &panel;
        if (std::abs(margins - reference_margins) >= pixel()) {
            owner = std::abs(low_margin) >= std::abs(high_margin) ? &low : &high;
        }
        add(LayoutFindingKind::gap_mismatched, low, high, *owner, "gap between them, against the line's first,", difference);
    }
}

[[nodiscard]] double side_of(const Insets& insets, BoundarySide side) noexcept {
    switch (side) {
    case BoundarySide::top: return insets.top;
    case BoundarySide::bottom: return insets.bottom;
    case BoundarySide::left: return insets.left;
    case BoundarySide::right: return insets.right;
    }
    return 0.0;
}

[[nodiscard]] std::string_view side_name(BoundarySide side) noexcept {
    switch (side) {
    case BoundarySide::top: return "top";
    case BoundarySide::bottom: return "bottom";
    case BoundarySide::left: return "left";
    case BoundarySide::right: return "right";
    }
    return "";
}

constexpr std::array<BoundarySide, 4U> boundary_sides{
    {BoundarySide::top, BoundarySide::bottom, BoundarySide::left, BoundarySide::right}};

// Inside before outside: a padded container against a padded container's
// content edge adds no second inset.
void Audit::insets(const Control& container, const std::vector<Control::Ptr>& children) {
    const Insets outer = container.padding.read();
    const Rect box = container.committed_arranged_bounds();
    const Rect content{outer.left, outer.top, std::max(0.0, box.width - outer.left - outer.right),
                       std::max(0.0, box.height - outer.top - outer.bottom)};
    for (const Control::Ptr& child : children) {
        if (full() || (*child).child_count() == 0U) {
            continue;
        }
        const Insets inner = (*child).padding.read();
        const Rect placed = (*child).committed_arranged_bounds();
        for (const BoundarySide side : boundary_sides) {
            if (side_of(outer, side) < pixel() || side_of(inner, side) < pixel()) {
                continue;
            }
            const double edge = side == BoundarySide::top    ? placed.y - content.y
                                : side == BoundarySide::bottom ? content.y + content.height - placed.y - placed.height
                                : side == BoundarySide::left   ? placed.x - content.x
                                                               : content.x + content.width - placed.x - placed.width;
            if (std::abs(edge) < pixel()) {
                add(LayoutFindingKind::inset_doubled, container, *child, *child,
                    std::string(side_name(side)) + " inset", 0.0);
            }
        }
    }
}

// A shared edge's line is drawn once.
void Audit::lines(const Control& container, const std::vector<Control::Ptr>& children) {
    const Rect box = container.committed_arranged_bounds();
    const Size parent{box.width, box.height};
    const bool all_pairs = children.size() <= paired_siblings;
    for (std::size_t index = 0U; index < children.size(); ++index) {
        const Control& child = *children[index];
        const Rect mine = child.committed_arranged_bounds();
        for (const BoundarySide side : boundary_sides) {
            if (full()) {
                return;
            }
            if (!child.draws_boundary_line(side)) {
                continue;
            }
            if (container.draws_boundary_line(side) && on_parent_line(mine, parent, side)) {
                const Control* owner = shared_boundary_owner(child, side);
                add(LayoutFindingKind::line_doubled, container, child, owner != nullptr ? *owner : container,
                    std::string(side_name(side)) + " line", 0.0);
                continue;
            }
            for (std::size_t other = index + 1U; other < children.size(); ++other) {
                if (!all_pairs && other != index + 1U) {
                    break;
                }
                const Control& sibling = *children[other];
                if (!sibling.draws_boundary_line(facing(side)) ||
                    !touches(mine, sibling.committed_arranged_bounds(), side)) {
                    continue;
                }
                const Control* owner = shared_boundary_owner(sibling, facing(side));
                add(LayoutFindingKind::line_doubled, child, sibling, owner != nullptr ? *owner : child,
                    std::string(side_name(side)) + " line", 0.0);
            }
        }
    }
}

void Audit::visit(const Control& container) {
    std::vector<Control::Ptr> children{};
    for (std::size_t index = 0U; index < container.child_count(); ++index) {
        Control::Ptr child = container.child_at(index);
        if (child && (*child).visible.read()) {
            children.push_back(std::move(child));
        }
    }
    if (children.empty()) {
        return;
    }
    const ContainerControl* const operators = dynamic_cast<const ContainerControl*>(&container);
    if (operators != nullptr) {
        pair_edges(*operators, children);
    }
    const FlexPanel* const flex = dynamic_cast<const FlexPanel*>(&container);
    if (flex != nullptr) {
        column_edges(*flex, children);
        line_gaps(*flex, children);
    }
    insets(container, children);
    lines(container, children);
}

} // namespace

const Control* shared_boundary_owner(const Control& control, BoundarySide side) noexcept {
    const Control::Ptr parent = control.parent();
    if (!parent) {
        return nullptr;
    }
    const Rect mine = control.committed_arranged_bounds();
    const Rect box = (*parent).committed_arranged_bounds();
    if ((*parent).claims_boundary_line(side) && on_parent_line(mine, Size{box.width, box.height}, side)) {
        return parent.get();
    }
    // The walk calls out to nothing that edits the tree (the claims are
    // const and noexcept), so it reads the borrowed child list.
    const Control::ChildView siblings = (*parent).children();
    const std::size_t count = (*parent).child_count();
    std::size_t self = count;
    std::size_t position = 0U;
    for (const Control::Ptr& sibling : siblings) {
        if (sibling.get() == &control) {
            self = position;
            break;
        }
        ++position;
    }
    if (self == count) {
        return nullptr;
    }
    const bool all_pairs = count <= paired_siblings;
    const BoundarySide other_side = facing(side);
    const Control* owner = nullptr;
    position = 0U;
    for (const Control::Ptr& sibling : siblings) {
        const std::size_t index = position;
        ++position;
        const bool neighbour = index + 1U == self || self + 1U == index;
        if (index == self || (!all_pairs && !neighbour)) {
            continue;
        }
        if (!sibling || !(*sibling).visible.read() || !(*sibling).claims_boundary_line(other_side) ||
            !touches(mine, (*sibling).committed_arranged_bounds(), side)) {
            continue;
        }
        if (index < self) {
            // The earliest touching sibling before this one owns the line.
            return sibling.get();
        }
        owner = &control;
    }
    return owner;
}

std::string_view layout_finding_kind_name(LayoutFindingKind kind) noexcept {
    switch (kind) {
    case LayoutFindingKind::edge_misaligned: return "edge_misaligned";
    case LayoutFindingKind::gap_mismatched: return "gap_mismatched";
    case LayoutFindingKind::inset_doubled: return "inset_doubled";
    case LayoutFindingKind::line_doubled: return "line_doubled";
    }
    return "";
}

std::vector<LayoutFinding> audit_layout(const Control& root, const LayoutAuditOptions& options) {
    std::vector<LayoutFinding> findings{};
    Audit audit(options, findings);
    // Tree order, on an explicit stack: no recursion over the tree's depth.
    std::vector<const Control*> pending{&root};
    std::vector<Control::Ptr> held{};
    while (!pending.empty() && findings.size() < options.maximum_findings) {
        const Control* const container = pending.back();
        pending.pop_back();
        audit.visit(*container);
        const std::size_t count = (*container).child_count();
        for (std::size_t index = count; index > 0U; --index) {
            Control::Ptr child = (*container).child_at(index - 1U);
            if (child && (*child).visible.read()) {
                pending.push_back(child.get());
                held.push_back(std::move(child));
            }
        }
    }
    return findings;
}

std::string describe_layout_finding(const LayoutFinding& finding) {
    std::string text(layout_finding_kind_name(finding.kind));
    text += ": " + finding.first + " and " + finding.second + ", " + finding.detail;
    if (finding.difference > 0.0) {
        text += " differ by ";
        number_text::append_number_text(text, finding.difference, std::chars_format::general, 6);
        text += " px";
    }
    text += "; set by " + finding.owner;
    return text;
}

} // namespace gui_forms
