#include "../../../core/collections/vector.hpp"
#include "gui_forms/layout/types/layout_types.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/property_list.hpp"
#include "gui_forms/controls/check_box.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../../../core/failure/fail_fast.hpp"

#include "property_list_utilities.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/window.hpp"
#include "../panel_anatomy.hpp"
#include "../details_columns.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_type/property_type.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/types/string/string.hpp"

#include <stxlib/optional.hpp>
#include <vector>
#include <string>
#include <array>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include "gui_forms/allocation/library_memory/library_containers.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms {

namespace {

// A boolean row's editor: a check box showing the row's value, "True" or
// "False", as its text. It publishes that text as its value, so a reader
// hears the value the row shows (the label-in-name rule reads the shown
// text as the value, not the label); the checked state is published as on
// any check box.
class BooleanEditor final : public CheckBox {
public:
    BooleanEditor(StableId id, std::string shown) : CheckBox(std::move(id), std::move(shown)) {}
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override {
        SemanticDescriptor descriptor = CheckBox::semantic_descriptor();
        descriptor.value = text.read();
        return descriptor;
    }
};

} // namespace

using detail::property_editor_height;
using detail::property_gap;
using detail::label_share;
using detail::property_group_height;
using detail::property_padding;
using detail::property_row_height;
using detail::property_validation_height;
using detail::require_property_text;

struct PropertyList::Impl final : public LibraryAllocated {
    struct RowState final {
        std::size_t group_index{};
        std::size_t row_index{};
        Control::Ptr editor;
        std::shared_ptr<Button> reset_button;
        SubscriptionToken value_subscription;
        SubscriptionToken commit_subscription;
        SubscriptionToken cancel_subscription;
        SubscriptionToken focus_subscription;
        SubscriptionToken reset_subscription;
        SubscriptionToken reset_focus_subscription;
        std::string committed_value;
        Rect row_bounds{};
        Rect name_bounds{};
        Rect value_bounds{};
        Rect reset_bounds{};
        Rect validation_bounds{};
        // The Tab stops of this row's editor and reset button the list took
        // out of the tab order while another row is selected; put back when
        // this row is selected (apply_tab_stops).
        std::vector<Control::WeakPtr> withheld;
    };
    using RowList = std::vector<RowState>;
    using GroupList = LibraryVector<PropertyGroupSpec>;

    struct TextValueChanged final {
        Impl* implementation{};
        std::string row_id;
        void operator()(const std::string& value) const {
            if ((*implementation).synchronizing) {
                return;
            }
            RowState* row = (*implementation).find_row(row_id);
            if (row == nullptr) {
                return;
            }
            PropertyRowSpec& model = (*implementation).spec(*row);
            const std::string previous = model.value;
            model.value = value;
            (*implementation).owner.publish_change(
                (*implementation).owner.value_changed_,
                PropertyValueChange{row_id, previous, model.value, false});
        }
    };

    struct TextCommitted final {
        Impl* implementation{};
        std::string row_id;
        void operator()(const std::string& value) const {
            RowState* row = (*implementation).find_row(row_id);
            if (row == nullptr) {
                return;
            }
            PropertyRowSpec& model = (*implementation).spec(*row);
            const std::string previous = (*row).committed_value;
            (*row).committed_value = value;
            model.value = value;
            if (model.required && value.empty()) {
                model.validation_message = model.name + " is required";
            }
            (*implementation).recompute_geometry();
            if (!detail::call_out(detail::CallOutCaller::of((*implementation).owner),
                                  (*implementation).owner.value_committed_, {row_id, previous, value, true})) {
                return;
            }
            (*implementation).owner.invalidate(
                Dirty::measure | Dirty::layout | Dirty::paint |
                Dirty::semantics);
        }
    };

    struct TextCancelled final {
        Impl* implementation{};
        std::string row_id;
        void operator()() const {
            RowState* row = (*implementation).find_row(row_id);
            if (row == nullptr) {
                return;
            }
            (*implementation).synchronizing = true;
            const std::shared_ptr<TextBox> editor =
                std::dynamic_pointer_cast<TextBox>((*row).editor);
            if (editor) {
                (*editor).text = (*row).committed_value;
            }
            (*implementation).spec(*row).value = (*row).committed_value;
            (*implementation).synchronizing = false;
            (*implementation).owner.invalidate(
                Dirty::paint | Dirty::semantics);
        }
    };

    struct ChoiceChanged final {
        Impl* implementation{};
        std::string row_id;
        std::weak_ptr<ComboBox> choice;
        void operator()(stxlib::Optional<std::size_t>) const {
            if ((*implementation).synchronizing) {
                return;
            }
            RowState* row = (*implementation).find_row(row_id);
            const std::shared_ptr<ComboBox> editor = choice.lock();
            if (row == nullptr || !editor) {
                return;
            }
            PropertyRowSpec& model = (*implementation).spec(*row);
            const std::string previous = (*row).committed_value;
            model.value = std::string((*editor).selected_text());
            (*row).committed_value = model.value;
            const PropertyValueChange change{
                row_id, previous, model.value, true};
            (*implementation).owner.publish_change(
                (*implementation).owner.value_changed_, change);
            gui_forms::detail::call_out_last((*implementation).owner.value_committed_, change);
        }
    };

    struct CheckChanged final {
        Impl* implementation{};
        std::string row_id;
        std::weak_ptr<CheckBox> check;
        void operator()(bool checked) const {
            if ((*implementation).synchronizing) {
                return;
            }
            RowState* row = (*implementation).find_row(row_id);
            const std::shared_ptr<CheckBox> editor = check.lock();
            if (row == nullptr || !editor) {
                return;
            }
            PropertyRowSpec& model = (*implementation).spec(*row);
            const std::string previous = (*row).committed_value;
            const std::string value = checked ? "True" : "False";
            model.value = value;
            (*row).committed_value = value;
            // The text write raises the check box's handlers, which may
            // replace the rows (audit 2026-12-20 Q32-001): the change is
            // made from the copy, never from `model` after it.
            (*editor).text = value;
            const PropertyValueChange change{
                row_id, previous, value, true};
            (*implementation).owner.publish_change(
                (*implementation).owner.value_changed_, change);
            gui_forms::detail::call_out_last((*implementation).owner.value_committed_, change);
        }
    };

    struct EnsureVisible final {
        Impl* implementation{};
        std::string row_id;
        void operator()(bool focused) const {
            if (focused) {
                (*implementation).select_row(row_id);
                (*implementation).ensure_visible(row_id);
            }
        }
    };

    struct ResetClicked final {
        Impl* implementation{};
        std::string row_id;
        void operator()(ButtonBase&) const {
            gui_forms::detail::call_out_last((*implementation).owner.reset_requested_, {row_id});
        }
    };

    explicit Impl(PropertyList& public_owner) : owner(public_owner) {}

    [[nodiscard]] double scale() const noexcept {
        return owner.effective_text_scale();
    }

    [[nodiscard]] double line_height() const {
        return owner.resolve_text_layout_utf8(
            "Mg", owner.effective_font(font)).logical_size.height / scale();
    }

    // The font the row names paint in.
    [[nodiscard]] FontSpec name_font() const {
        return owner.effective_font(font_overridden
            ? font : FontSpec{FontRole::content, 9.5, 600, false});
    }

    // How wide `row`'s name lays out in the name font.
    [[nodiscard]] double name_extent(const PropertyRowSpec& row) const {
        return owner.measure_text_extent_utf8(row.name, name_font()).logical_size.width;
    }

    // The name column beside the values: the authored label_width, widened
    // to the widest visible name and its indent, but to no more than
    // label_share of the list; a name wider than that is shortened with an
    // ellipsis and shows whole in its tooltip.
    [[nodiscard]] double label_column(double width) const {
        const double s = scale();
        const double authored = label_width * s;
        double widest = 0.0;
        for (const RowState& state : rows) {
            if (!groups[state.group_index].expanded || !row_visible(state)) {
                continue;
            }
            const PropertyRowSpec& row = spec(state);
            const double indent = static_cast<double>(row.depth) * 15.0 * s + (row.expandable ? 14.0 * s : 0.0);
            widest = std::max(widest, indent + name_extent(row) + property_gap * s);
        }
        const double cap = std::max(authored, (width - property_padding * s * 2.0) * label_share);
        return std::clamp(widest, authored, cap);
    }

    [[nodiscard]] double group_extent() const {
        return std::max(property_group_height, line_height() + 8.0) * scale();
    }

    // Whether the window's hit slop is on (SurfaceRoot::set_hit_slop): the
    // expanders take presses past the squares they draw.
    [[nodiscard]] bool hit_slop() const noexcept {
        const bool slop = owner.surface_root() == nullptr || (*owner.surface_root()).hit_slop();
        return slop;
    }

    // A row's expander as drawn: a 10-unit square before the first line of
    // its name slot `name`, in the name's coordinates.
    [[nodiscard]] Rect row_expander_square(const Rect& name) const {
        const double s = scale();
        const double side = 10.0 * s;
        const FontSpec font_of_names = name_font();
        const double baseline = name.y + std::max(15.0 * s, font_of_names.size);
        const Rect square{std::max(2.0 * s, name.x - 13.0 * s), baseline - font_of_names.size * 0.35 - side * 0.5,
                          side, side};
        return square;
    }

    // A group's expander as drawn: a 10-unit square centred in the header
    // band that starts at `top`, in the band's coordinates.
    [[nodiscard]] Rect group_expander_square(double top) const {
        const double s = scale();
        const double side = 10.0 * s;
        const Rect square{6.0 * s, top + (group_extent() - side) * 0.5, side, side};
        return square;
    }

    // Where a press on `state`'s expander lands, in content coordinates
    // (scrolled by scroll_offset): with `slop`, from 16 units before the
    // name through the name, over the row; without, the square it draws.
    [[nodiscard]] Rect row_disclosure_area(const RowState& state, bool slop) const {
        if (!slop) {
            return row_expander_square(state.name_bounds);
        }
        const double right = state.name_bounds.x;
        const double left = std::max(0.0, right - 16.0 * scale());
        const Rect band{left, state.row_bounds.y, right + state.name_bounds.width - left, state.row_bounds.height};
        const Rect area = Rect::intersection(band, state.row_bounds);
        return area;
    }

    // Where a press on the group whose header band starts at `top` (content
    // coordinates) toggles it: with `slop`, the whole band; without, the
    // square it draws.
    [[nodiscard]] Rect group_toggle_area(double top, double width, bool slop) const {
        if (!slop) {
            return group_expander_square(top);
        }
        const Rect band{0.0, top, width, group_extent()};
        return band;
    }

    void apply_editor_font(const Control::Ptr& editor) const {
        if (!font_overridden || !editor) {
            return;
        }
        if (const std::shared_ptr<TextBox> text =
                std::dynamic_pointer_cast<TextBox>(editor)) {
            (*text).font = font;
        } else if (const std::shared_ptr<NumericUpDown> numeric =
                       std::dynamic_pointer_cast<NumericUpDown>(editor)) {
            const std::shared_ptr<TextBox> text = (*numeric).editor();
            if (text) {
                (*text).font = font;
            }
        } else if (const std::shared_ptr<ComboBox> choice =
                       std::dynamic_pointer_cast<ComboBox>(editor)) {
            (*choice).font = font;
        } else if (const std::shared_ptr<ButtonBase> button =
                       std::dynamic_pointer_cast<ButtonBase>(editor)) {
            (*button).font = font;
        }
    }

