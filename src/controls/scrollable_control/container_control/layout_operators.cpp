// GUI.Forms form operators at run time (gui-study items 18 to 20): the
// records ContainerControl keeps for its pairs and runs, the facts it
// writes on their members, the index its layouts read, and the lead
// column several containers share. The layouts themselves are FlexPanel's
// and GridPanel's.

#include "gui_forms/controls/container_control.hpp"
#include "../../../core/failure/proven_calls.hpp"
#include "gui_forms/controls/label.hpp"
#include "gui_forms/controls/layout_operators.hpp"
#include "gui_forms/layout/geometry/geometry_access.hpp"
#include "gui_forms/layout/types/layout_types.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace gui_forms {

// A container's pairs, runs and lead column as its children name them
// (Control::child_relations): strong references, held only while children
// move to another control.
class ChildRelations final {
public:
    struct Pair final {
        Control::Ptr lead{};
        Control::Ptr subject{};
    };
    struct Run final {
        RunAxis axis{RunAxis::row};
        RunDistribution distribute{RunDistribution::left};
        std::vector<RunMember> members{};
    };
    std::vector<Pair> pairs{};
    std::vector<Run> runs{};
    std::shared_ptr<LeadColumn> lead_column{};
};

namespace {

// The most members a run publishes a position for (OperatorFacts holds
// 16 bits).
constexpr std::size_t maximum_run_members = std::numeric_limits<std::uint16_t>::max();

} // namespace

std::shared_ptr<const ChildRelations> ContainerControl::child_relations() const {
    if (pairs_.empty() && runs_.empty() && !lead_column_) {
        return std::shared_ptr<const ChildRelations>{};
    }
    std::shared_ptr<ChildRelations> taken = detail::make_library_shared<ChildRelations>();
    for (const PairRecord& record : pairs_) {
        ChildRelations::Pair pair{};
        pair.lead = record.lead.lock();
        pair.subject = record.subject.lock();
        if (pair.lead && pair.subject) {
            (*taken).pairs.push_back(std::move(pair));
        }
    }
    for (const RunRecord& record : runs_) {
        ChildRelations::Run run{};
        run.axis = record.axis;
        run.distribute = record.distribute;
        for (const HeldRunMember& held : record.members) {
            RunMember member{};
            member.first = held.first.lock();
            member.last = held.last.lock();
            if (member.first && member.last) {
                run.members.push_back(std::move(member));
            }
        }
        (*taken).runs.push_back(std::move(run));
    }
    (*taken).lead_column = lead_column_;
    std::shared_ptr<const ChildRelations> held = std::move(taken);
    return held;
}

void ContainerControl::clear_operators() {
    while (!pairs_.empty()) {
        const Control::Ptr lead = pairs_.back().lead.lock();
        if (!lead || !remove_pair(*lead)) {
            pairs_.pop_back();
        }
    }
    runs_.clear();
    write_member_facts();
    invalidate(invalidation::bounds);
}

void ContainerControl::set_child_relations(const std::shared_ptr<const ChildRelations>& relations) {
    require_mutable();
    // The earlier relations, put back if the new ones are refused.
    const std::shared_ptr<const ChildRelations> before = child_relations();
    clear_operators();
    try {
        if (relations) {
            for (const ChildRelations::Pair& pair : (*relations).pairs) {
                pair_children(pair.lead, pair.subject);
            }
            for (const ChildRelations::Run& run : (*relations).runs) {
                run_children(run.axis, run.distribute, run.members);
            }
            share_lead_column((*relations).lead_column);
        } else {
            share_lead_column(std::shared_ptr<LeadColumn>{});
        }
    } catch (const std::exception&) {
        clear_operators();
        if (before) {
            for (const ChildRelations::Pair& pair : (*before).pairs) {
                pair_children(pair.lead, pair.subject);
            }
            for (const ChildRelations::Run& run : (*before).runs) {
                run_children(run.axis, run.distribute, run.members);
            }
        }
        share_lead_column(before ? (*before).lead_column : std::shared_ptr<LeadColumn>{});
        throw;
    }
}

