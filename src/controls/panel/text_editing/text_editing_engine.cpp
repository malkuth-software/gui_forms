#include "text_editing_engine.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "../input_control_utilities.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace gui_forms::detail {
using namespace input_control_detail;

TextEditingEngine::TextEditingEngine(TextEditingHost& host, std::string_view text)
    : host_(host), store_(text) {
    selection_ = {store_.utf8_size(), store_.utf8_size()};
}

void TextEditingEngine::replace_whole_text(std::string_view text) {
    last_change_ = text_change_between(unchecked_view(store_.utf8()), text);
    store_.set_text(text);
}

void TextEditingEngine::set_text(std::string_view text) {
    // Replacing the whole text abandons any composition it held.
    composing_ = false;
    replace_whole_text(text);
    selection_ = {store_.utf8_size(), store_.utf8_size()};
    clear_history();
}

bool TextEditingEngine::show_text(std::string_view text, TextSelection selection) {
    if (text == store_.utf8()) {
        return false;
    }
    if (!shown_base_) {
        shown_base_.emplace(unchecked_view(store_.utf8()));
    }
    replace_whole_text(text);
    selection_ = selection;
    // Shown back to the history's own text: nothing is outside it any more.
    if (*shown_base_ == store_.utf8()) {
        shown_base_.reset();
    }
    return true;
}

std::string TextEditingEngine::selected_text() const {
    const Utf8Offset start = selection_.start();
    const std::size_t length = selection_.length();
    const BorrowedText source = store_.utf8();
    const std::string_view selected = unchecked_view(source.substr(start.value(), length));
    const std::string result(selected);
    return result;
}

std::size_t TextEditingEngine::history_size(const HistoryEdit& entry) noexcept {
    const std::size_t result = entry.removed.size() + entry.inserted.size();
    return result;
}

void TextEditingEngine::push_history(std::deque<HistoryEdit>& history, HistoryEdit entry) {
    history_bytes_ += history_size(entry);
    history.push_back(std::move(entry));
    while (undo_.size() + redo_.size() > maximum_history_entries_ ||
           history_bytes_ > maximum_history_bytes_) {
        std::deque<HistoryEdit>* source = !undo_.empty() ? &undo_ : &redo_;
        history_bytes_ -= history_size((*source).front());
        (*source).pop_front();
    }
}

void TextEditingEngine::clear_redo() noexcept {
    for (const HistoryEdit& entry : redo_) {
        history_bytes_ -= history_size(entry);
    }
    redo_.clear();
}

void TextEditingEngine::clear_history() noexcept {
    undo_.clear();
    redo_.clear();
    history_bytes_ = 0U;
    shown_base_.reset();
    typing_open_ = false;
}

void TextEditingEngine::record_edit(HistoryEdit entry) {
    clear_redo();
    // The shown text the edit was made over becomes a step of its own, so
    // the history's offsets stay its text's. Its selections are the edit's
    // starting selection: the shown text is never selected by undo alone.
    if (shown_base_) {
        // The text before this edit is no longer at hand, but `entry`
        // describes the edit exactly: rebuild it from the current text.
        std::string before(unchecked_view(store_.utf8()));
        before.replace(entry.start.value(), entry.inserted.size(), entry.removed);
        const TextChange shown = text_change_between(*shown_base_, before);
        HistoryEdit shown_entry{};
        shown_entry.start = shown.start;
        shown_entry.removed = (*shown_base_).substr(shown.start.value(), shown.removed_bytes);
        shown_entry.inserted = before.substr(shown.start.value(), shown.inserted_bytes);
        shown_entry.before = entry.before;
        shown_entry.after = entry.before;
        shown_base_.reset();
        typing_open_ = false;
        push_history(undo_, std::move(shown_entry));
    }
    if (entry.typing && typing_open_ && !undo_.empty()) {
        HistoryEdit& previous = undo_.back();
        const std::size_t previous_end = previous.start.value() + previous.inserted.size();
        const bool continues = previous.after == entry.before;
        // Appending at the end of the previous typing, unless that typing
        // ended a word.
        const bool word_ended = !previous.inserted.empty() &&
            (previous.inserted.back() == ' ' || previous.inserted.back() == '\t' ||
             previous.inserted.back() == '\n' || previous.inserted.back() == '\r');
        // A line break is a step of its own: typing does not join it, nor it
        // the typing before.
        const bool line_break = !entry.inserted.empty() &&
            (entry.inserted.front() == '\n' || entry.inserted.front() == '\r');
        const bool appends = entry.removed.empty() && entry.start.value() == previous_end && !word_ended &&
            !line_break;
        // Replacing part of the previous step's unfinished composition.
        const bool composes = previous.composition && entry.start.value() >= previous.start.value() &&
            entry.start.value() + entry.removed.size() <= previous_end;
        if (previous.typing && continues && (appends || composes)) {
            history_bytes_ -= history_size(previous);
            const std::size_t offset = entry.start.value() - previous.start.value();
            previous.inserted.replace(offset, entry.removed.size(), entry.inserted);
            previous.after = entry.after;
            previous.composition = entry.composition;
            history_bytes_ += history_size(previous);
            // A merged step can still pass the byte bound: drop the oldest.
            while (history_bytes_ > maximum_history_bytes_ && undo_.size() > 1U) {
                history_bytes_ -= history_size(undo_.front());
                undo_.pop_front();
            }
            return;
        }
    }
    typing_open_ = entry.typing;
    push_history(undo_, std::move(entry));
}