    PropertyRowSpec& spec(RowState& state) {
        return groups[state.group_index].rows[state.row_index];
    }
    const PropertyRowSpec& spec(const RowState& state) const {
        return groups[state.group_index].rows[state.row_index];
    }

    RowState* find_row(std::string_view id) noexcept {
        for (RowState& row : rows) {
            if (spec(row).stable_id == id) {
                return &row;
            }
        }
        return nullptr;
    }
    const RowState* find_row(std::string_view id) const noexcept {
        for (const RowState& row : rows) {
            if (spec(row).stable_id == id) {
                return &row;
            }
        }
        return nullptr;
    }

    [[nodiscard]] bool row_visible(const RowState& state) const noexcept {
        const PropertyRowSpec* current = &spec(state);
        std::size_t remaining = groups[state.group_index].rows.size();
        while (!(*current).parent_id.empty() && remaining-- > 0U) {
            const RowState* parent = find_row((*current).parent_id);
            if ((parent == nullptr) || (*parent).group_index != state.group_index ||
                !spec(*parent).expandable || !spec(*parent).expanded) {
                return false;
            }
            current = &spec(*parent);
        }
        return (*current).parent_id.empty();
    }

    // The rows leave the list before their editors leave the tree (state
    // hunt N1): removing an editor whose drop-down is open closes it, moves
    // focus and may flush layout, and that layout must find no rows rather
    // than old rows indexing new groups.
    // An editor that cannot be removed or disposed (wrong thread, no
    // memory) is a defect, reported and stopped at the gate.
    void clear_editors() noexcept {
        detail::call_failing_fast("property_list.clear_editors", &Impl::remove_editors, *this);
    }

    void remove_editors() {
        std::vector<RowState> leaving = std::move(rows);
        rows.clear();
        for (RowState& row : leaving) {
            if (row.editor && (*row.editor).parent().get() == &owner) {
                Control::Ptr removed = owner.remove_child((*row.editor).runtime_id());
                if (removed && (*removed).is_alive()) {
                    (*removed).dispose();
                }
            }
            if (row.reset_button && (*row.reset_button).parent().get() == &owner) {
                Control::Ptr removed = owner.remove_child(
                    (*row.reset_button).runtime_id());
                if (removed && (*removed).is_alive()) {
                    (*removed).dispose();
                }
            }
        }
    }

    // One editor and reset button per row of `groups`. A child the window
    // refuses part-way (state hunt C36: an editor identity another control
    // of the window holds) takes out those added and leaves: no row then
    // stands for an editor that is not there.
    void rebuild_editors() {
        clear_editors();
        try {
            add_editors();
        } catch (...) {
            clear_editors();
            throw;
        }
    }

    void add_editors() {
        for (std::size_t group_index = 0; group_index < groups.size(); ++group_index) {
            for (std::size_t row_index = 0;
                 row_index < groups[group_index].rows.size(); ++row_index) {
                PropertyRowSpec& row = groups[group_index].rows[row_index];
                RowState state;
                state.group_index = group_index;
                state.row_index = row_index;
                state.committed_value = row.value;
                // Read-only and custom rows have no built-in editor.
                if (row.editor == PropertyEditorKind::text) {
                    std::shared_ptr<gui_forms::TextBox> editor = make_control<TextBox>(
                        StableId(row.stable_id + ".editor"), row.value);
                    (*editor).font = FontSpec{FontRole::content, 10.0, 400, false};
                    (*editor).accessible_name = row.name;
                    (*editor).accessible_description = row.description;
                    (*editor).enabled = row.enabled;
                    state.editor = editor;
                    owner.add_child(editor);
                } else if (row.editor == PropertyEditorKind::choice) {
                    std::shared_ptr<gui_forms::ComboBox> editor = make_control<ComboBox>(
                        StableId(row.stable_id + ".editor"));
                    (*editor).items = row.choices;
                    const std::vector<std::string>::iterator selected =
                        std::find(row.choices.begin(),
                                                    row.choices.end(), row.value);
                    if (selected != row.choices.end()) {
                        (*editor).selected_index = stxlib::Optional<std::size_t>::of(static_cast<std::size_t>(
                            std::distance(row.choices.begin(), selected)));
                    }
                    (*editor).font = FontSpec{FontRole::content, 10.0, 400, false};
                    (*editor).accessible_name = row.name;
                    (*editor).accessible_description = row.description;
                    (*editor).enabled = row.enabled;
                    state.editor = editor;
                    owner.add_child(editor);
                } else if (row.editor == PropertyEditorKind::boolean) {
                    const bool checked = as_type(BindingValue{row.value}, types::boolean).value_or(false);
                    std::shared_ptr<gui_forms::CheckBox> editor = make_control<BooleanEditor>(
                        StableId(row.stable_id + ".editor"),
                        checked ? "True" : "False");
                    (*editor).checked = checked;
                    (*editor).font = {FontRole::content, 10.0, 400, false};
                    (*editor).accessible_name = row.name;
                    (*editor).accessible_description = row.description;
                    (*editor).enabled = row.enabled;
                    state.editor = editor;
                    owner.add_child(editor);
                }
                // The row's node holds the editor's and names it
                // (semantic_virtual_parent_of).
                if (state.editor) {
                    (*state.editor).set_semantic_labelled_by(row.stable_id);
                }
                if (row.resettable) {
                    std::shared_ptr<gui_forms::Button> reset = make_control<Button>(
                        StableId(row.stable_id + ".reset"), "Reset");
                    (*reset).font = {FontRole::control, 8.5, 600, false};
                    (*reset).enabled = row.enabled && row.reset_enabled;
                    (*reset).accessible_name = "Reset " + row.name;
                    (*reset).accessible_description = "Restore " + row.name + " to its declared default";
                    state.reset_button = reset;
                    owner.add_child(reset);
                }
                apply_editor_font(state.editor);
                apply_editor_font(state.reset_button);
                rows.push_back(std::move(state));
                connect_row(rows.back());
            }
        }
    }

    void connect_row(RowState& state) {
        const std::string row_id = spec(state).stable_id;
        if (const std::shared_ptr<gui_forms::TextBox> text = std::dynamic_pointer_cast<TextBox>(state.editor)) {
            // Enter commits the row (TextCommitted) and Escape reverts it
            // (TextCancelled); neither goes further.
            (*text).accepts_enter = true;
            (*text).accepts_escape = true;
            state.value_subscription = (*text).text_changed().subscribe(
                owner, TextValueChanged{this, row_id});
            state.commit_subscription = (*text).committed().subscribe(
                owner, TextCommitted{this, row_id});
            state.cancel_subscription = (*text).cancelled().subscribe(
                owner, TextCancelled{this, row_id});
        } else if (const std::shared_ptr<gui_forms::ComboBox> choice =
                       std::dynamic_pointer_cast<ComboBox>(state.editor)) {
            state.value_subscription = (*choice).selected_index_changed().subscribe(
                owner, ChoiceChanged{
                    this, row_id, std::weak_ptr<ComboBox>(choice)});
        } else if (const std::shared_ptr<gui_forms::CheckBox> check =
                       std::dynamic_pointer_cast<CheckBox>(state.editor)) {
            state.value_subscription = (*check).checked_changed().subscribe(
                owner, CheckChanged{
                    this, row_id, std::weak_ptr<CheckBox>(check)});
        }
        if (state.editor) {
            state.focus_subscription = (*state.editor).focus_observed().subscribe(
                owner, EnsureVisible{this, row_id});
        }
        if (state.reset_button) {
            state.reset_subscription = (*state.reset_button).clicked().subscribe(
                owner, ResetClicked{this, row_id});
            state.reset_focus_subscription =
                (*state.reset_button).focus_observed().subscribe(
                owner, EnsureVisible{this, row_id});
        }
    }

    void recompute_geometry() {
        const double width = std::max(0.0, owner.committed_arranged_bounds().width);
        const double viewport = std::max(0.0, owner.committed_arranged_bounds().height);
        const double s = scale();
        const double line = line_height();
        const double row_extra = std::max(row_height, line + 10.0) - property_row_height;
        const double stacked_extra = std::max(21.0, line + 6.0) - 21.0;
        const double padding = property_padding * s;
        const double gap = property_gap * s;
        // Whether the rows stack reads the authored column; the column the
        // names get beside the values is measured.
        const bool stacked = width < std::max(230.0 * s, label_width * s + 116.0 * s);
        const double scaled_label_width = label_column(width);
        const double validation_height = std::max(property_validation_height, line + 4.0) * s;
        double y{header_height};
        for (std::size_t group_index = 0; group_index < groups.size(); ++group_index) {
            y += group_extent();
            if (!groups[group_index].expanded) {
                continue;
            }
            for (RowState& state : rows) {
                if (state.group_index != group_index) {
                    continue;
                }
                const PropertyRowSpec& row = spec(state);
                if (!row_visible(state)) {
                    state.row_bounds = {};
                    state.name_bounds = {};
                    state.value_bounds = {};
                    state.reset_bounds = {};
                    state.validation_bounds = {};
                    continue;
                }
                const bool editable = row.editor != PropertyEditorKind::read_only;
                const bool interactive = editable || row.resettable;
                double height = ((interactive ? property_editor_height
                                              : property_row_height) + row_extra) * s;
                if (stacked) {
                    height += ((interactive ? 21.0 : 13.0) + stacked_extra) * s;
                }
                if (!row.validation_message.empty()) {
                    height += validation_height;
                }
                state.row_bounds = {0.0, y, width, height};
                const double indent = static_cast<double>(row.depth) * 15.0 * s +
                    (row.expandable ? 14.0 * s : 0.0);
                const double reset_width = row.resettable ? 48.0 * s : 0.0;
                const double reset_gap = row.resettable ? 5.0 * s : 0.0;
                if (stacked) {
                    state.name_bounds = {padding + indent, y + 3.0 * s,
                                         std::max(0.0, width - padding * 2.0 -
                                                           indent),
                                         (18.0 + stacked_extra) * s};
                    state.value_bounds = {padding, y + (21.0 + stacked_extra) * s,
                        std::max(0.0, width - padding * 2.0 - reset_width -
                                          reset_gap),
                        ((interactive ? 28.0 : 19.0) + row_extra) * s};
                } else {
                    state.name_bounds = {padding + indent, y + 5.0 * s,
                                         std::max(0.0, scaled_label_width - indent),
                                         (21.0 + row_extra) * s};
                    state.value_bounds = {
                        padding + scaled_label_width + gap, y + 3.0 * s,
                        std::max(0.0, width - padding * 2.0 -
                                          scaled_label_width - gap - reset_width -
                                          reset_gap),
                        ((interactive ? 28.0 : 22.0) + row_extra) * s};
                }
                state.reset_bounds = row.resettable
                    ? Rect{std::max(padding, width - padding - reset_width),
                           state.value_bounds.y, reset_width,
                           state.value_bounds.height}
                    : Rect{};
                state.validation_bounds = {
                    state.value_bounds.x,
                    y + height - validation_height,
                    state.value_bounds.width, validation_height};
                y += height;
            }
        }
        content_height = y;
        scroll_offset = std::clamp(scroll_offset, 0.0,
            std::max(0.0, content_height - viewport));
    }

