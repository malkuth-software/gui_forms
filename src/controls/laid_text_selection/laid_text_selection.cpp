#include "gui_forms/controls/laid_text_selection.hpp"

#include "../panel/input_control_utilities.hpp"
#include "gui_forms/anatomy.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/drag/drag_tracker/drag_tracker.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/host/services/host_services.hpp"

#include <stxlib/optional.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <string_view>

namespace gui_forms {

SelectableText::~SelectableText() {}

namespace {

// Two pieces of one line: their baselines within half a unit (a line's runs
// round their baselines on their own).
constexpr double same_baseline_tolerance = 0.5;

[[nodiscard]] bool same_baseline(double first, double second) noexcept {
    return std::fabs(first - second) < same_baseline_tolerance;
}

[[nodiscard]] bool selection_continuation(char c) noexcept {
    return (static_cast<unsigned char>(c) & 0xC0U) == 0x80U;
}

// The start of the UTF-8 character holding byte `at` of `text`.
[[nodiscard]] std::size_t character_start(std::string_view text, std::size_t at) noexcept {
    std::size_t start = std::min(at, text.size());
    while (start > 0U && start < text.size() && selection_continuation(text[start])) {
        --start;
    }
    return start;
}

// The byte after the UTF-8 character that starts at `at`.
[[nodiscard]] std::size_t next_character(std::string_view text, std::size_t at) noexcept {
    std::size_t next = std::min(at + 1U, text.size());
    while (next < text.size() && selection_continuation(text[next])) {
        ++next;
    }
    return next;
}

// A byte of a word for a double click: ASCII letters, digits and '_', and
// every byte of a non-ASCII character (a word of any script).
[[nodiscard]] bool selection_word_byte(char c) noexcept {
    const unsigned char byte = static_cast<unsigned char>(c);
    return byte >= 0x80U || (byte >= '0' && byte <= '9') || (byte >= 'A' && byte <= 'Z') ||
           (byte >= 'a' && byte <= 'z') || byte == '_';
}

} // namespace

void LaidTextSelection::index(const SelectableText& text) {
    const std::size_t count = text.selectable_piece_count();
    starts_.clear();
    size_ = 0U;
    if (starts_.resize(count).failed()) {
        // No room for the starts: the text indexes as empty, so nothing can
        // be selected until the next layout indexes it again.
        starts_.clear();
        anchor_ = 0U;
        caret_ = 0U;
        selecting_ = false;
        return;
    }
    std::size_t offset = 0U;
    for (std::size_t index = 0U; index < count; ++index) {
        starts_[index] = offset;
        offset += text.selectable_piece_text(index).size();
    }
    size_ = offset;
    anchor_ = std::min(anchor_, size_);
    caret_ = std::min(caret_, size_);
}

void LaidTextSelection::reset() noexcept {
    anchor_ = 0U;
    caret_ = 0U;
    selecting_ = false;
    deferred_ = false;
}

LaidTextRange LaidTextSelection::range() const noexcept {
    LaidTextRange held{};
    held.low = std::min(anchor_, caret_);
    held.high = std::max(anchor_, caret_);
    return held;
}

std::size_t LaidTextSelection::piece_start(std::size_t piece) const noexcept {
    return piece < starts_.count() ? starts_[piece] : size_;
}

std::size_t LaidTextSelection::piece_at(std::size_t offset) const noexcept {
    if (starts_.empty()) {
        return 0U;
    }
    const std::size_t* const after = std::upper_bound(starts_.begin(), starts_.end(), offset);
    const std::size_t index = static_cast<std::size_t>(after - starts_.begin());
    return index == 0U ? 0U : index - 1U;
}

std::size_t LaidTextSelection::offset_at(const SelectableText& text, Point point) const {
    const std::size_t count = std::min(text.selectable_piece_count(), starts_.count());
    if (count == 0U) {
        return 0U;
    }
    // The piece under the point, else the nearest: first by line, then
    // along it.
    std::size_t best = 0U;
    Rect best_bounds{};
    double best_vertical = std::numeric_limits<double>::infinity();
    double best_horizontal = std::numeric_limits<double>::infinity();
    for (std::size_t index = 0U; index < count; ++index) {
        const Rect bounds = text.selectable_piece(index).bounds;
        double vertical = 0.0;
        if (point.y < bounds.y) {
            vertical = bounds.y - point.y;
        } else if (point.y >= bounds.y + bounds.height) {
            vertical = point.y - (bounds.y + bounds.height) + 0.5;
        }
        double horizontal = 0.0;
        if (point.x < bounds.x) {
            horizontal = bounds.x - point.x;
        } else if (point.x > bounds.x + bounds.width) {
            horizontal = point.x - (bounds.x + bounds.width);
        }
        if (vertical < best_vertical || (vertical == best_vertical && horizontal < best_horizontal)) {
            best = index;
            best_bounds = bounds;
            best_vertical = vertical;
            best_horizontal = horizontal;
        }
    }
    const std::string_view piece_text = text.selectable_piece_text(best);
    const double into = point.x - best_bounds.x;
    if (into <= 0.0) {
        return starts_[best];
    }
    if (into >= best_bounds.width) {
        return starts_[best] + piece_text.size();
    }
    // The character boundary nearest the point, character by character
    // (a piece is one line's stretch of one run).
    std::size_t before = 0U;
    double before_width = 0.0;
    while (before < piece_text.size()) {
        const std::size_t next = next_character(piece_text, before);
        const double next_width = text.selectable_span_width(best, 0U, next);
        if (next_width >= into) {
            const bool nearer_next = next_width - into < into - before_width;
            return starts_[best] + (nearer_next ? next : before);
        }
        before = next;
        before_width = next_width;
    }
    return starts_[best] + piece_text.size();
}

void LaidTextSelection::set(SelectableText& text, std::size_t anchor, std::size_t caret) {
    const std::size_t clamped_anchor = std::min(anchor, size_);
    const std::size_t clamped_caret = std::min(caret, size_);
    if (clamped_anchor == anchor_ && clamped_caret == caret_) {
        return;
    }
    const LaidTextRange before = range();
    anchor_ = clamped_anchor;
    caret_ = clamped_caret;
    const LaidTextRange after = range();
    // A selection only repaints: the layout does not depend on it.
    text.selectable_selection_changed(before, after);
}

void LaidTextSelection::select_all(SelectableText& text) { set(text, 0U, size_); }

void LaidTextSelection::clear(SelectableText& text) { set(text, caret_, caret_); }

// A word: the run of word bytes about `offset` within its piece; a click
// on a space or a mark selects that character.
void LaidTextSelection::select_word_at(SelectableText& text, std::size_t offset) {
    if (starts_.empty() || text.selectable_piece_count() < starts_.count()) {
        return;
    }
    const std::size_t index = piece_at(offset);
    const std::size_t start = starts_[index];
    const std::string_view piece_text = text.selectable_piece_text(index);
    std::size_t local = std::min(offset - start, piece_text.size());
    if (local == piece_text.size() && local > 0U) {
        local = character_start(piece_text, local - 1U);
    }
    if (local >= piece_text.size() || !selection_word_byte(piece_text[local])) {
        const std::size_t begin = character_start(piece_text, local);
        const std::size_t end = begin < piece_text.size() ? next_character(piece_text, begin) : begin;
        set(text, start + begin, start + end);
        return;
    }
    std::string_view before = piece_text.substr(0U, local);
    while (!before.empty() && selection_word_byte(before.back())) {
        before.remove_suffix(1U);
    }
    const std::size_t begin = before.size();
    std::size_t end = local;
    while (end < piece_text.size() && selection_word_byte(piece_text[end])) {
        ++end;
    }
    set(text, start + begin, start + end);
}

// A line: every piece of the group on the piece's baseline.
void LaidTextSelection::select_line_at(SelectableText& text, std::size_t offset) {
    const std::size_t count = starts_.count();
    if (count == 0U || text.selectable_piece_count() < count) {
        return;
    }
    const std::size_t index = piece_at(offset);
    const SelectablePiece held = text.selectable_piece(index);
    std::size_t first = index;
    while (first > 0U) {
        const std::size_t before = first - 1U;
        const SelectablePiece previous = text.selectable_piece(before);
        if (previous.group != held.group || !same_baseline(previous.baseline, held.baseline)) {
            break;
        }
        first = before;
    }
    std::size_t last = index;
    for (std::size_t after = index + 1U; after < count; ++after) {
        const SelectablePiece next = text.selectable_piece(after);
        if (next.group != held.group || !same_baseline(next.baseline, held.baseline)) {
            break;
        }
        last = after;
    }
    set(text, starts_[first], starts_[last] + text.selectable_piece_text(last).size());
}

std::string LaidTextSelection::selected_text(const SelectableText& text) const {
    std::string selected;
    const LaidTextRange held = range();
    const std::size_t count = std::min(text.selectable_piece_count(), starts_.count());
    if (held.low == held.high || count == 0U) {
        return selected;
    }
    bool joined = false;
    SelectablePiece previous{};
    for (std::size_t index = piece_at(held.low); index < count; ++index) {
        const std::string_view piece_text = text.selectable_piece_text(index);
        const std::size_t start = starts_[index];
        const std::size_t end = start + piece_text.size();
        if (start >= held.high) {
            break;
        }
        if (end <= held.low) {
            continue;
        }
        const SelectablePiece piece = text.selectable_piece(index);
        if (joined) {
            // What joins two pieces: a tab per cell passed in a table row; a
            // line break between lines of code and between table rows; a
            // space where prose wrapped; a blank line between other groups.
            const bool same_line = piece.baseline == previous.baseline;
            std::string_view joint{};
            std::size_t tabs = 0U;
            if (piece.group == previous.group) {
                if (piece.cell != no_selectable_cell && previous.cell != no_selectable_cell &&
                    piece.cell > previous.cell) {
                    tabs = piece.cell - previous.cell;
                } else if (!same_line) {
                    joint = piece.kind == SelectableGroupKind::code ? std::string_view("\n") : std::string_view(" ");
                }
            } else if (piece.kind == SelectableGroupKind::table_row &&
                       previous.kind == SelectableGroupKind::table_row) {
                joint = "\n";
                tabs = piece.cell != no_selectable_cell ? piece.cell : 0U;
            } else {
                joint = "\n\n";
            }
            if (tabs > 0U || joint.find('\n') != std::string_view::npos) {
                while (!selected.empty() && selected.back() == ' ') {
                    selected.pop_back();
                }
            }
            const bool spaced = joint == " " && ((!selected.empty() && selected.back() == ' ') ||
                                                 (!piece_text.empty() && piece_text.front() == ' '));
            if (!spaced) {
                selected.append(joint);
            }
            selected.append(tabs, '\t');
        }
        const std::size_t from = std::max(held.low, start) - start;
        const std::size_t to = std::min(held.high, end) - start;
        selected.append(piece_text.substr(from, to - from));
        previous = piece;
        joined = true;
    }
    return selected;
}

bool LaidTextSelection::copy(HostServices* services, const SelectableText& text) const {
    const std::string selected = selected_text(text);
    if (selected.empty()) {
        return false;
    }
    if (services == nullptr) {
        return false;
    }
    const HostServiceStatus written = (*services).write_clipboard_text(selected);
    return written.accepted();
}

void LaidTextSelection::paint_piece(Painter& painter, const Control& owner, const SelectableText& text,
                                std::size_t piece, Rect bounds) const {
    if (anchor_ == caret_ || piece >= starts_.count()) {
        return;
    }
    const LaidTextRange held = range();
    const std::string_view piece_text = text.selectable_piece_text(piece);
    const std::size_t start = starts_[piece];
    const std::size_t end = start + piece_text.size();
    if (end <= held.low || start >= held.high) {
        return;
    }
    const std::size_t from = std::max(held.low, start) - start;
    const std::size_t to = std::min(held.high, end) - start;
    const double before = from == 0U ? 0.0 : text.selectable_span_width(piece, 0U, from);
    const double width = text.selectable_span_width(piece, from, to);
    PartPaint selected{};
    selected.family = ControlVisualRole::selection;
    selected.role = PartRole::selection;
    selected.bounds = Rect{bounds.x + before, bounds.y, width, bounds.height};
    selected.states.insert(AnatomyState::selected);
    selected.key.set(PartKey{"text_selection", {}, stxlib::Optional<std::size_t>::of(piece)});
    paint_part(painter, owner, selected);
}

void LaidTextSelection::press(Control& owner, SelectableText& text, Point point, std::uint32_t clicks,
                          Modifier modifiers) {
    deferred_ = false;
    const std::size_t at = offset_at(text, point);
    if (clicks >= 3U) {
        select_line_at(text, at);
    } else if (clicks == 2U) {
        select_word_at(text, at);
    } else if (has_modifier(modifiers, Modifier::shift)) {
        set(text, anchor_, at);
        selecting_ = true;
    } else {
        set(text, at, at);
        selecting_ = true;
    }
    if (selecting_) {
        owner.set_pointer_capture(true);
    }
}

void LaidTextSelection::defer_press(Point point) noexcept {
    deferred_ = true;
    deferred_at_ = point;
}

bool LaidTextSelection::drag(Control& owner, SelectableText& text, Point point) {
    if (selecting_) {
        // A drag extends the selection; it repaints only.
        set(text, anchor_, offset_at(text, point));
        return true;
    }
    if (!deferred_) {
        return false;
    }
    // The framework's drag travel: the threshold on either axis.
    const double across = std::fabs(point.x - deferred_at_.x);
    const double down = std::fabs(point.y - deferred_at_.y);
    if (across < default_drag_threshold && down < default_drag_threshold) {
        return false;
    }
    deferred_ = false;
    const std::size_t from = offset_at(text, deferred_at_);
    const std::size_t to = offset_at(text, point);
    selecting_ = true;
    set(text, from, to);
    owner.set_pointer_capture(true);
    return true;
}

bool LaidTextSelection::release(Control& owner) {
    deferred_ = false;
    if (!selecting_) {
        return false;
    }
    selecting_ = false;
    owner.set_pointer_capture(false);
    return true;
}

bool LaidTextSelection::key_down(HostServices* services, SelectableText& text, KeyEventArgs& arguments) {
    if (!input_control_detail::command_modifier(arguments.modifiers) ||
        has_modifier(arguments.modifiers, Modifier::shift) || has_modifier(arguments.modifiers, Modifier::alt)) {
        return false;
    }
    if (arguments.physical_key == PhysicalKey::a) {
        select_all(text);
        arguments.handled = true;
        return true;
    }
    if (arguments.physical_key == PhysicalKey::c) {
        static_cast<void>(copy(services, text));
        arguments.handled = true;
        return true;
    }
    return false;
}

} // namespace gui_forms
