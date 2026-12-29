// TokenBox: an editor whose accepted entries become removable tokens. The
// main sequence: the editor's events (committed, a delimiter in its text, an
// accepted completion) call accept_entry; layout_for places the tokens and
// the editor's field, and every reader of geometry goes through it;
// on_key_preview and the mouse raisers select and remove tokens.

#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/controls/token_box.hpp"

#include "../../../core/failure/proven_calls.hpp"
#include "../input_control_utilities.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/layout/types/layout_types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>

namespace gui_forms {
using namespace input_control_detail;

namespace {

// Whether `held` holds the token `id`.
bool holds_token(const stxlib::Optional<TokenId>& held, TokenId id) noexcept {
    const TokenId* const present = held.value();
    const bool holds = present != nullptr && *present == id;
    return holds;
}

// Logical units, before the text scale: the box's inner padding, a token's
// height, the pitch of its lines, the gap between tokens, the label's
// leading padding, the close glyph's side and the gap before it, and the
// narrowest field the editor keeps on a line.
constexpr double box_padding = 3.0;
constexpr double token_height = 22.0;
constexpr double line_pitch = 26.0;
constexpr double token_gap = 4.0;
constexpr double label_padding = 7.0;
constexpr double close_side = 14.0;
constexpr double close_gap = 3.0;
constexpr double minimum_field_width = 60.0;

bool space(char byte) noexcept {
    const bool result = byte == ' ';
    return result;
}

// The text without its leading and trailing ASCII spaces.
std::string_view trimmed(std::string_view text GUI_FORMS_LIFETIMEBOUND) noexcept {
    std::size_t first = 0U;
    while (first < text.size() && space(text[first])) {
        ++first;
    }
    std::size_t last = text.size();
    while (last > first && space(text[last - 1U])) {
        --last;
    }
    const std::string_view result = text_slice(text, first, last - first);
    return result;
}

bool admitted_delimiter(char byte) noexcept {
    const unsigned char value = static_cast<unsigned char>(byte);
    const bool punctuation = value >= 0x21U && value <= 0x7EU &&
        !((value >= '0' && value <= '9') || (value >= 'A' && value <= 'Z') ||
          (value >= 'a' && value <= 'z'));
    const bool result = punctuation || byte == ' ';
    return result;
}

} // namespace

TokenBox::TokenBox(StableId stable_id) : Control(std::move(stable_id)) {
    set_paint_plane(PaintPlane::control);
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::text);
    paint_declared_parts(typeid(TokenBox));
}

TokenBox::~TokenBox() {
    editor_commit_.disconnect();
    editor_text_.disconnect();
    editor_completion_.disconnect();
    editor_focus_.disconnect();
}

void TokenBox::initialize_control_tree() {
    const std::string prefix(stable_id().value());
    editor_ = make_control<TextBox>(StableId(prefix + ".editor"));
    (*editor_).border_style = BorderStyle::none;
    (*editor_).font = font.read();
    (*editor_).set_auto_complete_anchor(shared_from_this());
    // Enter turns the typed text into a token (editor_committed); with
    // nothing typed it goes on to the window's accept button (W decision 6),
    // so the editor accepts Enter only while it holds an entry.
    (*editor_).accepts_enter = false;
    add_child(editor_);
    editor_commit_ = (*editor_).committed().subscribe(*this,
        Delegate<const std::string&>::bind<TokenBox, &TokenBox::editor_committed>(*this));
    editor_text_ = (*editor_).text_changed().subscribe(*this,
        Delegate<const std::string&>::bind<TokenBox, &TokenBox::editor_text_changed>(*this));
    editor_completion_ = (*editor_).auto_complete_accepted().subscribe(*this,
        Delegate<const std::string&>::bind<TokenBox, &TokenBox::editor_completion_accepted>(*this));
    editor_focus_ = (*editor_).focus_observed().subscribe(*this,
        Delegate<bool>::bind<TokenBox, &TokenBox::editor_focus_changed>(*this));
}

// -- tokens ------------------------------------------------------------------

TokenId TokenBox::add_token(std::string text) {
    require_mutable();
    if (!validate_utf8(text).valid()) {
        throw std::invalid_argument("TokenBox token text must be valid UTF-8");
    }
    const std::string_view kept = trimmed(text);
    if (kept.empty()) {
        throw std::invalid_argument("TokenBox token text may not be empty");
    }
    const TokenId id{next_id_};
    ++next_id_;
    Token token{.id = id, .text = std::string(kept)};
    tokens_.push_back(token);
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    publish_change(token_added_, token);
    return id;
}