    void arrange_editors() {
        settle_selection();
        apply_tab_stops();
        if (header && (*header).parent().get() == &owner) {
            owner.set_child_layout(header,
                {0.0, -scroll_offset,
                 std::max(0.0, owner.committed_arranged_bounds().width),
                 header_height});
        }
        // Each `visible` write raises its change event, whose handler may
        // replace the rows or dispose the list (audit M7): the placements
        // are taken from the rows first, holding their controls, and the
        // writes walk that list, stopping when the list is disposed.
        stx::Vector<EditorPlacement> placements{};
        placements.reserve_or_throw(rows.size());
        for (const RowState& state : rows) {
            if (state.group_index >= groups.size() ||
                state.row_index >= groups[state.group_index].rows.size()) {
                continue;
            }
            EditorPlacement placement{};
            placement.visible = groups[state.group_index].expanded && row_visible(state);
            placement.editor = state.editor;
            placement.reset_button = state.reset_button;
            placement.editor_bounds = {state.value_bounds.x, state.value_bounds.y - scroll_offset,
                                       state.value_bounds.width, state.value_bounds.height};
            placement.reset_bounds = {state.reset_bounds.x, state.reset_bounds.y - scroll_offset,
                                      state.reset_bounds.width, state.reset_bounds.height};
            placements.append_or_throw(std::move(placement));
        }
        const Control::Ptr pinned = owner.weak_from_this().lock();
        for (const EditorPlacement& placement : placements.view()) {
            if (placement.editor) {
                (*placement.editor).visible = placement.visible;
            }
            if (!owner.is_alive()) {
                return;
            }
            if (placement.reset_button) {
                (*placement.reset_button).visible = placement.visible;
            }
            if (!owner.is_alive()) {
                return;
            }
            if (placement.visible && placement.editor && (*placement.editor).parent().get() == &owner) {
                owner.set_child_layout(placement.editor, placement.editor_bounds);
            }
            if (placement.visible && placement.reset_button && (*placement.reset_button).parent().get() == &owner) {
                owner.set_child_layout(placement.reset_button, placement.reset_bounds);
            }
        }
    }

    // One row's editor placement, taken before the writes (arrange_editors).
    struct EditorPlacement final {
        Control::Ptr editor;
        Control::Ptr reset_button;
        bool visible{};
        Rect editor_bounds{};
        Rect reset_bounds{};
    };

    void ensure_visible(std::string_view row_id) {
        RowState* row = find_row(row_id);
        if (row == nullptr) {
            return;
        }
        const double viewport = owner.committed_arranged_bounds().height;
        if ((*row).row_bounds.y < scroll_offset) {
            scroll_offset = (*row).row_bounds.y;
        } else if ((*row).row_bounds.y + (*row).row_bounds.height >
                   scroll_offset + viewport) {
            scroll_offset = (*row).row_bounds.y + (*row).row_bounds.height - viewport;
        }
        scroll_offset = std::clamp(scroll_offset, 0.0,
            std::max(0.0, content_height - viewport));
        arrange_editors();
        owner.invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
    }

    // The Windows Forms PropertyGrid keyboard model: the row list is one
    // Tab stop; Up, Down, Home, End and the page keys move the selected
    // row; Tab from the list enters the selected row's editor, then its
    // reset button, and the next Tab leaves the list. Only the selected
    // row's controls are in the tab order.
    std::string selected_row;

    [[nodiscard]] bool navigable(const RowState& state) const noexcept {
        const bool shown = state.group_index < groups.size() && groups[state.group_index].expanded &&
                           row_visible(state);
        return shown;
    }

    [[nodiscard]] std::optional<std::size_t> selected_position() const noexcept {
        for (std::size_t index = 0U; index < rows.size(); ++index) {
            if (spec(rows[index]).stable_id == selected_row && navigable(rows[index])) {
                return index;
            }
        }
        return std::nullopt;
    }

    // A selection that names no shown row moves to the first shown row.
    void settle_selection() {
        if (selected_position().has_value()) {
            return;
        }
        selected_row.clear();
        for (const RowState& state : rows) {
            if (navigable(state)) {
                selected_row = spec(state).stable_id;
                return;
            }
        }
    }

    // Takes `control`'s subtree's Tab stops out of the tab order into
    // `withheld`.
    // recursion-bound: maximum_control_tree_depth; about 64 bytes per level
    static void withhold_stops(Control& control, std::vector<Control::WeakPtr>& withheld) {
        if (control.focusable.read() && control.tab_stop.read()) {
            control.tab_stop = false;
            withheld.push_back(control.weak_from_this());
        }
        const Control::ChildView children = control.children();
        const std::vector<Control::Ptr> held(children.begin(), children.end());
        for (const Control::Ptr& child : held) {
            withhold_stops(*child, withheld);
        }
    }

    void apply_tab_stops() {
        for (RowState& state : rows) {
            const bool selected = spec(state).stable_id == selected_row;
            if (selected) {
                for (const Control::WeakPtr& weak : state.withheld) {
                    const Control::Ptr control = weak.lock();
                    if (control && (*control).is_alive()) {
                        (*control).tab_stop = true;
                    }
                }
                state.withheld.clear();
                continue;
            }
            if (state.editor) {
                withhold_stops(*state.editor, state.withheld);
            }
            if (state.reset_button) {
                withhold_stops(*state.reset_button, state.withheld);
            }
        }
    }

    // Selects `row_id`'s row and puts its controls in the tab order.
    void select_row(std::string_view row_id) {
        if (selected_row == row_id) {
            return;
        }
        selected_row = std::string(row_id);
        apply_tab_stops();
        owner.invalidate(Dirty::paint | Dirty::semantics);
    }

    // Moves the selection `steps` shown rows (negative: up), or to the
    // first or last, and scrolls it wholly into view; false when it stays.
    // A focused editor of the row left gives the focus to the list, which
    // keeps the keys.
    bool move_selection(std::ptrdiff_t steps, bool to_first, bool to_last) {
        std::vector<std::size_t> shown{};
        for (std::size_t index = 0U; index < rows.size(); ++index) {
            if (navigable(rows[index])) {
                shown.push_back(index);
            }
        }
        if (shown.empty()) {
            return false;
        }
        const std::optional<std::size_t> current = selected_position();
        std::ptrdiff_t at = 0;
        if (current.has_value()) {
            at = std::find(shown.begin(), shown.end(), *current) - shown.begin();
        }
        const std::ptrdiff_t last = static_cast<std::ptrdiff_t>(shown.size()) - 1;
        std::ptrdiff_t next = std::clamp(at + steps, std::ptrdiff_t{0}, last);
        if (to_first) {
            next = 0;
        }
        if (to_last) {
            next = last;
        }
        const std::string id = spec(rows[shown[static_cast<std::size_t>(next)]]).stable_id;
        // A key that moves nothing (Down on the last row) is left
        // unhandled, for an ancestor and for KeyboardNavigation's walkers.
        const bool moved = id != selected_row;
        select_row(id);
        ensure_visible(id);
        return moved;
    }

    // The number of shown rows a page key moves: the rows the viewport holds.
    [[nodiscard]] std::ptrdiff_t page_rows() const noexcept {
        const double viewport = owner.committed_arranged_bounds().height;
        const std::optional<std::size_t> current = selected_position();
        const double row = current.has_value() ? std::max(1.0, rows[*current].row_bounds.height) : 1.0;
        const std::ptrdiff_t count = static_cast<std::ptrdiff_t>(std::max(1.0, std::floor(viewport / row)));
        return count;
    }

    std::optional<std::size_t> group_at(Point absolute) const {
        const Rect bounds = owner.absolute_bounds();
        if (!bounds.contains(absolute)) {
            return {};
        }
        const Point pointer = owner.point_from_window(absolute);
        const Point content{pointer.x, pointer.y + scroll_offset};
        const double group_height = group_extent();
        const bool slop = hit_slop();
        double y{header_height};
        for (std::size_t group_index = 0; group_index < groups.size(); ++group_index) {
            if (content.y >= y && content.y < y + group_height) {
                if (!group_toggle_area(y, bounds.width, slop).contains(content)) {
                    return {};
                }
                return group_index;
            }
            y += group_height;
            if (!groups[group_index].expanded) {
                continue;
            }
            for (const RowState& state : rows) {
                if (state.group_index == group_index) {
                    y += state.row_bounds.height;
                }
            }
        }
        return {};
    }

    RowState* disclosure_at(Point absolute) noexcept {
        const stxlib::Optional<Rect> bounds = owner.hit_absolute_bounds();
        if (bounds.absent() || !(*bounds.value()).contains(absolute)) {
            return nullptr;
        }
        const stxlib::Optional<Point> mapped = owner.hit_point_from_window(absolute);
        if (mapped.absent()) {
            return nullptr;
        }
        const Point pointer = (*mapped.value());
        const Point local{pointer.x, pointer.y + scroll_offset};
        const bool slop = hit_slop();
        for (RowState& state : rows) {
            const PropertyRowSpec& row = spec(state);
            if (!groups[state.group_index].expanded || !row_visible(state) ||
                !row.expandable || !state.row_bounds.contains(local)) {
                continue;
            }
            if (row_disclosure_area(state, slop).contains(local)) {
                return &state;
            }
        }
        return nullptr;
    }

    PropertyList& owner;
    GroupList groups;
    RowList rows;
    Control::Ptr header;
    double header_height{};
    double label_width{76.0};
    FontSpec font{FontRole::content, 9.5, 400, false};
    double row_height{property_row_height};
    bool font_overridden{};
    double scroll_offset{};
    double content_height{};
    bool synchronizing{};
};

PropertyList::PropertyList(StableId stable_id)
    : Panel(std::move(stable_id)), impl_(std::make_unique<Impl>(*this)) {
    // The theme's panel ground, resolved per colour scheme (no colour
    // written here, which would fix a light grey in every scheme).
    border_style = BorderStyle::none;
    focusable = true;
    set_paint_plane(PaintPlane::control);
    paint_declared_parts(typeid(PropertyList));
    set_publishes_item_tool_tips(true);
}

PropertyList::~PropertyList() = default;

std::span<const PropertyGroupSpec> PropertyList::groups() const& noexcept {
    return (*impl_).groups;
}

