#include "basic_control_rendering.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"
#include "gui_forms/binding/property_spec/property_spec.hpp"
#include "../../core/collections/array.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace {
struct EstimatedWidth final {
    FontSpec font{};

    [[nodiscard]] double operator()(std::string_view candidate) const noexcept {
        const double width = estimated_text_width(candidate, font);
        return width;
    }
};

// One synchronous paragraph traversal has one stable width resolver. Keep a
// small exact-text cache for repeated words/line prefixes; long candidates and
// eviction still use the original resolver. No font/context borrow survives
// this call and no mutable line buffer is retained by reference.
class ParagraphWidths final {
public:
    explicit ParagraphWidths(const TextWidthResolver& resolver) noexcept
        : resolver_(resolver) {}

    [[nodiscard]] double resolve(const std::string_view text) {
        if (text.size() > maximum_key_bytes) {
            const double width = detail::call_out_last_gated("text.width_resolver", resolver_, text);
            return width;
        }
        for (std::size_t index = 0U; index < count_; ++index) {
            const Entry& entry = entries_[index];
            const std::string_view previous(entry.bytes.data(), entry.length);
            if (text == previous) {
                return entry.width;
            }
        }
        // Resolve before replacing a key: provider failure leaves this cache
        // coherent. Copy only the live key; unused fixed storage is never read.
        // The cache is a value its painter holds across the resolve: held.
        const double width = detail::call_out_held_gated("text.width_resolver", resolver_, text);
        Entry& entry = entries_[next_];
        std::copy(text.begin(), text.end(), entry.bytes.begin());
        entry.length = text.size();
        entry.width = width;
        if (count_ < entries_.size()) {
            ++count_;
        }
        ++next_;
        if (next_ == entries_.size()) {
            next_ = 0U;
        }
        return width;
    }

private:
    static constexpr std::size_t maximum_key_bytes = 128U;
    struct Entry final {
        std::array<char, maximum_key_bytes> bytes{};
        std::size_t length{};
        double width{};
    };
    const TextWidthResolver& resolver_;
    std::array<Entry, 32U> entries_{};
    std::size_t count_{};
    std::size_t next_{};
};

// How much of the `free` width an alignment leaves before the content: none
// at the left, half in the centre, all at the right.
double horizontal_offset(ContentAlignment alignment, double free) noexcept {
    switch (alignment) {
    case ContentAlignment::top_left:
    case ContentAlignment::middle_left:
    case ContentAlignment::bottom_left: return 0.0;
    case ContentAlignment::top_center:
    case ContentAlignment::middle_center:
    case ContentAlignment::bottom_center: return free * 0.5;
    case ContentAlignment::top_right:
    case ContentAlignment::middle_right:
    case ContentAlignment::bottom_right: return free;
    }
    // An alignment outside the enumeration keeps to the left.
    return 0.0;
}

// How much of the `free` height an alignment leaves above the content.
double vertical_offset(ContentAlignment alignment, double free) noexcept {
    switch (alignment) {
    case ContentAlignment::top_left:
    case ContentAlignment::top_center:
    case ContentAlignment::top_right: return 0.0;
    case ContentAlignment::middle_left:
    case ContentAlignment::middle_center:
    case ContentAlignment::middle_right: return free * 0.5;
    case ContentAlignment::bottom_left:
    case ContentAlignment::bottom_center:
    case ContentAlignment::bottom_right: return free;
    }
    // An alignment outside the enumeration keeps to the top.
    return 0.0;
}
}

namespace {

constexpr stx::Array<PropertyEnumChoiceSpec, 5U> picture_box_size_mode_enum_choices{{
    {"normal", 0}, {"stretch_image", 1}, {"auto_size", 2}, {"center_image", 3}, {"zoom", 4},
}};
constexpr PropertyEnumerationSpec picture_box_size_mode_enum_spec{
    "picture_box_size_mode", picture_box_size_mode_enum_choices, false};

} // namespace

std::shared_ptr<const PropertyEnumDescriptor> picture_box_size_mode_enum() {
    std::shared_ptr<const PropertyEnumDescriptor> held = property_enumeration<picture_box_size_mode_enum_spec>();
    return held;
}