stxlib::Optional<std::size_t> TokenBox::token_index(TokenId id) const noexcept {
    for (std::size_t index = 0U; index < tokens_.size(); ++index) {
        if (tokens_[index].id == id) {
            return stxlib::Optional<std::size_t>::of(index);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

bool TokenBox::remove_token(TokenId id) {
    require_mutable();
    const stxlib::Optional<std::size_t> index = token_index(id);
    if (index.absent()) {
        return false;
    }
    remove_at(*index.value());
    return true;
}

void TokenBox::remove_at(std::size_t index) {
    // The control as its handlers' caller (audit 2026-12-20 Q21-004):
    // a handler may drop the last reference to it, so survival is the
    // token's to say before is_alive() (disposed) is read.
    const detail::Survival<TokenBox> self = detail::survival_of(*this);
    const Token removed = tokens_[index];
    tokens_.erase(tokens_.begin() + static_cast<std::ptrdiff_t>(index));
    if (holds_token(hot_, removed.id)) {
        hot_.reset();
    }
    if (holds_token(pressed_close_, removed.id)) {
        pressed_close_.reset();
    }
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    if (holds_token(selected_, removed.id)) {
        set_selected(stxlib::Optional<TokenId>::none());
        if (!self.survived() || !is_alive()) {
            return;
        }
    }
    publish_change(token_removed_, removed);
}

void TokenBox::clear_tokens() {
    require_mutable();
    // The control as its handlers' caller (audit 2026-12-20 Q21-004):
    // a handler may drop the last reference to it, so survival is the
    // token's to say before is_alive() (disposed) is read.
    const detail::Survival<TokenBox> self = detail::survival_of(*this);
    while (!tokens_.empty() && self.survived() && is_alive()) {
        remove_at(tokens_.size() - 1U);
    }
}

void TokenBox::select_token(stxlib::Optional<TokenId> id) {
    require_mutable();
    if (id.present() && token_index(*id.value()).absent()) {
        throw std::invalid_argument("TokenBox can select only one of its own tokens");
    }
    set_selected(id);
}

void TokenBox::set_selected(stxlib::Optional<TokenId> id) {
    if (selected_ == id) {
        return;
    }
    selected_ = id;
    invalidate(Dirty::paint | Dirty::semantics);
    publish_change(selected_token_changed_, selected_);
}

// The font's hooks: an invalid specification is refused; a new font
// reaches the inner editor too.
void TokenBox::prepare_write(const decltype(font)&, FontSpec& incoming) {
    require_mutable();
    if (!valid_font_spec(incoming)) {
        throw std::invalid_argument("TokenBox font specification is invalid");
    }
    set_font_from_code(true);
}

void TokenBox::written(const decltype(font)&) {
    if (editor_) {
        (*editor_).font = font.read();
    }
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    on_font_changed();
}

// The auto-complete views: the inner editor owns the settings (see TextBox).
void TokenBox::write_view(const decltype(auto_complete_mode)&, AutoCompleteMode incoming) {
    require_mutable();
    (*editor_).auto_complete_mode = incoming;
}

AutoCompleteMode TokenBox::read_view(const decltype(auto_complete_mode)&) const {
    const AutoCompleteMode mode = (*editor_).auto_complete_mode.read();
    return mode;
}

void TokenBox::write_view(const decltype(auto_complete_source)&, AutoCompleteSource incoming) {
    require_mutable();
    (*editor_).auto_complete_source = incoming;
}

AutoCompleteSource TokenBox::read_view(const decltype(auto_complete_source)&) const {
    const AutoCompleteSource source = (*editor_).auto_complete_source.read();
    return source;
}

void TokenBox::write_view(const decltype(auto_complete_custom_source)&,
                          std::shared_ptr<AutoCompleteStringCollection> incoming) {
    require_mutable();
    (*editor_).auto_complete_custom_source = std::move(incoming);
}

std::shared_ptr<AutoCompleteStringCollection> TokenBox::read_view(const decltype(auto_complete_custom_source)&) const {
    std::shared_ptr<AutoCompleteStringCollection> source = (*editor_).auto_complete_custom_source.read();
    return source;
}

// -- the editor's events -----------------------------------------------------

void TokenBox::accept_entry(std::string_view entry) {
    const std::string_view kept = trimmed(entry);
    if (kept.empty() || !validate_utf8(kept).valid()) {
        return;
    }
    const std::string text(kept);
    synchronizing_ = true;
    (*editor_).text = std::string{};
    synchronizing_ = false;
    static_cast<void>(add_token(text));
}

void TokenBox::split_delimited(const std::string& text) {
    // The control as its handlers' caller (audit 2026-12-20 Q21-004):
    // a handler may drop the last reference to it, so survival is the
    // token's to say before is_alive() (disposed) is read.
    const detail::Survival<TokenBox> self = detail::survival_of(*this);
    // Every delimited piece but the last becomes a token; the last stays in
    // the editor, still being typed.
    const std::string& ends = delimiters.read();
    std::vector<std::string> pieces;
    std::size_t start = 0U;
    for (std::size_t index = 0U; index < text.size(); ++index) {
        if (ends.find(text[index]) == std::string::npos) {
            continue;
        }
        pieces.emplace_back(text, start, index - start);
        start = index + 1U;
    }
    std::string rest(text, start, std::string::npos);
    synchronizing_ = true;
    (*editor_).text = std::move(rest);
    synchronizing_ = false;
    for (const std::string& piece : pieces) {
        const std::string_view kept = trimmed(piece);
        if (kept.empty()) {
            continue;
        }
        static_cast<void>(add_token(std::string(kept)));
        if (!self.survived() || !is_alive()) {
            return;
        }
    }
}

void TokenBox::editor_committed(const std::string& text) {
    accept_entry(text);
}

void TokenBox::editor_completion_accepted(const std::string& text) {
    accept_entry(text);
}

void TokenBox::editor_text_changed(const std::string& text) {
    // The control as its handlers' caller (audit 2026-12-20 Q21-004):
    // a handler may drop the last reference to it, so survival is the
    // token's to say before is_alive() (disposed) is read.
    const detail::Survival<TokenBox> self = detail::survival_of(*this);
    // An entry of only spaces would make no token: Enter passes on then too.
    const bool entry = !trimmed(text).empty();
    if ((*editor_).accepts_enter.read() != entry) {
        (*editor_).accepts_enter = entry;
    }
    if (synchronizing_) {
        return;
    }
    // Typing goes back to the editor from a selected token.
    if (selected_.present()) {
        set_selected(stxlib::Optional<TokenId>::none());
        if (!self.survived() || !is_alive()) {
            return;
        }
    }
    // Any delimiter in the text (none without delimiters) splits it.
    const bool delimited = text.find_first_of(delimiters.read()) != std::string::npos;
    if (delimited) {
        split_delimited(text);
    }
}

void TokenBox::editor_focus_changed(bool focused) {
    editor_focused_ = focused;
    // A selected token is a keyboard position in the editor's focus.
    if (!focused && selected_.present()) {
        set_selected(stxlib::Optional<TokenId>::none());
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

// -- layout ------------------------------------------------------------------

TokenBox::Layout TokenBox::layout_for(double width, double height) const {
    Layout placed;
    const double scale = effective_text_scale();
    const double padding = box_padding;
    const double face_height = token_height * scale;
    const double pitch = line_pitch * scale;
    const double inner_right = std::max(padding, width - padding);
    const FontSpec token_font = text_font(font.read());
    double x = padding;
    double y = padding;
    placed.tokens.reserve(tokens_.size());
    for (std::size_t index = 0U; index < tokens_.size(); ++index) {
        const ResolvedTextLayout text = resolve_text_layout_utf8(tokens_[index].text, token_font);
        const double label_width = std::ceil(text.logical_size.width);
        const double face_width = label_padding + label_width + close_gap + close_side * scale + close_gap;
        // A token that does not fit the rest of the line starts the next
        // one, unless it is the first on its line.
        if (x + face_width > inner_right && x > padding) {
            x = padding;
            y += pitch;
        }
        TokenPlacement placement;
        placement.index = index;
        placement.face = Rect{x, y, std::min(face_width, inner_right - x), face_height};
        placement.label = Rect{x + label_padding, y, label_width, face_height};
        const double glyph = close_side * scale;
        placement.close = Rect{x + label_padding + label_width + close_gap,
                               y + (face_height - glyph) * 0.5, glyph, glyph};
        // Only tokens whose line fits the box are laid out.
        if (y + face_height <= height - padding + 0.5) {
            placed.tokens.push_back(placement);
        }
        x += face_width + token_gap;
    }
    if (inner_right - x < minimum_field_width && x > padding) {
        x = padding;
        y += pitch;
    }
    placed.field = Rect{x, y, std::max(0.0, inner_right - x), face_height};
    placed.height = y + face_height + padding;
    return placed;
}

TokenBox::Layout TokenBox::layout() const {
    const Rect bounds = client_rectangle();
    const Layout placed = layout_for(bounds.width, bounds.height);
    return placed;
}

// The width a TokenBox offered none measures at.
constexpr double natural_token_box_width = 240.0;

Size TokenBox::measure(Size available) {
    // Offered no width, a box of 240 units, its tokens wrapping in it.
    const double width = offered_or_natural(available.width, natural_token_box_width);
    const Layout placed = layout_for(width, std::numeric_limits<double>::infinity());
    const Size desired{width, placed.height};
    return desired;
}

void TokenBox::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    if (!editor_) {
        return;
    }
    const Layout placed = layout_for(final_bounds.width, final_bounds.height);
    set_child_layout(editor_, placed.field);
}

std::string TokenBox::token_stable_id(TokenId id) const {
    const std::string result = std::string(stable_id().value()) + ".token." + std::to_string(id.value);
    return result;
}

bool TokenBox::focus_visible() const noexcept {
    const bool result = editor_focused_ && surface_focus_cue_visible();
    return result;
}

AnatomyStateSet TokenBox::token_states(std::size_t index) const {
    AnatomyStateSet states;
    const TokenId id = tokens_[index].id;
    if (holds_token(selected_, id)) {
        states.insert(AnatomyState::selected);
        if (focus_visible()) {
            states.insert(AnatomyState::focus_visible);
        }
    }
    if (holds_token(hot_, id)) {
        states.insert(AnatomyState::hot);
    }
    return states;
}

// -- paint -------------------------------------------------------------------

void TokenBox::on_paint(Painter& painter, Rect) {
    const TokenBox::Parts declared = parts();
    PartPaint well{.role = PartRole::well, .bounds = declared.well.bounds, .states = declared.well.drawn_state_set(),
                   .family = ControlVisualRole::editor};
    well.key.set(PartKey{"well", {}, {}});
    paint_part(painter, *this, well);
    const Layout placed = layout();
    const FontSpec token_font = text_font(font.read());
    for (const TokenPlacement& placement : placed.tokens) {
        const Token& token = tokens_[placement.index];
        PartItemScope scope(painter, *this, PartItemIdentity{placement.index, 0U}, placement.face);
        // The token's states, as the item declaration draws its face, label
        // and focus with (the same function).
        const AnatomyStateSet states = token_states(placement.index);
        const std::string token_id = token_stable_id(token.id);
        const stxlib::Optional<std::size_t> token_index = stxlib::Optional<std::size_t>::of(placement.index);
        // No vocabulary atom names a token: its plate is a chip of the
        // choice family, the family whose selected state marks a chosen
        // item (an owner vocabulary decision).
        PartPaint part{.role = PartRole::chip, .bounds = placement.face, .states = states,
                       .family = ControlVisualRole::choice};
        part.key.set(PartKey{"token_face", token_id, token_index});
        paint_part(painter, *this, part);
        part.role = PartRole::label;
        part.bounds = placement.label;
        part.text = lend_paint_text(token.text);
        part.font = token_font;
        part.key.set(PartKey{"token_label", token_id, token_index});
        paint_part(painter, *this, part);
        part.text = {};
        part.role = PartRole::glyph;
        part.bounds = placement.close;
        part.mark = PartMark::close;
        AnatomyStateSet close_states;
        if (holds_token(hot_, token.id) && hot_close_) {
            close_states.insert(AnatomyState::hot);
        }
        if (holds_token(pressed_close_, token.id)) {
            close_states.insert(AnatomyState::pressed);
        }
        part.states = close_states;
        part.key.set(PartKey{"token_close", token_id, token_index});
        paint_part(painter, *this, part);
        part.mark = PartMark::none;
        part.role = PartRole::focus;
        part.bounds = placement.face;
        part.states = states;
        part.key.set(PartKey{"token_focus", token_id, token_index});
        paint_part(painter, *this, part);
    }
    PartPaint focus{.role = PartRole::focus, .bounds = declared.focus.bounds,
                    .states = declared.focus.drawn_state_set(), .family = ControlVisualRole::editor};
    focus.key.set(PartKey{"focus", {}, {}});
    paint_part(painter, *this, focus);
}

// -- input -------------------------------------------------------------------

TokenBox::TokenHit TokenBox::hit_token(Point window_point) const {
    TokenHit hit;
    const ScaleFrame local_frame = window_frame();
    const Point local = frame_to_inner(local_frame, window_point);
    const Layout placed = layout();
    for (const TokenPlacement& placement : placed.tokens) {
        if (!placement.face.contains(local)) {
            continue;
        }
        hit.index.set(placement.index);
        hit.close = placement.close.contains(local);
        return hit;
    }
    return hit;
}

void TokenBox::handle_pointer(PointerEvent& event) {
    if (!eligible_for_input()) {
        return;
    }
    const TokenHit hit = hit_token(event.position);
    if (event.action == PointerAction::move || event.action == PointerAction::leave) {
        stxlib::Optional<TokenId> hot{};
        if (event.action == PointerAction::move && hit.index.present()) {
            hot.set(tokens_[*hit.index.value()].id);
        }
        const bool close = event.action == PointerAction::move && hit.close;
        if (hot != hot_ || close != hot_close_) {
            hot_ = hot;
            hot_close_ = close;
            invalidate(Dirty::paint);
        }
        return;
    }
    if (event.button != PointerButton::primary) {
        return;
    }
    if (event.action == PointerAction::down) {
        // The focus moves first: the losing control's focus handlers run
        // inside request_focus and may edit the tokens or drop the box, so
        // the box is held and the press is hit-tested again afterwards
        // against the tokens that remain (A-gf-controls-09-F8).
        const Control::Ptr retained = weak_from_this().lock();
        Window* const host = window();
        if (host != nullptr) {
            static_cast<void>((*host).request_focus(editor_));
        }
        if (!is_alive() || !eligible_for_input()) {
            event.handled = true;
            return;
        }
        const TokenHit pressed = hit_token(event.position);
        if (pressed.index.present() && pressed.close) {
            // The close glyph acts on release over it, as a button does.
            pressed_close_.set(tokens_[*pressed.index.value()].id);
            set_pointer_capture(true);
            invalidate(Dirty::paint);
        } else if (pressed.index.present()) {
            set_selected(stxlib::Optional<TokenId>::of(tokens_[*pressed.index.value()].id));
        } else {
            set_selected(stxlib::Optional<TokenId>::none());
        }
        event.handled = true;
        return;
    }
    if (event.action == PointerAction::up && pressed_close_.present()) {
        // The release over the close glyph is judged before the capture is
        // released: the release raises capture-changed handlers, which may
        // edit the tokens or drop the box (audit 2026-12-20 Q33-001); after
        // it the token is an identity, reached through the token.
        const TokenId pressed = *pressed_close_.value();
        const bool over_close = hit.index.present() && hit.close && tokens_[*hit.index.value()].id == pressed;
        pressed_close_.reset();
        const detail::Survival<TokenBox> self = detail::survival_of(*this);
        set_pointer_capture(false);
        event.handled = true;
        TokenBox* const reached = self.reach();
        if (reached == nullptr || !(*reached).is_alive()) {
            return;
        }
        (*reached).invalidate(Dirty::paint);
        if (over_close) {
            static_cast<void>((*reached).remove_token(pressed));
        }
    }
}

// The mouse raisers hand the target phase to handle_pointer, whose
// handling predates the raisers and reads the routed form.
void TokenBox::on_mouse_down(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_down(arguments);
}

void TokenBox::on_mouse_up(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_up(arguments);
}

void TokenBox::on_mouse_move(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_move(arguments);
}

void TokenBox::on_mouse_wheel(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_wheel(arguments);
}

void TokenBox::on_mouse_leave() {
    PointerEvent leave{};
    leave.action = PointerAction::leave;
    handle_pointer(leave);
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_leave();
}

void TokenBox::on_key_preview(KeyEvent& event) {
    if (!editor_ || !enabled.read() || event.action != KeyAction::down) {
        return;
    }
    // The editor's suggestion list has the keys while it is open.
    if ((*editor_).auto_complete_open()) {
        return;
    }
    const std::uint32_t key = event.physical_key;
    if (event.modifiers != Modifier::none) {
        return;
    }
    if (selected_.present()) {
        const stxlib::Optional<std::size_t> found = token_index(*selected_.value());
        const std::size_t* const index = found.value();
        if (index == nullptr) {
            set_selected(stxlib::Optional<TokenId>::none());
            return;
        }
        if (key == PhysicalKey::backspace || key == PhysicalKey::delete_forward) {
            remove_at(*index);
            event.handled = true;
        } else if (key == PhysicalKey::left) {
            const std::size_t previous = *index == 0U ? 0U : *index - 1U;
            set_selected(stxlib::Optional<TokenId>::of(tokens_[previous].id));
            event.handled = true;
        } else if (key == PhysicalKey::right) {
            // Past the last token the editor has the caret again.
            if (*index + 1U < tokens_.size()) {
                set_selected(stxlib::Optional<TokenId>::of(tokens_[*index + 1U].id));
            } else {
                set_selected(stxlib::Optional<TokenId>::none());
            }
            event.handled = true;
        } else if (key == PhysicalKey::home) {
            set_selected(stxlib::Optional<TokenId>::of(tokens_.front().id));
            event.handled = true;
        } else if (key == PhysicalKey::end || key == PhysicalKey::escape) {
            set_selected(stxlib::Optional<TokenId>::none());
            event.handled = true;
        }
        return;
    }
    const TextSelection caret = (*editor_).selection();
    const bool at_start = caret.empty() && caret.caret == Utf8Offset(0U);
    if (at_start && !tokens_.empty() && (key == PhysicalKey::backspace || key == PhysicalKey::left)) {
        // Backspace or Left at the start selects the last token; a second
        // Backspace removes it.
        set_selected(stxlib::Optional<TokenId>::of(tokens_.back().id));
        event.handled = true;
    }
}

void TokenBox::on_detached_from_window() noexcept {
    hot_.reset();
    hot_close_ = false;
    pressed_close_.reset();
    editor_focused_ = false;
}

// -- semantics ---------------------------------------------------------------

SemanticDescriptor TokenBox::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    // No semantic role names a token field: it is published as the list of
    // its tokens, with the editor as a child (an owner vocabulary decision).
    descriptor.role = SemanticRole::list;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.actions = {SemanticAction::focus};
    descriptor.exposed = true;
    return descriptor;
}

std::vector<SemanticNode> TokenBox::semantic_virtual_children() const {
    std::vector<SemanticNode> nodes;
    const ScaleFrame local_frame = window_frame();
    const Layout placed = layout();
    nodes.reserve(placed.tokens.size());
    for (const TokenPlacement& placement : placed.tokens) {
        const Token& token = tokens_[placement.index];
        SemanticNode node;
        node.stable_id = token_stable_id(token.id);
        node.runtime_id = virtual_semantic_runtime_id(node.stable_id);
        node.role = SemanticRole::list_item;
        node.name = token.text;
        node.position_in_set.set(placement.index + 1U);
        node.set_size.set(tokens_.size());
        node.bounds = frame_to_outer(local_frame, placement.face);
        node.states = SemanticState::visible;
        if (effectively_enabled()) {
            node.states |= SemanticState::enabled;
        }
        if (holds_token(selected_, token.id)) {
            node.states |= SemanticState::selected;
        }
        node.actions = {SemanticAction::select};
        // The close glyph is a button of its own, so a token can be removed
        // without the keyboard.
        SemanticNode remove;
        remove.stable_id = node.stable_id + ".remove";
        remove.runtime_id = virtual_semantic_runtime_id(remove.stable_id);
        remove.role = SemanticRole::button;
        remove.name = "Remove " + token.text;
        remove.bounds = frame_to_outer(local_frame, placement.close);
        remove.states = SemanticState::visible;
        if (effectively_enabled()) {
            remove.states |= SemanticState::enabled;
        }
        remove.actions = {SemanticAction::press};
        node.children.push_back(std::move(remove));
        nodes.push_back(std::move(node));
    }
    return nodes;
}

bool TokenBox::on_semantic_action(SemanticAction action, std::string_view value) {
    Window* const host = window();
    if (action == SemanticAction::focus && editor_ && host != nullptr) {
        const bool focused = (*host).request_focus(editor_);
        return focused;
    }
    const bool handled = Control::on_semantic_action(action, value);
    return handled;
}

bool TokenBox::on_semantic_child_action(std::string_view id, SemanticAction action, std::string_view) {
    // The token is found first and acted on after the walk: selecting and
    // removing both change tokens_ (and run handlers that may), so neither
    // runs under the walk.
    stxlib::Optional<TokenId> selected{};
    stxlib::Optional<TokenId> removed{};
    for (const Token& token : tokens_) {
        const std::string node = token_stable_id(token.id);
        if (id == node && action == SemanticAction::select) {
            selected.set(token.id);
            break;
        }
        if (id == node + ".remove" && action == SemanticAction::press) {
            removed.set(token.id);
            break;
        }
    }
    if (selected.present()) {
        set_selected(selected);
        return true;
    }
    if (removed.present()) {
        static_cast<void>(remove_token(*removed.value()));
        return true;
    }
    return false;
}

// -- anatomy -----------------------------------------------------------------

namespace {

constexpr stx::Array<AnatomyState, 2> close_part_states{{AnatomyState::hot, AnatomyState::pressed}};

constexpr stx::Array<PartField<TokenBox::Parts>, 4> token_box_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &TokenBox::Parts::region},
    {.declaration = {.name = "well", .role = PartRole::well, .composed_from = {}, .states = {}},
     .member = &TokenBox::Parts::well},
    {.declaration = {.name = "field", .role = PartRole::well, .composed_from = "text_box", .states = {}},
     .member = &TokenBox::Parts::field},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &TokenBox::Parts::focus},
}};