void PropertyList::set_groups(std::vector<PropertyGroupSpec> groups) {
    require_mutable();
    std::unordered_set<std::string> identities;
    for (const gui_forms::PropertyGroupSpec& group : groups) {
        require_property_text(group.stable_id, "group ID");
        require_property_text(group.title, "group title");
        if (!valid_stable_id(group.stable_id) || group.title.empty() ||
            !identities.insert(group.stable_id).second) {
            throw std::invalid_argument(
                "PropertyList groups require unique identities following the StableId segment rule and titles");
        }
        std::unordered_map<std::string, const PropertyRowSpec*> prior_rows;
        for (const gui_forms::PropertyRowSpec& row : group.rows) {
            require_property_text(row.stable_id, "row ID");
            require_property_text(row.name, "row name");
            require_property_text(row.value, "row value");
            require_property_text(row.description, "row description");
            require_property_text(row.validation_message, "validation message");
            if (!valid_stable_id(row.stable_id) || row.name.empty() ||
                !identities.insert(row.stable_id).second) {
                throw std::invalid_argument(
                    "PropertyList rows require unique identities following the StableId segment rule and names");
            }
            if (row.depth > 8U ||
                (row.expanded && !row.expandable) ||
                (row.reset_enabled && !row.resettable)) {
                throw std::invalid_argument(
                    "PropertyList row hierarchy/reset state is inconsistent");
            }
            if (row.parent_id.empty()) {
                if (row.depth != 0U) {
                    throw std::invalid_argument(
                        "PropertyList root rows must have depth zero");
                }
            } else {
                const std::unordered_map<
                    std::string, const PropertyRowSpec*>::iterator parent =
                    prior_rows.find(row.parent_id);
                if (parent == prior_rows.end() ||
                    !(*(*parent).second).expandable ||
                    row.depth != (*(*parent).second).depth + 1U) {
                    throw std::invalid_argument(
                        "PropertyList child rows require an earlier expandable parent at the preceding depth");
                }
            }
            if (row.editor == PropertyEditorKind::choice && row.choices.empty()) {
                throw std::invalid_argument(
                    "PropertyList choice rows require at least one choice");
            }
            for (const std::string& choice : row.choices) {
                require_property_text(choice, "choice");
            }
            if (row.editor == PropertyEditorKind::choice && !row.value.empty() &&
                std::find(row.choices.begin(), row.choices.end(), row.value) ==
                    row.choices.end()) {
                throw std::invalid_argument(
                    "PropertyList choice value must be empty or one declared choice");
            }
            if (row.editor == PropertyEditorKind::boolean &&
                !as_type(BindingValue{row.value}, types::boolean).has_value()) {
                throw std::invalid_argument(
                    "PropertyList Boolean value must be True, False, 1, or 0");
            }
            prior_rows.emplace(row.stable_id, &row);
        }
    }
    // The old editors go while the old groups stand (state hunt N1); then
    // the groups and their editors change together (C36): a refused editor
    // brings back the groups before, with fresh editors, and the refusal
    // leaves. Should that be refused too, the list is left empty.
    (*impl_).clear_editors();
    Impl::GroupList previous = std::move((*impl_).groups);
    (*impl_).groups = to_library(std::move(groups));
    (*impl_).scroll_offset = 0.0;
    try {
        (*impl_).rebuild_editors();
    } catch (...) {
        (*impl_).groups = std::move(previous);
        try {
            (*impl_).rebuild_editors();
        } catch (...) {
            (*impl_).groups.clear();
        }
        (*impl_).recompute_geometry();
        try {
            invalidate(Dirty::measure | Dirty::layout | Dirty::paint | Dirty::hit_test | Dirty::semantics);
        } catch (...) {
        }
        throw;
    }
    (*impl_).recompute_geometry();
    invalidate(Dirty::measure | Dirty::layout | Dirty::paint | Dirty::hit_test |
               Dirty::semantics);
}

bool PropertyList::set_value(std::string_view row_id, std::string value) {
    require_mutable();
    require_property_text(value, "row value");
    Impl::RowState* row = (*impl_).find_row(row_id);
    if (row == nullptr) {
        return false;
    }
    PropertyRowSpec& model = (*impl_).spec(*row);
    if (model.editor == PropertyEditorKind::choice && !value.empty() &&
        std::find(model.choices.begin(), model.choices.end(), value) ==
            model.choices.end()) {
        throw std::invalid_argument(
            "PropertyList choice value must be empty or one declared choice");
    }
    if (model.editor == PropertyEditorKind::boolean &&
        !as_type(BindingValue{value}, types::boolean).has_value()) {
        throw std::invalid_argument(
            "PropertyList Boolean value must be True, False, 1, or 0");
    }
    if (model.value == value && (*row).committed_value == value) {
        return true;
    }
    (*impl_).synchronizing = true;
    model.value = value;
    (*row).committed_value = value;
    if (const std::shared_ptr<gui_forms::TextBox> text = std::dynamic_pointer_cast<TextBox>((*row).editor)) {
        (*text).text = value;
    } else if (const std::shared_ptr<gui_forms::ComboBox> choice = std::dynamic_pointer_cast<ComboBox>((*row).editor)) {
        const std::vector<std::string>::iterator found =
            std::find(model.choices.begin(), model.choices.end(), value);
        (*choice).selected_index = found == model.choices.end()
            ? stxlib::Optional<std::size_t>::none()
            : stxlib::Optional<std::size_t>::of(static_cast<std::size_t>(
                std::distance(model.choices.begin(), found)));
    } else if (const std::shared_ptr<gui_forms::CheckBox> check =
                   std::dynamic_pointer_cast<CheckBox>((*row).editor)) {
        const bool checked = as_type(BindingValue{value}, types::boolean).value_or(false);
        (*check).checked = checked;
        (*check).text = checked ? "True" : "False";
    }
    (*impl_).synchronizing = false;
    invalidate(Dirty::paint | Dirty::semantics);
    return true;
}

bool PropertyList::set_description(std::string_view row_id,
                                   std::string description) {
    require_mutable();
    require_property_text(description, "row description");
    Impl::RowState* row = (*impl_).find_row(row_id);
    if (row == nullptr) {
        return false;
    }
    PropertyRowSpec& model = (*impl_).spec(*row);
    if (model.description == description) {
        return true;
    }
    model.description = std::move(description);
    if ((*row).editor) {
        std::string accessible = model.description;
        if (!model.validation_message.empty()) {
            if (!accessible.empty()) {
                accessible += " · ";
            }
            accessible += "Error: " + model.validation_message;
        }
        (*(*row).editor).accessible_description = std::move(accessible);
    }
    invalidate(Dirty::paint | Dirty::semantics | Dirty::accessibility);
    return true;
}

bool PropertyList::set_validation(std::string_view row_id, std::string message) {
    require_mutable();
    require_property_text(message, "validation message");
    Impl::RowState* row = (*impl_).find_row(row_id);
    if (row == nullptr) {
        return false;
    }
    PropertyRowSpec& model = (*impl_).spec(*row);
    if (model.validation_message == message) {
        return true;
    }
    model.validation_message = std::move(message);
    if ((*row).editor) {
        std::string description = model.description;
        if (!model.validation_message.empty()) {
            if (!description.empty()) {
                description += " · ";
            }
            description += "Error: " + model.validation_message;
        }
        (*(*row).editor).accessible_description = std::move(description);
    }
    (*impl_).recompute_geometry();
    (*impl_).arrange_editors();
    invalidate(Dirty::measure | Dirty::layout | Dirty::paint | Dirty::hit_test |
               Dirty::semantics);
    return true;
}

bool PropertyList::set_reset_enabled(std::string_view row_id, bool enabled) {
    require_mutable();
    Impl::RowState* row = (*impl_).find_row(row_id);
    if ((row == nullptr) || !(*impl_).spec(*row).resettable || !(*row).reset_button) {
        return false;
    }
    PropertyRowSpec& model = (*impl_).spec(*row);
    if (model.reset_enabled == enabled) {
        return true;
    }
    model.reset_enabled = enabled;
    (*(*row).reset_button).enabled = model.enabled && enabled;
    invalidate(Dirty::paint | Dirty::semantics | Dirty::accessibility);
    return true;
}

bool PropertyList::set_group_expanded(std::string_view id, bool expanded) {
    require_mutable();
    Impl::GroupList::iterator found = (*impl_).groups.begin();
    while (found != (*impl_).groups.end() && (*found).stable_id != id) {
        ++found;
    }
    if (found == (*impl_).groups.end()) {
        return false;
    }
    if ((*found).expanded == expanded) {
        return true;
    }
    (*found).expanded = expanded;
    // The editors' visibility writes run application handlers that may
    // replace the rows or dispose the list (audit 2026-12-20 Q32-001): the
    // identity is copied first, and the list is reached through the token.
    const std::string group_id = (*found).stable_id;
    const detail::Survival<PropertyList> self = detail::survival_of(*this);
    (*impl_).recompute_geometry();
    (*impl_).arrange_editors();
    if (!self.survived()) {
        return true;
    }
    invalidate(Dirty::measure | Dirty::layout | Dirty::paint | Dirty::hit_test |
               Dirty::semantics);
    PropertyList* const reached = self.reach();
    if (reached == nullptr) {
        return true;
    }
    (*reached).publish_change((*reached).group_changed_, PropertyGroupChange{group_id, expanded});
    return true;
}

bool PropertyList::set_row_expanded(std::string_view id, bool expanded) {
    require_mutable();
    Impl::RowState* row = (*impl_).find_row(id);
    if ((row == nullptr) || !(*impl_).spec(*row).expandable) {
        return false;
    }
    PropertyRowSpec& model = (*impl_).spec(*row);
    if (model.expanded == expanded) {
        return true;
    }
    model.expanded = expanded;
    // The editors' visibility writes run application handlers that may
    // replace the rows or dispose the list (audit 2026-12-20 Q32-001): the
    // identity is copied first, and the list is reached through the token.
    const std::string row_id = model.stable_id;
    const detail::Survival<PropertyList> self = detail::survival_of(*this);
    (*impl_).recompute_geometry();
    (*impl_).arrange_editors();
    if (!self.survived()) {
        return true;
    }
    invalidate(Dirty::measure | Dirty::layout | Dirty::paint | Dirty::hit_test |
               Dirty::semantics);
    PropertyList* const reached = self.reach();
    if (reached == nullptr) {
        return true;
    }
    (*reached).publish_change((*reached).row_expansion_changed_, PropertyRowExpansionChange{row_id, expanded});
    return true;
}

stxlib::Optional<bool> PropertyList::row_expanded(std::string_view id) const {
    const Impl::RowState* row = (*impl_).find_row(id);
    return (row != nullptr) && (*impl_).spec(*row).expandable
        ? stxlib::Optional<bool>::of((*impl_).spec(*row).expanded)
        : stxlib::Optional<bool>::none();
}

stxlib::Optional<gui_forms::String> PropertyList::value(std::string_view id) const {
    const Impl::RowState* row = (*impl_).find_row(id);
    return (row != nullptr) ? stxlib::Optional<gui_forms::String>::of((*impl_).spec(*row).value)
               : stxlib::Optional<gui_forms::String>::none();
}

Control::Ptr PropertyList::editor(std::string_view id) const {
    const Impl::RowState* row = (*impl_).find_row(id);
    return (row != nullptr) ? (*row).editor : Control::Ptr{};
}

bool PropertyList::replace_editor(std::string_view id, Control::Ptr editor) {
    require_mutable();
    Impl::RowState* row = (*impl_).find_row(id);
    if (row == nullptr) {
        return false;
    }
    if (!editor || !(*editor).is_alive() || (*editor).parent() ||
        ((*editor).attached_window() != nullptr)) {
        throw std::invalid_argument(
            "PropertyList replacement editor must be an unattached live control");
    }
    PropertyRowSpec& model = (*impl_).spec(*row);
    if (!model.enabled) {
        (*editor).enabled = false;
    }
    if ((*editor).accessible_name.read().empty()) {
        (*editor).accessible_name = model.name;
    }
    if ((*editor).accessible_description.read().empty()) {
        (*editor).accessible_description = model.description;
    }
    (*editor).set_semantic_labelled_by(model.stable_id);

    // Attach first so an identity/lifecycle failure leaves the existing editor
    // and its subscriptions intact.
    (*impl_).apply_editor_font(editor);
    add_child(editor);
    Control::Ptr previous = (*row).editor;
    (*row).value_subscription.disconnect();
    (*row).commit_subscription.disconnect();
    (*row).cancel_subscription.disconnect();
    (*row).focus_subscription.disconnect();
    (*row).withheld.clear();
    (*row).editor = editor;
    model.editor = PropertyEditorKind::custom;
    (*row).focus_subscription = (*editor).focus_observed().subscribe(
        *this, Impl::EnsureVisible{impl_.get(), std::string(id)});
    if (previous && (*previous).parent().get() == this) {
        Control::Ptr removed = remove_child((*previous).runtime_id());
        if (removed && (*removed).is_alive()) {
            (*removed).dispose();
        }
    }
    (*impl_).recompute_geometry();
    (*impl_).arrange_editors();
    invalidate(Dirty::measure | Dirty::layout | Dirty::paint | Dirty::hit_test |
               Dirty::semantics);
    return true;
}

