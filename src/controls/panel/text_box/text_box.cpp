#include "../../../core/collections/array.hpp"
#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "text_box_auto_complete_session.hpp"
#include "../text_editing/caret_blink.hpp"
#include "../text_editing/caret_clip.hpp"
#include "../text_editing/text_editing_engine.hpp"

#include "../input_control_utilities.hpp"
#include "gui_forms/detail/algorithm/binary_search.hpp"
#include "gui_forms/detail/bound_member_function.hpp"
#include "gui_forms/detail/property_binding_adapters.hpp"
#include "gui_forms/host.hpp"
#include "gui_forms/window.hpp"
#include "../panel_anatomy.hpp"
#include "../../basic/basic_control_rendering.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "stxlib/rounding.hpp"

#include <array>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms {

using namespace input_control_detail;

TextBox::MultilineValidation TextBox::validate_multiline_text(std::string_view source) {
    if (source.size() > maximum_multiline_bytes) {
        return MultilineValidation::document_too_large;
    }
    const Utf8ValidationResult validation = validate_utf8(source);
    if (!validation.valid()) {
        return MultilineValidation::invalid_utf8;
    }
    const TextStore candidate(source);
    const std::size_t line_count = candidate.line_count();
    for (std::size_t i = 0U; i < line_count; ++i) {
        const LineIndex line_index(i);
        const Utf8Range range = candidate.line_content_range(line_index);
        const std::size_t line_bytes = range.end.value() - range.start.value();
        if (line_bytes > maximum_multiline_line_bytes) {
            return MultilineValidation::line_too_long;
        }
    }
    return MultilineValidation::valid;
}

// -- the editing engine's host -----------------------------------------------

// How TextBox's editing engine reaches the box: each call forwards to the
// box's own reaction, so the box keeps its cache updates, invalidation and
// event order. The box owns the host and outlives the engine that borrows it.
class TextBox::EditingHost final : public detail::TextEditingHost, public LibraryAllocated {
public:
    explicit EditingHost(TextBox& box) noexcept : box_(box) {}

    void editing_require_mutable() const override;
    void editing_restoring() override;
    void editing_text_changed() override;
    void editing_select(TextSelection selection) override;
    void editing_navigating() override;
    void editing_user_edit(TextEditKind kind, bool composing) override;
    [[nodiscard]] HostServices* editing_host_services() const override;
    [[nodiscard]] bool editing_password_protected() const override;
    [[nodiscard]] detail::CallOutCaller editing_caller() const override { return detail::CallOutCaller::of(box_); }

private:
    TextBox& box_;
};

void TextBox::EditingHost::editing_require_mutable() const {
    box_.require_mutable();
}

void TextBox::EditingHost::editing_restoring() {
    box_.end_auto_complete(false);
}

void TextBox::EditingHost::editing_text_changed() {
    box_.text_edited();
}

void TextBox::EditingHost::editing_select(TextSelection selection) {
    box_.set_selection(selection);
}

void TextBox::EditingHost::editing_navigating() {
    // Moving the caret ends a completion and keeps the text.
    box_.end_auto_complete(false);
}

void TextBox::EditingHost::editing_user_edit(TextEditKind kind, bool composing) {
    box_.auto_complete_after_edit(kind, composing);
}

HostServices* TextBox::EditingHost::editing_host_services() const {
    Window* owner = box_.window();
    if (owner == nullptr) {
        return nullptr;
    }
    HostServices* services = (*owner).host_services();
    return services;
}

bool TextBox::EditingHost::editing_password_protected() const {
    const bool masked = box_.password_protected();
    return masked;
}

// -- TextBox -------------------------------------------------------------------

TextBox::TextBox(StableId stable_id, std::string initial_text)
    : TextBoxBase(std::move(stable_id)),
      editing_host_(std::make_unique<EditingHost>(*this)),
      editing_(std::make_unique<detail::TextEditingEngine>(*editing_host_, initial_text)) {
    set_paint_plane(PaintPlane::control);
    border_style = BorderStyle::sunken;
    focusable = true;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::text);
    set_tool_tip_presentation(ToolTipPresentation::field_hint);
    paint_declared_parts(typeid(TextBox));
}

TextBox::~TextBox() {
    // The window may close the list after this box is gone; its revocation
    // and collection callbacks must not reach a destroyed box.
    if (auto_complete_session_) {
        detail::TextBoxAutoCompleteSession& session = *auto_complete_session_;
        session.revocation.disconnect();
        session.collection_change.disconnect();
    }
}

bool TextBox::can_redo() const noexcept {
    const bool result = (*editing_).can_redo();
    return result;
}

void TextBox::set_edit_filter(Delegate<TextEdit&> filter) noexcept {
    (*editing_).set_edit_filter(filter);
}

// The text, read_only and maximum_length views: the editing engine holds
// all three.
std::string TextBox::read_view(const decltype(text)&) const {
    std::string current(unchecked_view((*editing_).text()));
    return current;
}

// A new text ends any completion, starts a new history, scrolls to the start
// and raises text_changed, then selection_changed.
void TextBox::write_view(const decltype(text)&, std::string incoming) {
    require_mutable();
    if (multiline.read() && validate_multiline_text(incoming) != MultilineValidation::valid) {
        throw std::invalid_argument("Multiline TextBox requires valid UTF-8, at most 1 MiB total and 4096 bytes per line");
    }
    if (incoming == (*editing_).text()) {
        return;
    }
    end_auto_complete(false);
    // The engine ends any composition and the history with the old text.
    (*editing_).set_text(incoming);
    decorations_.shift_for_edit((*editing_).last_change());
    layout_positions_.clear();
    layout_offsets_.clear();
    horizontal_offset_ = 0.0;
    vertical_offset_ = 0.0;
    reset_caret_blink();
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_text_changed();
    publish_change(selection_changed_, (*editing_).selection());
}

void TextBox::text_edited() {
    // Decorations follow the text before anything lays it out again.
    decorations_.shift_for_edit((*editing_).last_change());
    layout_positions_.clear();
    layout_offsets_.clear();
    reset_caret_blink();
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_text_changed();
    publish_change(selection_changed_, (*editing_).selection());
}

std::string TextBox::empty_field_text() const {
    if (!placeholder_text.read().empty()) {
        return placeholder_text.read();
    }
    if (!focused_) {
        return {};
    }
    return field_hint_text();
}

bool TextBox::read_view(const decltype(read_only)&) const {
    const bool result = (*editing_).read_only();
    return result;
}

void TextBox::write_view(const decltype(read_only)&, bool incoming) {
    require_mutable();
    if ((*editing_).read_only() == incoming) {
        return;
    }
    end_auto_complete(false);
    (*editing_).set_read_only(incoming);
    set_type_focus_ring(!multiline.read() || incoming);
    invalidate(Dirty::paint | Dirty::semantics);
    on_read_only_changed();
}

void TextBox::prepare_write(const decltype(multiline)&, bool& incoming) {
    require_mutable();
    if (incoming && !multiline.read() &&
        (password_protected() ||
         validate_multiline_text(unchecked_view((*editing_).text())) != MultilineValidation::valid)) {
        throw std::invalid_argument("Multiline TextBox requires unmasked valid UTF-8, at most 1 MiB total and 4096 bytes per line");
    }
}

// The engine follows the mode; the wrap width and both scroll offsets start
// again.
void TextBox::written(const decltype(multiline)&) {
    end_auto_complete(false);
    (*editing_).set_multiline(multiline.read());
    // The caret of an editable text page shows the focus; the ring marks the
    // others.
    set_type_focus_ring(!multiline.read() || (*editing_).read_only());
    multiline_width_ = -1.0;
    horizontal_offset_ = 0.0;
    vertical_offset_ = 0.0;
    reset_caret_blink();
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_multiline_changed();
}

void TextBox::prepare_write(const decltype(word_wrap)&, bool&) {
    require_mutable();
}