// -- LeadColumn -------------------------------------------------------------------

double LeadColumn::share(Control& container, double widest) {
    std::size_t kept = 0U;
    bool found = false;
    for (std::size_t index = 0U; index < members_.size(); ++index) {
        if (members_[index].container.expired()) {
            continue;
        }
        if (kept != index) {
            members_[kept] = std::move(members_[index]);
        }
        if (members_[kept].identity == &container) {
            members_[kept].widest = widest;
            found = true;
        }
        ++kept;
    }
    members_.resize(kept);
    if (!found) {
        Member added{};
        added.container = container.weak_from_this();
        added.identity = &container;
        added.widest = widest;
        members_.push_back(std::move(added));
    }
    double width = 0.0;
    for (const Member& member : members_) {
        width = std::max(width, member.widest);
    }
    if (width == width_) {
        return width_;
    }
    width_ = width;
    // The others laid out against the old width: they lay out again in
    // this flush (SurfaceRoot runs a further pass for a mark made during
    // layout). Their own share then finds the width unchanged.
    for (const Member& member : members_) {
        if (member.identity == &container) {
            continue;
        }
        const Control::Ptr other = member.container.lock();
        if (other && (*other).is_alive()) {
            (*other).invalidate(invalidation::bounds);
        }
    }
    return width_;
}

std::size_t LeadColumn::container_count() const noexcept {
    std::size_t count = 0U;
    for (const Member& member : members_) {
        if (!member.container.expired()) {
            ++count;
        }
    }
    return count;
}

// -- ContainerControl's records ------------------------------------------------------

bool ContainerControl::lays_out_pairs() const noexcept { return false; }
bool ContainerControl::lays_out_runs() const noexcept { return false; }

bool ContainerControl::current_member(const Control::Ptr& control) const noexcept {
    return control && (*control).is_alive() && (*control).parent().get() == this && (*control).visible.read();
}

std::size_t ContainerControl::pair_holding(const Control& member) const noexcept {
    for (std::size_t index = 0U; index < pairs_.size(); ++index) {
        const Control::Ptr lead = pairs_[index].lead.lock();
        const Control::Ptr subject = pairs_[index].subject.lock();
        if (lead.get() == &member || subject.get() == &member) {
            return index;
        }
    }
    return pairs_.size();
}

std::size_t ContainerControl::run_holding(const Control& member) const noexcept {
    for (std::size_t index = 0U; index < runs_.size(); ++index) {
        for (const HeldRunMember& held : runs_[index].members) {
            const Control::Ptr first = held.first.lock();
            const Control::Ptr last = held.last.lock();
            if (first.get() == &member || last.get() == &member) {
                return index;
            }
        }
    }
    return runs_.size();
}

void ContainerControl::pair_children(const Control::Ptr& lead, const Control::Ptr& subject) {
    require_mutable();
    if (!lays_out_pairs()) {
        throw std::invalid_argument("GUI.Forms pair: this container lays out no pairs (a FlexPanel or a GridPanel does)");
    }
    if (!lead || !subject || lead == subject) {
        throw std::invalid_argument("GUI.Forms pair: a lead and a subject, two distinct controls");
    }
    require_direct_child(*lead);
    require_direct_child(*subject);
    if (pair_holding(*lead) != pairs_.size() || pair_holding(*subject) != pairs_.size()) {
        throw std::invalid_argument("GUI.Forms pair: a control is in one pair at most");
    }
    PairRecord record{};
    record.lead = lead;
    record.subject = subject;
    pairs_.push_back(std::move(record));
    // The lead names its subject; a lead of another kind (a glyph) has no
    // label relation on this base. gui-study item 6 (labelled-by): once
    // Control::set_semantic_labelled_by is on the base, a lead that is no
    // Label names its subject here, and only here, through it.
    Label* const caption = dynamic_cast<Label*>(lead.get());
    if (caption != nullptr) {
        (*caption).set_labelled_control(subject);
    }
    write_member_facts();
    invalidate(invalidation::bounds);
}