std::shared_ptr<Button> PropertyList::reset_button(std::string_view id) const {
    const Impl::RowState* row = (*impl_).find_row(id);
    return (row != nullptr) ? (*row).reset_button : std::shared_ptr<Button>{};
}

void PropertyList::set_header_content(Control::Ptr content, double height) {
    require_mutable();
    if (!std::isfinite(height) || height < 0.0 || height > 4096.0 ||
        (!content && height != 0.0)) {
        throw std::invalid_argument(
            "PropertyList header requires content and a 0 through 4096 height");
    }
    if ((*impl_).header == content && (*impl_).header_height == height) {
        return;
    }
    // The same header at another height keeps its control; only the height
    // changes (A-gf-controls-09-F7).
    if ((*impl_).header == content) {
        (*impl_).header_height = height;
        (*impl_).recompute_geometry();
        (*impl_).arrange_editors();
        invalidate(Dirty::measure | Dirty::layout | Dirty::paint | Dirty::hit_test |
                   Dirty::semantics);
        return;
    }
    // The new header joins first (state hunt N6): a refused add changes
    // nothing, where before the list named a header that was not its
    // child and every later layout threw. Then the old one goes.
    if (content) {
        add_child(content);
    }
    if ((*impl_).header && (*(*impl_).header).parent().get() == this) {
        Control::Ptr previous = remove_child((*(*impl_).header).runtime_id());
        if (previous && (*previous).is_alive()) {
            (*previous).dispose();
        }
    }
    (*impl_).header = std::move(content);
    (*impl_).header_height = height;
    (*impl_).recompute_geometry();
    (*impl_).arrange_editors();
    invalidate(Dirty::measure | Dirty::layout | Dirty::paint | Dirty::hit_test |
               Dirty::semantics);
}

bool PropertyList::agrees_with_itself() const noexcept {
    // Each row stands for one row of the groups, in order, and its editor
    // and reset button are this list's children; the header is a child.
    std::size_t expected = 0U;
    for (const PropertyGroupSpec& group : (*impl_).groups) {
        expected += group.rows.size();
    }
    if ((*impl_).rows.size() != expected) {
        return false;
    }
    std::size_t position = 0U;
    for (std::size_t group_index = 0; group_index < (*impl_).groups.size(); ++group_index) {
        for (std::size_t row_index = 0; row_index < (*impl_).groups[group_index].rows.size(); ++row_index) {
            const Impl::RowState& state = (*impl_).rows[position];
            if (state.group_index != group_index || state.row_index != row_index) {
                return false;
            }
            if (state.editor && (*state.editor).parent().get() != this) {
                return false;
            }
            if (state.reset_button && (*state.reset_button).parent().get() != this) {
                return false;
            }
            ++position;
        }
    }
    return !(*impl_).header || (*(*impl_).header).parent().get() == this;
}

Control::Ptr PropertyList::header_content() const noexcept {
    return (*impl_).header;
}

double PropertyList::read_view(const decltype(header_height)&) const { return (*impl_).header_height; }

void PropertyList::write_view(const decltype(header_height)&, double incoming) {
    require_mutable();
    if (!std::isfinite(incoming) || incoming < 0.0 || incoming > 4096.0 ||
        (!(*impl_).header && incoming != 0.0)) {
        throw std::invalid_argument("PropertyList header height must be 0 through 4096");
    }
    if (same_value((*impl_).header_height, incoming)) {
        return;
    }
    (*impl_).header_height = incoming;
    (*impl_).recompute_geometry();
    (*impl_).arrange_editors();
    invalidate(Dirty::measure | Dirty::layout | Dirty::paint | Dirty::hit_test |
               Dirty::semantics);
}

double PropertyList::read_view(const decltype(label_width)&) const { return (*impl_).label_width; }

FontSpec PropertyList::read_view(const decltype(font)&) const { return (*impl_).font; }

void PropertyList::write_view(const decltype(font)&, FontSpec incoming) {
    require_mutable();
    if (!valid_font_spec(incoming)) {
        throw std::invalid_argument("PropertyList font specification is invalid");
    }
    set_font_from_code(true);
    if ((*impl_).font_overridden && same_value((*impl_).font, incoming)) {
        return;
    }
    (*impl_).font = incoming;
    (*impl_).font_overridden = true;
    for (const Impl::RowState& row : (*impl_).rows) {
        (*impl_).apply_editor_font(row.editor);
        (*impl_).apply_editor_font(row.reset_button);
    }
    (*impl_).recompute_geometry();
    (*impl_).arrange_editors();
    invalidate(Dirty::measure | Dirty::layout | Dirty::paint |
               Dirty::hit_test | Dirty::semantics);
    on_font_changed();
}

double PropertyList::read_view(const decltype(row_height)&) const { return (*impl_).row_height; }

void PropertyList::write_view(const decltype(row_height)&, double incoming) {
    require_mutable();
    if (!std::isfinite(incoming) || incoming <= 0.0 || incoming > 4096.0) {
        throw std::invalid_argument("PropertyList row height must be positive and at most 4096");
    }
    if (same_value((*impl_).row_height, incoming)) {
        return;
    }
    (*impl_).row_height = incoming;
    (*impl_).recompute_geometry();
    (*impl_).arrange_editors();
    invalidate(Dirty::measure | Dirty::layout | Dirty::paint |
               Dirty::hit_test | Dirty::semantics);
}

void PropertyList::write_view(const decltype(label_width)&, double incoming) {
    require_mutable();
    if (!std::isfinite(incoming) || incoming < 40.0 || incoming > 320.0) {
        throw std::invalid_argument("PropertyList label width must be 40 through 320");
    }
    if (same_value((*impl_).label_width, incoming)) {
        return;
    }
    (*impl_).label_width = incoming;
    (*impl_).recompute_geometry();
    (*impl_).arrange_editors();
    invalidate(Dirty::measure | Dirty::layout | Dirty::paint | Dirty::hit_test |
               Dirty::semantics);
}

double PropertyList::read_view(const decltype(scroll_offset)&) const { return (*impl_).scroll_offset; }

void PropertyList::write_view(const decltype(scroll_offset)&, double incoming) {
    require_mutable();
    if (!std::isfinite(incoming)) {
        throw std::invalid_argument("PropertyList scroll offset must be finite");
    }
    const double maximum = std::max(0.0, (*impl_).content_height -
                                          committed_arranged_bounds().height);
    const double next = std::clamp(incoming, 0.0, maximum);
    if (next == (*impl_).scroll_offset) {
        return;
    }
    (*impl_).scroll_offset = next;
    (*impl_).arrange_editors();
    // Rows keep no hover or press of their own: a scroll moves them and
    // changes none, so the rows specified before may be kept.
    invalidate(Dirty::hit_test | Dirty::semantics);
    mark_items_moved();
}

double PropertyList::content_height() const noexcept { return (*impl_).content_height; }

Size PropertyList::measure(Size available) {
    return {available.width, std::min(available.height,
        std::max((*impl_).group_extent(),
                 (*impl_).content_height))};
}

Size PropertyList::measure_intrinsic(const LayoutConstraint& constraint) {
    const Size measured = Panel::measure_intrinsic(constraint);
    const Size least = min_content_within(constraint, measured, Size{});
    return least;
}

void PropertyList::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    (*impl_).recompute_geometry();
    (*impl_).arrange_editors();
}

