#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/rich_text_box.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "../input_control_utilities.hpp"
#include "../panel_anatomy.hpp"
#include "../text_editing/caret_blink.hpp"
#include "../text_editing/text_editing_engine.hpp"
#include "gui_forms/commands/command/command.hpp"
#include "gui_forms/components/context_menu/context_menu.hpp"
#include "gui_forms/detail/bound_member_function.hpp"
#include "gui_forms/detail/property_binding_adapters.hpp"
#include "gui_forms/host.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/types/string/string.hpp"
#include "../../../core/failure/fail_fast.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms {
using namespace input_control_detail;

namespace {

// Throws for a source the box does not take.
void require_source(std::string_view source) {
    if (!validate_utf8(source).valid()) {
        throw std::invalid_argument("RichTextBox markdown is not valid UTF-8");
    }
    if (source.size() > RichTextBox::maximum_bytes) {
        throw std::length_error("RichTextBox markdown exceeds maximum_bytes");
    }
}

[[nodiscard]] bool ascii_punctuation(char character) noexcept {
    const bool punctuation = (character >= '!' && character <= '/') || (character >= ':' && character <= '@') ||
                             (character >= '[' && character <= '`') || (character >= '{' && character <= '~');
    return punctuation;
}

// Plain text as markdown that reads back as it: every ASCII punctuation
// character escaped, a line's leading blanks as character references, each
// line feed a hard line break. Trailing line feeds are dropped, as a hard
// break cannot end a paragraph.
[[nodiscard]] std::string escaped_markdown(std::string_view text) {
    std::string_view rest = text;
    while (!rest.empty() && (rest.back() == '\n' || rest.back() == '\r')) {
        rest.remove_suffix(1U);
    }
    std::string result{};
    result.reserve(rest.size() + rest.size() / 8U);
    bool line_start = true;
    for (std::size_t index = 0U; index < rest.size(); ++index) {
        const char character = rest[index];
        if (character == '\r') {
            continue;
        }
        if (character == '\n') {
            result.append("\\\n");
            line_start = true;
            continue;
        }
        if (line_start && character == ' ') {
            result.append("&#32;");
            continue;
        }
        if (line_start && character == '\t') {
            result.append("&#9;");
            continue;
        }
        line_start = false;
        if (ascii_punctuation(character)) {
            result.push_back('\\');
        }
        result.push_back(character);
    }
    return result;
}

} // namespace

// -- the editing engine's host -----------------------------------------------

// How the box's editing engine reaches the box: each call forwards to the
// box, which keeps its parse, layout, invalidation and event order.
class RichTextBox::EditingHost final : public detail::TextEditingHost, public LibraryAllocated {
public:
    explicit EditingHost(RichTextBox& box) noexcept : box_(box) {}

    void editing_require_mutable() const override {
        box_.require_mutable();
    }
    void editing_restoring() override {}
    void editing_text_changed() override {
        box_.source_changed();
    }
    void editing_select(TextSelection selection) override {
        box_.set_selection(selection);
    }
    void editing_navigating() override {}
    void editing_user_edit(TextEditKind, bool) override {}
    [[nodiscard]] HostServices* editing_host_services() const override {
        Window* owner = box_.window();
        if (owner == nullptr) {
            return nullptr;
        }
        HostServices* services = (*owner).host_services();
        return services;
    }
    [[nodiscard]] detail::CallOutCaller editing_caller() const override { return detail::CallOutCaller::of(box_); }
    [[nodiscard]] bool editing_password_protected() const override {
        return false;
    }

private:
    RichTextBox& box_;
};

// -- RichTextBox --------------------------------------------------------------

RichTextBox::RichTextBox(StableId stable_id, std::string_view markdown)
    : TextBoxBase(std::move(stable_id)), editing_host_(std::make_unique<EditingHost>(*this)) {
    require_source(markdown);
    editing_ = std::make_unique<detail::TextEditingEngine>(*editing_host_, markdown);
    (*editing_).set_maximum_bytes(maximum_bytes);
    set_paint_plane(PaintPlane::control);
    border_style = BorderStyle::sunken;
    focusable = true;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::text);
    paint_declared_parts(typeid(RichTextBox));
    set_tool_tip_presentation(ToolTipPresentation::field_hint);
    Panel::auto_scroll = true;
    // The caret of an editable text page shows the focus; the ring marks a
    // read-only one.
    detail::ControlStorageAccess::set_type_focus_ring(*this, false);
    reparse();
    heading_menu_ = std::make_unique<ContextMenu>(std::string((*this).stable_id().value()) + ".heading-menu");
    heading_invoked_ = (*heading_menu_).item_invoked().subscribe(
        *this, Delegate<const MenuItemInvocation&>::bind<RichTextBox, &RichTextBox::heading_chosen>(*this));
    heading_open_changed_ = (*heading_menu_).open_changed().subscribe(
        *this, Delegate<bool>::bind<RichTextBox, &RichTextBox::heading_menu_open_changed>(*this));
}