bool TextEditingEngine::step_history(std::deque<HistoryEdit>& from, std::deque<HistoryEdit>& to, bool forward) {
    const HistoryEdit& entry = from.back();
    const std::string_view expected = forward ? std::string_view(entry.removed) : std::string_view(entry.inserted);
    const std::string_view replacement = forward ? std::string_view(entry.inserted) : std::string_view(entry.removed);
    // Undo first takes back text shown outside the history; the entry's
    // offsets are the text's before it was shown.
    const std::string_view base = shown_base_ ? std::string_view(*shown_base_) : unchecked_view(store_.utf8());
    const std::size_t start = entry.start.value();
    if (start > base.size() || expected.size() > base.size() - start ||
        base.substr(start, expected.size()) != expected) {
        return false;
    }
    std::string candidate{};
    if (multiline_ || shown_base_) {
        candidate.assign(base);
        candidate.replace(start, expected.size(), replacement);
        if (multiline_ && TextBox::validate_multiline_text(candidate) != TextBox::MultilineValidation::valid) {
            return false;
        }
    }
    host_.editing_restoring();
    if (shown_base_) {
        replace_whole_text(candidate);
        shown_base_.reset();
    } else {
        const Utf8Offset end(start + expected.size());
        static_cast<void>(store_.replace({entry.start, end}, replacement));
        last_change_ = TextChange{.start = entry.start, .removed_bytes = expected.size(),
                                  .inserted_bytes = replacement.size()};
    }
    selection_ = forward ? entry.after : entry.before;
    typing_open_ = false;
    HistoryEdit moved = std::move(from.back());
    history_bytes_ -= history_size(moved);
    from.pop_back();
    push_history(to, std::move(moved));
    host_.editing_text_changed();
    return true;
}

bool TextEditingEngine::undo() {
    host_.editing_require_mutable();
    if (read_only_ || undo_.empty()) {
        return false;
    }
    const bool result = step_history(undo_, redo_, false);
    return result;
}

bool TextEditingEngine::redo() {
    host_.editing_require_mutable();
    if (read_only_ || redo_.empty()) {
        return false;
    }
    const bool result = step_history(redo_, undo_, true);
    return result;
}

namespace {

// The line whose start is the last at or before `offset`: a binary search
// over the store's line starts, which ascend from 0.
std::size_t line_holding(const TextStore& store, Utf8Offset offset) {
    std::size_t first = 0U;
    std::size_t count = store.line_count();
    while (count > 1U) {
        const std::size_t half = count / 2U;
        const std::size_t middle = first + half;
        if (store.line_start(LineIndex(middle)).value() <= offset.value()) {
            first = middle;
            count -= half;
        } else {
            count = half;
        }
    }
    return first;
}

} // namespace