// The face, each group's header band, rule, expander and title, each row's
// expander, name, read-only value, validation message and separator rule,
// and the scroll thumb are parts the theme's engine draws. A disabled row's
// parts are disabled and a validation message is invalid. A background
// override supplies the face's ground (T4-1).
void PropertyList::on_paint(Painter& painter, Rect) {
    const PropertyList::Parts declared = parts();
    const Rect bounds{0.0, 0.0, committed_arranged_bounds().width,
                      committed_arranged_bounds().height};
    const double group_height = (*impl_).group_extent();
    FontSpec group_font = effective_font((*impl_).font_overridden
        ? (*impl_).font : FontSpec{FontRole::control, 8.5, 700, false, 0.24});
    group_font.weight = std::max<std::uint16_t>(group_font.weight, 700U);
    const FontSpec name_font = (*impl_).name_font();
    // A name wider than its column is shortened with an ellipsis (the
    // tooltip shows it whole); one buffer serves every row.
    std::string shown_name;
    const FontSpec value_font = text_font((*impl_).font);
    const FontSpec validation_font = effective_font((*impl_).font_overridden
        ? (*impl_).font : FontSpec{FontRole::content, 8.5, 600, false});
    // The control's states without hot, for the parts no declaration
    // carries (the group's rule, the overlay thumb).
    AnatomyStateSet states = anatomy_states();
    states.erase(AnatomyState::hot);
    PartPaint face;
    face.family = ControlVisualRole::panel;
    face.role = PartRole::face;
    face.bounds = declared.face.bounds;
    face.states = declared.face.drawn_state_set();
    if (has_background_override()) {
        face.authored_background.set(background());
    }
    face.key.set(PartKey{"face", {}, {}});
    paint_part(painter, *this, face);
    // The walk the item declaration makes (item_entries): each group header,
    // then its visible rows while the group is expanded. Every part is drawn
    // at the rectangle and in the states its declaration gives it.
    const std::vector<ItemEntry> entries = item_entries();
    for (std::size_t item = 0U; item < entries.size(); ++item) {
        const ItemEntry& entry = entries[item];
        const ItemParts parts_of_item = entry_parts(entry);
        const stxlib::Optional<std::size_t> item_index = stxlib::Optional<std::size_t>::of(item);
        if (entry.group) {
            const PropertyGroupSpec& group = (*impl_).groups[entry.group_index];
            const std::string_view group_id = group.stable_id;
            PartPaint header;
            header.family = ControlVisualRole::panel;
            header.role = PartRole::face;
            header.bounds = parts_of_item.group_header.drawn_bounds();
            header.states = parts_of_item.group_header.drawn_state_set();
            header.key.set(PartKey{"group_header", group_id, item_index});
            paint_part(painter, *this, header);
            // The rule under the header is no anatomy part: keyed outside
            // the anatomy.
            PartPaint rule;
            rule.family = ControlVisualRole::panel;
            rule.role = PartRole::divider;
            rule.bounds = {0.0, entry.group_y + group_height - 1.0, bounds.width, 1.0};
            rule.states = states;
            rule.key.set(PartKey{"group_rule", group_id, item_index});
            paint_part(painter, *this, rule);
            PartPaint group_expander;
            group_expander.family = ControlVisualRole::panel;
            group_expander.role = PartRole::disclosure;
            group_expander.mark = group.expanded ? PartMark::chevron_down : PartMark::chevron_right;
            group_expander.bounds = parts_of_item.group_expander.drawn_bounds();
            group_expander.states = parts_of_item.group_expander.drawn_state_set();
            group_expander.key.set(PartKey{"group_expander", group_id, item_index});
            paint_part(painter, *this, group_expander);
            if (!group.title.empty()) {
                PartPaint title;
                title.family = ControlVisualRole::panel;
                title.role = PartRole::caption;
                title.states = parts_of_item.group_title.drawn_state_set();
                title.text = lend_paint_text(group.title);
                title.font = group_font;
                title.bounds = parts_of_item.group_title.drawn_bounds();
                title.alignment = PartTextAlignment::start;
                title.orientation = TextOrientation::horizontal;
                title.key.set(PartKey{"group_title", group_id, item_index});
                paint_part(painter, *this, title);
            }
            continue;
        }
        const Impl::RowState& row_state = (*impl_).rows[entry.row_index];
        // The row is its piece: its band across the face (the routine opens
        // no clip; the control's bounds are the replay clip).
        const Rect row_band{0.0, row_state.row_bounds.y - (*impl_).scroll_offset, bounds.width,
                            row_state.row_bounds.height};
        PartItemScope scope(painter, *this, PartItemIdentity{entry.row_index, 0U}, row_band);
        if (scope.keep()) {
            continue;
        }
        const PropertyRowSpec& row = (*impl_).spec(row_state);
        const std::string_view row_id = row.stable_id;
        if (row_id == (*impl_).selected_row) {
            // The selected row: where Tab enters and the keys move from.
            PartPaint plate;
            plate.family = ControlVisualRole::selection;
            plate.role = PartRole::selection;
            plate.bounds = parts_of_item.property_row.drawn_bounds();
            plate.states = parts_of_item.property_row.drawn_state_set();
            plate.key.set(PartKey{"property_row", row_id, item_index});
            paint_part(painter, *this, plate);
        }
        if (row.expandable) {
            PartPaint row_expander;
            row_expander.family = ControlVisualRole::editor;
            row_expander.role = PartRole::disclosure;
            row_expander.mark = row.expanded ? PartMark::chevron_down : PartMark::chevron_right;
            row_expander.bounds = parts_of_item.row_expander.drawn_bounds();
            row_expander.states = parts_of_item.row_expander.drawn_state_set();
            row_expander.key.set(PartKey{"row_expander", row_id, item_index});
            paint_part(painter, *this, row_expander);
        }
        const double name_width = row_state.name_bounds.width;
        details_detail::elide_to_width(painter, row.name, name_font, name_width, shown_name);
        if (!shown_name.empty()) {
            PartPaint name_part;
            name_part.family = ControlVisualRole::editor;
            name_part.role = PartRole::label;
            name_part.states = parts_of_item.property_name.drawn_state_set();
            name_part.text = lend_paint_text(shown_name);
            name_part.font = name_font;
            name_part.bounds = parts_of_item.property_name.drawn_bounds();
            name_part.alignment = PartTextAlignment::start;
            name_part.orientation = TextOrientation::horizontal;
            name_part.key.set(PartKey{"property_name", row_id, item_index});
            paint_part(painter, *this, name_part);
        }
        if (row.editor == PropertyEditorKind::read_only && !row.value.empty()) {
            PartPaint value;
            value.family = ControlVisualRole::editor;
            value.role = PartRole::content;
            value.states = parts_of_item.property_value.drawn_state_set();
            value.text = lend_paint_text(row.value);
            value.font = value_font;
            value.bounds = parts_of_item.property_value.drawn_bounds();
            value.alignment = PartTextAlignment::start;
            value.orientation = TextOrientation::horizontal;
            value.key.set(PartKey{"property_value", row_id, item_index});
            paint_part(painter, *this, value);
        }
        if (!row.validation_message.empty()) {
            PartPaint message;
            message.family = ControlVisualRole::editor;
            message.role = PartRole::content;
            message.states = parts_of_item.validation.drawn_state_set();
            // PartPaint::text borrows: the line is held here, past the paint.
            const std::string line = "! " + row.validation_message;
            message.text = lend_paint_text(line);
            message.font = validation_font;
            message.bounds = parts_of_item.validation.drawn_bounds();
            message.alignment = PartTextAlignment::start;
            message.orientation = TextOrientation::horizontal;
            message.key.set(PartKey{"validation", row_id, item_index});
            paint_part(painter, *this, message);
        }
        PartPaint separator;
        separator.family = ControlVisualRole::editor;
        separator.role = PartRole::divider;
        separator.bounds = parts_of_item.row_divider.drawn_bounds();
        separator.states = parts_of_item.row_divider.drawn_state_set();
        separator.key.set(PartKey{"row_divider", row_id, item_index});
        paint_part(painter, *this, separator);
    }
    if ((*impl_).content_height > bounds.height && bounds.height > 12.0) {
        const double ratio = bounds.height / (*impl_).content_height;
        const double thumb_height = std::max(18.0, bounds.height * ratio);
        const double maximum = (*impl_).content_height - bounds.height;
        const double thumb_y = maximum <= 0.0 ? 0.0 :
            (bounds.height - thumb_height) * (*impl_).scroll_offset / maximum;
        PartPaint thumb;
        thumb.family = ControlVisualRole::panel;
        thumb.role = PartRole::thumb;
        thumb.bounds = {std::max(0.0, bounds.width - 4.0), thumb_y, 3.0, thumb_height};
        thumb.states = states;
        // Drawn inline over the face, no anatomy part: keyed outside the
        // anatomy.
        thumb.key.set(PartKey{"overlay_thumb", {}, {}});
        paint_part(painter, *this, thumb);
    }
}

void PropertyList::handle_pointer(PointerEvent& event) {
    if (event.action == PointerAction::wheel && event.wheel_delta.y != 0.0) {
        scroll_offset = ((*impl_).scroll_offset +
            (event.wheel_delta.y > 0.0 ? -54.0 : 54.0) *
                effective_text_scale());
        event.handled = true;
        return;
    }
    if (event.action == PointerAction::down &&
        event.button == PointerButton::primary) {
        if (Impl::RowState* row = (*impl_).disclosure_at(event.position)) {
            const PropertyRowSpec& model = (*impl_).spec(*row);
            static_cast<void>(set_row_expanded(model.stable_id,
                                               !model.expanded));
            event.handled = true;
            return;
        }
        const std::optional<std::size_t> group = (*impl_).group_at(event.position);
        if (group) {
            static_cast<void>(set_group_expanded(
                (*impl_).groups[*group].stable_id,
                !(*impl_).groups[*group].expanded));
            event.handled = true;
        }
    }
}

// The mouse raisers hand the target phase to handle_pointer, whose
// handling predates the raisers and reads the routed form.
void PropertyList::on_mouse_down(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_down(arguments);
}

void PropertyList::on_mouse_up(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_up(arguments);
}

void PropertyList::on_mouse_move(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_move(arguments);
}

void PropertyList::on_mouse_wheel(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_wheel(arguments);
}

// The list's own keys, while it holds the focus (an editor keeps its
// own): Up and Down move the selected row one, Page Up and Page Down by
// the rows the viewport holds, Home and End to the first and last; the
// selected row scrolls wholly into view (Impl::move_selection).
void PropertyList::handle_key(KeyEvent& event) {
    if (event.action != KeyAction::down || !focused_in_surface()) {
        return;
    }
    bool moved = false;
    if (event.physical_key == PhysicalKey::up) {
        moved = (*impl_).move_selection(-1, false, false);
    } else if (event.physical_key == PhysicalKey::down) {
        moved = (*impl_).move_selection(1, false, false);
    } else if (event.physical_key == PhysicalKey::home) {
        moved = (*impl_).move_selection(0, true, false);
    } else if (event.physical_key == PhysicalKey::end) {
        moved = (*impl_).move_selection(0, false, true);
    } else if (event.physical_key == PhysicalKey::page_up) {
        moved = (*impl_).move_selection(-(*impl_).page_rows(), false, false);
    } else if (event.physical_key == PhysicalKey::page_down) {
        moved = (*impl_).move_selection((*impl_).page_rows(), false, false);
    } else {
        return;
    }
    event.handled = moved;
}

// The key raisers raise the event first; an unhandled key reaches
// handle_key, whose handling predates the raisers and reads the routed
// form.
void PropertyList::on_key_down(KeyEventArgs& arguments) {
    Control::on_key_down(arguments);
    if (arguments.handled) {
        return;
    }
    KeyEvent event = key_event_of(arguments, KeyAction::down);
    handle_key(event);
    if (event.handled) {
        arguments.handled = true;
    }
}

// The selected row is the active descendant while the list holds the
// focus (semantic_virtual_children), and the band shows the focus.
void PropertyList::on_focus_changed(bool focused) {
    Control::on_focus_changed(focused);
    invalidate(Dirty::paint | Dirty::semantics);
}

bool PropertyList::content_scrolls() const noexcept { return true; }

SemanticDescriptor PropertyList::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::property_grid;
    descriptor.name = accessible_name.read().empty() ? "Properties" : accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.actions = {SemanticAction::focus};
    descriptor.exposed = true;
    descriptor.include_descendants = true;
    return descriptor;
}

std::vector<SemanticNode> PropertyList::semantic_virtual_children() const {
    std::vector<SemanticNode> nodes;
    const ScaleFrame local_frame = window_frame();
    const double width = arranged_bounds().width;
    const double group_height = (*impl_).group_extent();
    double y = (*impl_).header_height - (*impl_).scroll_offset;
    for (std::size_t group_index = 0;
         group_index < (*impl_).groups.size(); ++group_index) {
        const PropertyGroupSpec& group = (*impl_).groups[group_index];
        SemanticNode header;
        header.stable_id = group.stable_id;
        header.runtime_id = virtual_semantic_runtime_id(header.stable_id);
        header.role = SemanticRole::property_group;
        header.name = group.title;
        header.bounds = frame_to_outer(local_frame, Rect{0.0, y, width, group_height});
        header.states = SemanticState::visible | SemanticState::focusable |
                        SemanticState::enabled;
        if (group.expanded) {
            header.states |= SemanticState::expanded;
        }
        header.actions = {SemanticAction::focus,
            group.expanded ? SemanticAction::collapse : SemanticAction::expand};
        nodes.push_back(std::move(header));
        y += group_height;
        if (!group.expanded) {
            continue;
        }
        for (const Impl::RowState& row_state : (*impl_).rows) {
            if (row_state.group_index != group_index) {
                continue;
            }
            const PropertyRowSpec& row = (*impl_).spec(row_state);
            if (!(*impl_).row_visible(row_state)) {
                continue;
            }
            // Every shown row is a node holding its editor's and reset
            // button's (semantic_virtual_parent_of); the selected row is selected, and focused while the list holds
            // the focus: the list's active descendant, as ListView publishes
            // its focused item, so a selection move raises the hosts' focus
            // notification (UIA, AT-SPI, macOS) on the row moved to.
            {
                SemanticNode node;
                node.stable_id = row.stable_id;
                node.runtime_id = virtual_semantic_runtime_id(node.stable_id);
                node.role = SemanticRole::property_row;
                node.name = row.name;
                // An edited row's value is its editor's, a node below it.
                if (!row_state.editor) {
                    node.value = row.value;
                }
                node.description = row.validation_message.empty()
                    ? row.description : row.description + " · Error: " +
                                            row.validation_message;
                node.bounds = frame_to_outer(local_frame,
                    Rect{0.0, row_state.row_bounds.y - (*impl_).scroll_offset, width, row_state.row_bounds.height});
                node.states = SemanticState::visible | SemanticState::focusable;
                if (row.enabled) {
                    node.states |= SemanticState::enabled;
                }
                if (row.stable_id == (*impl_).selected_row) {
                    node.states |= SemanticState::selected;
                    if (focused_in_surface()) {
                        node.states |= SemanticState::focused;
                    }
                }
                node.actions = {SemanticAction::focus, SemanticAction::select};
                if (row.expandable) {
                    if (row.expanded) {
                        node.states |= SemanticState::expanded;
                    }
                    node.actions.push_back(row.expanded
                        ? SemanticAction::collapse : SemanticAction::expand);
                }
                nodes.push_back(std::move(node));
            }
            y += row_state.row_bounds.height;
        }
    }
    return nodes;
}

