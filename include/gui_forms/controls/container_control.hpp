#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/scrollable_control.hpp"
#include "gui_forms/controls/container_control_capabilities.hpp"
#include "gui_forms/controls/layout_operators.hpp"

#include <memory>
#include <unordered_map>
#include <vector>

namespace gui_forms {

class GUI_FORMS_API ContainerControl : public ScrollableControl, public ContainerControlCapabilities<ContainerControl> {
public:
    explicit ContainerControl(StableId stable_id);

    [[nodiscard]] bool contains_descendant(const Control::Ptr& control) const noexcept;
    [[nodiscard]] Control::Ptr active_control() const noexcept;
    bool request_active_control(const Control::Ptr& control);
    bool clear_active_control();
    [[nodiscard]] AutoValidate effective_auto_validate() const noexcept;
    [[nodiscard]] Event<AutoValidate>& auto_validate_changed() noexcept {
        return auto_validate_changed_;
    }
    bool validate(bool check_auto_validate = false);
    bool validate_children(
        ValidationConstraints constraints = ValidationConstraints::selectable);
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;

    // GUI.Forms pair (gui-study item 18; the form language's `pair`): `lead`,
    // a caption or a glyph, beside `subject`, the field it names. Every pair
    // of the container shares one lead column, as wide as its widest lead
    // (or a LeadColumn's, share_lead_column). A GridPanel puts the lead in
    // its row's first column and the subject in the second, unless their
    // item records place them; a FlexPanel column stands the lead in a
    // column before its subject; a FlexPanel row lays the two side by side.
    // Leads align to their subjects' first baselines. A Label lead labels
    // its subject (Label::set_labelled_control): its text names a subject
    // that has no name of its own, and its mnemonic focuses the subject.
    // The two carry the paint-only facts :lead and :subject. Throws
    // std::invalid_argument, changing nothing, unless the container lays
    // out pairs (FlexPanel, GridPanel), both are distinct direct children
    // and neither is in a pair already. UI thread.
    void pair_children(const Control::Ptr& lead, const Control::Ptr& subject);
    // Dissolves the pair holding `member`; false when no pair holds it.
    bool remove_pair(const Control& member);
    // The other member of the pair, or null when the control is no lead
    // (no subject) of a pair of this container.
    [[nodiscard]] Control::Ptr pair_subject(const Control& lead) const noexcept;
    [[nodiscard]] Control::Ptr pair_lead(const Control& subject) const noexcept;

    // GUI.Forms run (gui-study item 19; the form language's `run`): two or
    // more members laid out in document order along the container's main
    // axis, distributed by `distribute` (RunDistribution) through their
    // main-axis auto margins: the space the run fills is the free space of
    // its line. A run sets no gap and implies no contact. Each member
    // publishes its position in the run and the run's size (a pair member
    // as one). A FlexPanel lays runs out; while its main axis is not
    // `axis` the members flow as plain items. Throws std::invalid_argument,
    // changing nothing, unless the container lays out runs, there are two
    // or more members, each is a direct child (a pair member is one of
    // this container's pairs, lead first) and none is in a run already.
    void run_children(RunAxis axis, RunDistribution distribute, const std::vector<RunMember>& members);
    // Dissolves the run holding `member`; false when no run holds it.
    bool remove_run(const Control& member);