double estimated_text_width(std::string_view text, FontSpec font) noexcept {
    std::size_t scalars{};
    for (const unsigned char byte : text) {
        if ((byte & 0xc0U) != 0x80U) {
            ++scalars;
        }
    }
    const double width = static_cast<double>(scalars) * font.size * 0.56;
    return width;
}

FieldTextMetrics field_text_metrics(const Control& measurer, const FontSpec font) {
    const TextExtent zero = measurer.measure_text_extent_utf8("0", font);
    const TextExtent line = measurer.measure_text_extent_utf8("Mg", font);
    FieldTextMetrics metrics{};
    metrics.character_advance = zero.logical_size.width > 0.0 ? zero.logical_size.width : font.size * 0.5;
    const double face_line = line.ascent + line.descent + line.line_gap;
    metrics.line_height = std::max(1.0, std::max(line.logical_size.height, face_line));
    return metrics;
}

namespace {

double leaf_axis_extent(const AvailableExtent axis, const double requested, const double min_content,
                        const double max_content, const double least, const double most) noexcept {
    if (axis.kind == AvailableExtentKind::definite) {
        return axis.extent.value();
    }
    double extent = max_content;
    if (requested > 0.0) {
        extent = requested;
    } else if (axis.kind == AvailableExtentKind::min_content) {
        extent = min_content;
    } else if (axis.kind == AvailableExtentKind::at_most) {
        extent = std::min(max_content, std::max(min_content, axis.extent.value()));
    }
    if (axis.kind == AvailableExtentKind::at_most) {
        extent = std::min(extent, axis.extent.value());
    }
    extent = std::max(extent, least);
    if (most > 0.0) {
        extent = std::min(extent, most);
    }
    return std::max(0.0, extent);
}

} // namespace

Size leaf_intrinsic_size(const Control& control, const LayoutConstraint& constraint, const Size min_content,
                         const Size max_content) noexcept {
    const Rect requested = control.requested_bounds();
    const Size least = control.minimum_size.read();
    const Size most = control.maximum_size.read();
    const double width = leaf_axis_extent(constraint.width, requested.width, min_content.width, max_content.width,
                                          least.width, most.width);
    const double height = leaf_axis_extent(constraint.height, requested.height, min_content.height,
                                           max_content.height, least.height, most.height);
    const Size measured{width, height};
    return measured;
}

Size collection_view_natural_size(const Control& measurer, const FontSpec font) {
    constexpr double columns = 20.0;
    constexpr double lines = 8.0;
    constexpr double well_insets = 4.0;
    constexpr double scroll_bar = 16.0;
    const FieldTextMetrics metrics = field_text_metrics(measurer, font);
    const Size natural{columns * metrics.character_advance + well_insets + scroll_bar,
                       lines * metrics.line_height + well_insets};
    return natural;
}

LayoutConstraint width_given_query(const double width) noexcept {
    const double bounded = std::clamp(width, 0.0, practical_unbounded_extent);
    const LayoutConstraint constraint{definite_extent(LogicalLength{bounded}), max_content_extent()};
    return constraint;
}

double field_text_baseline(const double height, const FontSpec font) noexcept {
    const double centred = (height + font.size) * 0.5 - 1.0;
    const double baseline = std::max(font.size, centred);
    return baseline;
}

double widest_text_width(const Control& measurer, const std::span<const std::string> texts, const FontSpec font) {
    const std::size_t count = std::min(texts.size(), maximum_measured_items);
    double widest = 0.0;
    for (std::size_t index = 0U; index < count; ++index) {
        const TextExtent extent = measurer.measure_text_extent_utf8(texts[index], font);
        widest = std::max(widest, extent.logical_size.width);
    }
    return widest;
}

bool valid_content_alignment(ContentAlignment alignment) noexcept {
    switch (alignment) {
    case ContentAlignment::top_left:
    case ContentAlignment::top_center:
    case ContentAlignment::top_right:
    case ContentAlignment::middle_left:
    case ContentAlignment::middle_center:
    case ContentAlignment::middle_right:
    case ContentAlignment::bottom_left:
    case ContentAlignment::bottom_center:
    case ContentAlignment::bottom_right: return true;
    }
    return false;
}