void TextBox::written(const decltype(word_wrap)&) {
    multiline_width_ = -1.0;
    horizontal_offset_ = 0.0;
    // A multiline box with auto scroll (the default) scrolls through
    // ScrollableControl, and wrapped text has no horizontal offset there
    // either.
    if (word_wrap.read() && multiline.read() && auto_scroll.read() && scroll_position().x != 0.0) {
        static_cast<void>(scroll_to(Point{0.0, scroll_position().y}));
    }
    reset_caret_blink();
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

std::size_t TextBox::read_view(const decltype(maximum_length)&) const {
    const std::size_t result = (*editing_).maximum_length();
    return result;
}

void TextBox::write_view(const decltype(maximum_length)&, std::size_t incoming) {
    require_mutable();
    if (incoming > maximum_configured_length_) {
        throw std::out_of_range(
            "TextBox maximum length must be zero or no greater than 16 Mi scalars");
    }
    if ((*editing_).maximum_length() == incoming) {
        return;
    }
    (*editing_).set_maximum_length(incoming);
    invalidate(Dirty::semantics);
}

void TextBox::prepare_write(const decltype(password_character)&, char32_t& incoming) {
    require_mutable();
    if (multiline.read() && incoming != U'\0') {
        throw std::invalid_argument("Multiline TextBox does not support password masking");
    }
    if (!valid_password_character(incoming)) {
        throw std::invalid_argument(
            "TextBox password character must be one printable Unicode scalar");
    }
}

void TextBox::written(const decltype(password_character)&) {
    end_auto_complete(false);
    layout_positions_.clear();
    layout_offsets_.clear();
    horizontal_offset_ = 0.0;
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void TextBox::prepare_write(const decltype(use_system_password_character)&, bool& incoming) {
    require_mutable();
    if (multiline.read() && incoming) {
        throw std::invalid_argument("Multiline TextBox does not support password masking");
    }
}

void TextBox::written(const decltype(use_system_password_character)&) {
    end_auto_complete(false);
    layout_positions_.clear();
    layout_offsets_.clear();
    horizontal_offset_ = 0.0;
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void TextBox::prepare_write(const decltype(font)&, FontSpec& incoming) {
    require_mutable();
    if (!valid_font_spec(incoming)) {
        throw std::invalid_argument("TextBox font specification is invalid");
    }
    set_font_from_code(true);
}

void TextBox::written(const decltype(font)&) {
    layout_positions_.clear();
    layout_offsets_.clear();
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_font_changed();
}

Utf16Offset TextBox::utf16_offset(Utf8Offset position) const {
    const Utf16Offset result = (*editing_).store().utf16_offset(position);
    return result;
}

Utf8Offset TextBox::utf8_offset(Utf16Offset position) const {
    const Utf8Offset result = (*editing_).store().utf8_offset(position);
    return result;
}

bool TextBox::redo() {
    const bool result = (*editing_).redo();
    return result;
}

bool TextBox::replace_selection(std::string_view replacement) {
    const bool result = (*editing_).replace_selection(replacement);
    return result;
}

bool TextBox::delete_selection() {
    const bool result = (*editing_).delete_selection();
    return result;
}

detail::TextEditingEngine* TextBox::editing_engine() const noexcept {
    detail::TextEditingEngine* const engine = editing_.get();
    return engine;
}

void TextBox::apply_selection(TextSelection selection) {
    set_selection(selection);
}

void TextBox::set_selection(TextSelection selection, bool reveal_caret) {
    const bool upstream = std::exchange(next_upstream_, false);
    if ((*editing_).selection() == selection) {
        if (reveal_caret) {
            reset_caret_blink();
        }
        caret_upstream_ = upstream;
        if (reveal_caret) {
            reveal_multiline_after_caret_move();
        }
        invalidate(Dirty::paint);
        return;
    }
    (*editing_).set_selection_value(selection);
    if (reveal_caret) {
        reset_caret_blink();
    }
    caret_upstream_ = upstream;
    if (reveal_caret) {
        reveal_multiline_after_caret_move();
    }
    invalidate(Dirty::paint | Dirty::semantics);
    publish_change(selection_changed_, (*editing_).selection());
}

namespace {

// Store reads behind the fail-fast gate: the offsets come from the box's
// own editing state (a caret, a selection end, a count clamped to the
// store), so a refusal breaks an invariant.
struct GraphemeIndexRead final {
    const TextStore* store;
    Utf8Offset offset;

    GraphemeIndex operator()() const {
        return (*store).grapheme_index(offset);
    }
};

struct Utf8OffsetRead final {
    const TextStore* store;
    GraphemeIndex index;

    Utf8Offset operator()() const {
        return (*store).utf8_offset(index);
    }
};

} // namespace

double TextBox::boundary_x(Utf8Offset offset) const noexcept {
    if (layout_positions_.empty() ||
        layout_positions_.size() != layout_offsets_.size() ||
        layout_text_scale_ != effective_text_scale()) {
        const GraphemeIndexRead read{&(*editing_).store(), offset};
        const GraphemeIndex index = detail::call_library_failing_fast("text_box.boundary_x", read);
        const FontSpec content_font = text_font(font.read());
        const double grapheme_count = static_cast<double>(index.value());
        const double position = grapheme_count * content_font.size * 0.55;
        return position;
    }
    const std::size_t found = detail::lower_bound_index(
        std::span<const std::uint64_t>(layout_offsets_), offset.value());
    const std::size_t index = found == layout_offsets_.size()
        ? layout_offsets_.size() - 1U
        : found;
    return layout_positions_[index];
}

namespace {

// The field's text insets (paint's: the text starts text_left_ in and
// stops 4 short of the right edge; the line sits 4 below the top and above
// the bottom), the caret's room after content-sized text, and the scroll
// bar a multi-line box with auto scroll reserves (ScrollableControl's
// thickness).
constexpr double field_horizontal_insets = 10.0;
constexpr double field_vertical_insets = 8.0;
constexpr double field_top_inset = 4.0;
constexpr double caret_room = 1.0;
constexpr double multiline_scroll_bar_extent = 16.0;

} // namespace

bool TextBox::fills_layout_slot() const noexcept { return multiline.read(); }

Size TextBox::natural_field_size(const bool minimum) const {
    const FontSpec face = text_font(font.read());
    const FieldTextMetrics metrics = field_text_metrics(*this, face);
    const bool many = multiline.read();
    const double bar = many && auto_scroll.read() ? multiline_scroll_bar_extent : 0.0;
    double width = 0.0;
    double height = metrics.line_height;
    if (field_sizing.read() == FieldSizing::content) {
        std::string shown = many ? text.read() : display_text();
        if (shown.empty()) {
            shown = placeholder_text.read();
        }
        // Each line's width; a wrapped multi-line box may narrow to one
        // character per line.
        std::size_t lines = 0U;
        std::size_t start = 0U;
        while (start <= shown.size()) {
            const std::size_t found = many ? shown.find('\n', start) : std::string::npos;
            const std::size_t end = found == std::string::npos ? shown.size() : found;
            const std::string_view line = std::string_view(shown).substr(start, end - start);
            width = std::max(width, measure_text_extent_utf8(line, face).logical_size.width);
            ++lines;
            if (found == std::string::npos) {
                break;
            }
            start = found + 1U;
        }
        width += caret_room;
        if (many) {
            height = static_cast<double>(lines) * metrics.line_height;
            if (minimum) {
                width = word_wrap.read() ? metrics.character_advance + caret_room : width;
                height = metrics.line_height;
            }
        }
    } else if (many && minimum) {
        width = metrics.character_advance;
    } else {
        width = static_cast<double>(columns.read()) * metrics.character_advance;
        if (many) {
            height = static_cast<double>(rows.read()) * metrics.line_height;
        }
    }
    const Size natural{width + field_horizontal_insets + bar, height + field_vertical_insets};
    return natural;
}

Size TextBox::measure_intrinsic(const LayoutConstraint& constraint) {
    const Size largest = natural_field_size(false);
    const Size smallest = multiline.read() ? natural_field_size(true) : largest;
    const Size measured = leaf_intrinsic_size(*this, constraint, smallest, largest);
    return measured;
}

stxlib::Optional<double> TextBox::first_baseline(const double width) {
    const FontSpec face = text_font(font.read());
    if (multiline.read()) {
        const TextExtent line = measure_text_extent_utf8("Mg", face);
        return stxlib::Optional<double>::of(field_top_inset + line.ascent);
    }
    const double height = measure_for_layout(width_given_query(width)).height;
    return stxlib::Optional<double>::of(field_text_baseline(height, face));
}

stxlib::Optional<double> TextBox::last_baseline(const double width) {
    if (!multiline.read()) {
        const stxlib::Optional<double> single = first_baseline(width);
        return single;
    }
    // The last row the box shows at the height it measures at `width`.
    const FontSpec face = text_font(font.read());
    const FieldTextMetrics metrics = field_text_metrics(*this, face);
    const TextExtent line = measure_text_extent_utf8("Mg", face);
    const double height = measure_for_layout(width_given_query(width)).height;
    const double room = std::max(metrics.line_height, height - field_vertical_insets);
    const double shown_rows = std::max(1.0, std::floor(room / metrics.line_height));
    const double baseline = field_top_inset + (shown_rows - 1.0) * metrics.line_height + line.ascent;
    return stxlib::Optional<double>::of(baseline);
}

std::string TextBox::display_text() const {
    if (!password_protected()) {
        const std::string result(unchecked_view((*editing_).store().utf8()));
        return result;
    }
    const char32_t mask = use_system_password_character.read()
        ? U'\u2022' : password_character.read();
    const std::string encoded = utf8_scalar(mask);
    std::string result{};
    const std::size_t count = (*editing_).store().grapheme_count().value();
    const std::size_t maximum_count = result.max_size() / encoded.size();
    if (count > maximum_count) {
        throw std::length_error("TextBox mask exceeds string capacity");
    }
    const std::size_t capacity = encoded.size() * count;
    result.reserve(capacity);
    for (std::size_t index = 0U; index < count; ++index) {
        result += encoded;
    }
    return result;
}

void TextBox::rebuild_multiline_rows(const double width) {
    const FontSpec content_font = text_font(font.read());
    // Device-pixel rounding can change logical advances/ascent while the
    // provider address, authored font and logical viewport remain unchanged.
    const Window* owner = window();
    const double device_scale = surface_scale();
    const TextMetricsProvider* provider = nullptr;
    if (owner != nullptr) {
        provider = (*owner).text_metrics_provider();
    }
    const std::uint64_t measurement = (provider == nullptr ? 0U : (*provider).measurement_identity());
    if (!visual_lines_.empty() && multiline_revision_ == (*editing_).store().revision() &&
        multiline_font_ == content_font && multiline_width_ == width &&
        multiline_provider_ == provider && multiline_measurement_ == measurement &&
        multiline_device_scale_ == device_scale &&
        multiline_decoration_revision_ == decorations_.layout_revision()) {
        return;
    }
    // A decoration's font alone moves glyphs, not the caret's place in the
    // text: the view stays where it is.
    const bool decorations_only = !visual_lines_.empty() && multiline_revision_ == (*editing_).store().revision() &&
        multiline_font_ == content_font && multiline_width_ == width &&
        multiline_provider_ == provider && multiline_measurement_ == measurement &&
        multiline_device_scale_ == device_scale;
    // Only the text changed since a committed build, and no decoration sets
    // a font: the logical lines the edit did not touch keep their rows
    // (audit P3). Decided before the cache is invalidated below.
    const bool text_only = !visual_lines_.empty() && !laid_lines_.empty() &&
        multiline_font_ == content_font && multiline_width_ == width &&
        multiline_provider_ == provider && multiline_measurement_ == measurement &&
        multiline_device_scale_ == device_scale &&
        multiline_decoration_revision_ == decorations_.layout_revision() && !decorations_.changes_font();
    // Invalidate before modifying retained rows: an allocation/metrics failure
    // leaves the cache uncommitted and the next call must rebuild it.
    multiline_width_ = -1.0;
    document_width_ = 0.0;
    const ResolvedTextLayout metrics = resolve_text_layout_utf8("Mg", content_font);
    // The line box rule prepared text uses: the shaped height, or ascent,
    // descent and the primary face's line gap, whichever is larger.
    line_height_ = std::max(1.0, std::max(metrics.logical_size.height,
        metrics.ascent + metrics.descent + metrics.line_gap));
    line_ascent_ = metrics.ascent > 0.0 ? metrics.ascent : content_font.size;
    const ResolvedTextLayout tab_metrics = resolve_text_layout_utf8("    ", content_font);
    const double tab_width = std::max(1.0, tab_metrics.logical_size.width);
    const BorrowedText source = (*editing_).text();
    const std::size_t logical_count = (*editing_).store().line_count();
    std::size_t maximum_line_bytes = 0U;
    for (std::size_t logical = 0U; logical < logical_count; ++logical) {
        const Utf8Range range = (*editing_).store().line_content_range(LineIndex(logical));
        const std::size_t line_bytes = range.end.value() - range.start.value();
        maximum_line_bytes = std::max(maximum_line_bytes, line_bytes);
    }
    // One call-owned scratch row is reused across all visual rows. Byte bounds
    // dominate grapheme/run counts (4096 maximum), so the measured inner walk
    // cannot grow storage. Retained output rows reuse their existing capacity.
    const std::size_t boundary_capacity = maximum_line_bytes + 1U;
    VisualLine line{};
    line.offsets.reserve(boundary_capacity);
    line.positions.reserve(boundary_capacity);
    line.runs.reserve(maximum_line_bytes);
    visual_lines_.reserve(logical_count);
    // The kept lines: the first `kept_head` logical lines lie, with their
    // terminators, inside the bytes the edit left at the start, and the last
    // `kept_tail` start, after a terminator, inside the bytes it left at the
    // end, shifted by the change in size. Each kept line is checked against
    // the new text's line before its rows are copied.
    std::size_t kept_head = 0U;
    std::size_t kept_tail = 0U;
    const std::size_t laid_count = laid_lines_.size();
    if (text_only) {
        const std::size_t shorter = std::min(laid_text_.size(), source.size());
        std::size_t prefix = 0U;
        while (prefix < shorter && laid_text_[prefix] == source[prefix]) {
            ++prefix;
        }
        std::size_t suffix = 0U;
        while (suffix < shorter - prefix &&
               laid_text_[laid_text_.size() - 1U - suffix] == source[source.size() - 1U - suffix]) {
            ++suffix;
        }
        // The last laid line has no terminator: text appended after it
        // would extend it, so it is never kept by the prefix.
        while (kept_head + 1U < laid_count && laid_lines_[kept_head].next <= prefix) {
            ++kept_head;
        }
        const std::size_t tail_start = laid_text_.size() - suffix;
        while (kept_tail + kept_head < laid_count && laid_count - kept_tail > 1U &&
               laid_lines_[laid_count - 1U - kept_tail].start > tail_start) {
            ++kept_tail;
        }
        kept_head = std::min(kept_head, logical_count);
        kept_tail = std::min(kept_tail, logical_count - kept_head);
        previous_visual_lines_.swap(visual_lines_);
    }
    laying_lines_.clear();
    laying_lines_.reserve(logical_count);
    std::size_t row_count = 0U;
    // Keep complete visual-row shaping runs. Prefix measurement is quadratic
    // within the admitted 4096-byte logical-line bound, cached across paints.
    // Tabs are explicit shaping boundaries; arbitrary chunk cuts are forbidden.
    // Decorations that change the font split shaping runs where the font
    // changes, and each run is measured in its own font.
    const bool styled_fonts = decorations_.changes_font();
    for (std::size_t logical = 0U; logical < logical_count; ++logical) {
        const Utf8Range range = (*editing_).store().line_content_range(LineIndex(logical));
        const std::size_t next_start = logical + 1U < logical_count
            ? (*editing_).store().line_content_range(LineIndex(logical + 1U)).start.value()
            : source.size();
        LaidLine laid{.start = range.start.value(), .end = range.end.value(), .next = next_start,
                      .first_row = row_count, .row_count = 0U};
        // A kept line's rows are copied, shifted when it lies after the edit.
        const bool head = logical < kept_head;
        const bool tail = !head && logical >= logical_count - kept_tail;
        if (head || tail) {
            const std::size_t old_index = head ? logical : logical + laid_count - logical_count;
            const LaidLine& old = laid_lines_[old_index];
            const std::size_t shifted_start = tail ? old.start + source.size() - laid_text_.size() : old.start;
            const bool same = shifted_start == laid.start && old.end - old.start == laid.end - laid.start;
            if (same) {
                for (std::size_t row = 0U; row < old.row_count; ++row) {
                    if (row_count == visual_lines_.size()) {
                        visual_lines_.emplace_back();
                    }
                    VisualLine& target = visual_lines_[row_count];
                    target = previous_visual_lines_[old.first_row + row];
                    if (tail) {
                        for (std::size_t& offset : target.offsets) {
                            offset = offset + source.size() - laid_text_.size();
                        }
                        for (VisualRun& run : target.runs) {
                            run.start = run.start + source.size() - laid_text_.size();
                            run.end = run.end + source.size() - laid_text_.size();
                        }
                    }
                    document_width_ = std::max(document_width_, target.positions.back());
                    ++row_count;
                }
                laid.row_count = old.row_count;
                laying_lines_.push_back(laid);
                continue;
            }
        }
        if (styled_fonts) {
            decorations_.compose(range, styled_scratch_);
        } else {
            styled_scratch_.clear();
        }
        std::size_t cursor = range.start.value();
        do {
            line.offsets.clear();
            line.positions.clear();
            line.runs.clear();
            line.offsets.push_back(cursor);
            line.positions.push_back(0.0);
            std::size_t last_space{};
            bool wrapped{};
            while (cursor < range.end.value() && !wrapped) {
                const std::size_t run_start = cursor;
                const double run_x = line.positions.back();
                const bool tab = source[cursor] == '\t';
                if (tab) {
                    const double x = (std::floor(run_x / tab_width) + 1.0) * tab_width;
                    if (word_wrap.read() && x > width && line.offsets.size() > 1U) {
                        wrapped = true;
                        break;
                    }
                    const Utf8Offset position(cursor);
                    const Utf8Offset following = (*editing_).store().next_grapheme_boundary(position);
                    cursor = following.value();
                    line.offsets.push_back(cursor);
                    line.positions.push_back(x);
                    last_space = line.offsets.size() - 1U;
                    continue;
                }
                const RunFont run_font = run_font_at(cursor, range.end.value(), content_font);
                std::size_t run_end = cursor;
                while (cursor < range.end.value() && source[cursor] != '\t' && cursor < run_font.end) {
                    const Utf8Offset position(cursor);
                    const Utf8Offset following = (*editing_).store().next_grapheme_boundary(position);
                    const std::size_t next = following.value();
                    const std::size_t prefix_bytes = next - run_start;
                    const std::string_view prefix = unchecked_view(source.substr(run_start, prefix_bytes));
                    const ResolvedTextLayout prefix_metrics = resolve_text_layout_utf8(prefix, run_font.font);
                    const double x = run_x + prefix_metrics.logical_size.width;
                    if (word_wrap.read() && x > width && line.offsets.size() > 1) {
                        wrapped = true;
                        break;
                    }
                    cursor = next;
                    run_end = next;
                    line.offsets.push_back(next);
                    line.positions.push_back(x);
                    const char32_t scalar = (*editing_).store().scalar_at(position);
                    if (scalar == U' ' || scalar == U'\t') {
                        last_space = line.offsets.size() - 1;
                    }
                }
                if (run_end != run_start) {
                    line.runs.push_back({run_start, run_end, run_x, run_font.font});
                }
            }
            if (wrapped && last_space > 0 && last_space + 1 < line.offsets.size()) {
                cursor = line.offsets[last_space];
                line.offsets.resize(last_space + 1);
                line.positions.resize(last_space + 1);
                while (!line.runs.empty() && line.runs.back().start >= cursor) {
                    line.runs.pop_back();
                }
                if (!line.runs.empty()) {
                    line.runs.back().end = std::min(line.runs.back().end, cursor);
                }
            }
            document_width_ = std::max(document_width_, line.positions.back());
            if (row_count == visual_lines_.size()) {
                visual_lines_.emplace_back();
            }
            // Copy only the live row; scratch ownership stays in this call.
            visual_lines_[row_count] = line;
            ++row_count;
        } while (cursor < range.end.value());
        laid.row_count = row_count - laid.first_row;
        laying_lines_.push_back(laid);
    }
    visual_lines_.resize(row_count);
    laid_text_.assign(unchecked_view(source));
    laid_lines_.swap(laying_lines_);
    multiline_revision_ = (*editing_).store().revision();
    multiline_font_ = content_font;
    multiline_width_ = width;
    multiline_provider_ = provider;
    multiline_measurement_ = measurement;
    multiline_device_scale_ = device_scale;
    multiline_decoration_revision_ = decorations_.layout_revision();
    if (!decorations_only) {
        reveal_pending_ = true;
    }
}

std::size_t TextBox::visual_line_count() {
    require_mutable();
    if (!multiline.read()) {
        return 1;
    }
    ensure_multiline_layout();
    const std::size_t count = visual_lines_.size();
    return count;
}

std::size_t TextBox::caret_line() const {
    struct BeforeVisualLine final {
        bool operator()(const std::size_t value, const VisualLine& line) const {
            const bool before = value < line.offsets.front();
            return before;
        }
    };
    const std::span<const VisualLine> rows(visual_lines_);
    const BeforeVisualLine before{};
    const std::size_t found = detail::upper_bound_index(rows, (*editing_).selection().caret.value(), before);
    std::size_t row = found == 0U ? 0U : found - 1U;
    if (caret_upstream_ && row > 0 && visual_lines_[row - 1].offsets.back() == (*editing_).selection().caret.value()) {
        --row;
    }
    return row;
}

double TextBox::multiline_boundary_x(std::size_t line, Utf8Offset offset) const {
    const VisualLine& row = visual_lines_[line];
    const std::span<const std::size_t> offsets(row.offsets);
    const std::size_t found = detail::lower_bound_index(offsets, offset.value());
    const std::size_t index = std::min(found, row.positions.size() - 1U);
    return row.positions[index];
}

Utf8Offset TextBox::position_in_line(std::size_t line, double x) const {
    const VisualLine& row = visual_lines_[line];
    // Prefix advances need not be monotonic for every script. Nearest logical
    // boundary is deterministic without assuming sorted visual positions.
    std::size_t best{};
    double distance = std::abs(x - row.positions.front());
    for (std::size_t i = 1; i < row.positions.size(); ++i) {
        const double candidate = std::abs(x - row.positions[i]);
        if (candidate <= distance) { best = i; distance = candidate; }
    }
    const Utf8Offset result(row.offsets[best]);
    return result;
}

Utf8Offset TextBox::multiline_position_at(double x, double y) {
    ensure_multiline_layout();
    const Point offset = scroll_offset();
    const double row = std::max(0.0, std::floor((y - 4.0 + offset.y) / line_height_));
    const std::size_t index = std::min(gui_forms::detail::saturating_cast<std::size_t>(row), visual_lines_.size() - 1);
    const Utf8Offset position = position_in_line(index, x - text_left_ + offset.x);
    next_upstream_ = position.value() == visual_lines_[index].offsets.back();
    return position;
}

Point TextBox::multiline_caret_reveal_offset() const {
    const Rect viewport = multiline_text_rectangle();
    const double width = std::max(1.0, viewport.width);
    const double height = std::max(1.0, viewport.height);
    Point offset = scroll_offset();
    const std::size_t row = caret_line();
    const double x = multiline_boundary_x(row, (*editing_).selection().caret);
    const double y = static_cast<double>(row) * line_height_;
    if (y < offset.y) {
        offset.y = y;
    }
    if (y + line_height_ > offset.y + height) {
        offset.y = y + line_height_ - height;
    }
    if (x < offset.x) {
        offset.x = x;
    }
    if (x > offset.x + width - 1.0) {
        offset.x = x - width + 1.0;
    }
    return offset;
}

// At a caret move, over rows that are current: the scroll moves now and
// asks for its own arrange, as any scroll at an event does.
void TextBox::reveal_multiline_caret() {
    const bool glide = std::exchange(glide_next_reveal_, false);
    if (!reveal_pending_ || visual_lines_.empty()) {
        return;
    }
    Point offset = multiline_caret_reveal_offset();
    reveal_pending_ = false;
    // A paging key's reveal glides; with reduced motion it lands at once.
    if (glide && auto_scroll.read()) {
        if (word_wrap.read()) {
            offset.x = 0.0;
        }
        glide_to(offset);
        return;
    }
    set_multiline_scroll(offset);
    invalidate(Dirty::paint);
}

// From the arrange, once ensure_multiline_layout has laid the rows out (a
// text, decoration, font, wrap or size change): the position is placed
// without asking for another arrange, and with no glide.
void TextBox::reveal_multiline_caret_in_arrange() {
    glide_next_reveal_ = false;
    if (!reveal_pending_ || visual_lines_.empty()) {
        return;
    }
    Point offset = multiline_caret_reveal_offset();
    reveal_pending_ = false;
    if (auto_scroll.read()) {
        if (word_wrap.read()) {
            offset.x = 0.0;
        }
        static_cast<void>(place_scroll_in_arrange(offset));
        return;
    }
    const Point before{horizontal_offset_, vertical_offset_};
    set_multiline_scroll(offset);
    if (Point{horizontal_offset_, vertical_offset_} != before) {
        invalidate(Dirty::paint);
    }
}

void TextBox::reveal_multiline_after_caret_move() {
    if (!multiline.read()) {
        return;
    }
    if (multiline_layout_current()) {
        reveal_multiline_caret();
        return;
    }
    // The rows wait for the arrange (a change that made them stale asked
    // for it already; this request costs nothing more then).
    invalidate(Dirty::arrange);
}

AnatomyStateSet TextBox::text_states() const {
    AnatomyStateSet states = anatomy_states();
    states.erase(AnatomyState::hot);
    return states;
}

// A text run's part: the editor's content, or the selection's for the run
// inside a selection band. An overridden field's ink is authored: its text
// colour, or the highlight inside the band (T4-1).
PartPaint TextBox::text_part_template(FontSpec part_font, bool selected) const {
    const bool themed = !has_background_override() && !has_style_override();
    PartPaint part;
    part.family = selected ? ControlVisualRole::selection : ControlVisualRole::editor;
    part.role = PartRole::content;
    part.states = text_states();
    if (selected) {
        part.states.insert(AnatomyState::selected);
    }
    part.font = part_font;
    if (!themed) {
        part.authored_foreground.set(selected ? style().highlight : style().text);
    }
    // A text run is a piece of the content.
    part.key.set(PartKey{"content", "run", {}});
    return part;
}

// A selection band: the selection's plate, the accent as its ground in an
// overridden field (T4-1).
void TextBox::paint_selection_band(Painter& painter, Rect band, AnatomyStateSet states, PartKey key) const {
    const bool themed = !has_background_override() && !has_style_override();
    PartPaint plate;
    plate.family = ControlVisualRole::selection;
    plate.role = PartRole::selection;
    plate.bounds = band;
    plate.states = states;
    if (!themed) {
        plate.authored_background.set(style().accent);
    }
    plate.key.set(key);
    paint_part(painter, *this, plate);
}

void TextBox::paint_caret(Painter& painter, Rect caret, AnatomyStateSet states) const {
    PartPaint part;
    part.family = ControlVisualRole::editor;
    part.role = PartRole::caret;
    part.bounds = caret;
    part.states = states;
    part.key.set(PartKey{"caret", {}, {}});
    if (has_background_override() || has_style_override()) {
        part.authored_foreground.set(style().text);
    }
    paint_part(painter, *this, part);
}

Rect TextBox::paint_multiline(Painter& painter) {
    // Paint reads the rows and the scroll position the arrange left: it
    // never lays out or scrolls (layout_invalidated_in_paint; the reveal is
    // the arrange's). Rows a change left stale without an arrange are
    // measured again at their width, which moves nothing; the viewport and
    // the position wait for the next ensure_multiline_layout, at an event or
    // the arrange (the client key is cleared so that it runs).
    if (!multiline_layout_current()) {
        rebuild_multiline_rows(multiline_width_ >= 0.0 ? multiline_width_
                                                       : std::max(1.0, multiline_text_rectangle().width));
        multiline_client_size_ = {-1.0, -1.0};
    }
    // Read after the rows are settled: the caret and the selection follow
    // them.
    const TextBox::Parts declared = parts();
    const AnatomyStateSet band_states = declared.selection.drawn_state_set();
    const Rect viewport = multiline_text_rectangle();
    const double width = viewport.width;
    const double height = viewport.height;
    const Point offset = scroll_offset();
    const FontSpec content_font = text_font(font.read());
    // Text runs, selection bands, the cue and the caret are parts the
    // theme's engine draws (text_part_template); a style or background
    // override supplies the text's ink and the band's ground (T4-1).
    const PartPaint text_part = text_part_template(content_font, false);
    const PartPaint selected_part = text_part_template(content_font, true);
    painter.save();
    painter.clip_rect({text_left_, 4.0, width, height});
    const std::size_t first = gui_forms::detail::saturating_cast<std::size_t>(offset.y / line_height_);
    const std::size_t last = std::min(visual_lines_.size(), first +
        gui_forms::detail::saturating_cast<std::size_t>(std::ceil(height / line_height_)) + 1);
    const bool decorated = !decorations_.empty();
    for (std::size_t i = first; i < last; ++i) {
        const VisualLine& row = visual_lines_[i];
        const double y = 4.0 + static_cast<double>(i) * line_height_ - offset.y;
        const double origin = text_left_ - offset.x;
        const bool selected = focused_ && !(*editing_).selection().empty() &&
            (*editing_).selection().start().value() <= row.offsets.back() &&
            (*editing_).selection().end().value() > row.offsets.front();
        Rect selection_bounds{};
        if (selected) {
            const double left = multiline_boundary_x(i, (*editing_).selection().start());
            double right = multiline_boundary_x(i, (*editing_).selection().end());
            if ((*editing_).selection().end().value() > row.offsets.back()) {
                right += std::max(3.0, content_font.size * 0.35);
            }
            selection_bounds = {origin + left, y, std::max(0.0, right - left), line_height_};
        }
        if (decorated) {
            // Grounds go under the band, so the decorated row paints it.
            const DecoratedRow decorated_row{.line = i, .origin = origin, .y = y, .selected = selected,
                                             .band = selection_bounds, .band_states = band_states,
                                             .clip_left = text_left_, .clip_right = text_left_ + width};
            paint_decorated_row(painter, decorated_row, text_part, selected_part);
            continue;
        }
        if (selected) {
            paint_selection_band(painter, selection_bounds, band_states,
                                 PartKey{"selection", "row", stxlib::Optional<std::size_t>::of(i)});
        }
        const BorrowedText source = (*editing_).text();
        if (!selected) {
            for (const VisualRun& run : row.runs) {
                const Point baseline{origin + run.x, y + line_ascent_};
                PartPaint run_part = text_part;
                run_part.font = run.font;
                run_part.text = source.substr(run.start, run.end - run.start);
                paint_text_part_at(painter, *this, run_part, baseline, 0.0);
            }
            continue;
        }
        // Each glyph is drawn once: in the selection's ink inside the band,
        // in the text's ink to either side.
        const double band_right = selection_bounds.x + selection_bounds.width;
        const stx::Array<Rect, 3> spans{{
            {text_left_, y, std::max(0.0, selection_bounds.x - text_left_), line_height_},
            selection_bounds,
            {band_right, y, std::max(0.0, text_left_ + width - band_right), line_height_},
        }};
        std::size_t next_spans_position = 0;
        for (const Rect& spans_item : spans.view()) {
            const std::size_t span = next_spans_position;
            ++next_spans_position;
            if (spans_item.width <= 0.0) {
                continue;
            }
            painter.save();
            painter.clip_rect(spans_item);
            for (const VisualRun& run : row.runs) {
                const Point baseline{origin + run.x, y + line_ascent_};
                PartPaint run_part = span == 1U ? selected_part : text_part;
                run_part.font = run.font;
                run_part.text = source.substr(run.start, run.end - run.start);
                paint_text_part_at(painter, *this, run_part, baseline, 0.0);
            }
            painter.restore();
        }
    }
    if ((*editing_).text().empty()) {
        const std::string empty_text = empty_field_text();
        if (!empty_text.empty()) {
            PartPaint cue = text_part;
            cue.tone = PartTextTone::secondary;
            cue.authored_foreground.reset();
            cue.text = lend_paint_text(empty_text);
            // No anatomy part: keyed outside the anatomy.
            cue.key.set(PartKey{"hint", {}, {}});
            paint_text_part_at(painter, *this, cue, {text_left_, 4.0 + line_ascent_}, width);
        }
    }
    Rect caret_bounds{};
    if (focused_) {
        const std::size_t row = caret_line();
        const double x = text_left_ - offset.x + multiline_boundary_x(row, (*editing_).selection().caret);
        const double y = 4.0 + static_cast<double>(row) * line_height_ - offset.y;
        caret_bounds = {x, y, 0.0, line_height_};
    }
    painter.restore();
    if (focused_ && caret_visible_) {
        // The declared caret, drawn uncut (none is declared while there
        // are no rows: the stroke then stays the one computed here), under
        // the text's clip widened for a whole mark (caret_clip.hpp).
        const Rect caret = declared.caret.drawn.present() ? declared.caret.drawn_bounds()
                                                          : Rect{caret_bounds.x - 0.5, caret_bounds.y, 1.0,
                                                                 line_height_};
        painter.save();
        painter.clip_rect(detail::caret_clip({text_left_, 4.0, width, height}));
        paint_caret(painter, caret, declared.caret.drawn_state_set());
        painter.restore();
    }
    return caret_bounds;
}

Utf8Offset TextBox::position_at(double local_x) const noexcept {
    const double content_x = std::max(0.0,
        local_x - text_left_ + horizontal_offset_);
    if (layout_positions_.empty() ||
        layout_positions_.size() != layout_offsets_.size() ||
        layout_text_scale_ != effective_text_scale()) {
        const FontSpec content_font = text_font(font.read());
        const std::size_t grapheme = std::min(
            static_cast<std::size_t>(stxlib::round_to_i64_saturated(content_x / (content_font.size * 0.55))),
            (*editing_).store().grapheme_count().value());
        const Utf8OffsetRead read{&(*editing_).store(), GraphemeIndex(grapheme)};
        const Utf8Offset position = detail::call_library_failing_fast("text_box.position_at", read);
        return position;
    }
    const std::size_t index = detail::lower_bound_index(
        std::span<const double>(layout_positions_), content_x);
    if (index == 0U) {
        const Utf8Offset position(layout_offsets_.front());
        return position;
    }
    if (index == layout_positions_.size()) {
        const Utf8Offset position(layout_offsets_.back());
        return position;
    }
    const double left_distance = content_x - layout_positions_[index - 1U];
    const double right_distance = layout_positions_[index] - content_x;
    const std::size_t nearest = left_distance < right_distance ? index - 1U : index;
    const Utf8Offset position(layout_offsets_[nearest]);
    return position;
}

// The field is the editor's well, drawn by the theme's engine; an
// overridden field keeps the panel's own paint. Drawn first by on_paint,
// after the single-line layout is settled: the declaration read with the
// well's part is the one every later part is drawn from.
void TextBox::paint_field(Painter& painter, Rect damage, bool themed) {
    if (themed) {
        // BorderStyle::none is a field without a frame, as in Windows Forms:
        // the well's ground only. Composites that hold a borderless TextBox
        // (ComboBox, the up-downs, TokenBox, BreadcrumbTrail, the grid's cell
        // editor) draw the frame themselves (sweep defect D12).
        const TextBox::Parts declared_well = parts();
        PartPaint well;
        well.family = ControlVisualRole::editor;
        well.role = PartRole::well;
        well.bounds = declared_well.well.bounds;
        well.states = declared_well.well.drawn_state_set();
        // Keyed by its part's name, so that `text-box::part(well)` styles
        // the field as `:family(editor)` does (a rule naming a part matches
        // only a keyed part).
        well.key.set(PartKey{"well", {}, {}});
        well.frame = border_style.read() == BorderStyle::none ? PartFrame::none : PartFrame::drawn;
        paint_part(painter, *this, well);
    } else {
        Panel::on_paint(painter, damage);
    }
}

void TextBox::on_paint(Painter& painter, Rect damage) {
    caret_painted_ = true;
    if (caret_waiting_for_paint_) {
        caret_waiting_for_paint_ = false;
        schedule_caret_blink();
    }
    caret_damage_.valid = false;
    const Rect bounds = local_bounds();
    const bool themed = !has_background_override() && !has_style_override();
    if (multiline.read()) {
        paint_field(painter, damage, themed);
        const Rect caret_bounds = paint_multiline(painter);
        const Rect text_clip = multiline_text_rectangle();
        retain_caret_damage(caret_bounds, text_clip);
        return;
    }
    const FontSpec content_font = text_font(font.read());
    const double right = std::max(text_left_, bounds.width - 4.0);
    const double viewport = std::max(0.0, right - text_left_);
    const std::string presented = display_text();
    const std::string mask = password_protected()
        ? utf8_scalar(use_system_password_character.read() ? U'\u2022'
                                                     : password_character.read())
        : std::string{};
    // The positions come from one shaping of the presentation with this
    // painter (its cluster advances). They depend only on
    // what the painter measures with (measurement_identity: the window's
    // provider for the frames' recording painters, the painter itself
    // otherwise), the text revision, the presentation, the font and the
    // scales, so a paint that changes none of them (a caret blink, a
    // selection or scroll change) reuses them instead of measuring again
    // (A-gf-controls-09-F4).
    const std::uint64_t measured_with = painter.measurement_identity();
    const double device_scale = surface_scale();
    const double text_scale = effective_text_scale();
    const std::size_t count = (*editing_).store().grapheme_count().value();
    const std::uint64_t revision = (*editing_).store().revision();
    const bool positions_current = !layout_positions_.empty() && layout_positions_.size() == count + 1U &&
        layout_measurement_ == measured_with && layout_revision_ == revision &&
        layout_offsets_.size() == count + 1U && layout_text_scale_ == text_scale && layout_font_ == content_font &&
        layout_device_scale_ == device_scale && layout_presented_ == presented;
    Size presented_size = layout_presented_size_;
    if (!positions_current) {
        layout_positions_.clear();
        layout_offsets_.clear();
        layout_text_scale_ = text_scale;
        layout_positions_.reserve(count + 1U);
        layout_offsets_.reserve(count + 1U);
        const bool masked = password_protected();
        const std::string_view presentation(presented);
        // Each grapheme boundary sits where one shaping of the whole
        // presentation, the shaping the text is painted with, puts it: the
        // sum of its clusters' advances up to the boundary. Measuring each
        // prefix alone shaped every prefix afresh, and a prefix ending in
        // punctuation or a space between CJK and an emoji took another
        // font run's advances than the painted text did, so the selection
        // band missed the glyphs it selected (Windows field report D11).
        // The whole presentation is measured once, for the text parts.
        // A painter whose advances do not add up to the text's measured
        // width (one that measures each scalar alone in another way) keeps
        // the prefix measurements.
        std::vector<double> advances(presentation.size(), 0.0);
        presented_size = painter.measure_text_utf8(presentation, content_font);
        bool shaped = !presentation.empty() &&
            painter.fill_cluster_advances_utf8(presentation, content_font, advances) !=
                TextResolutionStatus::invalid_request;
        if (shaped) {
            double total = 0.0;
            for (const double advance : advances) {
                total += advance;
            }
            shaped = std::abs(total - presented_size.width) <= 0.01 * std::max(1.0, presented_size.width);
        }
        double advanced = 0.0;
        std::size_t summed = 0U;
        for (std::size_t index = 0U; index <= count; ++index) {
            const Utf8Offset offset = (*editing_).store().utf8_offset(GraphemeIndex(index));
            layout_offsets_.push_back(offset.value());
            const std::size_t presentation_offset = std::min(presentation.size(), masked
                ? index * mask.size() : offset.value());
            if (index == count) {
                layout_positions_.push_back(presented_size.width);
            } else if (shaped) {
                for (; summed < presentation_offset; ++summed) {
                    advanced += advances[summed];
                }
                layout_positions_.push_back(advanced);
            } else {
                const std::string_view prefix = presentation.substr(0U, presentation_offset);
                layout_positions_.push_back(painter.measure_text_utf8(prefix, content_font).width);
            }
        }
        layout_measurement_ = measured_with;
        layout_revision_ = revision;
        layout_presented_ = presented;
        layout_font_ = content_font;
        layout_device_scale_ = device_scale;
        layout_presented_size_ = presented_size;
    }
    const double caret_content_x = boundary_x((*editing_).selection().caret);
    if (caret_content_x < horizontal_offset_) {
        horizontal_offset_ = caret_content_x;
    } else if (caret_content_x > horizontal_offset_ + viewport) {
        horizontal_offset_ = caret_content_x - viewport;
    }
    horizontal_offset_ = std::clamp(horizontal_offset_, 0.0,
        std::max(0.0, layout_positions_.back() - viewport));
    // Text narrower than the box sits per text_alignment: a negative offset
    // moves it right, and position_at, the caret and the semantic layout
    // all read the same offset.
    // Near is the right edge under RightToLeft (Windows Forms mirrors
    // TextAlign).
    const double slack = viewport - layout_positions_.back();
    const HorizontalAlignment placed_alignment =
        directed_alignment(text_alignment.read(), effective_layout_direction());
    if (slack > 0.0 && placed_alignment != HorizontalAlignment::start) {
        horizontal_offset_ = placed_alignment == HorizontalAlignment::center ? -slack * 0.5 : -slack;
    }

    paint_field(painter, damage, themed);
    const double origin_x = text_left_ - horizontal_offset_;
    // Read after the layout is settled: the caret and the selection follow
    // it.
    const TextBox::Parts declared = parts();
    const double selection_x = origin_x + boundary_x((*editing_).selection().start());
    const double selection_end_x = origin_x + boundary_x((*editing_).selection().end());
    const double baseline = std::max(content_font.size,
        (bounds.height + content_font.size) * 0.5 - 1.0);
    painter.save();
    painter.clip_rect({text_left_, 2.0, viewport,
                       std::max(0.0, bounds.height - 4.0)});
    if (focused_ && !(*editing_).selection().empty()) {
        paint_selection_band(painter, declared.selection.drawn_bounds(), declared.selection.drawn_state_set(),
                             PartKey{"selection", {}, {}});
    }
    PartPaint text_part = text_part_template(content_font, false);
    text_part.text = lend_paint_text(presented);
    text_part.measured_text.set(presented_size);
    if (!(*editing_).store().utf8().empty() && (!focused_ || (*editing_).selection().empty())) {
        paint_text_part_at(painter, *this, text_part, {origin_x, baseline}, 0.0);
    } else if (!(*editing_).store().utf8().empty()) {
        // Each glyph is drawn once: in the selection's ink inside the band,
        // in the text's ink to either side.
        PartPaint selected_part = text_part_template(content_font, true);
        selected_part.text = lend_paint_text(presented);
        selected_part.measured_text.set(presented_size);
        const double band_width = std::max(0.0, selection_end_x - selection_x);
        const double band_right = selection_x + band_width;
        const double height = std::max(0.0, bounds.height - 4.0);
        const stx::Array<Rect, 3> spans{{
            {text_left_, 2.0, std::max(0.0, selection_x - text_left_), height},
            {selection_x, 2.0, band_width, height},
            {band_right, 2.0, std::max(0.0, text_left_ + viewport - band_right), height},
        }};
        std::size_t next_spans_position = 0;
        for (const Rect& spans_item : spans.view()) {
            const std::size_t span = next_spans_position;
            ++next_spans_position;
            if (spans_item.width <= 0.0) {
                continue;
            }
            painter.save();
            painter.clip_rect(spans_item);
            paint_text_part_at(painter, *this, span == 1U ? selected_part : text_part,
                               {origin_x, baseline}, 0.0);
            painter.restore();
        }
    } else {
        const std::string empty_text = empty_field_text();
        if (!empty_text.empty()) {
            PartPaint cue = text_part_template(content_font, false);
            cue.tone = PartTextTone::secondary;
            cue.authored_foreground.reset();
            cue.text = lend_paint_text(empty_text);
            // No anatomy part: keyed outside the anatomy.
            cue.key.set(PartKey{"hint", {}, {}});
            paint_text_part_at(painter, *this, cue, {text_left_, baseline}, viewport);
        }
    }
    painter.restore();
    if (focused_ && caret_visible_ && (*editing_).selection().empty()) {
        // Under the text's clip widened for a whole mark (caret_clip.hpp).
        painter.save();
        painter.clip_rect(detail::caret_clip({text_left_, 2.0, viewport, std::max(0.0, bounds.height - 4.0)}));
        paint_caret(painter, declared.caret.drawn_bounds(), declared.caret.drawn_state_set());
        painter.restore();
    }
    if (focused_) {
        PartPaint ring;
        ring.family = ControlVisualRole::editor;
        ring.role = PartRole::focus;
        ring.bounds = declared.scrollable.focus.drawn_bounds();
        ring.states = declared.scrollable.focus.drawn_state_set();
        ring.key.set(PartKey{"focus", {}, {}});
        paint_part(painter, *this, ring);
    }
    if ((*editing_).selection().empty()) {
        const double caret_x = origin_x + caret_content_x;
        const Rect caret_bounds{caret_x, 4.0, 0.0,
                                std::max(0.0, bounds.height - 8.0)};
        const Rect text_clip{text_left_, 2.0, viewport,
                             std::max(0.0, bounds.height - 4.0)};
        retain_caret_damage(caret_bounds, text_clip);
    }
}

void TextBox::handle_pointer(PointerEvent& event) {
    if (!eligible_for_input()) {
        return;
    }
    const Point local = point_from_window(event.position);
    const double local_x = local.x;
    const double local_y = local.y;
    if (multiline.read() && auto_scroll.read() && (!selecting_ || event.action == PointerAction::wheel)) {
        ensure_multiline_layout();
        scroll_pointer(event);
        if (event.handled || event.action == PointerAction::wheel) {
            return;
        }
        const Point local{local_x, local_y};
        if (!viewport_rectangle().contains(local)) {
            return;
        }
    }
    if (multiline.read() && event.action == PointerAction::wheel) {
        ensure_multiline_layout();
        vertical_offset_ = std::clamp(vertical_offset_ - event.wheel_delta.y * line_height_ * 3.0,
            0.0, std::max(0.0, static_cast<double>(visual_lines_.size()) * line_height_ -
                std::max(0.0, local_bounds().height - 8.0)));
        reveal_pending_ = false;
        invalidate(Dirty::paint);
        event.handled = true;
        return;
    }
    if (event.action == PointerAction::down &&
        event.button == PointerButton::primary) {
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
        // Placing the caret ends a completion and keeps the text.
        end_auto_complete(false);
        const Utf8Offset position = multiline.read() ? multiline_position_at(local_x, local_y) : position_at(local_x);
        const bool extend = includes(event.modifiers, Modifier::shift);
        set_selection(extend ? TextSelection{(*editing_).selection().anchor, position}
                             : TextSelection{position, position});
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
    } else if (event.action == PointerAction::move && selecting_ &&
               has_pointer_capture()) {
        const Utf8Offset position = multiline.read() ? multiline_position_at(local_x, local_y) : position_at(local_x);
        const TextSelection selected{.anchor = (*editing_).selection().anchor, .caret = position};
        set_selection(selected);
        event.handled = true;
    } else if (event.action == PointerAction::up &&
               event.button == PointerButton::primary && selecting_) {
        const Utf8Offset position = multiline.read() ? multiline_position_at(local_x, local_y) : position_at(local_x);
        const TextSelection selected{.anchor = (*editing_).selection().anchor, .caret = position};
        set_selection(selected);
        selecting_ = false;
        set_pointer_capture(false);
        event.handled = true;
    }
}

// The mouse raisers hand the target phase to handle_pointer, whose
// handling predates the raisers and reads the routed form.
void TextBox::on_mouse_down(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_down(arguments);
}

void TextBox::on_mouse_up(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_up(arguments);
}

void TextBox::on_mouse_move(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_move(arguments);
}

void TextBox::on_mouse_wheel(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_wheel(arguments);
}

void TextBox::handle_key(KeyEvent& event) {
    if (!focused_ || !enabled.read() || event.action != KeyAction::down) {
        return;
    }
    if (auto_complete_key(event)) {
        event.handled = true;
        return;
    }
    const bool extend = includes(event.modifiers, Modifier::shift);
    const bool command = command_modifier(event.modifiers);
    if (multiline.read() && accepts_tab.read() && event.physical_key == PhysicalKey::tab && !command) {
        if (!(*editing_).read_only()) {
            static_cast<void>(replace_selection("\t"));
        }
        event.handled = true;
        return;
    }
    if (multiline.read() && (event.physical_key == PhysicalKey::up ||
        event.physical_key == PhysicalKey::down ||
        event.physical_key == PhysicalKey::page_up ||
        event.physical_key == PhysicalKey::page_down ||
        event.physical_key == PhysicalKey::home ||
        event.physical_key == PhysicalKey::end)) {
        ensure_multiline_layout();
        const std::size_t row = caret_line();
        const bool home_end = event.physical_key == PhysicalKey::home ||
                              event.physical_key == PhysicalKey::end;
        Utf8Offset next{};
        double goal = preferred_x_;
        if (home_end) {
            const bool first = event.physical_key == PhysicalKey::home;
            next = command ? (first ? Utf8Offset(0) : (*editing_).store().utf8_size())
                : Utf8Offset(first ? visual_lines_[row].offsets.front()
                                   : visual_lines_[row].offsets.back());
            next_upstream_ = !command && !first;
        } else {
            if (goal < 0.0) {
                goal = multiline_boundary_x(row, (*editing_).selection().caret);
            }
            const bool up = event.physical_key == PhysicalKey::up ||
                            event.physical_key == PhysicalKey::page_up;
            const bool page = event.physical_key == PhysicalKey::page_up ||
                              event.physical_key == PhysicalKey::page_down;
            const std::size_t step = page ? gui_forms::detail::saturating_cast<std::size_t>(std::max(1.0,
                std::floor(multiline_text_rectangle().height / line_height_))) : 1U;
            const std::size_t target = up ? row - std::min(row, step)
                : std::min(visual_lines_.size() - 1, row + step);
            next = position_in_line(target, goal);
            next_upstream_ = next.value() == visual_lines_[target].offsets.back();
        }
        // Taken by the reveal the selection makes.
        glide_next_reveal_ = event.physical_key == PhysicalKey::page_up ||
                             event.physical_key == PhysicalKey::page_down;
        set_selection(extend ? TextSelection{(*editing_).selection().anchor, next} : TextSelection{next, next});
        glide_next_reveal_ = false;
        if (!home_end) {
            preferred_x_ = goal;
        }
        event.handled = true;
        return;
    }
    if (event.physical_key == PhysicalKey::enter) {
        // An open suggestion list or appended completion took Enter above.
        if ((*editing_).composing()) {
            // The composition is the input method's to commit; the box keeps
            // the key from reaching the containers or the accept button.
            event.handled = true;
            return;
        }
        if (multiline.read()) {
            if (!(*editing_).read_only()) {
                static_cast<void>(replace_selection(newline_sequence.read()));
            }
            event.handled = true;
            return;
        }
        if (accepts_enter.read() && event.modifiers == Modifier::none) {
            const std::string value(unchecked_view((*editing_).text()));
            if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this), committed_, value)) {
                return;
            }
            event.handled = true;
        }
        // Otherwise nothing here to commit: the key goes on unhandled.
        return;
    }
    if (event.physical_key == PhysicalKey::escape) {
        // An open suggestion list or appended completion took Escape above.
        if ((*editing_).composing()) {
            // The composition is the input method's to cancel; the box keeps
            // the key from reaching the containers or the cancel button.
            event.handled = true;
            return;
        }
        if (selecting_ && has_pointer_capture()) {
            // Escape ends a selection drag, keeping what it selected so far.
            selecting_ = false;
            set_pointer_capture(false);
            event.handled = true;
            return;
        }
        if (accepts_escape.read() && event.modifiers == Modifier::none) {
            if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this), cancelled_)) {
                return;
            }
            event.handled = true;
        }
        // Otherwise nothing here to cancel: the key goes on unhandled.
        return;
    }
    // The editing keys: select all, the clipboard, undo and redo, Left and
    // Right, Home and End of the text, Backspace and Delete.
    (*editing_).handle_key(event);
}