bool ContainerControl::remove_pair(const Control& member) {
    require_mutable();
    const std::size_t index = pair_holding(member);
    if (index == pairs_.size()) {
        return false;
    }
    const Control::Ptr lead = pairs_[index].lead.lock();
    const Control::Ptr subject = pairs_[index].subject.lock();
    // index: index < pairs_.size(), checked above.
    pairs_.erase(pairs_.begin() + static_cast<std::ptrdiff_t>(index));
    Label* const caption = dynamic_cast<Label*>(lead.get());
    if (caption != nullptr && (*caption).labelled_control() == subject) {
        (*caption).set_labelled_control(Control::Ptr{});
    }
    write_member_facts();
    invalidate(invalidation::bounds);
    return true;
}

Control::Ptr ContainerControl::pair_subject(const Control& lead) const noexcept {
    for (const PairRecord& record : pairs_) {
        const Control::Ptr held = record.lead.lock();
        if (held.get() == &lead) {
            Control::Ptr subject = record.subject.lock();
            return subject;
        }
    }
    return Control::Ptr{};
}

Control::Ptr ContainerControl::pair_lead(const Control& subject) const noexcept {
    for (const PairRecord& record : pairs_) {
        const Control::Ptr held = record.subject.lock();
        if (held.get() == &subject) {
            Control::Ptr lead = record.lead.lock();
            return lead;
        }
    }
    return Control::Ptr{};
}

void ContainerControl::run_children(RunAxis axis, RunDistribution distribute, const std::vector<RunMember>& members) {
    require_mutable();
    if (!lays_out_runs()) {
        throw std::invalid_argument("GUI.Forms run: this container lays out no runs (a FlexPanel does)");
    }
    if (members.size() < 2U || members.size() > maximum_run_members) {
        throw std::invalid_argument("GUI.Forms run: two or more members");
    }
    RunRecord record{};
    record.axis = axis;
    record.distribute = distribute;
    record.members.reserve(members.size());
    for (std::size_t index = 0U; index < members.size(); ++index) {
        const RunMember& member = members[index];
        if (!member.first || !member.last) {
            throw std::invalid_argument("GUI.Forms run: a member is a control or a pair");
        }
        require_direct_child(*member.first);
        require_direct_child(*member.last);
        if (member.first != member.last && pair_subject(*member.first) != member.last) {
            throw std::invalid_argument("GUI.Forms run: a two-control member is one of this container's pairs, "
                                        "its lead first");
        }
        if (run_holding(*member.first) != runs_.size() || run_holding(*member.last) != runs_.size()) {
            throw std::invalid_argument("GUI.Forms run: a control is in one run at most");
        }
        for (std::size_t earlier = 0U; earlier < index; ++earlier) {
            if (members[earlier].first == member.first || members[earlier].last == member.last) {
                throw std::invalid_argument("GUI.Forms run: a control is one member at most");
            }
        }
        HeldRunMember held{};
        held.first = member.first;
        held.last = member.last;
        record.members.push_back(std::move(held));
    }
    runs_.push_back(std::move(record));
    write_member_facts();
    invalidate(invalidation::bounds);
}

bool ContainerControl::remove_run(const Control& member) {
    require_mutable();
    const std::size_t index = run_holding(member);
    if (index == runs_.size()) {
        return false;
    }
    // index: index < runs_.size(), checked above.
    runs_.erase(runs_.begin() + static_cast<std::ptrdiff_t>(index));
    write_member_facts();
    invalidate(invalidation::bounds);
    return true;
}

void ContainerControl::share_lead_column(std::shared_ptr<LeadColumn> column) {
    require_mutable();
    if (lead_column_ == column) {
        return;
    }
    lead_column_ = std::move(column);
    invalidate(invalidation::bounds);
}