// Whether replacing [start, end) with `replacement` keeps every line within
// TextBox's multiline line bound (N51). A multiline text always meets the
// bounds (TextBox checks the whole text when it is set or the mode turns
// on, and every edit here), so only the lines the edit touches can break
// them: from the start of the line holding `start` to the end of the line
// content holding `end`. A line break ends each side and lies outside the
// edit, so those lines are the lines of that stretch of the new text.
// The total size is checked by the caller.
bool TextEditingEngine::edited_lines_fit(Utf8Offset start, Utf8Offset end, std::string_view replacement) const {
    const BorrowedText current = store_.utf8();
    const std::size_t line = line_holding(store_, start);
    const std::size_t stretch_start = store_.line_start(LineIndex(line)).value();
    const std::size_t last = line_holding(store_, end);
    const std::size_t stretch_end = std::max(end.value(), store_.line_content_range(LineIndex(last)).end.value());
    std::string stretch{};
    stretch.reserve(start.value() - stretch_start + replacement.size() + (stretch_end - end.value()));
    stretch.append(unchecked_view(current.substr(stretch_start, start.value() - stretch_start)));
    stretch.append(replacement);
    stretch.append(unchecked_view(current.substr(end.value(), stretch_end - end.value())));
    const TextStore edited(stretch);
    for (std::size_t index = 0U; index < edited.line_count(); ++index) {
        const Utf8Range range = edited.line_content_range(LineIndex(index));
        const std::size_t line_bytes = range.end.value() - range.start.value();
        if (line_bytes > TextBox::maximum_multiline_line_bytes) {
            return false;
        }
    }
    return true;
}

bool TextEditingEngine::replace(Utf8Offset start, Utf8Offset end, std::string_view replacement, TextEditKind kind) {
    host_.editing_require_mutable();
    const Utf8ValidationResult replacement_validation = validate_utf8(replacement);
    if (read_only_ || start.value() > end.value() ||
        !store_.is_grapheme_boundary(start) ||
        !store_.is_grapheme_boundary(end) ||
        !replacement_validation.valid()) {
        return false;
    }
    if (edit_filter_) {
        TextEdit edit{.kind = kind, .start = start, .end = end, .replacement = replacement};
        const std::uint64_t revision = store_.revision();
        // The filter may destroy the control, and this engine with it.
        if (!call_out_to(host_.editing_caller(), edit_filter_, edit)) {
            return false;
        }
        // A refusing filter may have shown a looked-up value; whatever the
        // verdict, the proposal no longer describes a changed text.
        if (store_.revision() != revision) {
            return false;
        }
        if (edit.verdict == TextEditVerdict::refuse) {
            return false;
        }
        if (edit.verdict == TextEditVerdict::rewrite) {
            const bool rewritten = apply_rewrite(edit.rewritten_text, edit.rewritten_caret);
            return rewritten;
        }
    }
    if (multiline_ && replacement.size() > TextBox::maximum_multiline_bytes -
            (text().size() - (end.value() - start.value()))) {
        return false;
    }
    if (multiline_ && !edited_lines_fit(start, end, replacement)) {
        return false;
    }
    if (maximum_bytes_ != 0U && replacement.size() > maximum_bytes_ -
            std::min(maximum_bytes_, text().size() - (end.value() - start.value()))) {
        return false;
    }
    const std::string_view existing = unchecked_view(store_.utf8().substr(start.value(), end.value() - start.value()));
    // The removed bytes' scalars, counted over those bytes alone (N51); the
    // range lies on grapheme boundaries of valid text, so it is valid.
    const std::size_t removed_scalars = validate_utf8(existing).scalar_count;
    if (maximum_length_ != 0U &&
        store_.scalar_count().value() - removed_scalars + replacement_validation.scalar_count > maximum_length_) {
        return false;
    }
    if (existing == replacement) {
        host_.editing_select({Utf8Offset(start.value() + replacement.size()),
                              Utf8Offset(start.value() + replacement.size())});
        return true;
    }
    HistoryEdit entry{};
    entry.start = start;
    entry.removed = std::string(existing);
    entry.inserted = std::string(replacement);
    entry.before = selection_;
    // Only text input may join a typing step, never a program's
    // replace_selection or a key's inserted Tab or line break.
    entry.typing = kind == TextEditKind::typing && text_input_active_;
    entry.composition = composing_;
    static_cast<void>(store_.replace({start, end}, replacement));
    last_change_ = TextChange{.start = start, .removed_bytes = end.value() - start.value(),
                              .inserted_bytes = replacement.size()};
    Utf8Offset next(start.value() + replacement.size());
    // An insertion may join a following combining sequence or CRLF. Keep the
    // resulting caret on a boundary of the new text, not merely the old text.
    while (!store_.is_grapheme_boundary(next)) {
        next = store_.next_scalar_boundary(next);
    }
    selection_ = {next, next};
    entry.after = selection_;
    record_edit(std::move(entry));
    host_.editing_text_changed();
    return true;
}