constexpr stx::Array<PartField<TokenBox::ItemParts>, 4> token_item_part_fields{{
    {.declaration = {.name = "token_face", .role = PartRole::chip, .composed_from = {}, .states = {}},
     .member = &TokenBox::ItemParts::token_face},
    {.declaration = {.name = "token_label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &TokenBox::ItemParts::token_label},
    {.declaration = {.name = "token_close", .role = PartRole::glyph, .composed_from = {},
                     .states = close_part_states},
     .member = &TokenBox::ItemParts::token_close},
    {.declaration = {.name = "token_focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &TokenBox::ItemParts::token_focus},
}};

constexpr stx::Array<StateField<TokenBox::ItemStates>, 3> token_item_state_fields{{
    {.state = AnatomyState::selected, .member = &TokenBox::ItemStates::selected},
    {.state = AnatomyState::hot, .member = &TokenBox::ItemStates::hot},
    {.state = AnatomyState::focus_visible, .member = &TokenBox::ItemStates::focus_visible},
}};

constexpr stx::Array<StateField<TokenBox::States>, 5> token_box_state_fields{{
    {.state = AnatomyState::normal, .member = &TokenBox::States::normal},
    {.state = AnatomyState::enabled, .member = &TokenBox::States::enabled},
    {.state = AnatomyState::disabled, .member = &TokenBox::States::disabled},
    {.state = AnatomyState::focused, .member = &TokenBox::States::focused},
    {.state = AnatomyState::focus_visible, .member = &TokenBox::States::focus_visible},
}};

constexpr stx::Array<PartDeclaration, 4> token_box_parts = part_declarations(token_box_part_fields);
constexpr stx::Array<PartDeclaration, 4> token_item_parts = part_declarations(token_item_part_fields);
constexpr stx::Array<AnatomyState, 3> token_item_states = state_declarations(token_item_state_fields);
constexpr stx::Array<AnatomyState, 5> token_box_states = state_declarations(token_box_state_fields);

constexpr stx::Array<ItemSystemDeclaration, 1> token_box_item_systems{{
    {.name = "token", .parts = token_item_parts, .states = token_item_states, .custom_states = {}},
}};

constexpr ControlAnatomy token_box_anatomy{
    .control_id = "token_box",
    .parts = token_box_parts,
    .states = token_box_states,
    .custom_states = {},
    .item_systems = token_box_item_systems,
};

} // namespace

const ControlAnatomy& TokenBox::anatomy() const noexcept {
    return token_box_anatomy;
}

AnatomyStateSet TokenBox::anatomy_states() const {
    AnatomyStateSet states = Control::anatomy_states();
    // The editor's focus is the box's.
    if (editor_focused_) {
        states.insert(AnatomyState::focused);
        if (focus_visible()) {
            states.insert(AnatomyState::focus_visible);
        }
    }
    return states;
}

void TokenBox::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect bounds = client_rectangle();
    const Layout placed = layout();
    Parts record;
    record.region = PartGeometry::from_bounds(bounds);
    record.well = PartGeometry::from_bounds(bounds);
    record.field = PartGeometry::from_bounds(placed.field);
    record.focus = PartGeometry::from_bounds(bounds);
    // The well and the focus ring are drawn focus visible while the cue
    // shows.
    AnatomyStateSet box_states;
    if (focus_visible()) {
        box_states.insert(AnatomyState::focus_visible);
    }
    record.well.drawn_states.set(box_states);
    record.focus.drawn_states.set(box_states);
    write_parts(anatomy(), token_box_part_fields, record, geometry);
}

TokenBox::Parts TokenBox::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), token_box_part_fields, published.parts(), record);
    return record;
}

