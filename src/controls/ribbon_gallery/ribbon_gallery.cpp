#include "gui_forms/controls/ribbon_gallery.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../../core/failure/fail_fast.hpp"

#include "../menu/command_tool_tips.hpp"
#include "../scrollable_control/scrolling_utilities.hpp"

#include "gui_forms/delegate.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/types/string/string.hpp"
#include "../../platform/optional_text_bridge.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <typeinfo>
#include <unordered_map>
#include <utility>

namespace gui_forms {
namespace {

constexpr std::size_t no_category = std::numeric_limits<std::size_t>::max();
constexpr std::size_t maximum_columns_bound = 32U;
constexpr std::size_t maximum_visible_rows = 8U;

bool valid_text(std::string_view text) {
    const bool result = validate_utf8(text).valid();
    return result;
}

// The source ID previews and commits carry: the gallery's stable ID.
std::string source_of(const Control& control) {
    std::string source(control.stable_id().value());
    return source;
}

} // namespace

// Fires once when a dwell ends; the gallery checks the item is still the one
// the pointer or keyboard rests on.
struct RibbonGallery::DwellCallback final {
    std::weak_ptr<Control> target;
    std::string item_id;

    void operator()(FrameTime) const {
        const std::shared_ptr<Control> control = target.lock();
        if (!control || !(*control).is_alive()) {
            return;
        }
        RibbonGallery& gallery = static_cast<RibbonGallery&>(*control);
        gallery.dwell_elapsed(item_id);
    }
};

RibbonGallery::RibbonGallery(StableId stable_id, RibbonGalleryForm form)
    : Control(std::move(stable_id)), form_(form) {
    if (form_ != RibbonGalleryForm::in_ribbon && form_ != RibbonGalleryForm::drop_down) {
        throw std::invalid_argument("RibbonGallery form is invalid");
    }
    focusable = true;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::arrow);
    // Its items show their labels as tooltips (tool_tip_items).
    set_publishes_item_tool_tips(true);
    set_paint_plane(form_ == RibbonGalleryForm::drop_down ? PaintPlane::overlay : PaintPlane::control);
    // Its routine draws the parts its declaration gives (stage C, 2.10).
    paint_declared_parts(typeid(RibbonGallery));
}

RibbonGallery::~RibbonGallery() {
    dwell_timer_.disconnect();
    AnchoredOpening* const shown = presentation_.shown_state();
    if (shown != nullptr) {
        (*shown).lease.overlay_closed.disconnect();
        (*shown).lease.overlay.disconnect();
    }
    presentation_.finish_closing();
}

void RibbonGallery::on_dispose() noexcept {
    stop_dwell();
    if (command.read() && (*command.read()).is_alive() && (*command.read()).previewing().present()) {
        try {
            (*command.read()).cancel_preview(source_of(*this));
        } catch (...) {
        }
    }
    if (presentation_.begin_closing()) {
        AnchoredOpening& closing = *presentation_.closing_state();
        closing.lease.overlay_closed.disconnect();
        closing.lease.overlay.disconnect();
        closing.popup_closed.disconnect();
    }
    presentation_.finish_closing();
    release_lift();
    command_value_.disconnect();
    command_state_.disconnect();
    more_open_changed_.disconnect();
    // A part that cannot be disposed (wrong thread, no memory) is a defect,
    // reported and stopped at the gate.
    if (more_gallery_) {
        Component& part = *more_gallery_;
        detail::call_failing_fast("ribbon_gallery.dispose", &Component::dispose, part);
    }
    release_layer_content();
    if (layer_) {
        Component& part = *layer_;
        detail::call_failing_fast("ribbon_gallery.dispose", &Component::dispose, part);
    }
    // The layer's content was this gallery: dropping the layer ends the
    // pair even if its content could not be cleared above.
    layer_.reset();
    Control::on_dispose();
}

// -- model -------------------------------------------------------------------

void RibbonGallery::set_items(std::vector<RibbonGalleryCategory> categories, std::vector<RibbonGalleryItem> items) {
    require_mutable();
    std::unordered_map<std::string, std::size_t> category_index{};
    for (std::size_t index = 0; index < categories.size(); ++index) {
        const RibbonGalleryCategory& category = categories[index];
        if (!valid_stable_id(category.stable_id) || !valid_text(category.caption) ||
            !category_index.emplace(category.stable_id, index).second) {
            throw std::invalid_argument(
                "RibbonGallery categories require unique IDs of '.'-separated lowercase dash segments and valid "
                "UTF-8");
        }
    }
    std::unordered_map<std::string, std::size_t> item_ids{};
    std::vector<std::size_t> item_category(items.size(), no_category);
    for (std::size_t index = 0; index < items.size(); ++index) {
        const RibbonGalleryItem& item = items[index];
        if (!valid_stable_id(item.stable_id) || !valid_text(item.label) ||
            !item_ids.emplace(item.stable_id, index).second) {
            throw std::invalid_argument(
                "RibbonGallery items require unique IDs of '.'-separated lowercase dash segments and valid UTF-8");
        }
        if (item.category.empty()) {
            continue;
        }
        const std::unordered_map<std::string, std::size_t>::const_iterator found = category_index.find(item.category);
        if (found == category_index.end()) {
            throw std::invalid_argument("RibbonGallery item names an unknown category");
        }
        item_category[index] = (*found).second;
    }
    if (presentation_.is_shown()) {
        close_overlay();
    }
    cancel_preview();
    // Display order: uncategorized items first, then category by category.
    std::vector<std::size_t> order{};
    order.reserve(items.size());
    for (std::size_t index = 0; index < items.size(); ++index) {
        if (item_category[index] == no_category) {
            order.push_back(index);
        }
    }
    for (std::size_t category = 0; category < categories.size(); ++category) {
        for (std::size_t index = 0; index < items.size(); ++index) {
            if (item_category[index] == category) {
                order.push_back(index);
            }
        }
    }
    categories_ = std::move(categories);
    items_ = std::move(items);
    order_ = std::move(order);
    hot_.reset();
    pressed_.reset();
    focused_.reset();
    first_line_ = 0U;
    if (own_selection_.present() && position_of((*own_selection_.value())).absent()) {
        own_selection_.reset();
    }
    model_changed();
    if (more_gallery_) {
        (*more_gallery_).set_items(categories_, items_);
    }
}

