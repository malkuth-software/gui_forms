#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/events.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include <stxlib/vector.hpp>

namespace gui_forms {

class Control;
class HostServices;
class Painter;

// What a group of laid pieces is, which decides how the copied text joins
// them: prose (a wrapped line joins the next with a space), code (each line
// keeps its line break) or a table row (its cells join with tabs, and the
// next row starts on a new line). Groups of any other pair are separated by
// a blank line.
enum class SelectableGroupKind : std::uint8_t { prose, code, table_row };

// A piece outside a table row.
inline constexpr std::size_t no_selectable_cell = static_cast<std::size_t>(-1);

// One laid piece of selectable text as its owner placed it: its box and
// baseline in the owner's selection space (the space the points it forwards
// are in), the group it belongs to (a block; one group's pieces are
// consecutive), what the group is, and its table cell (counted from 0 across
// the row) or no_selectable_cell.
struct GUI_FORMS_API SelectablePiece final {
    Rect bounds{};
    double baseline{};
    std::size_t group{};
    SelectableGroupKind kind{SelectableGroupKind::prose};
    std::size_t cell{no_selectable_cell};
};

// The selection as offsets into the laid text: `low` to `high`, empty when
// they are equal.
struct GUI_FORMS_API LaidTextRange final {
    std::size_t low{};
    std::size_t high{};
};

// The laid text a LaidTextSelection selects in, implemented by its owner over
// its own laid pieces. The laid text is every piece's text in reading order;
// an offset into it is a byte offset. The selection reads it on each call and
// keeps no copy, so the owner answers from its current layout, and calls
// LaidTextSelection::index after each layout.
class GUI_FORMS_API SelectableText {
public:
    virtual ~SelectableText();

    [[nodiscard]] virtual std::size_t selectable_piece_count() const noexcept = 0;
    // The piece's UTF-8 text, valid until the owner lays out again.
    [[nodiscard]] virtual std::string_view selectable_piece_text(std::size_t piece) const noexcept = 0;
    [[nodiscard]] virtual SelectablePiece selectable_piece(std::size_t piece) const noexcept = 0;
    // The painted width of bytes `from` to `to` of the piece's text (both
    // character boundaries, from <= to), any padding the piece draws before
    // its text counted when `from` is 0 and after it when `to` is its end;
    // an empty span is 0 wide. A hit test asks for prefixes (from 0); a
    // selection's paint asks for the width before it and its own width.
    [[nodiscard]] virtual double selectable_span_width(std::size_t piece, std::size_t from, std::size_t to) const = 0;
    // The selection changed from `before` to `after`; the owner repaints the
    // pieces whose selection changed (nothing is laid out). Called after the
    // change is complete.
    virtual void selectable_selection_changed(LaidTextRange before, LaidTextRange after) = 0;

protected:
    SelectableText() = default;
    SelectableText(const SelectableText&) = default;
    SelectableText& operator=(const SelectableText&) = default;
    SelectableText(SelectableText&&) = default;
    SelectableText& operator=(SelectableText&&) = default;
};

// LaidTextSelection: a selection over laid text that its owner paints
// itself (HelpBook's page body; a site's text flows). Not TextSelection,
// which is a text box's anchor and caret. A primary press starts a
// selection and a drag extends it, Shift extends from the old anchor, a
// double click selects a word and a triple click a line; Ctrl+A (Cmd+A)
// selects all and Ctrl+C (Cmd+C) copies to the host's clipboard. The owner
// forwards the presses, moves, releases and keys it does not take itself,
// with points in the space its pieces are laid in, and paints each piece's
// selected part through paint_piece, which draws the theme's selection
// family.
//
// A word is a run of ASCII letters, digits and '_', or of non-ASCII
// characters, within one piece; a click on any other character selects that
// character. A line is every piece of the group on the piece's baseline.
//
// Copying joins pieces by their groups: a tab per cell passed in a table
// row; a line break between lines of code and between table rows; a space
// where prose wrapped; a blank line between other groups. Spaces before a
// break are dropped.
//
// A selection change only repaints: the selection never lays out or
// measures a layout. Holder: the owning control, on its UI thread.
class GUI_FORMS_API LaidTextSelection final {
public:
    // Reads the laid text's piece lengths; call after each layout. The
    // selection keeps its offsets, clamped to the new text.
    void index(const SelectableText& text);
    // Forgets the selection (a new page): nothing selected, the caret at the
    // start, no drag. It does not notify.
    void reset() noexcept;