TokenBox::States TokenBox::states() const {
    States record;
    read_states(token_box_state_fields, anatomy_states(), record);
    return record;
}

std::size_t TokenBox::realized_item_count() const {
    const Layout placed = layout();
    const std::size_t count = placed.tokens.size();
    return count;
}

std::string TokenBox::realized_item_stable_id(std::size_t item) const {
    const Layout placed = layout();
    if (item >= placed.tokens.size()) {
        throw std::out_of_range("TokenBox realized token is past the laid-out tokens");
    }
    const std::string result = token_stable_id(tokens_[placed.tokens[item].index].id);
    return result;
}

AnatomyStateSet TokenBox::realized_item_anatomy_states(std::size_t item) const {
    const Layout placed = layout();
    if (item >= placed.tokens.size()) {
        throw std::out_of_range("TokenBox realized token is past the laid-out tokens");
    }
    const AnatomyStateSet states = token_states(placed.tokens[item].index);
    return states;
}

void TokenBox::publish_realized_item_geometry(std::size_t item, std::span<PartGeometry> geometry) const {
    const Layout placed = layout();
    // Checked as the two accessors above are (A-gf-controls-09-F9).
    if (item >= placed.tokens.size()) {
        throw std::out_of_range("TokenBox realized token is past the laid-out tokens");
    }
    const TokenPlacement& placement = placed.tokens[item];
    const Token& token = tokens_[placement.index];
    ItemParts record;
    record.token_face = PartGeometry::from_bounds(placement.face);
    record.token_label = PartGeometry::from_bounds(placement.label);
    record.token_close = PartGeometry::from_bounds(placement.close);
    if (holds_token(hot_, token.id) && hot_close_) {
        record.token_close.states.insert(AnatomyState::hot);
    }
    if (holds_token(pressed_close_, token.id)) {
        record.token_close.states.insert(AnatomyState::pressed);
    }
    record.token_focus = PartGeometry::from_bounds(placement.face);
    // The face, label and focus ring are drawn in the token's states.
    const AnatomyStateSet drawn_states = token_states(placement.index);
    record.token_face.drawn_states.set(drawn_states);
    record.token_label.drawn_states.set(drawn_states);
    record.token_focus.drawn_states.set(drawn_states);
    write_item_parts(anatomy().item_systems.front(), token_item_part_fields, record, geometry);
}