bool TextEditingEngine::apply_rewrite(std::string_view rewritten, Utf8Offset caret) {
    const Utf8ValidationResult validation = validate_utf8(rewritten);
    if (!validation.valid()) {
        return false;
    }
    if (multiline_ && TextBox::validate_multiline_text(rewritten) != TextBox::MultilineValidation::valid) {
        return false;
    }
    if (maximum_length_ != 0U && validation.scalar_count > maximum_length_) {
        return false;
    }
    if (maximum_bytes_ != 0U && rewritten.size() > maximum_bytes_) {
        return false;
    }
    const bool changes = rewritten != store_.utf8();
    HistoryEdit entry{};
    if (changes) {
        // The rewrite as the one span that differs: a step of its own, never
        // joined by typing.
        const TextChange change = text_change_between(unchecked_view(store_.utf8()), rewritten);
        entry.start = change.start;
        entry.removed = std::string(unchecked_view(store_.utf8().substr(change.start.value(), change.removed_bytes)));
        entry.inserted = std::string(rewritten.substr(change.start.value(), change.inserted_bytes));
        entry.before = selection_;
        replace_whole_text(rewritten);
    }
    // The caret lands on a grapheme boundary at or after the requested one.
    Utf8Offset next = store_.utf8_size();
    if (caret.value() < next.value() && store_.is_scalar_boundary(caret)) {
        next = caret;
    }
    while (!store_.is_grapheme_boundary(next)) {
        next = store_.next_scalar_boundary(next);
    }
    if (!changes) {
        // Only the caret moves (input that matched a literal, for example).
        host_.editing_select({next, next});
        return true;
    }
    selection_ = {next, next};
    entry.after = selection_;
    record_edit(std::move(entry));
    host_.editing_text_changed();
    return true;
}

bool TextEditingEngine::replace_selection(std::string_view replacement) {
    const Utf8Offset start = selection_.start();
    const Utf8Offset end = selection_.end();
    const TextEditKind kind = replacement.empty() ? TextEditKind::deletion : TextEditKind::typing;
    const bool result = replace(start, end, replacement, kind);
    return result;
}

bool TextEditingEngine::delete_selection() {
    if (selection_.empty()) {
        return false;
    }
    const bool result = replace_selection({});
    return result;
}

bool TextEditingEngine::copy() {
    host_.editing_require_mutable();
    HostServices* services = host_.editing_host_services();
    if (selection_.empty() || host_.editing_password_protected() || services == nullptr) {
        return false;
    }
    const std::string value = selected_text();
    const HostServiceStatus operation = (*services).write_clipboard_text(value);
    const bool result = operation.accepted();
    return result;
}

bool TextEditingEngine::cut() {
    host_.editing_require_mutable();
    if (read_only_ || host_.editing_password_protected() || selection_.empty()) {
        return false;
    }
    const bool copied = copy();
    if (!copied) {
        return false;
    }
    const bool result = delete_selection();
    return result;
}

bool TextEditingEngine::paste() {
    host_.editing_require_mutable();
    HostServices* services = host_.editing_host_services();
    if (read_only_ || services == nullptr) {
        return false;
    }
    const HostClipboardTextResult result = (*services).read_clipboard_text();
    if (!result.status.accepted() || !result.has_text) {
        return false;
    }
    const Utf8Offset start = selection_.start();
    const Utf8Offset end = selection_.end();
    const bool replaced = replace(start, end, result.text_utf8, TextEditKind::paste);
    return replaced;
}