// A shown row's node holds its editor's and its reset button's, as a grid
// row holds its value cell: a reader meets each property once.
std::string PropertyList::semantic_virtual_parent_of(const Control& child) const {
    for (const Impl::RowState& row_state : (*impl_).rows) {
        const bool held = row_state.editor.get() == &child ||
                          static_cast<const Control*>(row_state.reset_button.get()) == &child;
        if (!held) {
            continue;
        }
        if (!(*impl_).navigable(row_state)) {
            return {};
        }
        return (*impl_).spec(row_state).stable_id;
    }
    return {};
}

// Focus inside a row's editor or reset button, by Tab or otherwise, and
// however deep (a custom editor's inner field): the row is selected and
// scrolled wholly into view (Windows Forms' ScrollControlIntoView), and the
// list answers for the reveal, so enclosing scrollers reveal the list.
bool PropertyList::reveal_focused_descendant(const Control& descendant) {
    for (const Impl::RowState& row_state : (*impl_).rows) {
        const bool in_editor = row_state.editor &&
                               (row_state.editor.get() == &descendant || (*row_state.editor).contains(descendant));
        const bool in_reset = row_state.reset_button &&
                              (static_cast<const Control*>(row_state.reset_button.get()) == &descendant ||
                               (*row_state.reset_button).contains(descendant));
        if (!in_editor && !in_reset) {
            continue;
        }
        if (!(*impl_).navigable(row_state)) {
            return true;
        }
        const std::string row_id = (*impl_).spec(row_state).stable_id;
        (*impl_).select_row(row_id);
        (*impl_).ensure_visible(row_id);
        return true;
    }
    return true;
}

KeyboardNavigation PropertyList::keyboard_navigation() const noexcept {
    return KeyboardNavigation{.model = KeyboardNavigationModel::selection, .axis = ArrowAxis::vertical};
}

std::vector<SemanticNode> PropertyList::tool_tip_items() const {
    std::vector<SemanticNode> nodes;
    const ScaleFrame local_frame = window_frame();
    for (std::size_t group_index = 0; group_index < (*impl_).groups.size(); ++group_index) {
        if (!(*impl_).groups[group_index].expanded) {
            continue;
        }
        for (const Impl::RowState& row_state : (*impl_).rows) {
            if (row_state.group_index != group_index || !(*impl_).row_visible(row_state)) {
                continue;
            }
            const PropertyRowSpec& row = (*impl_).spec(row_state);
            if ((*impl_).name_extent(row) <= row_state.name_bounds.width) {
                continue;
            }
            SemanticNode node;
            node.stable_id = row.stable_id + ".name";
            node.runtime_id = virtual_semantic_runtime_id(node.stable_id);
            node.role = SemanticRole::static_text;
            node.name = row.name;
            node.tool_tip = row.name;
            node.bounds = frame_to_outer(local_frame, Rect{row_state.name_bounds.x,
                                                           row_state.name_bounds.y - (*impl_).scroll_offset,
                                                           row_state.name_bounds.width, row_state.name_bounds.height});
            node.states = SemanticState::visible;
            if (row.enabled) {
                node.states |= SemanticState::enabled;
            }
            nodes.push_back(std::move(node));
        }
    }
    return nodes;
}

bool PropertyList::on_semantic_child_action(std::string_view id,
                                            SemanticAction action,
                                            std::string_view) {
    Impl::GroupList::iterator found = (*impl_).groups.begin();
    while (found != (*impl_).groups.end() && (*found).stable_id != id) {
        ++found;
    }
    if (found != (*impl_).groups.end()) {
        if (action == SemanticAction::focus) {
            if (window() != nullptr) {
                static_cast<void>((*window()).request_focus(shared_from_this()));
            }
            return true;
        }
        if (action == SemanticAction::expand ||
            action == SemanticAction::collapse) {
            return set_group_expanded(id, action == SemanticAction::expand);
        }
        return false;
    }
    const Impl::RowState* row = (*impl_).find_row(id);
    if ((row != nullptr) && (action == SemanticAction::focus || action == SemanticAction::select)) {
        if (!(*impl_).navigable(*row)) {
            return false;
        }
        const std::string row_id(id);
        const Control::Ptr lifetime = shared_from_this();
        if (action == SemanticAction::focus && window() != nullptr) {
            static_cast<void>((*window()).request_focus(lifetime));
        }
        if (!is_alive()) {
            return true;
        }
        // The focus handlers may have replaced the rows: looked up again.
        const Impl::RowState* current = (*impl_).find_row(row_id);
        if (current != nullptr && (*impl_).navigable(*current)) {
            (*impl_).select_row(row_id);
            (*impl_).ensure_visible(row_id);
        }
        return true;
    }
    if ((row != nullptr) && (*impl_).spec(*row).expandable &&
        (action == SemanticAction::expand ||
         action == SemanticAction::collapse)) {
        return set_row_expanded(id, action == SemanticAction::expand);
    }
    return false;
}

void PropertyList::on_dispose() noexcept {
    // Component::dispose marks the control disposing before entering this
    // callback. Control::on_dispose owns the disposal-safe child detach path.
    (*impl_).rows.clear();
    (*impl_).header.reset();
    Control::on_dispose();
}

namespace {

constexpr stx::Array<PartField<PropertyList::Parts>, 1> property_list_extra_part_fields{{
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &PropertyList::Parts::face},
}};

constexpr stx::Array<PartField<PropertyList::ItemParts>, 9> property_list_item_part_fields{{
    {.declaration = {.name = "group_header", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &PropertyList::ItemParts::group_header},
    {.declaration = {.name = "group_expander", .role = PartRole::disclosure, .composed_from = {}, .states = {}},
     .member = &PropertyList::ItemParts::group_expander},
    {.declaration = {.name = "group_title", .role = PartRole::caption, .composed_from = {}, .states = {}},
     .member = &PropertyList::ItemParts::group_title},
    {.declaration = {.name = "property_row", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &PropertyList::ItemParts::property_row},
    {.declaration = {.name = "property_name", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &PropertyList::ItemParts::property_name},
    {.declaration = {.name = "property_value", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &PropertyList::ItemParts::property_value},
    {.declaration = {.name = "row_expander", .role = PartRole::disclosure, .composed_from = {}, .states = {}},
     .member = &PropertyList::ItemParts::row_expander},
    {.declaration = {.name = "validation", .role = PartRole::validation, .composed_from = {}, .states = {}},
     .member = &PropertyList::ItemParts::validation},
    {.declaration = {.name = "row_divider", .role = PartRole::divider, .composed_from = {}, .states = {}},
     .member = &PropertyList::ItemParts::row_divider},
}};

constexpr stx::Array<StateField<PropertyList::ItemStates>, 5> property_list_item_state_fields{{
    {.state = AnatomyState::open, .member = &PropertyList::ItemStates::open},
    {.state = AnatomyState::closed, .member = &PropertyList::ItemStates::closed},
    {.state = AnatomyState::invalid, .member = &PropertyList::ItemStates::invalid},
    {.state = AnatomyState::read_only, .member = &PropertyList::ItemStates::read_only},
    {.state = AnatomyState::disabled, .member = &PropertyList::ItemStates::disabled},
}};

constexpr stx::Array<PartDeclaration, 9> property_list_item_parts =
    part_declarations(property_list_item_part_fields);
constexpr stx::Array<AnatomyState, 5> property_list_item_states =
    state_declarations(property_list_item_state_fields);
constexpr stx::Array<CustomStateDeclaration, 1> property_list_item_custom_states{{
    {.name = "group_header"},
}};
constexpr CustomStateIndex group_header_item_state{0U};

constexpr stx::Array<PartDeclaration, scrollable_detail::part_count + 1>
    property_list_parts = joined_declarations(scrollable_detail::parts,
                                         part_declarations(property_list_extra_part_fields));

constexpr stx::Array<ItemSystemDeclaration, 1> property_list_item_systems{{
    {.name = "item", .parts = property_list_item_parts, .states = property_list_item_states,
     .custom_states = property_list_item_custom_states},
}};

constexpr ControlAnatomy property_list_anatomy{
    .control_id = "property_list",
    .parts = property_list_parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = property_list_item_systems,
};

} // namespace

const ControlAnatomy& PropertyList::anatomy() const noexcept {
    return property_list_anatomy;
}

void PropertyList::publish_part_geometry(std::span<PartGeometry> geometry) const {
    Parts record;
    record.scrollable = scrollable_parts();

    record.face = PartGeometry::from_bounds(local_bounds());
    // The face is drawn in the control's states without hot.
    AnatomyStateSet face_states = anatomy_states();
    face_states.erase(AnatomyState::hot);
    record.face.drawn_states.set(face_states);
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), property_list_extra_part_fields, record, geometry);
}

PropertyList::Parts PropertyList::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(),
               record.scrollable);
    read_parts(anatomy(), property_list_extra_part_fields, published.parts(), record);
    return record;
}

std::size_t PropertyList::realized_item_count() const {
    return item_entries().size();
}

// The realized-item accessors read their entry with .at(), so an item past
// the realized ones is refused with std::out_of_range (A-gf-controls-09-F9).
std::string PropertyList::realized_item_stable_id(std::size_t item) const {
    const ItemEntry entry = item_entries().at(item);
    if (entry.group) {
        return (*impl_).groups[entry.group_index].stable_id;
    }
    return (*impl_).spec((*impl_).rows[entry.row_index]).stable_id;
}

void PropertyList::publish_realized_item_geometry(std::size_t item,
                                          std::span<PartGeometry> geometry) const {
    const ItemEntry entry = item_entries().at(item);
    const ItemParts record = entry_parts(entry);
    write_item_parts(anatomy().item_systems.front(), property_list_item_part_fields, record, geometry);
}