bool valid_text_image_relation(TextImageRelation relation) noexcept {
    switch (relation) {
    case TextImageRelation::overlay:
    case TextImageRelation::image_before_text:
    case TextImageRelation::text_before_image:
    case TextImageRelation::image_above_text:
    case TextImageRelation::text_above_image: return true;
    }
    return false;
}

std::string elide_text_end(Painter& painter, std::string_view text, FontSpec font,
                           const double maximum_width) {
    if (text.empty() || maximum_width <= 0.0) {
        return {};
    }
    if (painter.measure_text_utf8(text, font).width <= maximum_width) {
        return std::string(text);
    }
    constexpr std::string_view ellipsis = "…";
    if (painter.measure_text_utf8(ellipsis, font).width > maximum_width) {
        return {};
    }
    // The longest grapheme prefix that fits with the ellipsis after it. A
    // longer prefix is never narrower, so a binary search over the grapheme
    // count finds it in about log2(n) measures rather than one per removed
    // grapheme (N55). `fitting` fits (the ellipsis alone was measured
    // above); `too_long` does not (the whole text did not fit without it).
    const TextStore store(text);
    std::size_t fitting = 0U;
    std::size_t too_long = store.grapheme_count().value();
    std::string candidate;
    candidate.reserve(text.size() + ellipsis.size());
    while (too_long - fitting > 1U) {
        const std::size_t middle = fitting + (too_long - fitting) / 2U;
        const std::size_t end = store.utf8_offset(GraphemeIndex(middle)).value();
        candidate.assign(text.substr(0U, end));
        candidate.append(ellipsis);
        if (painter.measure_text_utf8(candidate, font).width <= maximum_width) {
            fitting = middle;
        } else {
            too_long = middle;
        }
    }
    const std::size_t end = store.utf8_offset(GraphemeIndex(fitting)).value();
    candidate.assign(text.substr(0U, end));
    candidate.append(ellipsis);
    return candidate;
}

std::string elide_text_end(const Control& measurer, std::string_view text, FontSpec font,
                           const double maximum_width) {
    if (text.empty() || maximum_width <= 0.0) {
        return {};
    }
    if (measurer.measure_text_extent_utf8(text, font).logical_size.width <= maximum_width) {
        return std::string(text);
    }
    constexpr std::string_view ellipsis = "…";
    if (measurer.measure_text_extent_utf8(ellipsis, font).logical_size.width > maximum_width) {
        return {};
    }
    // The painter overload's search, with the control's measurement.
    const TextStore store(text);
    std::size_t fitting = 0U;
    std::size_t too_long = store.grapheme_count().value();
    std::string candidate;
    candidate.reserve(text.size() + ellipsis.size());
    while (too_long - fitting > 1U) {
        const std::size_t middle = fitting + (too_long - fitting) / 2U;
        const std::size_t end = store.utf8_offset(GraphemeIndex(middle)).value();
        candidate.assign(text.substr(0U, end));
        candidate.append(ellipsis);
        if (measurer.measure_text_extent_utf8(candidate, font).logical_size.width <= maximum_width) {
            fitting = middle;
        } else {
            too_long = middle;
        }
    }
    const std::size_t end = store.utf8_offset(GraphemeIndex(fitting)).value();
    candidate.assign(text.substr(0U, end));
    candidate.append(ellipsis);
    return candidate;
}

Rect aligned_rect(Rect bounds, Size size,
                  ContentAlignment alignment) noexcept {
    const double width = std::min(std::max(0.0, size.width), bounds.width);
    const double height = std::min(std::max(0.0, size.height), bounds.height);
    const double x = bounds.x + horizontal_offset(alignment, bounds.width - width);
    const double y = bounds.y + vertical_offset(alignment, bounds.height - height);
    return {x, y, width, height};
}

std::vector<std::string> label_lines(const std::string_view text, const FontSpec font,
                                     const double width, const TextWrapping wrapping,
                                     const std::size_t maximum_lines) {
    const TextWidthResolver resolve_width{EstimatedWidth{font}};
    std::vector<std::string> lines = label_lines(text, font, width, wrapping, resolve_width, maximum_lines);
    return lines;
}