Utf8Offset TextEditingEngine::previous_word_boundary(Utf8Offset offset) const {
    if (offset.value() == 0U) {
        return offset;
    }
    Utf8Offset cursor = store_.previous_grapheme_boundary(offset);
    WordClass category = word_class(store_.scalar_at(cursor));
    while (cursor.value() > 0U) {
        const Utf8Offset previous = store_.previous_grapheme_boundary(cursor);
        if (word_class(store_.scalar_at(previous)) != category) {
            break;
        }
        cursor = previous;
    }
    if (category == WordClass::spacing && cursor.value() > 0U) {
        cursor = store_.previous_grapheme_boundary(cursor);
        category = word_class(store_.scalar_at(cursor));
        while (cursor.value() > 0U) {
            const Utf8Offset previous = store_.previous_grapheme_boundary(cursor);
            if (word_class(store_.scalar_at(previous)) != category) {
                break;
            }
            cursor = previous;
        }
    }
    return cursor;
}

Utf8Offset TextEditingEngine::next_word_boundary(Utf8Offset offset) const {
    const Utf8Offset end = store_.utf8_size();
    if (offset == end) {
        return end;
    }
    WordClass category = word_class(store_.scalar_at(offset));
    Utf8Offset cursor = offset;
    while (cursor != end && word_class(store_.scalar_at(cursor)) == category) {
        cursor = store_.next_grapheme_boundary(cursor);
    }
    if (category != WordClass::spacing) {
        while (cursor != end && word_class(store_.scalar_at(cursor)) == WordClass::spacing) {
            cursor = store_.next_grapheme_boundary(cursor);
        }
    }
    return cursor;
}

// Ctrl+Left stops at 0 and at each word start; Ctrl+Right at each later
// word start and at the end. Empty text has no words.
void TextEditingEngine::fill_word_starts(SemanticTextLayout& layout) const {
    const Utf8Offset end = store_.utf8_size();
    if (end.value() == 0U) {
        return;
    }
    Utf8Offset cursor(0U);
    layout.word_starts.push_back(cursor);
    while (cursor != end) {
        cursor = next_word_boundary(cursor);
        layout.word_starts.push_back(cursor);
    }
}

void TextEditingEngine::handle_key(KeyEvent& event) {
    const bool extend = includes(event.modifiers, Modifier::shift);
    const bool command = command_modifier(event.modifiers);
    if (command && event.physical_key == PhysicalKey::a) {
        typing_open_ = false;
        host_.editing_navigating();
        host_.editing_select({Utf8Offset(0U), store_.utf8_size()});
        event.handled = true;
        return;
    }
    if (command && event.physical_key == PhysicalKey::c) {
        static_cast<void>(copy());
        event.handled = true;
        return;
    }
    if (command && event.physical_key == PhysicalKey::x) {
        const bool cut_done = cut();
        if (cut_done) {
            host_.editing_user_edit(TextEditKind::deletion, false);
        }
        event.handled = true;
        return;
    }
    if (command && event.physical_key == PhysicalKey::v) {
        const bool pasted = paste();
        if (pasted) {
            host_.editing_user_edit(TextEditKind::paste, false);
        }
        event.handled = true;
        return;
    }
    if (command && event.physical_key == PhysicalKey::z) {
        const bool redo_requested = includes(event.modifiers, Modifier::shift);
        if (redo_requested) {
            event.handled = redo();
        } else {
            event.handled = undo();
        }
        return;
    }
    if (command && event.physical_key == PhysicalKey::y) {
        event.handled = redo();
        return;
    }
    if (event.physical_key == PhysicalKey::left || event.physical_key == PhysicalKey::right) {
        // Moving the caret ends a completion and keeps the text.
        typing_open_ = false;
        host_.editing_navigating();
        const bool line_navigation = includes(event.modifiers, Modifier::meta);
        const bool word_navigation = !line_navigation &&
            (includes(event.modifiers, Modifier::control) || includes(event.modifiers, Modifier::alt));
        Utf8Offset next = selection_.caret;
        if (!extend && !selection_.empty()) {
            next = event.physical_key == PhysicalKey::left ? selection_.start() : selection_.end();
        } else if (line_navigation) {
            next = event.physical_key == PhysicalKey::left ? Utf8Offset(0U) : store_.utf8_size();
        } else if (word_navigation) {
            next = event.physical_key == PhysicalKey::left
                ? previous_word_boundary(selection_.caret)
                : next_word_boundary(selection_.caret);
        } else {
            next = event.physical_key == PhysicalKey::left
                ? store_.previous_grapheme_boundary(selection_.caret)
                : store_.next_grapheme_boundary(selection_.caret);
        }
        host_.editing_select(extend ? TextSelection{selection_.anchor, next} : TextSelection{next, next});
        event.handled = true;
        return;
    }
    if (event.physical_key == PhysicalKey::home || event.physical_key == PhysicalKey::end) {
        typing_open_ = false;
        host_.editing_navigating();
        const Utf8Offset next = event.physical_key == PhysicalKey::home ? Utf8Offset(0U) : store_.utf8_size();
        host_.editing_select(extend ? TextSelection{selection_.anchor, next} : TextSelection{next, next});
        event.handled = true;
        return;
    }
    if (!read_only_ && (event.physical_key == PhysicalKey::backspace ||
                        event.physical_key == PhysicalKey::delete_forward)) {
        if (!selection_.empty()) {
            event.handled = delete_selection();
        } else {
            const bool line_deletion = includes(event.modifiers, Modifier::meta);
            const bool word_deletion = !line_deletion &&
                (includes(event.modifiers, Modifier::control) || includes(event.modifiers, Modifier::alt));
            Utf8Offset other{};
            if (line_deletion) {
                other = event.physical_key == PhysicalKey::backspace ? Utf8Offset(0U) : store_.utf8_size();
            } else if (word_deletion) {
                other = event.physical_key == PhysicalKey::backspace
                    ? previous_word_boundary(selection_.caret)
                    : next_word_boundary(selection_.caret);
            } else {
                other = event.physical_key == PhysicalKey::backspace
                    ? store_.previous_grapheme_boundary(selection_.caret)
                    : store_.next_grapheme_boundary(selection_.caret);
            }
            event.handled = replace(std::min(other, selection_.caret), std::max(other, selection_.caret), {},
                                    TextEditKind::deletion);
        }
        if (event.handled) {
            host_.editing_user_edit(TextEditKind::deletion, false);
        }
    }
}