    [[nodiscard]] std::size_t anchor() const noexcept { return anchor_; }
    [[nodiscard]] std::size_t caret() const noexcept { return caret_; }
    [[nodiscard]] LaidTextRange range() const noexcept;
    [[nodiscard]] bool has_selection() const noexcept { return anchor_ != caret_; }
    // The laid text's size in bytes, from the last index.
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    // A press is selecting, until its release.
    [[nodiscard]] bool selecting() const noexcept { return selecting_; }
    // A press the owner took (defer_press) may still become a selection.
    [[nodiscard]] bool press_deferred() const noexcept { return deferred_; }
    // Where piece `piece` starts in the laid text (size() past the last).
    [[nodiscard]] std::size_t piece_start(std::size_t piece) const noexcept;
    // The piece holding `offset` (the last of the pieces starting there).
    [[nodiscard]] std::size_t piece_at(std::size_t offset) const noexcept;
    // The offset nearest `point`: in the piece under it, else in the nearest
    // piece, first by line, then along it.
    [[nodiscard]] std::size_t offset_at(const SelectableText& text, Point point) const;

    // Selects from `anchor` to `caret`, clamped to the text; notifies when it
    // changed.
    void set(SelectableText& text, std::size_t anchor, std::size_t caret);
    void select_all(SelectableText& text);
    // Collapses the selection at its caret.
    void clear(SelectableText& text);
    void select_word_at(SelectableText& text, std::size_t offset);
    void select_line_at(SelectableText& text, std::size_t offset);
    // The selected text, joined as the class comment says; empty when
    // nothing is selected.
    [[nodiscard]] std::string selected_text(const SelectableText& text) const;
    // Writes the selected text to the host's clipboard through `services`
    // (the owner's window's). False when nothing is selected, `services` is
    // null (no window, or a window without a host), or the host refused.
    bool copy(HostServices* services, const SelectableText& text) const;

    // Paints the selected part of piece `piece`, whose box is `bounds` on
    // `painter`, in `owner`'s theme; nothing when no part of it is selected.
    void paint_piece(Painter& painter, const Control& owner, const SelectableText& text, std::size_t piece,
                     Rect bounds) const;

    // The gestures. press takes a primary press the owner does not take for
    // itself, at `point`: a triple click selects the line, a double click
    // the word, Shift extends from the anchor, and any other press collapses
    // the selection there; the last two select as the pointer drags, with
    // the pointer captured to `owner`.
    void press(Control& owner, SelectableText& text, Point point, std::uint32_t clicks, Modifier modifiers);
    // A primary press the owner takes for itself (a link) at `point`: a drag
    // of default_drag_threshold (gui_forms/drag) on either axis from it
    // starts a selection there.
    void defer_press(Point point) noexcept;
    // The pointer moved to `point`. While selecting, extends the selection
    // and returns true; after a deferred press, starts selecting once the
    // pointer is past the threshold (the owner then drops its own press) and
    // returns true. False otherwise.
    bool drag(Control& owner, SelectableText& text, Point point);
    // The primary button was released: true when it ended a selecting drag
    // (the owner then takes the release as handled). A deferred press ends.
    bool release(Control& owner);
    // Ctrl+A (Cmd+A) selects all and Ctrl+C (Cmd+C) copies through
    // `services`, as copy does; true, with `arguments.handled` set, for
    // either.
    bool key_down(HostServices* services, SelectableText& text, KeyEventArgs& arguments);

private:
    // Each piece's start in the laid text, in piece order.
    stxlib::Vector<std::size_t> starts_{};
    std::size_t size_{};
    std::size_t anchor_{};
    std::size_t caret_{};
    bool selecting_{};
    // A press the owner took, which a drag may turn into a selection.
    bool deferred_{};
    Point deferred_at_{};
};

} // namespace gui_forms