RichTextBox::~RichTextBox() {
    if (heading_menu_) {
        (*heading_menu_).close();
    }
}

void RichTextBox::on_dispose() noexcept {
    // A menu that cannot be disposed (wrong thread, no memory) is a defect,
    // reported and stopped at the gate.
    if (heading_menu_) {
        Component& menu = *heading_menu_;
        detail::call_failing_fast("rich_text_box.dispose", &Component::dispose, menu);
    }
    Panel::on_dispose();
}

// -- the document ---------------------------------------------------------------

std::string_view RichTextBox::markdown() const noexcept {
    const std::string_view source = unchecked_view((*editing_).text());
    return source;
}

void RichTextBox::reparse() {
    const MarkdownParseResult parsed = parse_markdown(unchecked_view((*editing_).text()), document_);
    // A source within the box's bounds always parses; a failure leaves the
    // document empty, and the source is shown as markup.
    if (!parsed.succeeded()) {
        document_.clear();
    }
    markdown_plain_text(document_, plain_text_);
}

void RichTextBox::source_changed() {
    const std::string previous = std::move(plain_text_);
    ++content_revision_;
    reparse();
    reset_caret_blink();
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    publish_change(content_changed_);
    if (previous != plain_text_) {
        on_text_changed();
    }
    publish_change(selection_changed_, (*editing_).selection());
}

void RichTextBox::adopt(std::string_view source) {
    (*editing_).set_text(source);
    horizontal_offset_ = 0.0;
    vertical_offset_ = 0.0;
    source_changed();
}

void RichTextBox::set_markdown(std::string_view markdown) {
    require_mutable();
    require_source(markdown);
    adopt(markdown);
}

// The plain text: a view onto the parsed document.
std::string RichTextBox::read_view(const decltype(text)&) const {
    std::string current = plain_text_;
    return current;
}

// Writes the text as markdown that reads back as it, then adopts that source.
void RichTextBox::write_view(const decltype(text)&, std::string incoming) {
    require_mutable();
    if (!validate_utf8(incoming).valid()) {
        throw std::invalid_argument("RichTextBox text is not valid UTF-8");
    }
    const std::string source = escaped_markdown(incoming);
    require_source(source);
    adopt(source);
}

RtfConversionResult RichTextBox::set_rtf(std::span<const std::byte> rtf) {
    require_mutable();
    std::string source{};
    const RtfConversionResult result = import_rtf(rtf, source);
    if (!result.succeeded()) {
        return result;
    }
    if (source.size() > maximum_bytes) {
        const RtfConversionResult refused = RtfConversionResult::failed(RtfConversionError::limit_exceeded, 0U);
        return refused;
    }
    adopt(source);
    return result;
}

RtfConversionResult RichTextBox::rtf(std::vector<std::byte>& output) const {
    const RtfConversionResult result = export_rtf(unchecked_view((*editing_).text()), output);
    return result;
}

void RichTextBox::clear() {
    require_mutable();
    adopt({});
}

// -- settings -------------------------------------------------------------------

bool RichTextBox::read_view(const decltype(read_only)&) const {
    const bool result = (*editing_).read_only();
    return result;
}

void RichTextBox::write_view(const decltype(read_only)&, bool incoming) {
    require_mutable();
    if ((*editing_).read_only() == incoming) {
        return;
    }
    (*editing_).set_read_only(incoming);
    detail::ControlStorageAccess::set_type_focus_ring(*this, incoming);
    invalidate(Dirty::paint | Dirty::semantics);
    on_read_only_changed();
}

void RichTextBox::prepare_write(const decltype(word_wrap)&, bool&) {
    require_mutable();
}