PropertyList::ItemParts PropertyList::entry_parts(const ItemEntry& entry) const {
    ItemParts record;

    // Group headers and property rows share one item anatomy; the parts of
    // the other kind are absent. Text is published as the slots on_paint
    // draws into; value editors are child controls. The drawn facts are
    // where and in which states on_paint draws each part: the control's
    // states without hot (a row's disabled with its row); the group band
    // uncut; the expanders as squares of 10 units centred where their
    // glyphs sat, open when expanded; each text in its line box on its
    // baseline (the name as shortened to its column); the row's rule one
    // unit above the row's bottom.
    const Rect bounds = local_bounds();
    AnatomyStateSet states = anatomy_states();
    states.erase(AnatomyState::hot);
    const double s = effective_text_scale();
    if (entry.group) {
        const double group_height = (*impl_).group_extent();
        const Rect band{0.0, entry.group_y, bounds.width, group_height};
        record.group_header = PartGeometry::from_bounds(Rect::intersection(band, bounds));
        record.group_expander = PartGeometry::from_bounds(Rect::intersection(
            {7.0 * s, entry.group_y, 13.0 * s, group_height}, bounds));
        record.group_title = PartGeometry::from_bounds(Rect::intersection(
            {22.0 * s, entry.group_y, std::max(0.0, bounds.width - 26.0 * s), group_height},
            bounds));
        const PropertyGroupSpec& group = (*impl_).groups[entry.group_index];
        record.group_header.drawn.set(band);
        record.group_header.drawn_states.set(states);
        record.group_expander.drawn.set((*impl_).group_expander_square(entry.group_y));
        AnatomyStateSet expander_states = states;
        if (group.expanded) {
            expander_states.insert(AnatomyState::open);
        }
        record.group_expander.drawn_states.set(expander_states);
        FontSpec group_font = effective_font((*impl_).font_overridden
            ? (*impl_).font : FontSpec{FontRole::control, 8.5, 700, false, 0.24});
        group_font.weight = std::max<std::uint16_t>(group_font.weight, 700U);
        const double group_baseline = entry.group_y + std::max(group_font.size, group_height * 0.5 +
                                                                   group_font.size * 0.35);
        const double title_width = std::max(0.0, bounds.width - 22.0 * s);
        const Size title_measured = resolve_text_layout_utf8(group.title, group_font).logical_size;
        const double title_height = std::max(title_measured.height, group_font.size * 1.2);
        const double title_ascent = std::max(group_font.size, title_height * 0.82);
        record.group_title.drawn.set(Rect{22.0 * s, group_baseline - title_ascent,
                                          std::max(title_width, title_measured.width), title_height});
        record.group_title.drawn_states.set(states);
    } else {
        const Impl::RowState& state = (*impl_).rows[entry.row_index];
        const PropertyRowSpec& row = (*impl_).spec(state);
        const double offset = (*impl_).scroll_offset;
        const Rect band{state.row_bounds.x, state.row_bounds.y - offset,
                        state.row_bounds.width, state.row_bounds.height};
        const Rect name{state.name_bounds.x, state.name_bounds.y - offset,
                        state.name_bounds.width, state.name_bounds.height};
        const Rect value{state.value_bounds.x, state.value_bounds.y - offset,
                         state.value_bounds.width, state.value_bounds.height};
        record.property_row = PartGeometry::from_bounds(Rect::intersection(band, bounds));
        record.property_name = PartGeometry::from_bounds(Rect::intersection(name, bounds));
        record.property_value = PartGeometry::from_bounds(Rect::intersection(value, bounds));
        if (row.expandable) {
            record.row_expander = PartGeometry::from_bounds(Rect::intersection(
                {std::max(2.0 * s, name.x - 13.0 * s), name.y, 11.0 * s, name.height}, bounds));
        }
        if (!row.validation_message.empty()) {
            const Rect validation{state.validation_bounds.x, state.validation_bounds.y - offset,
                                  state.validation_bounds.width, state.validation_bounds.height};
            record.validation = PartGeometry::from_bounds(Rect::intersection(validation, bounds));
        }
        // The one-unit rule along the row's bottom, inset by the padding.
        const double padding = property_padding * s;
        const Rect divider{padding, band.bottom() - 1.5,
                           std::max(0.0, bounds.width - padding * 2.0), 1.0};
        record.row_divider = PartGeometry::from_bounds(Rect::intersection(divider, bounds));

        AnatomyStateSet row_states = states;
        if (!row.enabled) {
            row_states.insert(AnatomyState::disabled);
        }
        // The selected row's band (on_paint draws it), selected; focused
        // while the list itself holds the focus.
        if (row.stable_id == (*impl_).selected_row) {
            AnatomyStateSet band_states = row_states;
            band_states.insert(AnatomyState::selected);
            if (focused_in_surface()) {
                band_states.insert(AnatomyState::focused);
            }
            record.property_row.drawn.set(band);
            record.property_row.drawn_states.set(band_states);
        }
        const FontSpec name_font = (*impl_).name_font();
        const double name_baseline = name.y + std::max(15.0 * s, name_font.size);
        if (row.expandable) {
            record.row_expander.drawn.set((*impl_).row_expander_square(name));
            AnatomyStateSet expander_states = row_states;
            if (row.expanded) {
                expander_states.insert(AnatomyState::open);
            }
            record.row_expander.drawn_states.set(expander_states);
        }
        // The name as the paint shortens it to its column.
        std::string shown_name;
        details_detail::elide_to_width(*this, row.name, name_font, name.width, shown_name);
        const Size name_measured = resolve_text_layout_utf8(shown_name, name_font).logical_size;
        const double name_height = std::max(name_measured.height, name_font.size * 1.2);
        const double name_ascent = std::max(name_font.size, name_height * 0.82);
        record.property_name.drawn.set(Rect{name.x, name_baseline - name_ascent,
                                            std::max(name.width, name_measured.width), name_height});
        record.property_name.drawn_states.set(row_states);
        if (row.editor == PropertyEditorKind::read_only) {
            const FontSpec value_font = text_font((*impl_).font);
            const double value_baseline = value.y + std::max(15.0 * s, value_font.size);
            const Size value_measured = resolve_text_layout_utf8(row.value, value_font).logical_size;
            const double value_height = std::max(value_measured.height, value_font.size * 1.2);
            const double value_ascent = std::max(value_font.size, value_height * 0.82);
            record.property_value.drawn.set(Rect{value.x, value_baseline - value_ascent,
                                                 std::max(value.width, value_measured.width), value_height});
            record.property_value.drawn_states.set(row_states);
        }
        if (!row.validation_message.empty()) {
            const Rect validation{state.validation_bounds.x, state.validation_bounds.y - offset,
                                  state.validation_bounds.width, state.validation_bounds.height};
            const FontSpec validation_font = effective_font((*impl_).font_overridden
                ? (*impl_).font : FontSpec{FontRole::content, 8.5, 600, false});
            const std::string line = "! " + row.validation_message;
            const double validation_baseline = validation.y + std::max(13.0 * s, validation_font.size);
            const Size validation_measured = resolve_text_layout_utf8(line, validation_font).logical_size;
            const double validation_height = std::max(validation_measured.height, validation_font.size * 1.2);
            const double validation_ascent = std::max(validation_font.size, validation_height * 0.82);
            record.validation.drawn.set(Rect{validation.x, validation_baseline - validation_ascent,
                                             std::max(validation.width, validation_measured.width),
                                             validation_height});
            AnatomyStateSet validation_states = row_states;
            validation_states.insert(AnatomyState::invalid);
            record.validation.drawn_states.set(validation_states);
        }
        record.row_divider.drawn.set(Rect{padding, band.bottom() - 1.0,
                                          std::max(0.0, bounds.width - padding * 2.0), 1.0});
        record.row_divider.drawn_states.set(states);
    }
    return record;
}

AnatomyStateSet PropertyList::realized_item_anatomy_states(std::size_t item) const {
    AnatomyStateSet states;
    const ItemEntry entry = item_entries().at(item);
    if (entry.group) {
        states.insert(group_header_item_state);
        const bool expanded = (*impl_).groups[entry.group_index].expanded;
        states.insert(expanded ? AnatomyState::open : AnatomyState::closed);
    } else {
        const PropertyRowSpec& row = (*impl_).spec((*impl_).rows[entry.row_index]);
        if (row.expandable) {
            states.insert(row.expanded ? AnatomyState::open : AnatomyState::closed);
        }
        if (!row.validation_message.empty()) {
            states.insert(AnatomyState::invalid);
        }
        if (row.editor == PropertyEditorKind::read_only) {
            states.insert(AnatomyState::read_only);
        }
        if (!row.enabled) {
            states.insert(AnatomyState::disabled);
        }
    }
    return states;
}

std::vector<PropertyList::Item> PropertyList::realized_items() const {
    const std::size_t count = realized_item_count();
    std::vector<Item> records;
    records.reserve(count);
    for (std::size_t item = 0; item < count; ++item) {
        const PartGeometryBuffer published = published_realized_item_geometry(item);
        Item record;
        record.index = item;
        record.stable_id = realized_item_stable_id(item);
        read_item_parts(anatomy().item_systems.front(), property_list_item_part_fields, published.parts(), record.parts);
        const AnatomyStateSet item_states = realized_item_anatomy_states(item);
        read_states(property_list_item_state_fields, item_states, record.states);
        record.states.group_header = item_states.contains(group_header_item_state);
        records.push_back(record);
    }
    return records;
}

void PropertyList::append_hit_areas(std::vector<HitArea>& areas) const {
    // Content coordinates less the scroll are local ones; the walk is the
    // one the items make (item_entries).
    const Rect bounds = local_bounds();
    const bool slop = (*impl_).hit_slop();
    const double offset = (*impl_).scroll_offset;
    const ScaleFrame frame = committed_window_frame();
    for (const ItemEntry& entry : item_entries()) {
        HitArea area{};
        area.runtime_id = runtime_id().value;
        if (entry.group) {
            area.part = "group_expander";
            area.drawn = (*impl_).group_expander_square(entry.group_y);
            area.hit = (*impl_).group_toggle_area(entry.group_y, bounds.width, slop);
        } else {
            const Impl::RowState& state = (*impl_).rows[entry.row_index];
            if (!(*impl_).spec(state).expandable) {
                continue;
            }
            area.part = "row_expander";
            const Rect drawn = (*impl_).row_expander_square(state.name_bounds);
            const Rect hit = (*impl_).row_disclosure_area(state, slop);
            area.drawn = {drawn.x, drawn.y - offset, drawn.width, drawn.height};
            area.hit = {hit.x, hit.y - offset, hit.width, hit.height};
        }
        area.drawn = frame_to_outer(frame, Rect::intersection(area.drawn, bounds));
        area.hit = frame_to_outer(frame, Rect::intersection(area.hit, bounds));
        areas.push_back(area);
    }
}

std::vector<PropertyList::ItemEntry> PropertyList::item_entries() const {
    // The walk on_paint makes: each group header, then its visible rows
    // while the group is expanded.
    std::vector<ItemEntry> entries;
    double y = (*impl_).header_height - (*impl_).scroll_offset;
    for (std::size_t group_index = 0; group_index < (*impl_).groups.size(); ++group_index) {
        ItemEntry header;
        header.group = true;
        header.group_index = group_index;
        header.group_y = y;
        entries.push_back(header);
        y += (*impl_).group_extent();
        if (!(*impl_).groups[group_index].expanded) {
            continue;
        }
        for (std::size_t row_index = 0; row_index < (*impl_).rows.size(); ++row_index) {
            const Impl::RowState& state = (*impl_).rows[row_index];
            if (state.group_index != group_index || !(*impl_).row_visible(state)) {
                continue;
            }
            ItemEntry row;
            row.group_index = group_index;
            row.row_index = row_index;
            entries.push_back(row);
        }
    }
    return entries;
}

namespace {

// The events PropertyList adds to those of Panel, in declaration order.
constexpr stx::Array<InteractionDeclaration, 5> property_list_interactions{{
    {.name = "value_changed", .payload = "PropertyValueChange", .mutable_payload = false},
    {.name = "value_committed", .payload = "PropertyValueChange", .mutable_payload = false},
    {.name = "group_changed", .payload = "PropertyGroupChange", .mutable_payload = false},
    {.name = "row_expansion_changed", .payload = "PropertyRowExpansionChange", .mutable_payload = false},
    {.name = "reset_requested", .payload = "PropertyResetRequest", .mutable_payload = false},
}};

} // namespace

void PropertyList::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), property_list_interactions.begin(), property_list_interactions.end());
}

// property_codemod begin PropertyList (tools/property_families/property_list.json; generated, do not edit)

void PropertyList::on_font_changed() {}

// property_codemod end PropertyList

} // namespace gui_forms