// The key raisers raise the event first; an unhandled key reaches
// handle_key, whose handling predates the raisers and reads the routed
// form.
void TextBox::on_key_down(KeyEventArgs& arguments) {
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

void TextBox::on_text_input(TextInputEvent& event) {
    if (!focused_ || !enabled.read()) {
        return;
    }
    (*editing_).handle_text_input(event);
}

void TextBox::reset_caret_blink() {
    caret_damage_.valid = false;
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

void TextBox::schedule_caret_blink() {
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
        const std::shared_ptr<TextBox> self =
            std::static_pointer_cast<TextBox>(shared_from_this());
        const detail::CaretBlinkSchedule schedule{window()};
        caret_frame_ = schedule(*this, *phase, now + *phase, CaretTick{self});
    }
}

void TextBox::CaretTick::operator()(FrameTime now) const {
    static_cast<void>(now);
    const std::shared_ptr<TextBox> live = box.lock();
    if (live) {
        (*live).toggle_caret();
    }
}

void TextBox::on_focus_changed(bool focused) {
    caret_damage_.valid = false;
    focused_ = focused;
    selecting_ = false;
    (*editing_).end_composition();
    if (focused_) {
        reset_caret_blink();
        reveal_multiline_after_caret_move();
    } else {
        caret_frame_.disconnect();
        caret_visible_ = false;
        // Leaving the box ends a completion and keeps the text.
        end_auto_complete(false);
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

void TextBox::toggle_caret() {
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
    if (caret_damage_current()) {
        // A caret outside the view repaints nothing; the next tick finds it
        // unpainted and waits for a paint (above).
        if (!caret_damage_.rectangle.empty()) {
            invalidate(caret_damage_.rectangle);
        }
    } else {
        invalidate(Dirty::paint);
    }
}

void TextBox::retain_caret_damage(const Rect line_bounds, const Rect clip) {
    const Window* owner = window();
    if (!focused_ || owner == nullptr || !line_bounds.finite() || line_bounds.height <= 0.0) {
        return;
    }
    const double scale = surface_scale();
    if (!std::isfinite(scale) || scale <= 0.0) {
        return;
    }
    // Half of the one-DIP stroke plus one device pixel for antialiasing,
    // including both endpoint caps. The clip the caret is drawn under (the
    // text's, widened for a whole mark: caret_clip.hpp) constrains the
    // damage as it does the ink, so a blink repaints all of a caret at the
    // text's first boundary.
    const double padding = 0.5 + 1.0 / scale;
    const Rect padded{line_bounds.x - padding, line_bounds.y - padding,
                      line_bounds.width + 2.0 * padding,
                      line_bounds.height + 2.0 * padding};
    const Rect clipped = Rect::intersection(padded, detail::caret_clip(clip));
    // Empty when the caret is outside the view: kept, so a blink there
    // damages nothing.
    const Rect damage = Rect::intersection(clipped, client_rectangle());
    CaretDamage candidate{};
    candidate.rectangle = damage;
    candidate.bounds = local_bounds();
    candidate.font = text_font(font.read());
    candidate.selection = (*editing_).selection();
    candidate.scroll = scroll_offset();
    candidate.provider = (*owner).text_metrics_provider();
    candidate.revision = (*editing_).store().revision();
    candidate.scale = scale;
    candidate.valid = true;
    caret_damage_ = candidate;
}

bool TextBox::caret_damage_current() const {
    const Window* owner = window();
    if (!caret_damage_.valid || owner == nullptr || (multiline.read() && reveal_pending_) ||
        has_dirty(dirty(), Dirty::measure | Dirty::arrange | Dirty::paint)) {
        return false;
    }
    const Point scroll = scroll_offset();
    const bool current = caret_damage_.bounds == local_bounds() &&
        caret_damage_.font == text_font(font.read()) &&
        caret_damage_.selection == (*editing_).selection() && caret_damage_.scroll == scroll &&
        caret_damage_.provider == (*owner).text_metrics_provider() &&
        caret_damage_.revision == (*editing_).store().revision() && caret_damage_.scale == surface_scale();
    return current;
}

SemanticDescriptor TextBox::semantic_descriptor() const {
    SemanticDescriptor descriptor{};
    descriptor.role = SemanticRole::text_box;
    descriptor.name = accessible_name.read();
    descriptor.value = password_protected() ? std::string{} : std::string(unchecked_view((*editing_).text()));
    descriptor.description = accessible_description.read().empty()
        ? placeholder_text.read() : accessible_description.read();
    descriptor.placeholder = placeholder_text.read();
    if ((*editing_).read_only()) {
        descriptor.states |= SemanticState::read_only;
    }
    if (password_protected()) {
        descriptor.states |= SemanticState::protected_content;
    }
    // The selection and caret index the value (A-T1, 12.13); a password box
    // publishes neither its text nor where in it the caret is.
    if (!password_protected()) {
        descriptor.text_selection.set(
            SemanticTextSelection{.anchor = (*editing_).selection().anchor, .caret = (*editing_).selection().caret});
    }
    descriptor.multiline = multiline.read();
    // Its length and limit in Unicode scalars, as maximum_length counts
    // (gui-study item 5); a password box publishes neither, its length
    // being part of the secret.
    const std::size_t limit = (*editing_).maximum_length();
    if (!password_protected() && limit != 0U) {
        descriptor.current_length.set((*editing_).store().scalar_count().value());
        descriptor.maximum_length.set(limit);
    }
    descriptor.actions = {SemanticAction::focus};
    if (!(*editing_).read_only()) {
        descriptor.actions.push_back(SemanticAction::set_value);
    }
    // A suggesting box opens a list; it is expanded while the list is open.
    const bool suggesting = auto_complete_mode.read() == AutoCompleteMode::suggest ||
                            auto_complete_mode.read() == AutoCompleteMode::suggest_append;
    if (suggesting && auto_complete_active()) {
        descriptor.has_popup = true;
    }
    if (auto_complete_open()) {
        descriptor.states |= SemanticState::expanded;
        // The suggestion list the box drives (gui-study item 7); a reader
        // follows it to the suggestions while typing stays here.
        descriptor.controlled_nodes.push_back(std::string(stable_id().value()) + ".auto-complete.list");
    }
    descriptor.exposed = true;
    return descriptor;
}

bool TextBox::on_semantic_action(SemanticAction action, std::string_view value) {
    if (action == SemanticAction::set_value && !(*editing_).read_only()) {
        end_auto_complete(false);
        const Utf8Offset start(0U);
        const Utf8Offset end = (*editing_).store().utf8_size();
        const bool replaced = (*editing_).replace(start, end, value, TextEditKind::value);
        return replaced;
    }
    const bool handled = Panel::on_semantic_action(action, value);
    return handled;
}

// -- editable text for hosts (A-T1) ------------------------------------------

SemanticTextResult TextBox::on_semantic_text_layout(SemanticTextLayout& layout) {
    if (password_protected()) {
        return SemanticTextResult::no_text;
    }
    const std::size_t graphemes = (*editing_).store().grapheme_count().value();
    layout.graphemes.reserve(graphemes);
    if (multiline.read()) {
        // Builds the visual rows as painting would, when they are stale.
        ensure_multiline_layout();
        fill_multiline_text_layout(layout);
    } else {
        fill_single_line_text_layout(layout);
    }
    (*editing_).fill_word_starts(layout);
    return SemanticTextResult::done;
}

SemanticTextResult TextBox::on_set_semantic_text_selection(SemanticTextSelection selection) {
    if (password_protected()) {
        return SemanticTextResult::no_text;
    }
    // A boundary lies within the text; one inside a combining sequence is
    // not a boundary.
    const TextStore& store = (*editing_).store();
    if (!store.is_grapheme_boundary(selection.anchor) || !store.is_grapheme_boundary(selection.caret)) {
        return SemanticTextResult::off_boundary;
    }
    set_selection({selection.anchor, selection.caret});
    return SemanticTextResult::done;
}

// The one line spans the text as last painted (estimated before the first
// paint, as boundary_x is), scrolled by the horizontal offset; its height is
// the selection band's.
void TextBox::fill_single_line_text_layout(SemanticTextLayout& layout) const {
    const Rect bounds = local_bounds();
    const double origin = text_left_ - horizontal_offset_;
    const double top = 3.0;
    const double height = std::max(0.0, bounds.height - 6.0);
    const Utf8Offset end = (*editing_).store().utf8_size();
    const double right = boundary_x(end);
    const Rect line_box{origin, top, right, height};
    layout.lines.push_back({.range = {Utf8Offset(0U), end}, .bounds = rectangle_to_window(line_box)});
    Utf8Offset cursor(0U);
    while (cursor != end) {
        const Utf8Offset next = (*editing_).store().next_grapheme_boundary(cursor);
        const double left = boundary_x(cursor);
        const double following = boundary_x(next);
        const Rect box{origin + left, top, std::max(0.0, following - left), height};
        layout.graphemes.push_back({.range = {cursor, next}, .line = LineIndex(0U), .bounds = rectangle_to_window(box)});
        cursor = next;
    }
}

// Each visual row's offsets are its grapheme boundaries, from the row's
// start to its end (a wrapped row ends after its last space; a logical
// line's break belongs to no row), with the prefix advance of each.
void TextBox::fill_multiline_text_layout(SemanticTextLayout& layout) const {
    const Point offset = scroll_offset();
    const double origin = text_left_ - offset.x;
    const std::size_t rows = visual_lines_.size();
    layout.lines.reserve(rows);
    for (std::size_t row = 0U; row < rows; ++row) {
        const VisualLine& line = visual_lines_[row];
        const double top = 4.0 + static_cast<double>(row) * line_height_ - offset.y;
        const Utf8Offset start(line.offsets.front());
        const Utf8Offset finish(line.offsets.back());
        const Rect line_box{origin, top, line.positions.back(), line_height_};
        layout.lines.push_back({.range = {start, finish}, .bounds = rectangle_to_window(line_box)});
        const std::size_t boundaries = line.offsets.size();
        for (std::size_t index = 1U; index < boundaries; ++index) {
            const double left = line.positions[index - 1U];
            const double right = line.positions[index];
            const Rect box{origin + left, top, std::max(0.0, right - left), line_height_};
            const TextRange<Utf8Offset> range{Utf8Offset(line.offsets[index - 1U]), Utf8Offset(line.offsets[index])};
            layout.graphemes.push_back({.range = range, .line = LineIndex(row), .bounds = rectangle_to_window(box)});
        }
    }
}

void TextBox::on_detached_from_window() noexcept {
    discard_auto_complete_list();
    caret_damage_.valid = false;
    caret_frame_.disconnect();
    focused_ = false;
    selecting_ = false;
    (*editing_).end_composition();
}

namespace {

constexpr stx::Array<PartField<TextBox::Parts>, 6> text_box_extra_part_fields{{
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &TextBox::Parts::face},
    {.declaration = {.name = "edge", .role = PartRole::edge, .composed_from = {}, .states = {}},
     .member = &TextBox::Parts::edge},
    {.declaration = {.name = "well", .role = PartRole::well, .composed_from = {}, .states = {}},
     .member = &TextBox::Parts::well},
    {.declaration = {.name = "content", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &TextBox::Parts::content},
    {.declaration = {.name = "caret", .role = PartRole::caret, .composed_from = {}, .states = {}},
     .member = &TextBox::Parts::caret},
    {.declaration = {.name = "selection", .role = PartRole::selection, .composed_from = {}, .states = {}},
     .member = &TextBox::Parts::selection},
}};

constexpr stx::Array<StateField<TextBox::States>, 10> text_box_state_fields{{
    {.state = AnatomyState::normal, .member = &TextBox::States::normal},
    {.state = AnatomyState::pressed, .member = &TextBox::States::pressed},
    {.state = AnatomyState::captured, .member = &TextBox::States::captured},
    {.state = AnatomyState::enabled, .member = &TextBox::States::enabled},
    {.state = AnatomyState::disabled, .member = &TextBox::States::disabled},
    {.state = AnatomyState::focused, .member = &TextBox::States::focused},
    {.state = AnatomyState::focus_visible, .member = &TextBox::States::focus_visible},
    {.state = AnatomyState::read_only, .member = &TextBox::States::read_only},
    {.state = AnatomyState::invalid, .member = &TextBox::States::invalid},
    {.state = AnatomyState::pending, .member = &TextBox::States::pending},
}};

constexpr stx::Array<PartDeclaration, scrollable_detail::part_count + 6>
    text_box_parts = joined_declarations(scrollable_detail::parts,
                                         part_declarations(text_box_extra_part_fields));
constexpr stx::Array<AnatomyState, 10> text_box_states =
    state_declarations(text_box_state_fields);

constexpr ControlAnatomy text_box_anatomy{
    .control_id = "text_box",
    .parts = text_box_parts,
    .states = text_box_states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& TextBox::anatomy() const noexcept {
    return text_box_anatomy;
}

TextBox::Parts TextBox::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(),
               record.scrollable);
    read_parts(anatomy(), text_box_extra_part_fields, published.parts(), record);
    return record;
}

TextBox::States TextBox::states() const {
    States record;
    read_states(text_box_state_fields, anatomy_states(), record);
    return record;
}

void TextBox::publish_part_geometry(std::span<PartGeometry> geometry) const {
    // Text is laid out while painting, so the caret and selection follow the
    // layout of the last paint, which is what the window shows; before the
    // first paint they use the estimated layout.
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
    if (multiline.read()) {
        const Rect viewport = multiline_text_rectangle();
        record.content = PartGeometry::from_bounds(viewport);
        if (!visual_lines_.empty()) {
            const Point offset = scroll_offset();
            // The caret as paint_multiline draws it: uncut, whenever it is
            // drawn (with or without a selection).
            const std::size_t caret_row_index = caret_line();
            const double caret_x = text_left_ - offset.x +
                multiline_boundary_x(caret_row_index, (*editing_).selection().caret);
            const double caret_y = 4.0 + static_cast<double>(caret_row_index) * line_height_ - offset.y;
            record.caret.drawn.set(Rect{caret_x - 0.5, caret_y, 1.0, line_height_});
            record.caret.drawn_states.set(text_states());
            if ((*editing_).selection().empty()) {
                const std::size_t row = caret_line();
                const double x = text_left_ - offset.x + multiline_boundary_x(row, (*editing_).selection().caret);
                const double y = 4.0 + static_cast<double>(row) * line_height_ - offset.y;
                // The one-unit caret stroke is centred on its boundary.
                const Rect caret{x - 0.5, y, 1.0, line_height_};
                record.caret = PartGeometry::from_bounds(Rect::intersection(caret, viewport));
                // Drawn uncut, as set above for every caret.
                record.caret.drawn.set(Rect{caret_x - 0.5, caret_y, 1.0, line_height_});
                record.caret.drawn_states.set(text_states());
            } else {
                // The union of the selected rows' highlights, as paint draws them.
                const FontSpec content_font = text_font(font.read());
                Rect united{};
                bool any = false;
                for (std::size_t index = 0; index < visual_lines_.size(); ++index) {
                    const VisualLine& row = visual_lines_[index];
                    const bool selected = (*editing_).selection().start().value() <= row.offsets.back() &&
                                          (*editing_).selection().end().value() > row.offsets.front();
                    if (!selected) {
                        continue;
                    }
                    const double y = 4.0 + static_cast<double>(index) * line_height_ - offset.y;
                    const double origin = text_left_ - offset.x;
                    const double left = multiline_boundary_x(index, (*editing_).selection().start());
                    double right = multiline_boundary_x(index, (*editing_).selection().end());
                    if ((*editing_).selection().end().value() > row.offsets.back()) {
                        right += std::max(3.0, content_font.size * 0.35);
                    }
                    const Rect highlight{origin + left, y, std::max(0.0, right - left), line_height_};
                    united = any ? Rect::united(united, highlight) : highlight;
                    any = true;
                }
                if (any) {
                    record.selection = PartGeometry::from_bounds(Rect::intersection(united, viewport));
                }
            }
        }
    } else {
        const double right = std::max(text_left_, bounds.width - 4.0);
        const double viewport_width = std::max(0.0, right - text_left_);
        const Rect content{text_left_, 2.0, viewport_width, std::max(0.0, bounds.height - 4.0)};
        record.content = PartGeometry::from_bounds(content);
        const double origin_x = text_left_ - horizontal_offset_;
        if ((*editing_).selection().empty()) {
            const double caret_x = origin_x + boundary_x((*editing_).selection().caret);
            const Rect caret{caret_x - 0.5, 4.0, 1.0, std::max(0.0, bounds.height - 8.0)};
            record.caret = PartGeometry::from_bounds(Rect::intersection(caret, content));
            // Drawn uncut.
            record.caret.drawn.set(caret);
            record.caret.drawn_states.set(text_states());
        } else {
            const double start_x = origin_x + boundary_x((*editing_).selection().start());
            const double end_x = origin_x + boundary_x((*editing_).selection().end());
            const Rect highlight{start_x, 3.0, std::max(0.0, end_x - start_x),
                                 std::max(0.0, bounds.height - 6.0)};
            record.selection = PartGeometry::from_bounds(Rect::intersection(highlight, content));
            // Drawn uncut (only while focused).
            record.selection.drawn.set(highlight);
        }
    }
    // Where and in which states the paint draws them: the well in the text
    // states; the selection's plates selected and focused; the focus ring
    // inset 1, focus visible.
    record.well.drawn_states.set(text_states());
    AnatomyStateSet band_states = text_states();
    band_states.insert(AnatomyState::selected);
    band_states.insert(AnatomyState::focused);
    record.selection.drawn_states.set(band_states);
    record.scrollable.focus.drawn.set(Rect{1.0, 1.0, std::max(0.0, bounds.width - 2.0),
                                           std::max(0.0, bounds.height - 2.0)});
    AnatomyStateSet ring_states = text_states();
    ring_states.insert(AnatomyState::focus_visible);
    record.scrollable.focus.drawn_states.set(ring_states);
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), text_box_extra_part_fields, record, geometry);
}

AnatomyStateSet TextBox::anatomy_states() const {
    AnatomyStateSet states = ScrollableControl::anatomy_states();
    if ((*editing_).read_only()) {
        states.insert(AnatomyState::read_only);
    }
    if (visual_status() == ControlVisualStatus::invalid) {
        states.insert(AnatomyState::invalid);
    } else if (visual_status() == ControlVisualStatus::pending) {
        states.insert(AnatomyState::pending);
    }
    return states;
}

namespace {

// The events TextBox adds to those of Panel, in declaration order.
constexpr stx::Array<InteractionDeclaration, 6> text_box_interactions{{
    {.name = "text_changed", .payload = "std::string", .mutable_payload = false},
    {.name = "selection_changed", .payload = "TextSelection", .mutable_payload = false},
    {.name = "committed", .payload = "std::string", .mutable_payload = false},
    {.name = "cancelled", .payload = "", .mutable_payload = false},
    {.name = "auto_complete_open_changed", .payload = "bool", .mutable_payload = false},
    {.name = "auto_complete_accepted", .payload = "std::string", .mutable_payload = false},
}};

} // namespace

void TextBox::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), text_box_interactions.begin(), text_box_interactions.end());
}

