#pragma once
// A geometry container's entry to its own record in Control (layout study
// 9.5): FlexPanel, GridPanel and BlockPanel register their member store
// once, at construction, and the inspection read finds it from any control.

#include "gui_forms/control.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/layout/geometry/geometry_facts.hpp"
#include "gui_forms/layout/geometry/geometry_store.hpp"

#include <cstddef>

namespace gui_forms::detail {

class GUI_FORMS_API ControlGeometryAccess final {
public:
    // Registers `store`, a member of `container`, and its client offset.
    static void hold(Control& container, const GeometryStore& store, GeometryClientOffset offset) noexcept {
        container.held_geometry_ = &store;
        container.geometry_offset_ = offset;
    }
    // The control's frame in its window from committed geometry (Control::
    // committed_window_frame), for the window's focus ring, which places and
    // clips its ring by committed frames without forcing layout.
    [[nodiscard]] static ScaleFrame committed_window_frame(const Control& control) noexcept {
        return control.committed_window_frame();
    }
    // The container's store, or null for a control that holds no geometry.
    [[nodiscard]] static const GeometryStore* held(const Control& container) noexcept {
        return container.held_geometry_;
    }
    [[nodiscard]] static Point client_offset(const Control& container) noexcept {
        if (container.geometry_offset_ == nullptr) {
            return Point{};
        }
        return (*container.geometry_offset_)(container);
    }
    // The child's relation facts, while its parent still holds the store
    // that wrote them; none otherwise.
    [[nodiscard]] static GeometryFacts facts(const Control& child) noexcept {
        if (!current(child)) {
            return GeometryFacts{};
        }
        return child.geometry_facts_;
    }
    // Whether the child's parent still holds the store that wrote its facts.
    [[nodiscard]] static bool current(const Control& child) noexcept {
        const Control* const parent = child.parent_link_;
        return child.geometry_facts_owner_ != nullptr && parent != nullptr &&
               (*parent).held_geometry_ == child.geometry_facts_owner_;
    }
    // `states` with the child's fact states added: what the theme matches.
    // A child of a geometry container has one edge state per side, free
    // included; any other control has none.
    [[nodiscard]] static AnatomyStateSet with_facts(const Control& child, AnatomyStateSet states) noexcept {
        // The pair role (gui-study item 18), whatever the parent's geometry.
        const OperatorFacts operated = operator_facts(child);
        if (operated.pair == PairRole::lead) {
            states.insert(AnatomyState::lead);
        } else if (operated.pair == PairRole::subject) {
            states.insert(AnatomyState::subject);
        }
        if (!current(child)) {
            return states;
        }
        const AnatomyStateSet added = geometry_fact_states(child.geometry_facts_);
        const std::size_t count = static_cast<std::size_t>(AnatomyState::count);
        for (std::size_t index = 0U; index < count; ++index) {
            const AnatomyState state = static_cast<AnatomyState>(index);
            if (added.contains(state)) {
                states.insert(state);
            }
        }
        return states;
    }
    // Whether `child` holds facts `store` wrote and they still count.
    [[nodiscard]] static bool holds_facts_of(const Control& child, const GeometryStore& store) noexcept {
        const bool held = current(child) && child.geometry_facts_owner_ == &store;
        return held;
    }
    // Writes the record `store` computed for `child`; a change marks the
    // child's paint only (its states changed), never its layout.
    static void write_facts(Control& child, const GeometryStore& store, const GeometryFacts& written) {
        const bool was_current = current(child) && child.geometry_facts_owner_ == &store;
        if (was_current && child.geometry_facts_ == written) {
            return;
        }
        child.geometry_facts_ = written;
        child.geometry_facts_owner_ = &store;
        child.invalidate(invalidation::paint_only);
    }
    // The child's operator facts while `container`, which wrote them, is
    // still its parent; none otherwise.
    [[nodiscard]] static OperatorFacts operator_facts(const Control& child) noexcept {
        if (child.operator_facts_owner_ == nullptr || child.operator_facts_owner_ != child.parent_link_) {
            return OperatorFacts{};
        }
        return child.operator_facts_;
    }
    // Writes the operator facts `container` computed for `child`, its
    // child; a change of the pair role marks the child's paint only (its
    // states changed), and a change of the run position its semantics.
    static void write_operator_facts(Control& child, const Control& container, const OperatorFacts& written) {
        const OperatorFacts before = operator_facts(child);
        child.operator_facts_ = written;
        child.operator_facts_owner_ = written == OperatorFacts{} ? nullptr : &container;
        if (before.pair != written.pair) {
            child.invalidate(invalidation::paint_only);
        }
        if (before.run_position != written.run_position || before.run_size != written.run_size) {
            child.invalidate(Dirty::semantics);
        }
    }
    // Clears what `store` wrote on `child`.
    static void clear_facts(Control& child, const GeometryStore& store) {
        if (child.geometry_facts_owner_ != &store) {
            return;
        }
        child.geometry_facts_ = GeometryFacts{};
        child.geometry_facts_owner_ = nullptr;
        child.invalidate(invalidation::paint_only);
    }
};

} // namespace gui_forms::detail