void ContainerControl::child_leaving(const Control& child) noexcept {
    // A leaving member ends its pair; a run keeps its other members while
    // two remain. The facts it holds read as none once it has another
    // parent (operator_facts); the partner's are rewritten by the next
    // layout (index_operators, through fact_holders_), as are its own if it
    // comes back. Erasing moves records, which does not throw.
    const std::size_t paired = pair_holding(child);
    if (paired != pairs_.size()) {
        // index: paired < pairs_.size(), checked above (pair_holding returns size() for none).
        pairs_.erase(pairs_.begin() + static_cast<std::ptrdiff_t>(paired));
    }
    for (std::size_t run = 0U; run < runs_.size();) {
        std::vector<HeldRunMember>& members = runs_[run].members;
        std::size_t kept = 0U;
        for (std::size_t index = 0U; index < members.size(); ++index) {
            const Control::Ptr first = members[index].first.lock();
            const Control::Ptr last = members[index].last.lock();
            if (first.get() == &child || last.get() == &child) {
                continue;
            }
            if (kept != index) {
                members[kept] = std::move(members[index]);
            }
            ++kept;
        }
        shrink_to(members, kept, "container.child_leaving");
        if (kept < 2U) {
            // index: run < runs_.size(), the loop's position.
            runs_.erase(runs_.begin() + static_cast<std::ptrdiff_t>(run));
            continue;
        }
        ++run;
    }
    operator_index_.erase(&child);
}

// -- Facts and the layout index ------------------------------------------------------

OperatorFacts ContainerControl::facts_for(const Control& member) const noexcept {
    OperatorFacts facts{};
    for (const PairRecord& record : pairs_) {
        const Control::Ptr lead = record.lead.lock();
        const Control::Ptr subject = record.subject.lock();
        if (lead.get() == &member) {
            facts.pair = PairRole::lead;
        } else if (subject.get() == &member) {
            facts.pair = PairRole::subject;
        }
    }
    for (const RunRecord& record : runs_) {
        for (std::size_t index = 0U; index < record.members.size(); ++index) {
            const Control::Ptr first = record.members[index].first.lock();
            const Control::Ptr last = record.members[index].last.lock();
            if (first.get() == &member || last.get() == &member) {
                facts.run_position = static_cast<std::uint16_t>(index + 1U);
                facts.run_size = static_cast<std::uint16_t>(record.members.size());
            }
        }
    }
    return facts;
}

void ContainerControl::write_member_facts() {
    std::vector<Control::Ptr> named{};
    for (const PairRecord& record : pairs_) {
        named.push_back(record.lead.lock());
        named.push_back(record.subject.lock());
    }
    for (const RunRecord& record : runs_) {
        for (const HeldRunMember& held : record.members) {
            named.push_back(held.first.lock());
            if (held.last.lock() != named.back()) {
                named.push_back(held.last.lock());
            }
        }
    }
    for (const Control::WeakPtr& holder : fact_holders_) {
        const Control::Ptr held = holder.lock();
        if (!held || (*held).parent().get() != this) {
            continue;
        }
        if (std::find(named.begin(), named.end(), held) == named.end()) {
            detail::ControlGeometryAccess::write_operator_facts(*held, *this, OperatorFacts{});
        }
    }
    fact_holders_.clear();
    for (const Control::Ptr& member : named) {
        if (!member || !(*member).is_alive() || (*member).parent().get() != this) {
            continue;
        }
        detail::ControlGeometryAccess::write_operator_facts(*member, *this, facts_for(*member));
        fact_holders_.push_back(member);
    }
}