std::vector<TokenBox::Item> TokenBox::realized_items() const {
    const Layout placed = layout();
    std::vector<Item> records;
    records.reserve(placed.tokens.size());
    for (std::size_t item = 0U; item < placed.tokens.size(); ++item) {
        const PartGeometryBuffer published = published_realized_item_geometry(item);
        const std::size_t index = placed.tokens[item].index;
        Item record;
        record.id = tokens_[index].id;
        record.index = index;
        record.stable_id = token_stable_id(record.id);
        read_item_parts(anatomy().item_systems.front(), token_item_part_fields, published.parts(),
                        record.parts);
        read_states(token_item_state_fields, token_states(index), record.states);
        records.push_back(record);
    }
    return records;
}

namespace {

// The events TokenBox adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 3> token_box_interactions{{
    {.name = "token_added", .payload = "Token", .mutable_payload = false},
    {.name = "token_removed", .payload = "Token", .mutable_payload = false},
    {.name = "selected_token_changed", .payload = "stxlib::Optional<TokenId>", .mutable_payload = false},
}};

} // namespace

void TokenBox::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), token_box_interactions.begin(), token_box_interactions.end());
}

// property_codemod begin TokenBox (tools/property_families/token_box.json; generated, do not edit)

void TokenBox::prepare_write(const decltype(delimiters)&, std::string& incoming) {
    require_mutable();
    for (const char byte : incoming) {
        if (!admitted_delimiter(byte)) {
            throw std::invalid_argument("TokenBox delimiters must be ASCII punctuation or the space");
        }
    }
}

void TokenBox::written(const decltype(delimiters)&) {}

void TokenBox::on_font_changed() {}

// property_codemod end TokenBox

} // namespace gui_forms