// The hand-written hooks of TextBox's table properties (tools/property_families/text_box.json,
// "hooks": "hand"): regeneration leaves them alone.

void TextBox::prepare_write(const decltype(placeholder_text)&, std::string& incoming) {
    require_mutable();
    if (!validate_utf8(incoming).valid()) {
        throw std::invalid_argument("TextBox placeholder must be valid UTF-8");
    }
}

void TextBox::written(const decltype(placeholder_text)&) {
    // A box sized to its content measures the placeholder while empty.
    const Dirty measure = field_sizing.read() == FieldSizing::content ? Dirty::measure : Dirty::none;
    invalidate(measure | Dirty::paint | Dirty::semantics);
}

void TextBox::prepare_write(const decltype(columns)&, std::uint32_t& incoming) {
    require_mutable();
    if (incoming < 1U || incoming > 1000U) {
        throw std::invalid_argument("TextBox columns must be 1 to 1000");
    }
}

void TextBox::written(const decltype(columns)&) {
    invalidate(Dirty::measure);
}

void TextBox::prepare_write(const decltype(rows)&, std::uint32_t& incoming) {
    require_mutable();
    if (incoming < 1U || incoming > 1000U) {
        throw std::invalid_argument("TextBox rows must be 1 to 1000");
    }
}