void ContainerControl::index_operators(bool leads_in_flow) {
    operator_index_.clear();
    if (pairs_.empty() && runs_.empty() && fact_holders_.empty()) {
        return;
    }
    write_member_facts();
    for (const PairRecord& record : pairs_) {
        const Control::Ptr lead = record.lead.lock();
        const Control::Ptr subject = record.subject.lock();
        if (!current_member(lead) || !current_member(subject)) {
            continue;
        }
        OperatorItem& led = operator_index_[lead.get()];
        led.role = PairRole::lead;
        led.partner = subject;
        OperatorItem& named = operator_index_[subject.get()];
        named.role = PairRole::subject;
        named.partner = lead;
    }
    for (const RunRecord& record : runs_) {
        const std::size_t count = record.members.size();
        for (std::size_t index = 0U; index < count; ++index) {
            const Control::Ptr first = record.members[index].first.lock();
            const Control::Ptr last = record.members[index].last.lock();
            // The member's two edges as the layout has them: a pair's lead
            // standing beside its subject is no item, so the subject is both.
            const std::unordered_map<const Control*, OperatorItem>::const_iterator paired =
                operator_index_.find(first.get());
            const bool lead_beside = first != last && !leads_in_flow && paired != operator_index_.end() &&
                                     (*paired).second.role == PairRole::lead;
            const Control::Ptr start_item = lead_beside || !current_member(first) ? last : first;
            const Control::Ptr end_item = current_member(last) ? last : first;
            if (!current_member(start_item) || !current_member(end_item)) {
                continue;
            }
            bool start_auto = false;
            bool end_auto = false;
            const bool first_member = index == 0U;
            const bool last_member = index + 1U == count;
            switch (record.distribute) {
            case RunDistribution::left:
                end_auto = last_member;
                break;
            case RunDistribution::right:
                start_auto = first_member;
                break;
            case RunDistribution::center:
                start_auto = first_member;
                end_auto = last_member;
                break;
            case RunDistribution::justify:
                start_auto = !first_member;
                break;
            case RunDistribution::equispaced:
                start_auto = true;
                end_auto = last_member;
                break;
            default:
                // A value outside the enumeration: the fallback after the switch.
                break;
            }
            OperatorItem& opening = operator_index_[start_item.get()];
            opening.in_run = true;
            opening.run_axis = record.axis;
            opening.run_start_auto = opening.run_start_auto || start_auto;
            OperatorItem& closing = operator_index_[end_item.get()];
            closing.in_run = true;
            closing.run_axis = record.axis;
            closing.run_end_auto = closing.run_end_auto || end_auto;
            if (first != last && current_member(first) && first != start_item) {
                OperatorItem& beside = operator_index_[first.get()];
                beside.in_run = true;
                beside.run_axis = record.axis;
            }
        }
    }
}

const ContainerControl::OperatorItem* ContainerControl::operator_item(const Control& item) const noexcept {
    const std::unordered_map<const Control*, OperatorItem>::const_iterator found = operator_index_.find(&item);
    if (found == operator_index_.end()) {
        return nullptr;
    }
    return &(*found).second;
}

double ContainerControl::settle_lead_column() {
    double widest = 0.0;
    std::vector<Control::Ptr> leads{};
    for (const PairRecord& record : pairs_) {
        const Control::Ptr lead = record.lead.lock();
        if (current_member(lead) && current_member(record.subject.lock())) {
            leads.push_back(lead);
        }
    }
    for (const Control::Ptr& lead : leads) {
        // A lead's measure may run application code: the tree can change.
        if (!current_member(lead)) {
            continue;
        }
        const Size measured = (*lead).measure_for_layout(LayoutConstraint{max_content_extent(), max_content_extent()});
        if (!is_alive()) {
            return 0.0;
        }
        const Insets margin = (*lead).margin.read();
        widest = std::max(widest, measured.width + margin.left + margin.right);
    }
    const double used = lead_column_ ? (*lead_column_).share(*this, widest) : widest;
    used_lead_width_ = leads.empty() && !lead_column_ ? 0.0 : used;
    return used_lead_width_;
}

} // namespace gui_forms