    // GUI.Forms lead scope (gui-study item 20; `lead-scope="yes"`): the
    // container's pairs share `column`'s width with every other container
    // holding it; null gives the container a column of its own again.
    void share_lead_column(std::shared_ptr<LeadColumn> column);
    [[nodiscard]] std::shared_ptr<LeadColumn> lead_column() const noexcept { return lead_column_; }
    // The lead column's width, margins included, at the last layout; 0
    // without pairs.
    [[nodiscard]] double used_lead_width() const noexcept { return used_lead_width_; }
    // The pairs, runs and lead column, to move with the children
    // (Control::child_relations); null when the container keeps none.
    [[nodiscard]] std::shared_ptr<const ChildRelations> child_relations() const override;
    // Replaces the pairs, runs and lead column with `relations`, made again
    // through pair_children, run_children and share_lead_column over this
    // container's children; on a refusal the earlier ones are put back.
    void set_child_relations(const std::shared_ptr<const ChildRelations>& relations) override;

protected:
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void child_leaving(const Control& child) noexcept override;
    // Whether this container lowers pairs and runs in its layout: false
    // here; FlexPanel answers both, GridPanel pairs.
    [[nodiscard]] virtual bool lays_out_pairs() const noexcept;
    [[nodiscard]] virtual bool lays_out_runs() const noexcept;

    // What a layout reads of one item's operators (index_operators).
    struct GUI_FORMS_API OperatorItem final {
        PairRole role{PairRole::none};
        // On a subject: its lead; on a lead: its subject. Both are current
        // (direct children, alive and visible) or the item has no role.
        Control::Ptr partner{};
        // The run margins on the main axis's start and end sides, for a
        // layout whose leads are items (leads_in_flow) or stand beside
        // their subjects (a lead then carries none; its subject carries
        // the pair's).
        bool run_start_auto{};
        bool run_end_auto{};
        // The run's axis, for an item in a run.
        RunAxis run_axis{RunAxis::row};
        bool in_run{};
    };
    // Indexes the current operators for one layout and writes every
    // member's facts (OperatorFacts): a pair whose member left or is
    // hidden lays out as plain items. Linear in the records; allocates
    // nothing while the container holds none.
    void index_operators(bool leads_in_flow);
    // The item's operators at the last index_operators, or null.
    [[nodiscard]] const OperatorItem* operator_item(const Control& item) const noexcept;
    [[nodiscard]] bool has_operators() const noexcept { return !operator_index_.empty(); }
    // The lead column's width for this layout: the widest current lead's
    // max-content margin box, shared through the lead column when one is
    // set; kept as used_lead_width.
    double settle_lead_column();

private:
    [[nodiscard]] AutoValidate authored_auto_validate() const noexcept override {
        return auto_validate.read();
    }
    Event<AutoValidate> auto_validate_changed_;

    struct PairRecord final {
        Control::WeakPtr lead{};
        Control::WeakPtr subject{};
    };
    struct HeldRunMember final {
        Control::WeakPtr first{};
        Control::WeakPtr last{};
    };
    struct RunRecord final {
        RunAxis axis{RunAxis::row};
        RunDistribution distribute{RunDistribution::left};
        std::vector<HeldRunMember> members{};
    };
    // Dissolves every pair and run (the lead column stays).
    void clear_operators();
    // The record index of the pair holding `member`, or the records' size.
    [[nodiscard]] std::size_t pair_holding(const Control& member) const noexcept;
    [[nodiscard]] std::size_t run_holding(const Control& member) const noexcept;
    // Whether `control` is a live, visible direct child.
    [[nodiscard]] bool current_member(const Control::Ptr& control) const noexcept;
    // Writes the facts of every child the records name, and clears them on
    // a child that held some and is named no longer (fact_holders_).
    void write_member_facts();
    [[nodiscard]] OperatorFacts facts_for(const Control& member) const noexcept;
    std::vector<PairRecord> pairs_{};
    std::vector<RunRecord> runs_{};
    std::unordered_map<const Control*, OperatorItem> operator_index_{};
    // The children the last write_member_facts gave facts to.
    std::vector<Control::WeakPtr> fact_holders_{};
    std::shared_ptr<LeadColumn> lead_column_{};
    double used_lead_width_{};
    // property_codemod begin ContainerControl (tools/property_families/container_control.json; generated, do not edit)
private:
    friend struct ContainerControlAutoValidateCapability<ContainerControl>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(auto_validate)& cell, AutoValidate& incoming);
    void written(const decltype(auto_validate)& cell);
    // property_codemod end ContainerControl
};

} // namespace gui_forms
