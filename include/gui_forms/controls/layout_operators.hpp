#pragma once
// GUI.Forms form operators at run time (gui-study items 18 to 20): the
// relations the form language writes as `pair`, `run` and `lead-scope`.
// They are no controls: a container keeps them as records over its own
// children (ContainerControl::pair_children, run_children) and lowers them
// in its own layout to the tracks, margins and lines its solver already
// takes. No record names another control by ID.

#include "gui_forms/control.hpp"
#include "gui_forms/export/application_export.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace gui_forms {

// RunAxis, RunDistribution and RunMember are declared with the operator
// facts (gui_forms/layout/geometry/geometry_facts.hpp), which the form
// language reads too.

// A lead column several containers share (the form language's
// `lead-scope="yes"`): every pair of each container takes one lead width,
// the widest lead of all of them, so captions in separate group boxes line
// up. Containers hold it (ContainerControl::share_lead_column); it holds
// them weakly. UI thread.
class GUI_FORMS_API LeadColumn final {
public:
    // Records `widest`, the widest lead `container` lays out (its margin
    // box), and returns the column's width: the widest recorded by any
    // live container. When the width changes, every other live container
    // sharing the column is marked for layout, so the column settles in
    // the same layout flush. Linear in the containers sharing it.
    double share(Control& container, double widest);
    // The width the last share returned.
    [[nodiscard]] double width() const noexcept { return width_; }
    // How many live containers share the column.
    [[nodiscard]] std::size_t container_count() const noexcept;

private:
    struct Member final {
        Control::WeakPtr container{};
        const Control* identity{};
        double widest{};
    };
    std::vector<Member> members_{};
    double width_{};
};

} // namespace gui_forms
