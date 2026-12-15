#pragma once

#include "gui_forms/binding_types.hpp"
#include "gui_forms/controls/button_base.hpp"
#include "gui_forms/controls/label.hpp"
#include "gui_forms/controls/picture_box.hpp"

#include <cstddef>
#include <memory>
#include <span>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// Source-private helpers shared by the basic retained controls. Keeping these
// renderer-neutral operations together avoids duplicating text approximation,
// content alignment, and legacy relief geometry across per-control files.
std::shared_ptr<const PropertyEnumDescriptor> picture_box_size_mode_enum();
[[nodiscard]] double estimated_text_width(std::string_view text,
                                          FontSpec font) noexcept;
[[nodiscard]] bool valid_content_alignment(
    ContentAlignment alignment) noexcept;
[[nodiscard]] bool valid_text_image_relation(
    TextImageRelation relation) noexcept;
// `text` cut at a grapheme boundary and ended with an ellipsis so that it
// measures at most `maximum_width` with `painter`; the whole text when it
// fits, empty when not even the ellipsis does. Measures once per grapheme
// removed: for short display strings painted at most once a frame.
[[nodiscard]] std::string elide_text_end(Painter& painter, std::string_view text, FontSpec font,
                                         double maximum_width);
// The same, measured with `measurer`'s own text measurement
// (Control::measure_text_extent_utf8) instead of a painter: for a part
// declaration, which runs with no painter and must lay out what the
// routine draws (structure refactor stage C, 2.10).
[[nodiscard]] std::string elide_text_end(const Control& measurer, std::string_view text, FontSpec font,
                                         double maximum_width);

// Field sizing (layout study, stage A): what the single-line text fields
// (TextBox, ComboBox, the up-down controls, DateTimePicker) and the list
// controls size and align themselves by, from the control's own text
// measurement (Control::measure_text_extent_utf8: the window's text engine,
// the estimate while detached), never from a per-character estimate.
struct FieldTextMetrics final {
    // The advance of "0" in the font: CSS's `ch` unit, which HTML's
    // `<input size>` and `<textarea cols>` count in. Half the font size
    // when the font measures no advance, as CSS falls back.
    double character_advance{};
    // One line box: the larger of the shaped height of "Mg" and the face's
    // ascent, descent and line gap (the rule TextBox lays its lines by).
    double line_height{};
};
[[nodiscard]] FieldTextMetrics field_text_metrics(const Control& measurer, FontSpec font);
// The baseline a single-line field paints its text on, from the top of a
// field `height` tall: the line centred, never above one font size. TextBox,
// ComboBox, LinkLabel and DateTimePicker paint by this rule; their
// first_baseline answers it.
[[nodiscard]] double field_text_baseline(double height, FontSpec font) noexcept;
// The query a container asks for an item's height at a given border-box
// width (the width definite, clamped to the practical unbounded extent; the
// height max-content): what a control's first_baseline measures its own
// height by, so it answers from the same cache entry its container filled.
[[nodiscard]] LayoutConstraint width_given_query(double width) noexcept;
// A leaf control's answer to a layout constraint from its min-content and
// max-content border-box sizes (layout study, stage A): a definite axis is
// answered exactly; a requested extent (bounds) wins on its axis, within an
// at-most extent; a content axis takes the matching size; an at-most axis
// the fit-content size, min(max-content, max(min-content, available)),
// within the available extent. The control's minimum and maximum sizes
// clamp every axis but a definite one.
[[nodiscard]] Size leaf_intrinsic_size(const Control& control, const LayoutConstraint& constraint, Size min_content,
                                       Size max_content) noexcept;
// The natural size of a collection view (TreeView, ListView, TreeListView,
// DataGridView, ObjectView) in `font`: twenty ch wide and eight lines tall
// within a 2-unit well, with a vertical scroll bar's room, as a list box's
// rows-and-columns floor (layout study, stage A). A view fills what its
// container stretches it to; this is what it contributes otherwise.
[[nodiscard]] Size collection_view_natural_size(const Control& measurer, FontSpec font);
// The most items a natural width measures (the widest of the first this
// many): a list's intrinsic width stays bounded however long the list is.
inline constexpr std::size_t maximum_measured_items = 1024U;
// The width of the widest of the first maximum_measured_items `texts` in
// `font`; zero for none.
[[nodiscard]] double widest_text_width(const Control& measurer, std::span<const std::string> texts, FontSpec font);

[[nodiscard]] Rect aligned_rect(Rect bounds, Size size,
                                ContentAlignment alignment) noexcept;
// Zero admits all lines. A positive limit returns the exact unlimited prefix
// and stops resolving widths once that many complete lines are available.
// The resolver is borrowed synchronously and is never retained. It supplies
// stable metrics for identical bytes during a call; short repeated candidates
// may reuse an exact previously resolved width within the paragraph traversal.
[[nodiscard]] std::vector<std::string> label_lines(
    std::string_view text, FontSpec font, double width, TextWrapping wrapping,
    std::size_t maximum_lines = 0U);
using TextWidthResolver = std::function<double(std::string_view)>;
[[nodiscard]] std::vector<std::string> label_lines(
    std::string_view text, FontSpec font, double width, TextWrapping wrapping,
    const TextWidthResolver& resolve_width, std::size_t maximum_lines = 0U);
// The default ring, then the focus ring, drawn from a recipe the program
// authored (ButtonBase::set_visual_recipes), which the theme's engine does
// not resolve. The focus ring only where `control`'s window draws none
// (window_draws_focus_ring): the window's ring is the only one.
void paint_theme_cues(Painter& painter, const Control& control, Rect bounds,
                      const ControlVisualRecipe& recipe,
                      ControlVisualContext context);
// The bytes label wrapping breaks at: the six ASCII whitespace characters
// that std::isspace reports in the C locale, tested directly, so a program's
// single-byte locale cannot make a UTF-8 continuation byte (0xA0 in Latin-1)
// a break (A-gf-controls-06-F7, 01-F2). label_lines and Label's min-content
// width must agree, so both use this.
[[nodiscard]] constexpr bool is_wrap_space(char byte) noexcept {
    const bool space = byte == ' ' || byte == '\t' || byte == '\n' || byte == '\v' || byte == '\f' || byte == '\r';
    return space;
}

} // namespace gui_forms