void TextBox::written(const decltype(rows)&) {
    invalidate(Dirty::measure);
}

void TextBox::prepare_write(const decltype(field_sizing)&, FieldSizing& incoming) {
    require_mutable();
    if (incoming > FieldSizing::content) {
        throw std::invalid_argument("TextBox field sizing is unknown");
    }
}

void TextBox::written(const decltype(field_sizing)&) {
    invalidate(Dirty::measure);
}

// property_codemod begin TextBox (tools/property_families/text_box.json; generated, do not edit)

namespace {

constexpr PropertySpec text_box_text_spec{
    .name = "text",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "Editable UTF-8 text content.",
    .default_value = PropertyDefault::text(""),
    .effects = invalidation::text_content,
    .operations = {true, true, false, true},
    .assignable_member = true,
    .binding_direction = PropertyBindingDirection::two_way,
};

constexpr PropertySpec text_box_placeholder_text_spec{
    .name = "placeholder_text",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The hint the box shows while it is empty.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec text_box_read_only_spec{
    .name = "read_only",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether the user may select and copy the text but not change it.",
    .default_value = PropertyDefault::boolean(false),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec text_box_multiline_spec{
    .name = "multiline",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether the box holds several lines, wrapping and scrolling vertically.",
    .default_value = PropertyDefault::boolean(false),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec text_box_maximum_length_spec{
    .name = "maximum_length",
    .kind = BindingValueKind::unsigned_integer,
    .category = "Behavior",
    .description = "The most Unicode scalars a user edit or a paste may leave; zero admits any length.",
    .default_value = PropertyDefault::unsigned_integer(0U),
    .effects = Dirty::semantics,
    .range = PropertyRange::between(0.0, 16777216.0),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec text_box_columns_spec{
    .name = "columns",
    .kind = BindingValueKind::unsigned_integer,
    .category = "Layout",
    .description = "The natural width in characters of the font's ch advance (HTML's size and cols); a multi-line "
                   "box uses it only where its container has no definite width.",
    .default_value = PropertyDefault::unsigned_integer(20U),
    .effects = Dirty::measure,
    .range = PropertyRange::between(1.0, 1000.0),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec text_box_rows_spec{
    .name = "rows",
    .kind = BindingValueKind::unsigned_integer,
    .category = "Layout",
    .description = "The natural height of a multi-line box in lines (HTML's rows), used only where its container "
                   "has no definite height.",
    .default_value = PropertyDefault::unsigned_integer(2U),
    .effects = Dirty::measure,
    .range = PropertyRange::between(1.0, 1000.0),
    .bindable = false,
    .assignable_member = true,
};

constexpr stx::Array<PropertyEnumChoiceSpec, 2U> field_sizing_enum_choices{{{"fixed", 0}, {"content", 1}}};
constexpr PropertyEnumerationSpec field_sizing_enum_spec{"field_sizing", field_sizing_enum_choices, false};
constexpr PropertyEnumerationSource field_sizing_enum = &property_enumeration<field_sizing_enum_spec>;

constexpr PropertySpec text_box_field_sizing_spec{
    .name = "field_sizing",
    .kind = BindingValueKind::enumeration,
    .category = "Layout",
    .description = "Whether the natural size follows the columns and rows (fixed) or what the box shows (content; "
                   "CSS field-sizing).",
    .default_value = PropertyDefault::enumerator("field_sizing", "fixed", 0),
    .effects = Dirty::measure,
    .enumeration = field_sizing_enum,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<FieldSizing>::type() {
    return PropertyType{BindingValueKind::enumeration, false, field_sizing_enum()};
}

BindingValue PropertyValueTraits<FieldSizing>::to_binding(FieldSizing value) {
    BindingValue general = enumeration_value_to_binding(value, field_sizing_enum());
    return general;
}

FieldSizing PropertyValueTraits<FieldSizing>::from_binding(const BindingValue& value) {
    const FieldSizing typed = enumeration_value_from_binding<FieldSizing>(value);
    return typed;
}

const std::array<PropertyEntry, TextBox::text_box_property_count>& TextBox::text_box_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 8U> own{{
        {"text", &describe_property<text_box_text_spec>,
         &read_cell_entry<TextBox, decltype(&TextBox::text), &TextBox::text>,
         &write_cell_entry<TextBox, decltype(&TextBox::text), &TextBox::text>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<TextBox, decltype(&TextBox::text_changed_), &TextBox::text_changed_>},
        {"placeholder_text", &describe_property<text_box_placeholder_text_spec>,
         &read_cell_entry<TextBox, decltype(&TextBox::placeholder_text), &TextBox::placeholder_text>,
         &write_cell_entry<TextBox, decltype(&TextBox::placeholder_text), &TextBox::placeholder_text>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"read_only", &describe_property<text_box_read_only_spec>,
         &read_cell_entry<TextBox, decltype(&TextBox::read_only), &TextBox::read_only>,
         &write_cell_entry<TextBox, decltype(&TextBox::read_only), &TextBox::read_only>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<TextBox, decltype(&TextBox::read_only_changed_), &TextBox::read_only_changed_>},
        {"multiline", &describe_property<text_box_multiline_spec>,
         &read_cell_entry<TextBox, decltype(&TextBox::multiline), &TextBox::multiline>,
         &write_cell_entry<TextBox, decltype(&TextBox::multiline), &TextBox::multiline>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"maximum_length", &describe_property<text_box_maximum_length_spec>,
         &read_cell_entry<TextBox, decltype(&TextBox::maximum_length), &TextBox::maximum_length>,
         &write_cell_entry<TextBox, decltype(&TextBox::maximum_length), &TextBox::maximum_length>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"columns", &describe_property<text_box_columns_spec>,
         &read_cell_entry<TextBox, decltype(&TextBox::columns), &TextBox::columns>,
         &write_cell_entry<TextBox, decltype(&TextBox::columns), &TextBox::columns>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"rows", &describe_property<text_box_rows_spec>,
         &read_cell_entry<TextBox, decltype(&TextBox::rows), &TextBox::rows>,
         &write_cell_entry<TextBox, decltype(&TextBox::rows), &TextBox::rows>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"field_sizing", &describe_property<text_box_field_sizing_spec>,
         &read_cell_entry<TextBox, decltype(&TextBox::field_sizing), &TextBox::field_sizing>,
         &write_cell_entry<TextBox, decltype(&TextBox::field_sizing), &TextBox::field_sizing>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "TextBox's property table names a property twice");
    static const std::array<PropertyEntry, text_box_property_count> entries =
        join_property_tables(Panel::panel_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> TextBox::property_table() const noexcept {
    const std::array<PropertyEntry, text_box_property_count>& entries = text_box_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void TextBox::on_text_changed() {
    publish_change(text_changed_, text.read());
}

void TextBox::on_read_only_changed() {
    publish_change(read_only_changed_, (*editing_).read_only());
}

void TextBox::on_multiline_changed() {}

void TextBox::prepare_write(const decltype(newline_sequence)&, std::string& incoming) {
    require_mutable();
    if (incoming != "\n" && incoming != "\r" && incoming != "\r\n") {
        throw std::invalid_argument("TextBox newline must be LF, CR, or CRLF");
    }
}

void TextBox::written(const decltype(newline_sequence)&) {}

void TextBox::prepare_write(const decltype(accepts_tab)&, bool&) {
    require_mutable();
}

void TextBox::written(const decltype(accepts_tab)&) {
    on_accepts_tab_changed();
}

void TextBox::on_accepts_tab_changed() {}

void TextBox::prepare_write(const decltype(accepts_enter)&, bool&) {
    require_mutable();
}

void TextBox::written(const decltype(accepts_enter)&) {}

void TextBox::prepare_write(const decltype(accepts_escape)&, bool&) {
    require_mutable();
}

void TextBox::written(const decltype(accepts_escape)&) {}

void TextBox::on_font_changed() {}

void TextBox::prepare_write(const decltype(text_alignment)&, HorizontalAlignment& incoming) {
    require_mutable();
    if (incoming > HorizontalAlignment::end) {
        throw std::invalid_argument("TextBox text alignment is unknown");
    }
}

void TextBox::written(const decltype(text_alignment)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

// property_codemod end TextBox

} // namespace gui_forms
