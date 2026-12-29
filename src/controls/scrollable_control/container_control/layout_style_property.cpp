// The layout style properties' reading and refusal (layout_style_property.hpp).

#include "layout_style_property.hpp"

#include "../../../core/layout/style_reader/layout_style_reader.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <stdexcept>

namespace gui_forms::layout_style_property {

namespace {

// One diagnostic as a refusal's clause: "W101 unknown_property at 1:9 (float)".
void append_diagnostic(std::string& message, const theme_language::ThemeDiagnostic& diagnostic) {
    message.append(theme_language::diagnostic_code_name(diagnostic.code));
    message.append(" at ");
    message.append(std::to_string(diagnostic.position.line.value));
    message.push_back(':');
    message.append(std::to_string(diagnostic.position.column.value));
    if (!diagnostic.property.empty()) {
        message.append(" (");
        message.append(diagnostic.property);
        message.push_back(')');
    }
    if (!diagnostic.detail.empty()) {
        message.append(": ");
        message.append(diagnostic.detail);
    }
}

} // namespace

LayoutStyle read(std::string_view text, const LayoutStyle& base, std::string_view property) {
    const theme_language::ThemeSource source{property, text};
    theme_language::ThemeDiagnosticList diagnostics{};
    layout_style::LayoutStyleReader reader{};
    LayoutStyle style = base;
    const layout_style::StyleReadOutcome outcome = reader.read_inline_style(source, style, diagnostics);
    const std::span<const theme_language::ThemeDiagnostic> records = diagnostics.records();
    if (outcome == layout_style::StyleReadOutcome::applied && records.empty()) {
        return style;
    }
    std::string message(property);
    message.append(" refuses its style");
    for (const theme_language::ThemeDiagnostic& diagnostic : records) {
        message.append("; ");
        append_diagnostic(message, diagnostic);
    }
    throw std::invalid_argument(message);
}

std::optional<LayoutStyle> read_reporting(std::string_view text, const LayoutStyle& base, std::string_view property,
                                          theme_language::ThemeDiagnosticList& diagnostics) {
    const theme_language::ThemeSource source{property, text};
    layout_style::LayoutStyleReader reader{};
    LayoutStyle style = base;
    const layout_style::StyleReadOutcome outcome = reader.read_inline_style(source, style, diagnostics);
    if (outcome == layout_style::StyleReadOutcome::applied && diagnostics.records().empty()) {
        return style;
    }
    return std::nullopt;
}

std::string refusal_text(const std::invalid_argument& refusal) {
    const std::string_view message = refusal.what();
    const std::size_t admit = message.find("does not admit");
    const std::string text(admit == std::string_view::npos ? message : message.substr(admit));
    return text;
}

void require_admitted(const LayoutStyle& read, const LayoutStyle& kept, std::string_view property,
                      std::string_view guidance) {
    if (read == kept) {
        return;
    }
    std::string message(property);
    message.append(" does not admit ");
    message.append(layout_style::describe_layout_style(read, kept));
    if (!guidance.empty()) {
        message.append("; ");
        message.append(guidance);
    }
    throw std::invalid_argument(message);
}

std::string describe(const LayoutStyle& style, const LayoutStyle& base) {
    std::string text = layout_style::describe_layout_style(style, base);
    return text;
}

BoxSides<bool> keep_auto_margins(const LayoutStyle& read, LayoutStyle& kept) {
    BoxSides<bool> automatic{};
    automatic.top = read.margin.top.automatic;
    automatic.right = read.margin.right.automatic;
    automatic.bottom = read.margin.bottom.automatic;
    automatic.left = read.margin.left.automatic;
    kept.margin = auto_margin_sides(automatic);
    return automatic;
}

FontRelativeBasis font_relative_basis(const Control& element, const FontUnitUse& use, const double scale) {
    FontRelativeBasis basis{};
    if (!use.any()) {
        return basis;
    }
    if (use.dpx) {
        const bool usable = std::isfinite(scale) && scale > 0.0;
        basis.device_pixel = usable ? 1.0 / scale : 1.0;
    }
    if (use.em || use.ch) {
        const FontSpec font = element.layout_font();
        basis.em = font.size;
        if (use.ch) {
            const TextExtent zero = element.measure_text_extent_utf8("0", font);
            basis.ch = zero.logical_size.width > 0.0 ? zero.logical_size.width : font.size * 0.5;
        }
    }
    if (use.rem) {
        // The topmost ancestor, within the tree depth.
        const Control* root = &element;
        for (std::size_t depth = 0U; depth < maximum_control_tree_depth; ++depth) {
            const Control* const parent = (*root).parent().get();
            if (parent == nullptr) {
                break;
            }
            root = parent;
        }
        basis.rem = (*root).layout_font().size;
    }
    return basis;
}

void add_size_units(FontUnitUse& use, const SizeValue& size) noexcept {
    if (size.kind == SizeKind::length_percentage || size.kind == SizeKind::fit_content) {
        add_font_units(use, size.value);
    }
}

namespace {

bool definite_against(const SizeValue& size, bool basis_definite) noexcept {
    return size.kind == SizeKind::length_percentage && (!depends_on_percent(size.value) || basis_definite);
}

} // namespace

void transfer_aspect_ratio(double ratio, SizeValue& width, SizeValue& height, double width_basis,
                           bool width_basis_definite, double height_basis, bool height_basis_definite,
                           const FontRelativeBasis& font) {
    if (!(ratio > 0.0) || !std::isfinite(ratio)) {
        return;
    }
    const bool width_automatic = width.kind == SizeKind::automatic;
    const bool height_automatic = height.kind == SizeKind::automatic;
    if (width_automatic && definite_against(height, height_basis_definite)) {
        const double used = std::max(0.0, resolve_length(height.value, height_basis, font));
        width = SizeValue{SizeKind::length_percentage, LengthPercentage{LogicalLength{used * ratio}, 0.0}};
        return;
    }
    if (height_automatic && definite_against(width, width_basis_definite)) {
        const double used = std::max(0.0, resolve_length(width.value, width_basis, font));
        height = SizeValue{SizeKind::length_percentage, LengthPercentage{LogicalLength{used / ratio}, 0.0}};
    }
}

void require_held(const LengthPercentage& value, const LengthExpressions& expressions, std::string_view property) {
    if (expressions.holds(value)) {
        return;
    }
    std::string message(property);
    message.append(" holds a bounded length without its expression; move it with adopt_length or share_length");
    throw std::invalid_argument(message);
}

void require_held(const SizeValue& value, const LengthExpressions& expressions, std::string_view property) {
    require_held(value.value, expressions, property);
}

void require_held(const std::vector<GridTrackSize>& tracks, const LengthExpressions& expressions,
                  std::string_view property) {
    for (const GridTrackSize& track : tracks) {
        require_held(track.minimum.length, expressions, property);
        require_held(track.maximum.length, expressions, property);
        require_held(track.fit_content_limit, expressions, property);
    }
}

void require_held(const GridTrackList& tracks, const LengthExpressions& expressions, std::string_view property) {
    require_held(tracks.tracks, expressions, property);
    require_held(tracks.auto_repeat_tracks, expressions, property);
}

BoxSides<AutoLengthPercentage> auto_margin_sides(const BoxSides<bool>& auto_margin) noexcept {
    BoxSides<AutoLengthPercentage> sides{};
    sides.top.automatic = auto_margin.top;
    sides.right.automatic = auto_margin.right;
    sides.bottom.automatic = auto_margin.bottom;
    sides.left.automatic = auto_margin.left;
    return sides;
}

} // namespace gui_forms::layout_style_property