void RichTextBox::written(const decltype(word_wrap)&) {
    layout_width_ = -1.0;
    horizontal_offset_ = 0.0;
    reset_caret_blink();
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void RichTextBox::prepare_write(const decltype(control_bar_visible)&, bool&) {
    require_mutable();
}

void RichTextBox::written(const decltype(control_bar_visible)&) {
    hot_button_.reset();
    pressed_button_.reset();
    if (heading_menu_) {
        (*heading_menu_).close();
    }
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

// An invalid font is refused; a valid one is the box's own from now on,
// even when it equals the current font.
void RichTextBox::prepare_write(const decltype(font)&, FontSpec& incoming) {
    require_mutable();
    if (!valid_font_spec(incoming)) {
        throw std::invalid_argument("RichTextBox font specification is invalid");
    }
    set_font_from_code(true);
}

void RichTextBox::written(const decltype(font)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_font_changed();
}

void RichTextBox::on_auto_scroll_changed(const Point previous_position) {
    Panel::on_auto_scroll_changed(previous_position);
    layout_client_ = {-1.0, -1.0};
    if (auto_scroll.read()) {
        return;
    }
    adjust_scrollbars(false);
    horizontal_offset_ = previous_position.x;
    vertical_offset_ = previous_position.y;
}

void RichTextBox::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    ensure_layout();
    reveal_caret_in_arrange();
    Control::arrange(final_bounds);
}

void RichTextBox::on_scroll_position_changed() {
    if (!auto_scroll.read()) {
        return;
    }
    // Explicit scrolling must not snap back to an offscreen caret at the
    // next arrange.
    reveal_pending_ = false;
}

// -- selection ------------------------------------------------------------------

detail::TextEditingEngine* RichTextBox::editing_engine() const noexcept {
    detail::TextEditingEngine* const engine = editing_.get();
    return engine;
}

void RichTextBox::apply_selection(TextSelection selection) {
    set_selection(selection);
}

void RichTextBox::set_selection(TextSelection selection, bool reveal) {
    const bool upstream = std::exchange(next_upstream_, false);
    if ((*editing_).selection() == selection) {
        if (reveal) {
            reset_caret_blink();
        }
        caret_upstream_ = upstream;
        if (reveal) {
            reveal_after_caret_move();
        }
        invalidate(Dirty::paint);
        return;
    }
    (*editing_).set_selection_value(selection);
    if (reveal) {
        reset_caret_blink();
    }
    caret_upstream_ = upstream;
    if (reveal) {
        reveal_after_caret_move();
    }
    invalidate(Dirty::paint | Dirty::semantics);
    publish_change(selection_changed_, (*editing_).selection());
}

// -- editing --------------------------------------------------------------------

bool RichTextBox::can_redo() const noexcept {
    const bool result = (*editing_).can_redo();
    return result;
}

bool RichTextBox::redo() {
    const bool result = (*editing_).redo();
    return result;
}

bool RichTextBox::replace_selection(std::string_view replacement) {
    const bool result = (*editing_).replace_selection(replacement);
    return result;
}

bool RichTextBox::delete_selection() {
    const bool result = (*editing_).delete_selection();
    return result;
}

// -- keyboard -------------------------------------------------------------------

bool RichTextBox::vertical_key(const KeyEvent& event, bool extend, bool command) {
    const std::uint32_t key = event.physical_key;
    const bool home_end = key == PhysicalKey::home || key == PhysicalKey::end;
    const bool up = key == PhysicalKey::up || key == PhysicalKey::page_up;
    const bool page = key == PhysicalKey::page_up || key == PhysicalKey::page_down;
    if (!home_end && !up && !page && key != PhysicalKey::down) {
        return false;
    }
    ensure_layout();
    const TextSelection selection = (*editing_).selection();
    const std::size_t row = caret_row();
    Utf8Offset next{};
    double goal = preferred_x_;
    if (home_end) {
        const bool first = key == PhysicalKey::home;
        if (command) {
            next = first ? Utf8Offset(0U) : (*editing_).store().utf8_size();
        } else {
            next = Utf8Offset(first ? rows_[row].offsets.front() : rows_[row].offsets.back());
        }
        next_upstream_ = !command && !first;
    } else {
        if (goal < 0.0) {
            goal = boundary_x(rows_[row], selection.caret);
        }
        std::size_t target = row;
        if (page) {
            const double step = std::max(1.0, text_rectangle().height);
            const double y = up ? rows_[row].y - step : rows_[row].y + step;
            target = row_at_y(std::max(0.0, y));
        } else if (up) {
            target = row == 0U ? 0U : row - 1U;
        } else {
            target = std::min(rows_.size() - 1U, row + 1U);
        }
        next = position_in_row(target, goal);
        next_upstream_ = next.value() == rows_[target].offsets.back();
    }
    // Taken by the reveal the selection makes.
    glide_next_reveal_ = page;
    set_selection(extend ? TextSelection{selection.anchor, next} : TextSelection{next, next});
    glide_next_reveal_ = false;
    if (!home_end) {
        preferred_x_ = goal;
    }
    return true;
}

void RichTextBox::handle_key(KeyEvent& event) {
    if (!focused_ || !enabled.read() || event.action != KeyAction::down) {
        return;
    }
    const bool extend = includes(event.modifiers, Modifier::shift);
    const bool command = command_modifier(event.modifiers);
    if (accepts_tab.read() && event.physical_key == PhysicalKey::tab && !command) {
        if (!read_only.read()) {
            static_cast<void>(replace_selection("\t"));
        }
        event.handled = true;
        return;
    }
    if (event.physical_key == PhysicalKey::enter) {
        // A composition is the input method's to commit. Enter continues a
        // list or a quote; Shift+Enter is a plain line feed.
        if (!(*editing_).composing() && !read_only.read()) {
            const bool continued = !extend && continue_list();
            if (!continued) {
                static_cast<void>(replace_selection("\n"));
            }
        }
        event.handled = true;
        return;
    }
    if (event.physical_key == PhysicalKey::escape) {
        if ((*editing_).composing()) {
            event.handled = true;
        } else if (selecting_ && has_pointer_capture()) {
            // Escape ends a selection drag, keeping what it selected so far.
            selecting_ = false;
            set_pointer_capture(false);
            event.handled = true;
        }
        // Otherwise nothing here to cancel: the key goes on unhandled.
        return;
    }
    if (command && !extend && (event.physical_key == PhysicalKey::b || event.physical_key == PhysicalKey::i ||
                               event.physical_key == PhysicalKey::k)) {
        // The control bar's keys: bold, italic and link.
        if (event.physical_key == PhysicalKey::b) {
            static_cast<void>(toggle_bold());
        } else if (event.physical_key == PhysicalKey::i) {
            static_cast<void>(toggle_italic());
        } else {
            static_cast<void>(insert_link());
        }
        event.handled = true;
        return;
    }
    if (vertical_key(event, extend, command)) {
        event.handled = true;
        return;
    }
    // The editing keys: select all, the clipboard, undo and redo, Left and
    // Right, Backspace and Delete.
    (*editing_).handle_key(event);
}

// The key raisers raise the event first; an unhandled key reaches
// handle_key, whose handling predates the raisers and reads the routed
// form.
void RichTextBox::on_key_down(KeyEventArgs& arguments) {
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

void RichTextBox::on_text_input(TextInputEvent& event) {
    if (!focused_ || !enabled.read()) {
        return;
    }
    (*editing_).handle_text_input(event);
}

// -- pointer --------------------------------------------------------------------

void RichTextBox::handle_pointer(PointerEvent& event) {
    if (!eligible_for_input()) {
        return;
    }
    const Point local = point_from_window(event.position);
    const double local_x = local.x;
    const double local_y = local.y;
    if (!selecting_ && control_bar_visible.read() && event.action != PointerAction::wheel && bar_pointer(event, local)) {
        return;
    }
    if (auto_scroll.read() && (!selecting_ || event.action == PointerAction::wheel)) {
        ensure_layout();
        scroll_pointer(event);
        if (event.handled || event.action == PointerAction::wheel) {
            return;
        }
        if (!viewport_rectangle().contains(local)) {
            return;
        }
    }
    if (event.action == PointerAction::wheel) {
        ensure_layout();
        const double step = rows_.empty() ? 16.0 : rows_.front().height;
        vertical_offset_ = std::clamp(vertical_offset_ - event.wheel_delta.y * step * 3.0, 0.0,
                                      std::max(0.0, document_height() - text_rectangle().height));
        reveal_pending_ = false;
        invalidate(Dirty::paint);
        event.handled = true;
        return;
    }
    const bool command = command_modifier(event.modifiers);
    if (event.action == PointerAction::down && event.button == PointerButton::primary) {
        const Control::Ptr lifetime = shared_from_this();
        event.handled = true;
        if (window() != nullptr) {
            static_cast<void>((*window()).request_focus(lifetime));
        }
        // The focus handlers may detach or dispose the box: nothing below
        // runs on a box that left its window (`lifetime` keeps it until the
        // press is done).
        if (!is_alive() || window() == nullptr) {
            return;
        }
        if (command) {
            // Ctrl or Cmd with a click opens a link; the caret stays.
            const stxlib::Optional<gui_forms::String> target = link_at(local_x, local_y);
            if (target.present()) {
                event.handled = true;
                publish_change(link_clicked_, (*target.value()));
                return;
            }
        }
        const Utf8Offset position = position_at(local_x, local_y);
        const bool extend = includes(event.modifiers, Modifier::shift);
        const TextSelection selection = (*editing_).selection();
        set_selection(extend ? TextSelection{selection.anchor, position} : TextSelection{position, position});
        // The selection drag starts with the capture and only if it was
        // taken: a refused capture, or handlers that drop the box, leave no
        // drag waiting for a release that may never come.
        if (!is_alive() || window() == nullptr) {
            return;
        }
        set_pointer_capture(true);
        if (!is_alive()) {
            return;
        }
        selecting_ = has_pointer_capture();
        return;
    }
    if (event.action == PointerAction::move && selecting_ && has_pointer_capture()) {
        const Utf8Offset position = position_at(local_x, local_y);
        set_selection({(*editing_).selection().anchor, position});
        event.handled = true;
        return;
    }
    if (event.action == PointerAction::move) {
        // The hand over a link while Ctrl or Cmd is held; the text cursor
        // elsewhere.
        const bool over_link = command && link_at(local_x, local_y).present();
        const CursorKind wanted = over_link ? CursorKind::hand : CursorKind::text;
        if (cursor.read() != stxlib::Optional<CursorKind>::of(wanted)) {
            cursor = stxlib::Optional<CursorKind>::of(wanted);
        }
        return;
    }
    if (event.action == PointerAction::up && event.button == PointerButton::primary && selecting_) {
        const Utf8Offset position = position_at(local_x, local_y);
        set_selection({(*editing_).selection().anchor, position});
        selecting_ = false;
        set_pointer_capture(false);
        event.handled = true;
    }
}

// The mouse raisers hand the target phase to handle_pointer, whose
// handling predates the raisers and reads the routed form.
void RichTextBox::on_mouse_down(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_down(arguments);
}

void RichTextBox::on_mouse_up(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_up(arguments);
}

void RichTextBox::on_mouse_move(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_move(arguments);
}

void RichTextBox::on_mouse_wheel(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_wheel(arguments);
}

// -- focus, caret and paint -----------------------------------------------------

void RichTextBox::reset_caret_blink() {
    caret_upstream_ = false;
    reveal_pending_ = true;
    preferred_x_ = -1.0;
    caret_visible_ = true;
    caret_frame_.disconnect();
    // A box focused in an occluded window (hidden, minimized or covered)
    // starts its blink at the window's next paint, so the window holds no
    // wake meanwhile (the macOS idle-visibility probe; ADR-016).
    const bool occluded = window() != nullptr && (*window()).occluded();
    caret_waiting_for_paint_ = occluded;
    if (!occluded) {
        schedule_caret_blink();
    }
}

void RichTextBox::schedule_caret_blink() {
    if (focused_ && attached() && window() != nullptr) {
        // ADR-016: a UI timer the box stops on blur and detachment and
        // replaces when the caret moves, so the caret stays visible for one
        // whole blink interval after each movement. It rests while the
        // window is occluded (CaretBlinkSchedule).
        // The platform's phase (audit N75); a caret that never blinks
        // stays shown with no timer.
        const std::optional<FrameInterval> phase = detail::caret_blink_phase(*window());
        if (!phase) {
            caret_frame_.disconnect();
            caret_visible_ = true;
            return;
        }
        const FrameTime now = FrameClock::now();
        const std::shared_ptr<RichTextBox> self =
            std::static_pointer_cast<RichTextBox>(shared_from_this());
        const detail::CaretBlinkSchedule schedule{window()};
        caret_frame_ = schedule(*this, *phase, now + *phase, CaretTick{self});
    }
}

void RichTextBox::CaretTick::operator()(FrameTime now) const {
    static_cast<void>(now);
    const std::shared_ptr<RichTextBox> live = box.lock();
    if (live) {
        (*live).toggle_caret();
    }
}

void RichTextBox::on_focus_changed(bool focused) {
    focused_ = focused;
    selecting_ = false;
    (*editing_).end_composition();
    if (focused_) {
        reset_caret_blink();
        reveal_after_caret_move();
    } else {
        caret_frame_.disconnect();
        caret_visible_ = false;
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

void RichTextBox::toggle_caret() {
    if (!focused_) {
        return;
    }
    if (!caret_painted_) {
        caret_frame_.disconnect();
        caret_waiting_for_paint_ = true;
        return;
    }
    // Blinking turned off since the timer started: the caret stays shown.
    const bool never = window() != nullptr && !detail::caret_blink_phase(*window());
    if (never) {
        caret_frame_.disconnect();
        if (caret_visible_) {
            return;
        }
    }
    caret_painted_ = false;
    caret_visible_ = !caret_visible_;
    invalidate(Dirty::paint);
}

void RichTextBox::on_detached_from_window() noexcept {
    caret_frame_.disconnect();
    focused_ = false;
    selecting_ = false;
    hot_button_.reset();
    pressed_button_.reset();
    (*editing_).end_composition();
    if (heading_menu_) {
        (*heading_menu_).close();
    }
}

void RichTextBox::on_paint(Painter& painter, Rect damage) {
    caret_painted_ = true;
    if (caret_waiting_for_paint_) {
        caret_waiting_for_paint_ = false;
        schedule_caret_blink();
    }
    const RichTextBox::Parts declared = parts();
    const bool themed = !has_background_override() && !has_style_override();
    // The field is the editor's well and its focus ring a part, drawn by
    // the theme's engine; an overridden field keeps the panel's own paint.
    if (themed) {
        PartPaint well;
        well.family = ControlVisualRole::editor;
        well.role = PartRole::well;
        well.bounds = declared.well.bounds;
        well.states = declared.well.drawn_state_set();
        well.key.set(PartKey{"well", {}, {}});
        paint_part(painter, *this, well);
    } else {
        Panel::on_paint(painter, damage);
    }
    paint_bar(painter);
    static_cast<void>(paint_rows(painter));
    if (!focused_) {
        return;
    }
    PartPaint ring;
    ring.family = ControlVisualRole::editor;
    ring.role = PartRole::focus;
    ring.bounds = declared.scrollable.focus.drawn_bounds();
    ring.states = declared.scrollable.focus.drawn_state_set();
    ring.key.set(PartKey{"focus", {}, {}});
    paint_part(painter, *this, ring);
}

// -- semantics ------------------------------------------------------------------

SemanticDescriptor RichTextBox::semantic_descriptor() const {
    const TextSelection selection = (*editing_).selection();
    SemanticDescriptor descriptor{};
    descriptor.role = SemanticRole::text_box;
    descriptor.name = accessible_name.read();
    // The value is the source, as shown: the text layout and the selection
    // are offsets into it.
    descriptor.value = std::string(unchecked_view((*editing_).text()));
    descriptor.description = accessible_description.read();
    if (read_only.read()) {
        descriptor.states |= SemanticState::read_only;
    }
    descriptor.text_selection.set(SemanticTextSelection{.anchor = selection.anchor, .caret = selection.caret});
    descriptor.multiline = true;
    descriptor.actions = {SemanticAction::focus};
    if (!read_only.read()) {
        descriptor.actions.push_back(SemanticAction::set_value);
    }
    descriptor.exposed = true;
    return descriptor;
}

bool RichTextBox::on_semantic_action(SemanticAction action, std::string_view value) {
    if (action == SemanticAction::set_value && !read_only.read()) {
        const Utf8Offset end = (*editing_).store().utf8_size();
        const bool replaced = (*editing_).replace(Utf8Offset(0U), end, value, TextEditKind::value);
        return replaced;
    }
    const bool handled = Panel::on_semantic_action(action, value);
    return handled;
}

SemanticTextResult RichTextBox::on_semantic_text_layout(SemanticTextLayout& layout) {
    ensure_layout();
    const Point offset = scroll_offset();
    const Point origin{text_left_ - offset.x, text_rectangle().y - offset.y};
    layout.lines.reserve(rows_.size());
    for (std::size_t index = 0U; index < rows_.size(); ++index) {
        const Row& row = rows_[index];
        const double top = origin.y + row.y;
        const Rect line_box{origin.x + row.positions.front(), top,
                            std::max(0.0, row.positions.back() - row.positions.front()), row.height};
        const TextRange<Utf8Offset> range{Utf8Offset(row.offsets.front()), Utf8Offset(row.offsets.back())};
        layout.lines.push_back({.range = range, .bounds = rectangle_to_window(line_box)});
        for (std::size_t boundary = 1U; boundary < row.offsets.size(); ++boundary) {
            const double left = row.positions[boundary - 1U];
            const double right = row.positions[boundary];
            const Rect box{origin.x + left, top, std::max(0.0, right - left), row.height};
            const TextRange<Utf8Offset> grapheme{Utf8Offset(row.offsets[boundary - 1U]),
                                                 Utf8Offset(row.offsets[boundary])};
            layout.graphemes.push_back({.range = grapheme, .line = LineIndex(index), .bounds = rectangle_to_window(box)});
        }
    }
    (*editing_).fill_word_starts(layout);
    return SemanticTextResult::done;
}

SemanticTextResult RichTextBox::on_set_semantic_text_selection(SemanticTextSelection selection) {
    const TextStore& store = (*editing_).store();
    if (!store.is_grapheme_boundary(selection.anchor) || !store.is_grapheme_boundary(selection.caret)) {
        return SemanticTextResult::off_boundary;
    }
    set_selection({selection.anchor, selection.caret});
    return SemanticTextResult::done;
}

// -- anatomy --------------------------------------------------------------------

namespace {

constexpr stx::Array<PartField<RichTextBox::Parts>, 7> rich_text_box_extra_part_fields{{
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &RichTextBox::Parts::face},
    {.declaration = {.name = "edge", .role = PartRole::edge, .composed_from = {}, .states = {}},
     .member = &RichTextBox::Parts::edge},
    {.declaration = {.name = "well", .role = PartRole::well, .composed_from = {}, .states = {}},
     .member = &RichTextBox::Parts::well},
    {.declaration = {.name = "bar", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &RichTextBox::Parts::bar},
    {.declaration = {.name = "content", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &RichTextBox::Parts::content},
    {.declaration = {.name = "caret", .role = PartRole::caret, .composed_from = {}, .states = {}},
     .member = &RichTextBox::Parts::caret},
    {.declaration = {.name = "selection", .role = PartRole::selection, .composed_from = {}, .states = {}},
     .member = &RichTextBox::Parts::selection},
}};

constexpr stx::Array<StateField<RichTextBox::States>, 10> rich_text_box_state_fields{{
    {.state = AnatomyState::normal, .member = &RichTextBox::States::normal},
    {.state = AnatomyState::pressed, .member = &RichTextBox::States::pressed},
    {.state = AnatomyState::captured, .member = &RichTextBox::States::captured},
    {.state = AnatomyState::enabled, .member = &RichTextBox::States::enabled},
    {.state = AnatomyState::disabled, .member = &RichTextBox::States::disabled},
    {.state = AnatomyState::focused, .member = &RichTextBox::States::focused},
    {.state = AnatomyState::focus_visible, .member = &RichTextBox::States::focus_visible},
    {.state = AnatomyState::read_only, .member = &RichTextBox::States::read_only},
    {.state = AnatomyState::invalid, .member = &RichTextBox::States::invalid},
    {.state = AnatomyState::pending, .member = &RichTextBox::States::pending},
}};

constexpr stx::Array<PartField<RichTextBox::ItemParts>, 3> rich_text_box_item_part_fields{{
    {.declaration = {.name = "button", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &RichTextBox::ItemParts::button},
    {.declaration = {.name = "button_label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &RichTextBox::ItemParts::button_label},
    {.declaration = {.name = "button_glyph", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &RichTextBox::ItemParts::button_glyph},
}};

constexpr stx::Array<StateField<RichTextBox::ItemStates>, 6> rich_text_box_item_state_fields{{
    {.state = AnatomyState::hot, .member = &RichTextBox::ItemStates::hot},
    {.state = AnatomyState::pressed, .member = &RichTextBox::ItemStates::pressed},
    {.state = AnatomyState::checked, .member = &RichTextBox::ItemStates::checked},
    {.state = AnatomyState::indeterminate, .member = &RichTextBox::ItemStates::indeterminate},
    {.state = AnatomyState::disabled, .member = &RichTextBox::ItemStates::disabled},
    {.state = AnatomyState::open, .member = &RichTextBox::ItemStates::open},
}};

constexpr stx::Array<PartDeclaration, scrollable_detail::part_count + 7> rich_text_box_parts =
    joined_declarations(scrollable_detail::parts, part_declarations(rich_text_box_extra_part_fields));
constexpr stx::Array<AnatomyState, 10> rich_text_box_states = state_declarations(rich_text_box_state_fields);
constexpr stx::Array<PartDeclaration, 3> rich_text_box_item_parts =
    part_declarations(rich_text_box_item_part_fields);
constexpr stx::Array<AnatomyState, 6> rich_text_box_item_states =
    state_declarations(rich_text_box_item_state_fields);

constexpr stx::Array<ItemSystemDeclaration, 1> rich_text_box_item_systems{{
    {.name = "bar_button", .parts = rich_text_box_item_parts, .states = rich_text_box_item_states,
     .custom_states = {}},
}};

constexpr ControlAnatomy rich_text_box_anatomy{
    .control_id = "rich_text_box",
    .parts = rich_text_box_parts,
    .states = rich_text_box_states,
    .custom_states = {},
    .item_systems = rich_text_box_item_systems,
};

// The events RichTextBox adds to those of Panel, in declaration order.
constexpr stx::Array<InteractionDeclaration, 4> rich_text_box_interactions{{
    {.name = "text_changed", .payload = "std::string", .mutable_payload = false},
    {.name = "content_changed", .payload = "", .mutable_payload = false},
    {.name = "selection_changed", .payload = "TextSelection", .mutable_payload = false},
    {.name = "link_clicked", .payload = "std::string", .mutable_payload = false},
}};

} // namespace

const ControlAnatomy& RichTextBox::anatomy() const noexcept {
    return rich_text_box_anatomy;
}

RichTextBox::Parts RichTextBox::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(), record.scrollable);
    read_parts(anatomy(), rich_text_box_extra_part_fields, published.parts(), record);
    return record;
}

RichTextBox::States RichTextBox::states() const {
    States record;
    read_states(rich_text_box_state_fields, anatomy_states(), record);
    return record;
}

void RichTextBox::publish_part_geometry(std::span<PartGeometry> geometry) const {
    // The caret and selection follow the layout of the last paint, which is
    // what the window shows.
    const Rect bounds = local_bounds();
    const bool themed = !has_background_override() && !has_style_override();
    const Panel::Parts panel = panel_parts();
    Parts record;
    record.scrollable = panel.scrollable;
    if (!themed) {
        record.face = panel.face;
        record.edge = panel.edge;
    }
    record.well = PartGeometry::from_bounds(bounds);
    if (control_bar_visible.read()) {
        record.bar = PartGeometry::from_bounds({1.0, 1.0, std::max(0.0, bounds.width - 2.0), bar_height() - 1.0});
    }
    const Rect viewport = text_rectangle();
    record.content = PartGeometry::from_bounds(viewport);
    if (!rows_.empty()) {
        const TextSelection selection = (*editing_).selection();
        const Point offset = scroll_offset();
        const Point origin{text_left_ - offset.x, viewport.y - offset.y};
        if (selection.empty()) {
            const Row& row = rows_[caret_row()];
            const double x = origin.x + boundary_x(row, selection.caret);
            // The one-unit caret stroke is centred on its boundary.
            const Rect caret{x - 0.5, origin.y + row.y, 1.0, row.height};
            record.caret = PartGeometry::from_bounds(Rect::intersection(caret, viewport));
        } else {
            Rect united{};
            bool any = false;
            for (const Row& row : rows_) {
                const stxlib::Optional<Rect> band = selection_band(row);
                if (band.absent()) {
                    continue;
                }
                const Rect placed{origin.x + ((*band.value())).x, origin.y + ((*band.value())).y, ((*band.value())).width, ((*band.value())).height};
                united = any ? Rect::united(united, placed) : placed;
                any = true;
            }
            if (any) {
                record.selection = PartGeometry::from_bounds(Rect::intersection(united, viewport));
            }
        }
    }
    // Where and in which states on_paint draws them: the field in the
    // control's states without hot; the focus ring inset 1, focus visible;
    // the caret uncut, whenever the caret is drawn (with or without a
    // selection); the selection's plates selected.
    AnatomyStateSet field_states = anatomy_states();
    field_states.erase(AnatomyState::hot);
    record.well.drawn_states.set(field_states);
    record.scrollable.focus.drawn.set(Rect{1.0, 1.0, std::max(0.0, bounds.width - 2.0),
                                           std::max(0.0, bounds.height - 2.0)});
    AnatomyStateSet ring_states = field_states;
    ring_states.insert(AnatomyState::focus_visible);
    record.scrollable.focus.drawn_states.set(ring_states);
    if (!rows_.empty()) {
        const Point offset = scroll_offset();
        const Point origin{text_left_ - offset.x, viewport.y - offset.y};
        const Row& caret_row_ref = rows_[caret_row()];
        const double caret_x = origin.x + boundary_x(caret_row_ref, (*editing_).selection().caret);
        record.caret.drawn.set(Rect{caret_x - 0.5, origin.y + caret_row_ref.y, 1.0, caret_row_ref.height});
        record.caret.drawn_states.set(field_states);
    }
    AnatomyStateSet selected_states = field_states;
    selected_states.insert(AnatomyState::selected);
    record.selection.drawn_states.set(selected_states);
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), rich_text_box_extra_part_fields, record, geometry);
}

void RichTextBox::publish_realized_item_geometry(std::size_t item, std::span<PartGeometry> geometry) const {
    require_realized_item(item);
    const ItemParts record = bar_item_parts(item);
    write_item_parts(anatomy().item_systems.front(), rich_text_box_item_part_fields, record, geometry);
}

std::vector<RichTextBox::Item> RichTextBox::realized_items() const {
    const std::size_t count = realized_item_count();
    std::vector<Item> records{};
    records.reserve(count);
    for (std::size_t item = 0U; item < count; ++item) {
        const PartGeometryBuffer published = published_realized_item_geometry(item);
        Item record{};
        record.index = item;
        record.stable_id = realized_item_stable_id(item);
        record.button = static_cast<RichTextBarButton>(item);
        read_item_parts(anatomy().item_systems.front(), rich_text_box_item_part_fields, published.parts(),
                        record.parts);
        read_states(rich_text_box_item_state_fields, realized_item_anatomy_states(item), record.states);
        records.push_back(std::move(record));
    }
    return records;
}

AnatomyStateSet RichTextBox::anatomy_states() const {
    AnatomyStateSet states = ScrollableControl::anatomy_states();
    if (read_only.read()) {
        states.insert(AnatomyState::read_only);
    }
    if (visual_status() == ControlVisualStatus::invalid) {
        states.insert(AnatomyState::invalid);
    } else if (visual_status() == ControlVisualStatus::pending) {
        states.insert(AnatomyState::pending);
    } else {
        // Normal: no status state.
    }
    return states;
}

void RichTextBox::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), rich_text_box_interactions.begin(), rich_text_box_interactions.end());
}

// property_codemod begin RichTextBox (tools/property_families/rich_text_box.json; generated, do not edit)

namespace {

constexpr PropertySpec rich_text_box_text_spec{
    .name = "text",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The plain text of the document.",
    .default_value = PropertyDefault::text(""),
    .effects = invalidation::text_content,
    .operations = {true, true, false, true},
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, RichTextBox::rich_text_box_property_count>& RichTextBox::rich_text_box_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 1U> own{{
        {"text", &describe_property<rich_text_box_text_spec>,
         &read_cell_entry<RichTextBox, decltype(&RichTextBox::text), &RichTextBox::text>,
         &write_cell_entry<RichTextBox, decltype(&RichTextBox::text), &RichTextBox::text>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<RichTextBox, decltype(&RichTextBox::text_changed_), &RichTextBox::text_changed_>},
    }};
    static_assert(property_names_distinct(own), "RichTextBox's property table names a property twice");
    static const std::array<PropertyEntry, rich_text_box_property_count> entries =
        join_property_tables(Panel::panel_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> RichTextBox::property_table() const noexcept {
    const std::array<PropertyEntry, rich_text_box_property_count>& entries = rich_text_box_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void RichTextBox::on_text_changed() {
    publish_change(text_changed_, text.read());
}

void RichTextBox::on_read_only_changed() {}

void RichTextBox::prepare_write(const decltype(accepts_tab)&, bool&) {
    require_mutable();
}

void RichTextBox::written(const decltype(accepts_tab)&) {
    on_accepts_tab_changed();
}

void RichTextBox::on_accepts_tab_changed() {}

void RichTextBox::on_font_changed() {}

// property_codemod end RichTextBox

} // namespace gui_forms