stxlib::Optional<Utf8Range> TextEditingEngine::composition_range() const noexcept {
    const bool marked_current = composing_ && store_.revision() == marked_revision_ &&
                                marked_start_.value() <= marked_end_.value() &&
                                marked_end_.value() <= store_.utf8_size().value();
    if (!marked_current) {
        return stxlib::Optional<Utf8Range>::none();
    }
    const Utf8Range range{marked_start_, marked_end_};
    return stxlib::Optional<Utf8Range>::of(range);
}

void TextEditingEngine::handle_text_input(TextInputEvent& event) {
    if (read_only_ || !validate_utf8(event.text_utf8).valid()) {
        return;
    }
    Utf8Offset start = selection_.start();
    Utf8Offset end = selection_.end();
    // A composition's next update replaces its marked text, not the caret's
    // empty selection, so "k", "ka", "か" leave one か (audit N106).
    const bool marked_current = composing_ && store_.revision() == marked_revision_ &&
                                marked_start_.value() <= marked_end_.value() &&
                                marked_end_.value() <= store_.utf8_size().value();
    if (marked_current) {
        start = marked_start_;
        end = marked_end_;
    }
    if (event.replacement_start >= 0 && event.replacement_length >= 0) {
        try {
            // Widen validated nonnegative host units before summation; never
            // add two signed 32-bit offsets at the foreign-input boundary.
            const std::size_t first_unit = static_cast<std::size_t>(event.replacement_start);
            const std::size_t unit_count = static_cast<std::size_t>(event.replacement_length);
            const std::size_t last_unit = first_unit + unit_count;
            const Utf16Offset first(first_unit);
            const Utf16Offset last(last_unit);
            start = store_.utf8_offset(first);
            end = store_.utf8_offset(last);
        } catch (const std::out_of_range&) {
            return;
        }
    }
    // An empty composition is the input method cancelling one.
    composing_ = event.composing && !event.text_utf8.empty();
    const TextInputScope input_scope(text_input_active_);
    event.handled = replace(start, end, event.text_utf8, TextEditKind::typing);
    if (event.handled && composing_) {
        marked_start_ = start;
        marked_end_ = Utf8Offset(std::min(start.value() + event.text_utf8.size(), store_.utf8_size().value()));
        marked_revision_ = store_.revision();
    }
    if (event.handled) {
        host_.editing_user_edit(TextEditKind::typing, event.composing);
    }
}

} // namespace gui_forms::detail
