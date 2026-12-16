#include "../../../core/binding/property_table/local_entries.hpp"
#include "gui_forms/controls/form_layout.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../panel_anatomy.hpp"
#include "../../label/horizontal_alignment_property.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/layout/geometry/geometry_access.hpp"
#include "form_layout_ic_checks.hpp"
#include "gui_forms/layout/types/layout_types.hpp"

#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace gui_forms {
namespace ic = detail::ic::form_layout;

namespace {

constexpr ControlAnatomy form_layout_anatomy{
    .control_id = "form_layout",
    .parts = panel_detail::parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

FormLayout::FormLayout(StableId stable_id) : Panel(std::move(stable_id)) {}

std::shared_ptr<Label> FormLayout::add_row(std::string caption, Control::Ptr control, double height) {
    require_mutable();
    if (!control) {
        throw std::invalid_argument("FormLayout row control may not be null");
    }
    if ((*control).parent()) {
        throw std::invalid_argument("FormLayout row control already has a parent");
    }
    if (!std::isfinite(height) || height < 0.0) {
        throw std::invalid_argument("FormLayout row height must be finite and not negative");
    }
    const std::string caption_id = std::string((*control).stable_id().value()) + ".caption";
    std::shared_ptr<Label> label = make_control<Label>(StableId(caption_id), caption);
    (*label).alignment = caption_alignment.read();
    add_child(label);
    add_child(control);
    if ((*control).accessible_name.read().empty()) {
        (*control).accessible_name = caption;
    }
    // A row is the run-time form of a pair (gui-study item 18): the caption
    // is the lead, labelling its control and focusing it by its mnemonic,
    // and the two carry the facts :lead and :subject.
    (*label).set_labelled_control(control);
    OperatorFacts lead_facts{};
    lead_facts.pair = PairRole::lead;
    detail::ControlGeometryAccess::write_operator_facts(*label, *this, lead_facts);
    OperatorFacts subject_facts{};
    subject_facts.pair = PairRole::subject;
    detail::ControlGeometryAccess::write_operator_facts(*control, *this, subject_facts);
    Row row{};
    row.caption = label;
    row.control = control;
    row.height = height;
    rows_.push_back(std::move(row));
    invalidate(invalidation::bounds);
    return label;
}

Control::Ptr FormLayout::row_control(const Row& row) const {
    Control::Ptr control = row.control.lock();
    if (!control) {
        return {};
    }
    if ((*control).parent().get() != this) {
        return {};
    }
    return control;
}

Control::Ptr FormLayout::shown_control(const Row& row) const {
    Control::Ptr control = row_control(row);
    if (!control || !(*control).visible.read()) {
        return {};
    }
    return control;
}

void FormLayout::erase_row(std::size_t index) {
    const Row row = rows_[index];
    rows_.erase(rows_.begin() + static_cast<std::ptrdiff_t>(index));
    const Control::Ptr control = row_control(row);
    if (control) {
        (void)remove_child((*control).runtime_id());
    }
    if (row.caption && (*row.caption).parent().get() == this) {
        (void)remove_child((*row.caption).runtime_id());
    }
    invalidate(invalidation::bounds);
}

bool FormLayout::remove_row(const Control& control) {
    require_mutable();
    for (std::size_t index = 0U; index < rows_.size(); ++index) {
        const Control::Ptr held = rows_[index].control.lock();
        if (held.get() != &control) {
            continue;
        }
        erase_row(index);
        return true;
    }
    return false;
}

std::size_t FormLayout::forget_empty_rows() {
    require_mutable();
    std::size_t removed = 0U;
    std::size_t index = 0U;
    while (index < rows_.size()) {
        if (row_control(rows_[index])) {
            ++index;
            continue;
        }
        erase_row(index);
        ++removed;
    }
    return removed;
}

std::shared_ptr<Label> FormLayout::caption_of(const Control& control) const {
    for (const Row& row : rows_) {
        const Control::Ptr held = row.control.lock();
        if (held.get() == &control) {
            return row.caption;
        }
    }
    return {};
}

double FormLayout::caption_column(Size available) const {
    const double fixed = caption_width.read();
    if (fixed > 0.0) {
        return fixed;
    }
    double widest = 0.0;
    for (const Row& row : rows_) {
        if (!shown_control(row)) {
            continue;
        }
        // Held: the row's caption, a library-made Label; its measure runs
        // no application code.
        const Size measured = detail::call_out_held_to(&Control::measure, *row.caption, available);
        widest = std::max(widest, measured.width);
    }
    return widest;
}

double FormLayout::row_height(const Row& row, double width) const {
    const Control::Ptr control = shown_control(row);
    if (!control) {
        return 0.0;
    }
    const double unbounded = std::numeric_limits<double>::infinity();
    // Held: the row's caption, a library-made Label.
    const Size caption_size = detail::call_out_held_to(&Control::measure, *row.caption, Size{unbounded, unbounded});
    double control_height = row.height;
    if (control_height <= 0.0) {
        Size measured{};
        if (!detail::call_out_for(detail::CallOutCaller::of(*this), measured, &Control::measure, *control, Size{width, unbounded})) {
            return 0.0;
        }
        control_height = measured.height;
    }
    const double result = std::max(caption_size.height, control_height);
    return result;
}

// The layout is as wide as it is offered (a form fills its column) and as
// tall as its rows, their spacing and the padding.
Size FormLayout::measure(Size available) {
    const Insets inset = padding.read();
    const double unbounded = std::numeric_limits<double>::infinity();
    const double caption = caption_column({unbounded, unbounded});
    const double offered = std::isfinite(available.width) ? available.width : caption;
    const double inner = std::max(0.0, offered - inset.left - inset.right);
    const double control_width = std::max(0.0, inner - caption - column_spacing.read());
    double height = 0.0;
    std::size_t shown = 0U;
    for (const Row& row : rows_) {
        if (!shown_control(row)) {
            continue;
        }
        if (shown > 0U) {
            height += row_spacing.read();
        }
        height += row_height(row, control_width);
        ++shown;
    }
    const Size result{std::max(0.0, offered), height + inset.top + inset.bottom};
    return result;
}

Size FormLayout::measure_intrinsic(const LayoutConstraint& constraint) {
    const Size measured = Panel::measure_intrinsic(constraint);
    if (constraint.width.kind != AvailableExtentKind::min_content || !unconstrained_extent(measured.width)) {
        return measured;
    }
    const double unbounded = std::numeric_limits<double>::infinity();
    const double caption = caption_column({unbounded, unbounded});
    const LayoutConstraint narrowest{min_content_extent(), max_content_extent()};
    double widest = 0.0;
    for (const Row& row : rows_) {
        const Control::Ptr control = shown_control(row);
        if (!control) {
            continue;
        }
        Size wanted{};
        if (!detail::call_out_for(detail::CallOutCaller::of(*this), wanted, &Control::measure_for_layout, *control,
                                  narrowest) ||
            !is_alive()) {
            return measured;
        }
        if (!unconstrained_extent(wanted.width)) {
            widest = std::max(widest, wanted.width);
        }
    }
    const Insets inset = padding.read();
    const double spacing = widest > 0.0 ? column_spacing.read() : 0.0;
    const Size least{caption + spacing + widest + inset.left + inset.right, measured.height};
    return min_content_within(constraint, measured, least);
}

void FormLayout::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    const Insets inset = padding.read();
    const double unbounded = std::numeric_limits<double>::infinity();
    const double inner = std::max(0.0, final_bounds.width - inset.left - inset.right);
    const double caption = std::min(caption_column({unbounded, unbounded}), inner);
    used_caption_width_ = caption;
    const double control_x = inset.left + std::min(inner, caption + column_spacing.read());
    const double control_width = std::max(0.0, inset.left + inner - control_x);
    double y = inset.top;
    std::size_t shown = 0U;
    for (const Row& row : rows_) {
        const Control::Ptr control = shown_control(row);
        if (!control) {
            if ((*row.caption).parent().get() == this) {
                set_child_layout(row.caption, Rect{});
            }
            continue;
        }
        if (shown > 0U) {
            y += row_spacing.read();
        }
        const double height = row_height(row, control_width);
        set_child_layout(row.caption, Rect{inset.left, y, caption, height});
        set_child_layout(control, Rect{control_x, y, control_width, height});
        y += height;
        ++shown;
    }
}

const ControlAnatomy& FormLayout::anatomy() const noexcept {
    return form_layout_anatomy;
}

void FormLayout::prepare_write(const decltype(caption_alignment)&, HorizontalAlignment& incoming) {
    require_mutable();
    if (static_cast<std::uint8_t>(incoming) > static_cast<std::uint8_t>(HorizontalAlignment::end)) {
        throw std::invalid_argument("FormLayout caption alignment is invalid");
    }
}

void FormLayout::written(const decltype(caption_alignment)&) {
    for (const Row& row : rows_) {
        (*row.caption).alignment = caption_alignment.read();
    }
    invalidate(Dirty::paint);
}

// property_codemod begin FormLayout (tools/property_families/form_layout.json; generated, do not edit)

namespace {

constexpr PropertySpec form_layout_caption_width_spec{
    .name = "caption_width",
    .kind = BindingValueKind::number,
    .category = "Layout",
    .description = "The caption column's width in logical units, or 0 for the widest caption's.",
    .default_value = PropertyDefault::number(0.0),
    .effects = invalidation::bounds,
    .range = PropertyRange::between(0.0, 4096.0),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec form_layout_caption_alignment_spec{
    .name = "caption_alignment",
    .kind = BindingValueKind::enumeration,
    .category = "Layout",
    .description = "Where each caption sits in the caption column: start, center or end.",
    .default_value = PropertyDefault::enumerator("horizontal_alignment", "start", 0),
    .effects = Dirty::paint,
    .enumeration = label_detail::horizontal_alignment_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec form_layout_row_spacing_spec{
    .name = "row_spacing",
    .kind = BindingValueKind::number,
    .category = "Layout",
    .description = "The space between rows in logical units.",
    .default_value = PropertyDefault::number(6.0),
    .effects = invalidation::bounds,
    .range = PropertyRange::between(0.0, 256.0),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec form_layout_column_spacing_spec{
    .name = "column_spacing",
    .kind = BindingValueKind::number,
    .category = "Layout",
    .description = "The space between the caption column and the controls in logical units.",
    .default_value = PropertyDefault::number(8.0),
    .effects = invalidation::bounds,
    .range = PropertyRange::between(0.0, 256.0),
    .bindable = false,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, FormLayout::form_layout_property_count>& FormLayout::form_layout_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 4U> own{{
        {"caption_width", &describe_property<form_layout_caption_width_spec>,
         &read_cell_entry<FormLayout, decltype(&FormLayout::caption_width), &FormLayout::caption_width>,
         &write_cell_entry<FormLayout, decltype(&FormLayout::caption_width), &FormLayout::caption_width>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"caption_alignment", &describe_property<form_layout_caption_alignment_spec>,
         &read_cell_entry<FormLayout, decltype(&FormLayout::caption_alignment), &FormLayout::caption_alignment>,
         &write_cell_entry<FormLayout, decltype(&FormLayout::caption_alignment), &FormLayout::caption_alignment>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"row_spacing", &describe_property<form_layout_row_spacing_spec>,
         &read_cell_entry<FormLayout, decltype(&FormLayout::row_spacing), &FormLayout::row_spacing>,
         &write_cell_entry<FormLayout, decltype(&FormLayout::row_spacing), &FormLayout::row_spacing>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"column_spacing", &describe_property<form_layout_column_spacing_spec>,
         &read_cell_entry<FormLayout, decltype(&FormLayout::column_spacing), &FormLayout::column_spacing>,
         &write_cell_entry<FormLayout, decltype(&FormLayout::column_spacing), &FormLayout::column_spacing>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "FormLayout's property table names a property twice");
    static const std::array<PropertyEntry, form_layout_property_count> entries =
        join_property_tables(Panel::panel_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> FormLayout::property_table() const noexcept {
    const std::array<PropertyEntry, form_layout_property_count>& entries = form_layout_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void FormLayout::prepare_write(const decltype(caption_width)&, double& incoming) {
    require_mutable();
    if (!ic::admits_caption_width(incoming)) {
        throw std::invalid_argument("FormLayout caption width must be within [0, 4096]");
    }
}

void FormLayout::written(const decltype(caption_width)&) {
    invalidate(invalidation::bounds);
}

void FormLayout::prepare_write(const decltype(row_spacing)&, double& incoming) {
    require_mutable();
    if (!ic::admits_row_spacing(incoming)) {
        throw std::invalid_argument("FormLayout row spacing must be within [0, 256]");
    }
}

void FormLayout::written(const decltype(row_spacing)&) {
    invalidate(invalidation::bounds);
}

void FormLayout::prepare_write(const decltype(column_spacing)&, double& incoming) {
    require_mutable();
    if (!ic::admits_column_spacing(incoming)) {
        throw std::invalid_argument("FormLayout column spacing must be within [0, 256]");
    }
}

void FormLayout::written(const decltype(column_spacing)&) {
    invalidate(invalidation::bounds);
}

// property_codemod end FormLayout

} // namespace gui_forms