void RibbonGallery::model_changed() {
    rebuild_lines();
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

stxlib::Optional<std::size_t> RibbonGallery::position_of(std::string_view item_id) const noexcept {
    for (std::size_t position = 0; position < order_.size(); ++position) {
        if (items_[order_[position]].stable_id == item_id) {
            return stxlib::Optional<std::size_t>::of(position);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

bool RibbonGallery::item_enabled(std::size_t position) const noexcept {
    if (position >= order_.size() || !effectively_enabled()) {
        return false;
    }
    if (command.read() && !(*command.read()).state().enabled) {
        return false;
    }
    const bool result = items_[order_[position]].enabled;
    return result;
}

// A changed command first ends the old one's preview and subscriptions.
void RibbonGallery::prepare_write(const decltype(command)&, std::shared_ptr<GalleryCommand>& incoming) {
    require_mutable();
    if (command.read() == incoming) {
        return;
    }
    cancel_preview();
    command_value_.disconnect();
    command_state_.disconnect();
}

void RibbonGallery::written(const decltype(command)&) {
    const std::shared_ptr<GalleryCommand> bound = command.read();
    if (bound) {
        command_value_ = (*bound).value_changed().subscribe(
            Delegate<const std::optional<std::string>&>::bind<RibbonGallery, &RibbonGallery::on_command_value>(*this));
        command_state_ = (*(*bound).command()).state_changed().subscribe(
            Delegate<const CommandState&>::bind<RibbonGallery, &RibbonGallery::on_command_state>(*this));
    }
    invalidate(Dirty::paint | Dirty::semantics);
    if (more_gallery_) {
        (*more_gallery_).command = bound;
    }
}

std::optional<std::string> RibbonGallery::read_view(const decltype(selected_id)&) const {
    if (command.read()) {
        return platform::standard_optional_text((*command.read()).value());
    }
    return platform::standard_optional_text(own_selection_);
}

void RibbonGallery::write_view(const decltype(selected_id)&, std::optional<std::string> incoming) {
    stxlib::Optional<gui_forms::String> item_id = platform::membrane_optional_text(incoming);
    require_mutable();
    if (item_id.present() && position_of((*item_id.value())).absent()) {
        throw std::invalid_argument("RibbonGallery has no item with this ID");
    }
    if (command.read()) {
        (*command.read()).set_value(std::move(item_id));
        return;
    }
    if (own_selection_ == item_id) {
        return;
    }
    own_selection_ = std::move(item_id);
    if (own_selection_.present()) {
        const stxlib::Optional<std::size_t> found = position_of((*own_selection_.value()));
        const std::size_t* const position = found.value();
        if (position != nullptr) {
            scroll_into_view(*position);
        }
    }
    invalidate(Dirty::paint | Dirty::semantics);
    gui_forms::detail::call_out_last(selection_changed_, platform::standard_optional_text(own_selection_));
}

void RibbonGallery::on_command_value(const std::optional<std::string>& carried) {
    const stxlib::Optional<gui_forms::String> value = platform::membrane_optional_text(carried);
    if (value.present()) {
        const stxlib::Optional<std::size_t> found = position_of((*value.value()));
        const std::size_t* const position = found.value();
        if (position != nullptr) {
            scroll_into_view(*position);
        }
    }
    invalidate(Dirty::paint | Dirty::semantics);
    gui_forms::detail::call_out_last(selection_changed_, carried);
}

void RibbonGallery::on_command_state(const CommandState& state) {
    if (!state.enabled) {
        cancel_preview();
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

// -- layout settings -------------------------------------------------------------

void RibbonGallery::prepare_write(const decltype(item_size)&, Size& incoming) {
    require_mutable();
    if (!std::isfinite(incoming.width) || !std::isfinite(incoming.height) || incoming.width < 16.0 ||
        incoming.height < 16.0 || incoming.width > 256.0 || incoming.height > 256.0) {
        throw std::out_of_range("RibbonGallery item size must be between 16 and 256");
    }
}

void RibbonGallery::written(const decltype(item_size)&) {
    model_changed();
    if (more_gallery_) {
        (*more_gallery_).item_size = item_size.read();
    }
}

void RibbonGallery::prepare_write(const decltype(show_labels)&, bool&) {
    require_mutable();
}

void RibbonGallery::written(const decltype(show_labels)&) {
    model_changed();
    if (more_gallery_) {
        (*more_gallery_).show_labels = show_labels.read();
    }
}

void RibbonGallery::prepare_write(const decltype(visible_rows)&, std::size_t& incoming) {
    require_mutable();
    if (incoming == 0U || incoming > maximum_visible_rows) {
        throw std::out_of_range("RibbonGallery shows 1 to 8 rows");
    }
}

void RibbonGallery::written(const decltype(visible_rows)&) {
    model_changed();
}

void RibbonGallery::set_column_range(std::size_t minimum, std::size_t maximum) {
    require_mutable();
    if (minimum == 0U || maximum > maximum_columns_bound || minimum > maximum) {
        throw std::out_of_range("RibbonGallery column range must lie within 1 to 32");
    }
    minimum_columns_ = minimum;
    maximum_columns_ = maximum;
    columns_ = std::clamp(columns_, minimum_columns_, maximum_columns_);
    model_changed();
}

// columns is a view: set_column_range clamps the field directly.
void RibbonGallery::write_view(const decltype(columns)&, std::size_t incoming) {
    require_mutable();
    if (incoming < minimum_columns_ || incoming > maximum_columns_) {
        throw std::out_of_range("RibbonGallery column count is outside its range");
    }
    if (columns_ == incoming) {
        return;
    }
    columns_ = incoming;
    model_changed();
    const std::size_t* const focused = focused_.value();
    if (focused != nullptr) {
        scroll_into_view(*focused);
    }
}

std::size_t RibbonGallery::read_view(const decltype(columns)&) const {
    return columns_;
}

void RibbonGallery::set_drop_down_size(std::size_t columns, std::size_t rows) {
    require_mutable();
    if (columns == 0U || rows == 0U || columns > maximum_columns_bound || rows > maximum_columns_bound) {
        throw std::out_of_range("RibbonGallery drop-down columns and rows must lie within 1 to 32");
    }
    drop_down_columns_ = columns;
    drop_down_rows_ = rows;
    model_changed();
    if (more_gallery_) {
        (*more_gallery_).set_drop_down_size(columns, rows);
    }
}

void RibbonGallery::scroll_to_line(std::size_t line) {
    require_mutable();
    const std::size_t last = lines_.empty() ? 0U : lines_.size() - 1U;
    const std::size_t next = std::min(line, last);
    if (first_line_ == next) {
        return;
    }
    first_line_ = next;
    // A pure move (stage C, 2.9): the hot, pressed and focused items are
    // held by position and stay; the items' content stays.
    invalidate(Dirty::arrange | Dirty::hit_test | Dirty::semantics);
    mark_items_moved();
}

void RibbonGallery::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    // Scale or font changes reach the line heights here; lines laid out at
    // the current scale and row height are kept.
    if (!lines_current()) {
        rebuild_lines();
    }
    const Geometry layout = geometry();
    // Keep the last page full: the first line is at most the one from which
    // the remaining lines fill the viewport.
    if (!lines_.empty()) {
        const double total = lines_.back().top + lines_.back().height;
        std::size_t last_first = lines_.size() - 1U;
        while (last_first > 0U && total - lines_[last_first - 1U].top <= layout.viewport.height + 0.5) {
            --last_first;
        }
        first_line_ = std::min(first_line_, last_first);
    } else {
        first_line_ = 0U;
    }
}

// -- selection, preview and commit --------------------------------------------------

void RibbonGallery::commit(std::size_t position) {
    // The command or a selection handler may drop the last other reference;
    // the gallery stays alive until it has closed its overlay
    // (A-gf-controls-12-F6).
    const Control::Ptr lifetime = weak_from_this().lock();
    stop_dwell();
    if (!item_enabled(position)) {
        return;
    }
    const std::string item_id = items_[order_[position]].stable_id;
    if (command.read()) {
        const std::shared_ptr<GalleryCommand> bound = command.read();
        // Through the window's command chain (owner decision DK-47).
        if (window() != nullptr) {
            static_cast<void>((*bound).commit_routed(item_id, *window(), source_of(*this)));
        } else {
            static_cast<void>((*bound).commit(item_id, source_of(*this)));
        }
    } else if (!(own_selection_.present() && (*own_selection_.value()) == item_id)) {
        own_selection_.set(item_id);
        invalidate(Dirty::paint | Dirty::semantics);
        if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                         selection_changed_, platform::standard_optional_text(own_selection_))) {
            return;
        }
    }
    if (is_alive() && presentation_.is_shown()) {
        close_overlay();
    }
}

void RibbonGallery::start_dwell(std::size_t position) {
    if (!command.read() || !item_enabled(position) || attached_window() == nullptr) {
        stop_dwell();
        return;
    }
    const std::string& item_id = items_[order_[position]].stable_id;
    if (dwell_item_ == item_id && dwell_timer_.connected()) {
        return;
    }
    const stxlib::Optional<gui_forms::String>& previewing = (*command.read()).previewing();
    stop_dwell();
    if (previewing.present() && (*previewing.value()) == item_id) {
        return;
    }
    dwell_item_ = item_id;
    const std::weak_ptr<Control> weak = shared_from_this();
    // A UI timer repeats at its interval; a day's interval makes it fire
    // once, at the dwell's end, and dwell_elapsed disconnects it then.
    dwell_timer_ = (*attached_window()).schedule_ui_timer(
        *this, std::chrono::hours(24), FrameClock::now() + preview_dwell, DwellCallback{weak, item_id});
}

void RibbonGallery::stop_dwell() noexcept {
    dwell_timer_.disconnect();
    dwell_item_.clear();
}

void RibbonGallery::dwell_elapsed(const std::string& item_id) {
    if (dwell_item_ != item_id) {
        return;
    }
    stop_dwell();
    const stxlib::Optional<std::size_t> found = position_of(item_id);
    const std::size_t* const position = found.value();
    if (!command.read() || position == nullptr || !item_enabled(*position)) {
        return;
    }
    // The pointer or the keyboard must still rest on the item.
    const bool resting = holds_position(hot_, *position) || (has_focus_ && holds_position(focused_, *position));
    if (!resting) {
        return;
    }
    const std::shared_ptr<GalleryCommand> bound = command.read();
    static_cast<void>((*bound).preview(item_id, source_of(*this)));
}

void RibbonGallery::cancel_preview() {
    stop_dwell();
    if (!command.read() || (*command.read()).previewing().absent()) {
        return;
    }
    const std::shared_ptr<GalleryCommand> bound = command.read();
    (*bound).cancel_preview(source_of(*this));
}

// -- focus and keyboard ---------------------------------------------------------------

stxlib::Optional<gui_forms::String> RibbonGallery::focused_id() const {
    const std::size_t* const focused = focused_.value();
    if (focused == nullptr || *focused >= order_.size()) {
        return stxlib::Optional<gui_forms::String>::none();
    }
    return stxlib::Optional<gui_forms::String>::of(items_[order_[*focused]].stable_id);
}

void RibbonGallery::focus_position(std::size_t position) {
    if (position >= order_.size()) {
        return;
    }
    focused_.set(position);
    scroll_into_view(position);
    invalidate(Dirty::paint | Dirty::semantics);
    if (has_focus_) {
        start_dwell(position);
    }
}

void RibbonGallery::on_focus_changed(bool focused) {
    has_focus_ = focused;
    // Focus a press gave (defect 9): the pressed item takes focus where it
    // stands, and nothing scrolls, so that the press acts on the item under
    // the pointer.
    if (focused && press_hit_.present()) {
        const HitResult pressed = *press_hit_.value();
        if (pressed.zone == HitZone::item && item_enabled(pressed.position)) {
            focused_.set(pressed.position);
        }
        if (focused_.absent() && !order_.empty()) {
            focused_.set(0U);
        }
        invalidate(Dirty::paint | Dirty::semantics);
        return;
    }
    if (focused) {
        if (focused_.absent() && !order_.empty()) {
            const std::optional<std::string> selected = selected_id.read();
            stxlib::Optional<std::size_t> position{};
            if (selected) {
                position = position_of(*selected);
            }
            focused_.set(position.value_or(0U));
        }
        const std::size_t* const current = focused_.value();
        if (current != nullptr) {
            scroll_into_view(*current);
        }
    } else {
        press_hit_.reset();
        cancel_preview();
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

bool RibbonGallery::navigate(std::uint32_t key) {
    if (order_.empty()) {
        return false;
    }
    if (!lines_agree()) {
        rebuild_lines();
    }
    const std::size_t current = focused_.value_or(0U);
    const std::size_t last = order_.size() - 1U;
    std::size_t target = current;
    if (key == PhysicalKey::left) {
        target = current == 0U ? 0U : current - 1U;
    } else if (key == PhysicalKey::right) {
        target = std::min(last, current + 1U);
    } else if (key == PhysicalKey::home) {
        target = 0U;
    } else if (key == PhysicalKey::end) {
        target = last;
    } else if (key == PhysicalKey::up || key == PhysicalKey::down || key == PhysicalKey::page_up ||
               key == PhysicalKey::page_down) {
        // Up and Down move one item row, Page Up and Page Down a viewport of
        // lines, keeping the column where the target row has one.
        const stxlib::Optional<std::size_t> found_line = line_of(current);
        const std::size_t* const line = found_line.value();
        if (line == nullptr) {
            return false;
        }
        const std::size_t column = current - lines_[*line].first;
        const bool upward = key == PhysicalKey::up || key == PhysicalKey::page_up;
        const bool paging = key == PhysicalKey::page_up || key == PhysicalKey::page_down;
        const std::size_t steps = paging ? std::max<std::size_t>(1U, lines_per_page(geometry())) : 1U;
        std::size_t candidate = *line;
        std::size_t moved = 0U;
        std::size_t found = *line;
        while (moved < steps) {
            if (upward) {
                if (candidate == 0U) {
                    break;
                }
                --candidate;
            } else {
                if (candidate + 1U >= lines_.size()) {
                    break;
                }
                ++candidate;
            }
            if (lines_[candidate].kind != LineKind::items) {
                continue;
            }
            found = candidate;
            ++moved;
        }
        if (found == *line) {
            // At the edge, paging goes to the first or last item.
            if (paging) {
                target = upward ? 0U : last;
            }
        } else {
            const Line& row = lines_[found];
            target = row.first + std::min(column, row.count - 1U);
        }
    } else {
        return false;
    }
    focus_position(target);
    return true;
}

void RibbonGallery::on_key_down(KeyEventArgs& arguments) {
    Control::on_key_down(arguments);
    if (arguments.handled || !has_focus_) {
        return;
    }
    const std::uint32_t key = arguments.physical_key;
    if (key == PhysicalKey::enter || key == PhysicalKey::space) {
        const std::size_t* const focused = focused_.value();
        if (focused != nullptr) {
            commit(*focused);
        }
        arguments.handled = true;
        return;
    }
    if (key == PhysicalKey::escape) {
        // Escape withdraws a preview first; a second Escape closes an overlay.
        if (command.read() && (*command.read()).previewing().present()) {
            cancel_preview();
            arguments.handled = true;
        } else if (presentation_.is_shown()) {
            close_overlay();
            arguments.handled = true;
        }
        return;
    }
    if (navigate(key)) {
        arguments.handled = true;
    }
}

// -- pointer --------------------------------------------------------------------------

// A primary press is hit-tested here, before the window moves focus to
// the gallery (whose focus would scroll the selected item into view and
// move the items under the pointer); on_mouse_down acts on this hit.
void RibbonGallery::on_pointer_preview(PointerEvent& event) {
    const bool press = event.action == PointerAction::down && event.button == PointerButton::primary;
    if (!press) {
        return;
    }
    const Point local = point_from_window(event.position);
    press_hit_.set(hit_test(local, pointer_source(event.pointer_id)));
}

void RibbonGallery::on_mouse_down(MouseEventArgs& arguments) {
    handle_mouse(arguments);
    Control::on_mouse_down(arguments);
}

void RibbonGallery::on_mouse_up(MouseEventArgs& arguments) {
    handle_mouse(arguments);
    Control::on_mouse_up(arguments);
}

void RibbonGallery::on_mouse_move(MouseEventArgs& arguments) {
    handle_mouse(arguments);
    Control::on_mouse_move(arguments);
}

void RibbonGallery::on_mouse_wheel(MouseEventArgs& arguments) {
    handle_mouse(arguments);
    Control::on_mouse_wheel(arguments);
}

void RibbonGallery::on_mouse_leave() {
    // Any event but the press ends the press's hit from before its focus
    // move.
    press_hit_.reset();
    if (hot_.present() || hot_zone_ != HitZone::none) {
        hot_.reset();
        hot_zone_ = HitZone::none;
        invalidate(Dirty::paint);
    }
    // Leaving the gallery withdraws the preview.
    cancel_preview();
    Control::on_mouse_leave();
}

// The press, release, move (the move that enters the gallery sets the hot
// item) and wheel, by arguments.action.
void RibbonGallery::handle_mouse(MouseEventArgs& arguments) {
    const Point local = point_from_window(arguments.window_position);
    // The press's hit from before its focus move; any other event ends it.
    const stxlib::Optional<HitResult> before_focus = press_hit_;
    press_hit_.reset();
    const bool press = arguments.action == PointerAction::down && arguments.button == PointerButton::primary;
    const HitResult* const held_hit = before_focus.value();
    const HitResult hit =
        press && held_hit != nullptr ? *held_hit : hit_test(local, pointer_source(arguments.pointer_id));
    if (arguments.action == PointerAction::move) {
        stxlib::Optional<std::size_t> hot{};
        if (hit.zone == HitZone::item && item_enabled(hit.position)) {
            hot.set(hit.position);
        }
        if (hot != hot_ || hit.zone != hot_zone_) {
            hot_ = hot;
            hot_zone_ = hit.zone;
            invalidate(Dirty::paint);
            const std::size_t* const hot_position = hot_.value();
            if (hot_position != nullptr) {
                start_dwell(*hot_position);
            } else if (!(has_focus_ && focused_.present())) {
                cancel_preview();
            } else {
                stop_dwell();
            }
        }
        return;
    }
    if (arguments.action == PointerAction::wheel) {
        const double delta = arguments.wheel_delta.y;
        if (delta == 0.0) {
            return;
        }
        // A delta of up to 8 counts lines (whole lines, at least one); a
        // larger one, such as a pixel delta, scrolls one line.
        const double magnitude = std::abs(delta);
        double counted = 1.0;
        if (magnitude <= 8.0) {
            counted = std::max(1.0, magnitude);
        }
        const std::size_t lines = gui_forms::detail::saturating_cast<std::size_t>(counted);
        if (delta > 0.0) {
            scroll_to_line(first_line_ > lines ? first_line_ - lines : 0U);
        } else if (can_scroll_down()) {
            scroll_to_line(first_line_ + lines);
        }
        arguments.handled = true;
        return;
    }
    if (arguments.button != PointerButton::primary) {
        return;
    }
    if (arguments.action == PointerAction::down) {
        pressed_zone_ = hit.zone;
        pressed_.reset();
        if (hit.zone == HitZone::item && item_enabled(hit.position)) {
            pressed_.set(hit.position);
        }
        if (hit.zone == HitZone::scroll_up && can_scroll_up()) {
            scroll_to_line(first_line_ - 1U);
        }
        if (hit.zone == HitZone::scroll_down && can_scroll_down()) {
            scroll_to_line(first_line_ + 1U);
        }
        if (hit.zone == HitZone::more) {
            static_cast<void>(show_more());
        }
        arguments.handled = hit.zone != HitZone::none;
        invalidate(Dirty::paint);
        return;
    }
    if (arguments.action == PointerAction::up) {
        const stxlib::Optional<std::size_t> released = pressed_;
        pressed_.reset();
        pressed_zone_ = HitZone::none;
        invalidate(Dirty::paint);
        // A click is a press and release on the same item.
        const std::size_t* const pressed = released.value();
        if (pressed != nullptr && hit.zone == HitZone::item && hit.position == *pressed) {
            commit(*pressed);
        }
        arguments.handled = pressed != nullptr;
    }
}

// -- overlays ----------------------------------------------------------------------------

bool RibbonGallery::open_overlay(const Control::Ptr& anchor) {
    require_mutable();
    if (form_ != RibbonGalleryForm::drop_down || !presentation_.is_closed() || !anchor || (*anchor).attached_window() == nullptr) {
        return false;
    }
    Window& window = *(*anchor).attached_window();
    AnchoredOverlayPlacement placement;
    if (!detail::call_out_for(detail::CallOutCaller::of(*this), placement.preferred_size, &RibbonGallery::measure, *this,
                              Size{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()})) {
        return false;
    }
    placement.horizontal_alignment = OverlayHorizontalAlignment::start;
    placement.vertical_preference = OverlayVerticalPreference::below;
    placement.gap = 2.0;
    if (!layer_) {
        layer_ = make_control<AnchoredOverlayLayer>(StableId(std::string(stable_id().value()) + ".layer"), anchor,
                                                  placement);
        layer_dismissed_ = (*layer_).dismiss_requested().subscribe(
            Delegate<OverlayDismissReason>::bind<RibbonGallery, &RibbonGallery::on_layer_dismissed>(*this));
    } else {
        (*layer_).set_anchor(anchor);
        (*layer_).placement = placement;
    }
    // In the picker Popup the gallery may reach past the owner onto the
    // desktop. Otherwise the gallery owns its layer, and is the layer's
    // content only while open (release_layer_content).
    const Rect anchor_bounds = (*anchor).absolute_bounds();
    const Rect hung{anchor_bounds.x, anchor_bounds.y, anchor_bounds.width, anchor_bounds.height + placement.gap};
    const stxlib::Optional<Rect> face =
        drop_down_popup_face(window, hung, placement.preferred_size, anchor_bounds.x);
    const bool lifted = face.present() && lift_.lift(window, shared_from_this(), (*face.value()));
    if (!lifted) {
        (*layer_).set_content(shared_from_this());
    }
    (*layer_).focusable = lifted;
    const Size client = window.client_size();
    (*layer_).set_requested_bounds({0.0, 0.0, client.width, client.height});
    AnchoredOpening opening{};
    try {
        opening.lease.overlay = window.open_overlay(anchor, layer_, OverlayOptions{.transient = true});
    } catch (...) {
        release_lift();
        release_layer_content();
        throw;
    }
    if (lifted) {
        opening.popup_closed = window.popup_window_closed().subscribe(
            Delegate<std::size_t>::bind<RibbonGallery, &RibbonGallery::on_popup_window_closed>(*this));
    }
    if (Event<>* closed = opening.lease.overlay.closed_event()) {
        opening.lease.overlay_closed =
            (*closed).subscribe(Delegate<>::bind<RibbonGallery, &RibbonGallery::on_overlay_revoked>(*this));
    }
    presentation_ = AnchoredPresentation::opening(std::move(opening));
    const Control::Ptr preferred_focus = lifted ? Control::Ptr(layer_) : shared_from_this();
    // begin_focus_scope runs the previous control's focus and validation
    // handlers; one that closed the overlay found no scope to end, so this
    // one is ended here and nothing reports an opening (A-gf-controls-12-F4).
    // `lifetime` holds the gallery across them.
    const Control::Ptr lifetime = shared_from_this();
    // A refused scope (state hunt N3: a containing scope, the nesting
    // limit) takes the overlay down again before the refusal leaves: a
    // failed open leaves nothing shown and reports nothing.
    FocusScopeId started{};
    try {
        started = window.begin_focus_scope(layer_, preferred_focus);
    } catch (...) {
        abandon_opening();
        throw;
    }
    if (!is_alive() || !presentation_.settle_open()) {
        if (started) {
            static_cast<void>(window.end_focus_scope(started));
        }
        return false;
    }
    (*presentation_.open_state()).lease.scope = started;
    invalidate(Dirty::paint | Dirty::semantics);
    gui_forms::detail::call_out_last(overlay_open_changed_, true);
    return true;
}

void RibbonGallery::close_overlay() {
    if (!presentation_.is_shown()) {
        return;
    }
    // The preview is withdrawn before the overlay goes.
    cancel_preview();
    // Closing from here on (a handler of the preview's withdrawal may have
    // closed it already): a handler the steps run can neither close nor
    // open the overlay again until it is closed.
    if (!presentation_.begin_closing()) {
        return;
    }
    AnchoredOpening& closing = *presentation_.closing_state();
    // The scope is the owner's, where the layer is (the gallery itself may
    // be in the picker Popup).
    Window* const window = layer_ ? (*layer_).attached_window() : attached_window();
    if (window != nullptr && closing.lease.scope) {
        static_cast<void>((*window).end_focus_scope(closing.lease.scope));
    }
    closing.lease.scope = {};
    closing.lease.overlay_closed.disconnect();
    closing.lease.overlay.disconnect();
    closing.popup_closed.disconnect();
    presentation_.finish_closing();
    release_lift();
    release_layer_content();
    hot_.reset();
    pressed_.reset();
    invalidate(Dirty::paint | Dirty::semantics);
    gui_forms::detail::call_out_last(overlay_open_changed_, false);
}

// An opening whose scope was refused: its record is dismantled and the
// gallery leaves the layer and the Popup, with nothing reported (no
// opening was reported either).
void RibbonGallery::abandon_opening() noexcept {
    if (presentation_.begin_closing()) {
        AnchoredOpening& closing = *presentation_.closing_state();
        closing.lease.overlay_closed.disconnect();
        closing.lease.overlay.disconnect();
        closing.popup_closed.disconnect();
        presentation_.finish_closing();
    }
    release_lift();
    release_layer_content();
}

bool RibbonGallery::agrees_with_itself() const noexcept {
    // Its lines lay out its display order. Open, its overlay is in the
    // window. Closed, it is neither its layer's content nor lifted into a
    // Popup.
    if (!lines_agree()) {
        return false;
    }
    const AnchoredOpening* const open = presentation_.open_state();
    if (open != nullptr) {
        return (*open).lease.overlay.connected();
    }
    if (!presentation_.is_closed()) {
        return true;
    }
    if (layer_ && (*layer_).content().get() == this) {
        return false;
    }
    return !lift_.lifted();
}

void RibbonGallery::on_layer_dismissed(OverlayDismissReason) {
    close_overlay();
}

void RibbonGallery::on_overlay_revoked() {
    if (!presentation_.is_shown()) {
        return;
    }
    cancel_preview();
    // The window closed the overlay: the lease and scope are gone with it.
    if (!presentation_.begin_closing()) {
        return;
    }
    (*presentation_.closing_state()).popup_closed.disconnect();
    presentation_.finish_closing();
    release_lift();
    release_layer_content();
    invalidate(Dirty::paint | Dirty::semantics);
    gui_forms::detail::call_out_last(overlay_open_changed_, false);
}

// The gallery owns its layer (layer_), and while open the layer holds the
// gallery as its content. Closed, the gallery leaves the layer, so the two
// never hold each other and both are freed when the gallery's owner lets
// go (house style §1, §4). A layer already being disposed refuses the
// change; on_dispose then drops the layer instead.
void RibbonGallery::release_layer_content() noexcept {
    if (!layer_ || !(*layer_).content()) {
        return;
    }
    try {
        (*layer_).clear_content();
    } catch (...) {
    }
}

// The lifted Popup's closing subscription is the presentation's, ended
// with it.
void RibbonGallery::release_lift() noexcept {
    lift_.release();
}

void RibbonGallery::on_popup_window_closed(const std::size_t slot) {
    if (slot != Window::picker_popup_window_slot || !lift_.lifted()) {
        return;
    }
    close_overlay();
}

bool RibbonGallery::show_more() {
    require_mutable();
    if (form_ != RibbonGalleryForm::in_ribbon || attached_window() == nullptr) {
        return false;
    }
    if (!more_gallery_) {
        more_gallery_ = make_control<RibbonGallery>(StableId(std::string(stable_id().value()) + ".more"),
                                                    RibbonGalleryForm::drop_down);
        RibbonGallery& more = *more_gallery_;
        more.item_size = item_size.read();
        more.show_labels = show_labels.read();
        more.set_drop_down_size(drop_down_columns_, drop_down_rows_);
        more.set_items(categories_, items_);
        more.command = command.read();
        more.accessible_name = accessible_name.read();
        more_open_changed_ = more.overlay_open_changed().subscribe(
            Delegate<bool>::bind<RibbonGallery, &RibbonGallery::on_more_open_changed>(*this));
    }
    if ((*more_gallery_).overlay_open()) {
        return true;
    }
    if (!command.read()) {
        (*more_gallery_).own_selection_ = own_selection_;
    }
    // The pointer is on the more button now: the in-ribbon preview ends.
    cancel_preview();
    const bool opened = (*more_gallery_).open_overlay(shared_from_this());
    return opened;
}

void RibbonGallery::on_more_open_changed(bool open) {
    // Disposing closes the menu with this control no longer alive: the
    // state above is reset, nothing is repainted or raised.
    if (!is_alive()) {
        return;
    }
    // Without a command the full gallery's choice becomes this gallery's.
    if (!open && !command.read() && more_gallery_ && (*more_gallery_).own_selection_ != own_selection_) {
        own_selection_ = (*more_gallery_).own_selection_;
        if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                         selection_changed_, platform::standard_optional_text(own_selection_))) {
            return;
        }
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

// -- semantics -------------------------------------------------------------------------

SemanticDescriptor RibbonGallery::semantic_descriptor() const {
    // The vocabulary has no grid role: a gallery is a list of items.
    SemanticDescriptor descriptor{};
    descriptor.role = SemanticRole::list;
    descriptor.name = accessible_name.read().empty() ? "Gallery" : accessible_name.read();
    descriptor.description = accessible_description.read();
    const std::optional<std::string> selected = selected_id.read();
    stxlib::Optional<std::size_t> found{};
    if (selected) {
        found = position_of(*selected);
    }
    const std::size_t* const position = found.value();
    if (position != nullptr) {
        descriptor.value = items_[order_[*position]].label;
    }
    descriptor.actions = {SemanticAction::focus};
    descriptor.exposed = true;
    return descriptor;
}

std::vector<SemanticNode> RibbonGallery::semantic_virtual_children() const {
    std::vector<SemanticNode> nodes{};
    const ScaleFrame local_frame = window_frame();
    const Geometry layout = geometry();
    const std::string prefix(stable_id().value());
    const std::optional<std::string> selected = selected_id.read();
    // Every item is published, with bounds only where it is in view, so the
    // whole collection is readable (RIBBON_STUDY.md §5.2).
    const std::size_t end = visible_line_end(layout);
    std::vector<SemanticNode> groups{};
    const bool grouped = form_ == RibbonGalleryForm::drop_down && !categories_.empty();
    std::size_t group_start = 0U;
    for (std::size_t line = 0; line < lines_.size(); ++line) {
        const Line& entry = lines_[line];
        if (entry.kind == LineKind::caption) {
            SemanticNode group{};
            group.stable_id = prefix + ".category." + categories_[entry.category].stable_id;
            group.runtime_id = virtual_semantic_runtime_id(group.stable_id);
            group.role = SemanticRole::group;
            group.name = categories_[entry.category].caption;
            group.states = SemanticState::visible | SemanticState::enabled;
            groups.push_back(std::move(group));
            group_start = entry.first;
            continue;
        }
        const bool in_view = line >= first_line_ && line < end;
        for (std::size_t offset = 0; offset < entry.count; ++offset) {
            const std::size_t position = entry.first + offset;
            const RibbonGalleryItem& item = items_[order_[position]];
            SemanticNode node{};
            node.stable_id = item.stable_id;
            node.runtime_id = virtual_semantic_runtime_id(node.stable_id);
            node.role = SemanticRole::list_item;
            node.name = item.label.empty() ? item.stable_id : item.label;
            if (in_view) {
                const Rect cell = Rect::intersection(cell_bounds(position, layout), layout.viewport);
                node.bounds = frame_to_outer(local_frame, cell);
            }
            node.states = SemanticState::visible | SemanticState::focusable;
            if (item_enabled(position)) {
                node.states |= SemanticState::enabled;
            }
            if (selected && *selected == item.stable_id) {
                node.states |= SemanticState::selected;
            }
            if (has_focus_ && holds_position(focused_, position)) {
                node.states |= SemanticState::focused;
            }
            node.actions = {SemanticAction::focus, SemanticAction::select, SemanticAction::press};
            if (grouped && !groups.empty()) {
                SemanticNode& group = groups.back();
                node.position_in_set.set(position - group_start + 1U);
                group.children.push_back(std::move(node));
            } else {
                node.position_in_set.set(position + 1U);
                nodes.push_back(std::move(node));
            }
        }
    }
    // Set sizes once every item of a set is known.
    for (SemanticNode& node : nodes) {
        node.set_size.set(nodes.size());
    }
    for (SemanticNode& group : groups) {
        for (SemanticNode& child : group.children) {
            child.set_size.set(group.children.size());
        }
        nodes.push_back(std::move(group));
    }
    const Parts placed = gallery_parts(layout);
    if (placed.scroll_up.present) {
        SemanticNode up{};
        up.stable_id = prefix + ".scroll-up";
        up.runtime_id = virtual_semantic_runtime_id(up.stable_id);
        up.role = SemanticRole::button;
        up.name = "Scroll up";
        up.bounds = frame_to_outer(local_frame, placed.scroll_up.bounds);
        up.states = SemanticState::visible;
        if (can_scroll_up()) {
            up.states |= SemanticState::enabled;
        }
        up.actions = {SemanticAction::press};
        nodes.push_back(std::move(up));
        SemanticNode down{};
        down.stable_id = prefix + ".scroll-down";
        down.runtime_id = virtual_semantic_runtime_id(down.stable_id);
        down.role = SemanticRole::button;
        down.name = "Scroll down";
        down.bounds = frame_to_outer(local_frame, placed.scroll_down.bounds);
        down.states = SemanticState::visible;
        if (can_scroll_down()) {
            down.states |= SemanticState::enabled;
        }
        down.actions = {SemanticAction::press};
        nodes.push_back(std::move(down));
    }
    if (placed.more_button.present) {
        SemanticNode more{};
        more.stable_id = prefix + ".more-button";
        more.runtime_id = virtual_semantic_runtime_id(more.stable_id);
        more.role = SemanticRole::menu_button;
        more.name = "More";
        more.has_popup = true;
        more.bounds = frame_to_outer(local_frame, placed.more_button.bounds);
        more.states = SemanticState::visible | SemanticState::enabled;
        if (more_gallery_ && (*more_gallery_).overlay_open()) {
            more.states |= SemanticState::expanded;
        }
        more.actions = {SemanticAction::press, SemanticAction::expand};
        nodes.push_back(std::move(more));
    }
    return nodes;
}

std::vector<SemanticNode> RibbonGallery::tool_tip_items() const {
    std::vector<SemanticNode> nodes = semantic_virtual_children();
    menu_detail::name_command_tool_tips(nodes);
    return nodes;
}

bool RibbonGallery::on_semantic_child_action(std::string_view id, SemanticAction action, std::string_view) {
    const std::string prefix(stable_id().value());
    if (id == prefix + ".more-button") {
        if (action != SemanticAction::press && action != SemanticAction::expand) {
            return false;
        }
        const bool opened = show_more();
        return opened;
    }
    if (id == prefix + ".scroll-up" || id == prefix + ".scroll-down") {
        if (action != SemanticAction::press) {
            return false;
        }
        const bool up = id == prefix + ".scroll-up";
        if (up && can_scroll_up()) {
            scroll_to_line(first_line_ - 1U);
        }
        if (!up && can_scroll_down()) {
            scroll_to_line(first_line_ + 1U);
        }
        return true;
    }
    const stxlib::Optional<std::size_t> found = position_of(id);
    const std::size_t* const position = found.value();
    if (position == nullptr) {
        return false;
    }
    if (action == SemanticAction::focus || action == SemanticAction::select) {
        // The focus move runs the losing control's handlers, which may
        // change the items or drop the gallery (audit 2026-12-20 Q34-003):
        // the item is an identity, found again through the token.
        const std::string item_id(id);
        const detail::Survival<RibbonGallery> self = detail::survival_of(*this);
        if (attached_window() != nullptr) {
            static_cast<void>((*attached_window()).request_focus(shared_from_this()));
        }
        RibbonGallery* const reached = self.reach();
        if (reached == nullptr || !(*reached).is_alive()) {
            return true;
        }
        const stxlib::Optional<std::size_t> now = (*reached).position_of(item_id);
        if (now.absent()) {
            return true;
        }
        (*reached).focus_position(*now.value());
        if (action == SemanticAction::select) {
            (*reached).commit(*now.value());
        }
        return true;
    }
    if (action == SemanticAction::press) {
        if (!item_enabled(*position)) {
            return false;
        }
        commit(*position);
        return true;
    }
    return false;
}

// property_codemod begin RibbonGallery (tools/property_families/ribbon_gallery.json; generated, do not edit)

// property_codemod end RibbonGallery

} // namespace gui_forms