// The font is the resolver's: resolve_width measures with the face it was made
// for, so this overload does not read it.
std::vector<std::string> label_lines(
    const std::string_view text, const FontSpec, const double width, const TextWrapping wrapping,
    const TextWidthResolver& resolve_width, const std::size_t maximum_lines) {
    std::vector<std::string> lines{};
    const std::size_t line_limit = maximum_lines == 0U
        ? std::numeric_limits<std::size_t>::max() : maximum_lines;
    const bool wrap_paragraphs = wrapping != TextWrapping::no_wrap && !(width <= 4.0);
    std::size_t paragraph_start{};
    while (paragraph_start <= text.size()) {
        const std::size_t newline = text.find('\n', paragraph_start);
        const std::size_t paragraph_end = newline == std::string_view::npos
            ? text.size() : newline;
        const std::string_view paragraph =
            text.substr(paragraph_start, paragraph_end - paragraph_start);
        if (!wrap_paragraphs || paragraph.empty()) {
            lines.emplace_back(paragraph);
            if (lines.size() >= line_limit) {
                return lines;
            }
        } else {
            ParagraphWidths widths(resolve_width);
            // Build and measure in reusable line storage. Its capacity grows
            // only for a larger candidate, not for whitespace or paragraph size.
            // Published lines own just their live text rather than this scratch.
            std::string line{};
            std::size_t cursor{};
            while (cursor < paragraph.size()) {
                while (cursor < paragraph.size() &&
                       is_wrap_space(paragraph[cursor])) {
                    ++cursor;
                }
                if (cursor >= paragraph.size()) {
                    break;
                }
                std::size_t word_end = cursor;
                while (word_end < paragraph.size() &&
                       !is_wrap_space(paragraph[word_end])) {
                    ++word_end;
                }
                const std::string_view word = paragraph.substr(cursor, word_end - cursor);
                // CJK paragraphs and long unbroken identifiers have no ASCII
                // word boundary. Break only at grapheme boundaries, retaining
                // combining marks and joined emoji with their base character.
                if (widths.resolve(word) > width) {
                    const TextStore store(word);
                    if (!line.empty()) { line.push_back(' '); }
                    const std::size_t graphemes = store.grapheme_count().value();
                    for (std::size_t index = 0; index < graphemes; ++index) {
                        const Utf8Range range = store.grapheme_range(GraphemeIndex(index));
                        const std::string_view cluster = word.substr(range.start.value(), range.end.value() - range.start.value());
                        const std::size_t previous_length = line.size();
                        line.append(cluster);
                        if (previous_length != 0U && widths.resolve(line) > width) {
                            line.resize(previous_length);
                            if (line.back() == ' ') { line.pop_back(); }
                            lines.push_back(line);
                            if (lines.size() >= line_limit) {
                                return lines;
                            }
                            line.assign(cluster);
                        }
                    }
                    cursor = word_end;
                    continue;
                }
                const std::size_t previous_length = line.size();
                if (previous_length != 0U) {
                    line.push_back(' ');
                }
                line.append(word);
                if (previous_length != 0U && widths.resolve(line) > width) {
                    line.resize(previous_length);
                    lines.push_back(line);
                    if (lines.size() >= line_limit) {
                        return lines;
                    }
                    line.assign(word);
                }
                cursor = word_end;
            }
            if (!line.empty()) {
                lines.push_back(line);
                if (lines.size() >= line_limit) {
                    return lines;
                }
            } else if (paragraph.empty()) {
                lines.emplace_back();
            }
        }
        if (newline == std::string_view::npos) {
            break;
        }
        paragraph_start = newline + 1U;
    }
    if (lines.empty()) {
        lines.emplace_back();
    }
    return lines;
}

void paint_theme_cues(Painter& painter, const Control& control, Rect bounds,
                      const ControlVisualRecipe& recipe,
                      ControlVisualContext context) {
    PartPaint cue;
    cue.bounds = bounds;
    cue.role = PartRole::preselect;
    paint_part_from_recipe(painter, cue, recipe, context);
    if (window_draws_focus_ring(control)) {
        return;
    }
    cue.role = PartRole::focus;
    paint_part_from_recipe(painter, cue, recipe, context);
}

} // namespace gui_forms
