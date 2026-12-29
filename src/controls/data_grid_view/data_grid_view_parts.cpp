// DataGridView layout, part geometry, painting and anatomy. Every part has
// one geometry function, used both by on_paint and by the published anatomy.

#include "../../core/collections/array.hpp"
#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/data_grid_view.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "data_grid_view_cells_control.hpp"

#include "../text_block/line_wrapping.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace gui_forms {
namespace {

// Geometry in logical units at text scale 1 (Windows Forms' 17-unit scroll
// bars and combo box buttons, 13-unit check boxes).
constexpr double scroll_bar_thickness = 17.0;
constexpr double cell_padding = 4.0;
constexpr double check_box_size = 13.0;
constexpr double check_mark_inset = 3.0;
// A sparkline cell's line: the accent Sparkline draws with.
constexpr AccentIndex sparkline_accent{5U};
constexpr double drop_down_width = 17.0;
constexpr double glyph_size = 7.0;
constexpr double button_inset = 2.0;
constexpr double sort_glyph_size = 8.0;
constexpr double sort_glyph_margin = 14.0;
// The strip at the column header band's bottom edge a press resizes the
// band from, in logical units.
constexpr double column_headers_grip = 4.0;
constexpr double row_glyph_size = 8.0;
constexpr double row_glyph_margin = 4.0;
// The error glyph of a cell or row with error text.
constexpr double error_glyph_size = 11.0;
constexpr double grip_half_width = 4.0;
// Half the width of the bar that shows where a dragged column goes.
constexpr double drop_indicator_half_width = 1.0;
// Content overlapping the viewport by less than this does not scroll a bar
// into view.
constexpr double fit_tolerance = 0.5;

// A square of `side` centred in `area`, on whole units.
Rect centred_square(Rect area, double side) noexcept {
    if (area.width < side || area.height < side) {
        return {};
    }
    const Rect square{std::floor(area.x + (area.width - side) * 0.5),
                      std::floor(area.y + (area.height - side) * 0.5), side, side};
    return square;
}

Rect inset_rect(Rect area, double inset) noexcept {
    const Rect inner{area.x + inset, area.y + inset, std::max(0.0, area.width - inset * 2.0),
                     std::max(0.0, area.height - inset * 2.0)};
    return inner;
}

PartGeometry visible_part(Rect bounds, Rect clip) noexcept {
    const PartGeometry geometry = PartGeometry::from_bounds(Rect::intersection(bounds, clip));
    return geometry;
}

// A cell's own area, which stops short of its right and bottom grid lines.
Rect cell_inside(Rect cell) noexcept {
    const Rect result{cell.x, cell.y, std::max(0.0, cell.width - 1.0), std::max(0.0, cell.height - 1.0)};
    return result;
}

// The text's alignment across its box for a style's alignment; start when
// none is set. Right to left the start is the cell's right edge, as
// Windows Forms mirrors a cell's alignment under RightToLeft.
PartTextAlignment reading_alignment(const stxlib::Optional<DataGridViewContentAlignment>& held) noexcept {
    const DataGridViewContentAlignment* const alignment = held.value();
    if (alignment == nullptr) {
        return PartTextAlignment::start;
    }
    switch (*alignment) {
    case DataGridViewContentAlignment::top_center:
    case DataGridViewContentAlignment::middle_center:
    case DataGridViewContentAlignment::bottom_center:
        return PartTextAlignment::center;
    case DataGridViewContentAlignment::top_end:
    case DataGridViewContentAlignment::middle_end:
    case DataGridViewContentAlignment::bottom_end:
        return PartTextAlignment::end;
    case DataGridViewContentAlignment::top_start:
    case DataGridViewContentAlignment::middle_start:
    case DataGridViewContentAlignment::bottom_start:
        return PartTextAlignment::start;
    }
    // Validated styles hold only the enumerators above.
    return PartTextAlignment::start;
}

// As `grid` draws it: start and end exchange when it resolves right to left.
PartTextAlignment text_alignment(const stxlib::Optional<DataGridViewContentAlignment>& alignment,
                                 const Control& grid) noexcept {
    const bool mirrored = grid.effective_layout_direction() == LayoutDirection::right_to_left;
    const PartTextAlignment reading = reading_alignment(alignment);
    if (mirrored && reading == PartTextAlignment::start) {
        return PartTextAlignment::end;
    }
    if (mirrored && reading == PartTextAlignment::end) {
        return PartTextAlignment::start;
    }
    return reading;
}

// Where a line of text sits up and down in its content box.
enum class LinePlacement : std::uint8_t { top, middle, bottom };

LinePlacement line_placement(const stxlib::Optional<DataGridViewContentAlignment>& held) noexcept {
    const DataGridViewContentAlignment* const alignment = held.value();
    if (alignment == nullptr) {
        return LinePlacement::middle;
    }
    switch (*alignment) {
    case DataGridViewContentAlignment::top_start:
    case DataGridViewContentAlignment::top_center:
    case DataGridViewContentAlignment::top_end:
        return LinePlacement::top;
    case DataGridViewContentAlignment::bottom_start:
    case DataGridViewContentAlignment::bottom_center:
    case DataGridViewContentAlignment::bottom_end:
        return LinePlacement::bottom;
    case DataGridViewContentAlignment::middle_start:
    case DataGridViewContentAlignment::middle_center:
    case DataGridViewContentAlignment::middle_end:
        return LinePlacement::middle;
    }
    return LinePlacement::middle;
}

// The space a style keeps around a cell's content, at `scale`: the style's
// padding, else the grid's own margins (cell_padding at the start and end).
Insets content_padding(const DataGridViewCellStyle& style, double scale) noexcept {
    const Insets* const authored = style.padding.value();
    if (authored == nullptr) {
        const Insets margins{cell_padding * scale, 0.0, cell_padding * scale, 0.0};
        return margins;
    }
    const Insets& padding = *authored;
    const Insets scaled{padding.left * scale, padding.top * scale, padding.right * scale, padding.bottom * scale};
    return scaled;
}

// `area` less `padding`, never negative.
Rect padded_rect(Rect area, Insets padding) noexcept {
    const Rect inner{area.x + padding.left, area.y + padding.top,
                     std::max(0.0, area.width - padding.left - padding.right),
                     std::max(0.0, area.height - padding.top - padding.bottom)};
    return inner;
}

// The box one line of text takes in `content`: the whole box in the middle
// (the content role centres the line), else a line at its top or bottom.
Rect line_box(Rect content, LinePlacement placement, double line_height) noexcept {
    if (placement == LinePlacement::middle || content.height <= line_height) {
        return content;
    }
    if (placement == LinePlacement::top) {
        const Rect top{content.x, content.y, content.width, line_height};
        return top;
    }
    const Rect bottom{content.x, content.y + content.height - line_height, content.width, line_height};
    return bottom;
}

// The box `line_count` lines of `line_height` take in `content`: placed as
// one line is, except that a block taller than the content starts at its
// top and is cut at its bottom.
Rect lines_box(Rect content, LinePlacement placement, double line_height, std::size_t line_count) noexcept {
    const double height = line_height * static_cast<double>(line_count);
    double top = content.y;
    if (placement == LinePlacement::middle) {
        top = content.y + std::max(0.0, (content.height - height) * 0.5);
    } else if (placement == LinePlacement::bottom) {
        top = content.y + std::max(0.0, content.height - height);
    }
    const Rect result{content.x, top, content.width, height};
    return result;
}

bool draws_vertical_lines(DataGridViewCellBorderStyle style) noexcept {
    return style == DataGridViewCellBorderStyle::single || style == DataGridViewCellBorderStyle::raised ||
           style == DataGridViewCellBorderStyle::sunken || style == DataGridViewCellBorderStyle::single_vertical ||
           style == DataGridViewCellBorderStyle::raised_vertical ||
           style == DataGridViewCellBorderStyle::sunken_vertical;
}

bool draws_horizontal_lines(DataGridViewCellBorderStyle style) noexcept {
    return style == DataGridViewCellBorderStyle::single || style == DataGridViewCellBorderStyle::raised ||
           style == DataGridViewCellBorderStyle::sunken || style == DataGridViewCellBorderStyle::single_horizontal ||
           style == DataGridViewCellBorderStyle::raised_horizontal ||
           style == DataGridViewCellBorderStyle::sunken_horizontal;
}

} // namespace

// -- automatic column sizing ----------------------------------------------------

namespace {

// The column mode a grid mode stands for.
DataGridViewAutoSizeColumnMode column_mode(DataGridViewAutoSizeColumnsMode mode) noexcept {
    switch (mode) {
    case DataGridViewAutoSizeColumnsMode::none:
        return DataGridViewAutoSizeColumnMode::none;
    case DataGridViewAutoSizeColumnsMode::all_cells_except_header:
        return DataGridViewAutoSizeColumnMode::all_cells_except_header;
    case DataGridViewAutoSizeColumnsMode::all_cells:
        return DataGridViewAutoSizeColumnMode::all_cells;
    case DataGridViewAutoSizeColumnsMode::displayed_cells_except_header:
        return DataGridViewAutoSizeColumnMode::displayed_cells_except_header;
    case DataGridViewAutoSizeColumnsMode::displayed_cells:
        return DataGridViewAutoSizeColumnMode::displayed_cells;
    case DataGridViewAutoSizeColumnsMode::column_header:
        return DataGridViewAutoSizeColumnMode::column_header;
    case DataGridViewAutoSizeColumnsMode::fill:
        return DataGridViewAutoSizeColumnMode::fill;
    }
    return DataGridViewAutoSizeColumnMode::none;
}

// Whether a mode sizes by measuring (cells or header), not by sharing.
bool measures(DataGridViewAutoSizeColumnMode mode) noexcept {
    const bool result = mode != DataGridViewAutoSizeColumnMode::not_set &&
                        mode != DataGridViewAutoSizeColumnMode::none && mode != DataGridViewAutoSizeColumnMode::fill;
    return result;
}

// Whether a measuring mode reads only the rows shown, so that a scroll
// changes it.
bool displayed_only(DataGridViewAutoSizeColumnMode mode) noexcept {
    const bool result = mode == DataGridViewAutoSizeColumnMode::displayed_cells ||
                        mode == DataGridViewAutoSizeColumnMode::displayed_cells_except_header;
    return result;
}

} // namespace

void DataGridView::prepare_write(const decltype(auto_size_columns_mode)&, DataGridViewAutoSizeColumnsMode& incoming) {
    require_mutable();
    if (static_cast<std::uint8_t>(incoming) > static_cast<std::uint8_t>(DataGridViewAutoSizeColumnsMode::fill)) {
        throw std::invalid_argument("DataGridView auto size columns mode is outside the enumeration");
    }
}

void DataGridView::written(const decltype(auto_size_columns_mode)&) {
    structure_changed();
    on_auto_size_columns_mode_changed();
}

DataGridViewAutoSizeColumnMode DataGridView::column_auto_size_mode(std::size_t column) const {
    require_column(column);
    const DataGridViewAutoSizeColumnMode own = columns_[column].auto_size_mode;
    if (own != DataGridViewAutoSizeColumnMode::not_set) {
        return own;
    }
    return column_mode(auto_size_columns_mode.read());
}

void DataGridView::set_column_auto_size_mode(std::size_t column, DataGridViewAutoSizeColumnMode mode) {
    require_mutable();
    require_column(column);
    if (static_cast<std::uint8_t>(mode) > static_cast<std::uint8_t>(DataGridViewAutoSizeColumnMode::fill)) {
        throw std::invalid_argument("DataGridView column auto size mode is outside the enumeration");
    }
    if (columns_[column].auto_size_mode == mode) {
        return;
    }
    columns_[column].auto_size_mode = mode;
    structure_changed();
}

void DataGridView::set_column_fill_weight(std::size_t column, double weight) {
    require_mutable();
    require_column(column);
    if (!std::isfinite(weight) || weight <= 0.0) {
        throw std::invalid_argument("DataGridView column fill weight must be finite and positive");
    }
    if (columns_[column].fill_weight == weight) {
        return;
    }
    columns_[column].fill_weight = weight;
    structure_changed();
}

bool DataGridView::row_resizable() const noexcept {
    const bool result = allow_user_to_resize_rows.read() && row_headers_visible.read() &&
                        auto_size_rows_mode.read() == DataGridViewAutoSizeRowsMode::none;
    return result;
}

bool DataGridView::column_resizable(std::size_t column) const {
    if (column >= columns_.size()) {
        return false;
    }
    const bool allowed = columns_[column].resizable.value_or(allow_user_to_resize_columns.read());
    const bool result = allowed && column_auto_size_mode(column) == DataGridViewAutoSizeColumnMode::none;
    return result;
}

bool DataGridView::sized_by_cells() const {
    bool sized = auto_size_rows_mode.read() != DataGridViewAutoSizeRowsMode::none;
    for (std::size_t column = 0U; column < columns_.size() && !sized; ++column) {
        const DataGridViewAutoSizeColumnMode mode = column_auto_size_mode(column);
        sized = measures(mode) && mode != DataGridViewAutoSizeColumnMode::column_header;
    }
    return sized;
}

void DataGridView::values_changed() {
    size_validity_.content_changed();
    // A column sized by its cells may change width, and rows sized by
    // their cells height: lay the grid out again.
    if (sized_by_cells()) {
        invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    } else {
        invalidate(Dirty::paint | Dirty::semantics);
    }
}

// One cell's value changed, from any row source. Unless the cells size
// rows or columns (values_changed lays the grid out again), the cell region
// notes the cell: no layout, its rectangle damaged after the next layout
// (gather_content_regions), and the semantics republished.
void DataGridView::cell_changed(const CellKey& key) {
    const stxlib::Optional<DataGridViewCellAddress> placed = address_of(key);
    if (placed.absent() || sized_by_cells()) {
        values_changed();
        return;
    }
    size_validity_.content_changed();
    const ContentItemKey cell{static_cast<std::uint64_t>((*placed.value()).row.value),
                              static_cast<std::uint64_t>((*placed.value()).column)};
    cells_region_.note_item(cell, Dirty::paint | Dirty::semantics);
}

// The noted cells shown, each damaged at its final geometry within the
// cell viewport; cells scrolled out of view or since removed damage
// nothing. An unbound row's store also left the row marked replaced in the
// rows collection, which no layout has taken: it is taken here, as arrange
// would (settle_rows_damage), so it does not damage the row again later. A
// failed damage mark drops the rest and rethrows (the region is cleared
// either way, so its next note asks for a gather again).
void DataGridView::gather_content_regions() {
    const std::span<const ContentItemKey> cells = cells_region_.pending();
    if (cells.empty()) {
        return;
    }
    const GridLayout layout = grid_layout();
    const IndexSpan rows = row_span(layout);
    try {
        settle_rows_damage(false, layout);
        for (const ContentItemKey& cell : cells) {
            const bool shown = rows.contains(static_cast<std::size_t>(cell.major)) && cell.minor < columns_.size();
            if (!shown) {
                continue;
            }
            const DataGridViewRowPosition row{static_cast<std::size_t>(cell.major)};
            const std::size_t column = static_cast<std::size_t>(cell.minor);
            const Rect bounds = cell_bounds(row, column, layout);
            const Rect visible = Rect::intersection(bounds, cell_pane(row, column, layout));
            if (!visible.empty()) {
                invalidate(visible);
            }
        }
    } catch (...) {
        cells_region_.clear_pending();
        throw;
    }
    cells_region_.clear_pending();
}

Dirty DataGridView::fold_content_regions() noexcept {
    const Dirty folded = cells_region_.fold_pending();
    return folded;
}

double DataGridView::preferred_cell_width(DataGridViewRowPosition row, std::size_t column) const {
    require_cell(row, column);
    const std::uint64_t revision = structure_revision_;
    FormattedCell formatted = formatted_cell(row, column);
    // A formatting handler that changed the grid leaves no width to measure.
    if (structure_revision_ != revision) {
        return 0.0;
    }
    const std::string text = shown_text(row, column, std::move(formatted.text));
    const DataGridViewCellStyle& style = formatted.style;
    const double scale = effective_text_scale();
    const FontSpec face = cell_face(style);
    // Text is measured in the scaled font; widths are logical units.
    const double text_width = text.empty() ? 0.0 : measure_text_extent_utf8(text, face).logical_size.width / scale;
    const Insets padding = content_padding(style, 1.0);
    const DataGridViewColumnKind kind = columns_[column].kind;
    double content = 0.0;
    if (kind == DataGridViewColumnKind::check_box) {
        content = check_box_size;
    } else if (kind == DataGridViewColumnKind::button) {
        // The face's inset and its label's margins.
        content = text_width + button_inset * 2.0 + cell_padding;
    } else if (kind == DataGridViewColumnKind::combo_box) {
        // Text alone takes no button's width.
        const bool button = columns_[column].display_style != DataGridViewComboBoxDisplayStyle::nothing;
        content = button ? text_width + drop_down_width : text_width;
    } else if (kind == DataGridViewColumnKind::image) {
        // An image's pixels are logical units (cell_image).
        const BindingValue value = stored_value(row, column);
        const ImageId* const image = std::get_if<ImageId>(&value);
        const Window* const host = attached_window();
        if (image != nullptr && (*image).value != 0U && host != nullptr) {
            const stxlib::Optional<ImageResourceView> resource = (*host).image_resources().find(*image);
            if (resource.present()) {
                content = static_cast<double>(((*resource.value())).metadata.width);
            }
        }
    } else {
        // Text and link cells: their text.
        content = text_width;
    }
    if (show_cell_errors.read() && !cell_error_text(row, column).empty()) {
        content += error_glyph_size + cell_padding;
    }
    // The cell's grid line is inside its width.
    const double result = content + padding.left + padding.right + 1.0;
    return result;
}

double DataGridView::preferred_column_header_width(std::size_t column) const {
    require_column(column);
    const DataGridViewCellStyle style = inherited_column_header_style(column);
    const DataGridViewColumn& definition = columns_[column];
    const double scale = effective_text_scale();
    const FontSpec face = cell_face(style);
    const double text_width = definition.header_text.empty()
        ? 0.0
        : measure_text_extent_utf8(definition.header_text, face).logical_size.width / scale;
    const Insets padding = content_padding(style, 1.0);
    // A sortable column keeps the glyph's lane, as Windows Forms does.
    const bool sortable = column_sort_mode(column) != DataGridViewColumnSortMode::not_sortable ||
                          definition.sort_glyph != DataGridViewSortDirection::none;
    const double glyph_lane = sortable ? sort_glyph_margin : 0.0;
    const double result = text_width + padding.left + padding.right + glyph_lane + 1.0;
    return result;
}

stxlib::Optional<double> DataGridView::automatic_width(std::size_t column, DataGridViewAutoSizeColumnMode mode,
                                                    const GridLayout& layout) const {
    if (!measures(mode) || column >= columns_.size()) {
        return stxlib::Optional<double>::none();
    }
    const std::uint64_t revision = structure_revision_;
    double widest = 0.0;
    const bool header = mode == DataGridViewAutoSizeColumnMode::column_header ||
                        mode == DataGridViewAutoSizeColumnMode::all_cells ||
                        mode == DataGridViewAutoSizeColumnMode::displayed_cells;
    if (header && (column_headers_visible.read() || mode == DataGridViewAutoSizeColumnMode::column_header)) {
        widest = preferred_column_header_width(column);
    }
    if (mode != DataGridViewAutoSizeColumnMode::column_header) {
        // Every row, or the rows shown: the frozen ones, then the scrolling
        // ones.
        IndexSpan span{0U, 0U, row_count()};
        if (displayed_only(mode)) {
            span = row_span(layout);
        }
        for (std::size_t position = span.start(); position < span.end; position = span.next(position)) {
            widest = std::max(widest, preferred_cell_width(DataGridViewRowPosition{position}, column));
            // A formatting handler changed the grid: the rows are not these.
            if (structure_revision_ != revision) {
                return stxlib::Optional<double>::none();
            }
        }
    }
    const double result = std::max(columns_[column].minimum_width, widest);
    return stxlib::Optional<double>::of(result);
}

void DataGridView::apply_auto_sizes() {
    const double scale = effective_text_scale();
    if (scale != auto_size_scale_) {
        auto_size_scale_ = scale;
        size_validity_.widths_changed();
    }
    const std::uint64_t revision = structure_revision_;
    const GridLayout layout = grid_layout();
    bool fills = false;
    for (std::size_t column = 0U; column < columns_.size(); ++column) {
        if (!columns_[column].visible) {
            continue;
        }
        const DataGridViewAutoSizeColumnMode mode = column_auto_size_mode(column);
        if (mode == DataGridViewAutoSizeColumnMode::fill) {
            fills = true;
        }
        // Widths from every row or the header change only with the grid's
        // content; widths from the rows shown change with every scroll.
        if (!measures(mode) || (!size_validity_.widths_stale() && !displayed_only(mode))) {
            continue;
        }
        const stxlib::Optional<double> width = automatic_width(column, mode, layout);
        if (structure_revision_ != revision) {
            return;
        }
        if (width.present()) {
            columns_[column].width = *width.value();
        }
        columns_placed_changed();
    }
    size_validity_.widths_applied();
    if (fills) {
        distribute_fill_width();
    }
}

void DataGridView::distribute_fill_width() {
    // The fill columns start at their minimums, so that their widths
    // cannot bring in the horizontal bar that narrows the space they share.
    double fixed = 0.0;
    double weights = 0.0;
    for (std::size_t column = 0U; column < columns_.size(); ++column) {
        DataGridViewColumn& definition = columns_[column];
        // A hidden column takes no width and no share.
        if (!definition.visible) {
            continue;
        }
        if (column_auto_size_mode(column) == DataGridViewAutoSizeColumnMode::fill) {
            definition.width = definition.minimum_width;
            columns_placed_changed();
            weights += definition.fill_weight;
        } else {
            fixed += definition.width;
        }
    }
    const GridLayout layout = grid_layout();
    double available = std::max(0.0, layout.data.width / layout.scale - fixed);
    // A column whose share is under its minimum keeps the minimum and leaves
    // the sharing; the others share what is left, until every share holds.
    std::vector<bool> settled(columns_.size(), false);
    bool changed = true;
    while (changed && weights > 0.0) {
        changed = false;
        for (std::size_t column = 0U; column < columns_.size(); ++column) {
            if (settled[column] || !columns_[column].visible ||
                column_auto_size_mode(column) != DataGridViewAutoSizeColumnMode::fill) {
                continue;
            }
            const DataGridViewColumn& definition = columns_[column];
            const double share = available * definition.fill_weight / weights;
            if (share < definition.minimum_width) {
                settled[column] = true;
                available = std::max(0.0, available - definition.minimum_width);
                weights -= definition.fill_weight;
                changed = true;
            }
        }
    }
    for (std::size_t column = 0U; column < columns_.size(); ++column) {
        if (settled[column] || !columns_[column].visible ||
            column_auto_size_mode(column) != DataGridViewAutoSizeColumnMode::fill) {
            continue;
        }
        DataGridViewColumn& definition = columns_[column];
        if (weights > 0.0) {
            definition.width = available * definition.fill_weight / weights;
        }
        columns_placed_changed();
    }
}

void DataGridView::auto_resize_column(std::size_t column, DataGridViewAutoSizeColumnMode mode) {
    require_mutable();
    require_column(column);
    if (!measures(mode)) {
        throw std::invalid_argument("DataGridView auto_resize_column takes a cell mode or column_header");
    }
    const stxlib::Optional<double> width = automatic_width(column, mode, grid_layout());
    // A formatting handler may have changed the columns.
    if (width.absent() || !is_alive() || column >= columns_.size() || columns_[column].width == *width.value()) {
        return;
    }
    columns_[column].width = *width.value();
    columns_placed_changed();
    structure_changed();
    gui_forms::detail::call_out_last(column_width_changed_, column);
}

// -- automatic row heights -----------------------------------------------------

namespace {

DataGridViewAutoSizeRowMode row_mode(DataGridViewAutoSizeRowsMode mode) noexcept {
    DataGridViewAutoSizeRowMode result = DataGridViewAutoSizeRowMode::all_cells;
    if (mode == DataGridViewAutoSizeRowsMode::all_headers || mode == DataGridViewAutoSizeRowsMode::displayed_headers) {
        result = DataGridViewAutoSizeRowMode::row_header;
    } else if (mode == DataGridViewAutoSizeRowsMode::all_cells_except_headers ||
               mode == DataGridViewAutoSizeRowsMode::displayed_cells_except_headers) {
        result = DataGridViewAutoSizeRowMode::all_cells_except_header;
    }
    return result;
}

bool displayed_rows_only(DataGridViewAutoSizeRowsMode mode) noexcept {
    const bool result = mode == DataGridViewAutoSizeRowsMode::displayed_headers ||
                        mode == DataGridViewAutoSizeRowsMode::displayed_cells_except_headers ||
                        mode == DataGridViewAutoSizeRowsMode::displayed_cells;
    return result;
}

} // namespace

double DataGridView::preferred_cell_height(DataGridViewRowPosition row, std::size_t column) const {
    require_cell(row, column);
    const std::uint64_t revision = structure_revision_;
    FormattedCell formatted = formatted_cell(row, column);
    // A formatting handler that changed the grid leaves no height to measure.
    if (structure_revision_ != revision) {
        return 0.0;
    }
    const std::string text = shown_text(row, column, std::move(formatted.text));
    const DataGridViewCellStyle& style = formatted.style;
    const double scale = effective_text_scale();
    const FontSpec face = cell_face(style);
    // Lines are measured in the scaled font; heights are logical units.
    const double line = text_line_height(face) / scale;
    const Insets padding = content_padding(style, 1.0);
    const DataGridViewColumnKind kind = columns_[column].kind;
    double content = line;
    if (kind == DataGridViewColumnKind::check_box) {
        content = check_box_size;
    } else if (kind == DataGridViewColumnKind::button) {
        // The face's inset and its label's margins.
        content = line + button_inset * 2.0 + cell_padding;
    } else if (kind == DataGridViewColumnKind::image) {
        content = 0.0;
        const BindingValue value = stored_value(row, column);
        const ImageId* const image = std::get_if<ImageId>(&value);
        const Window* const host = attached_window();
        if (image != nullptr && (*image).value != 0U && host != nullptr) {
            const stxlib::Optional<ImageResourceView> resource = (*host).image_resources().find(*image);
            if (resource.present()) {
                content = static_cast<double>(((*resource.value())).metadata.height);
            }
        }
    } else if (kind == DataGridViewColumnKind::text && style.wrap_mode.value_or(false) && !text.empty()) {
        // The lines at the content's width, as cell_layout wraps them.
        double reserved = 0.0;
        if (show_cell_errors.read() && !cell_error_text(row, column).empty()) {
            reserved = error_glyph_size + cell_padding;
        }
        const double width = std::max(0.0, columns_[column].width - 1.0 - padding.left - padding.right - reserved);
        std::vector<LineBreakOpportunity> opportunities(text.size(), LineBreakOpportunity::prohibited);
        static_cast<void>(fill_line_break_opportunities_utf8(text, std::span<LineBreakOpportunity>(opportunities)));
        std::vector<WrappedTextLine> lines;
        const line_wrapping_detail::ControlRunWidth measure{this, face};
        line_wrapping_detail::wrap_lines_greedy(std::string_view(text),
                                                std::span<const LineBreakOpportunity>(opportunities), width * scale,
                                                measure, lines);
        content = line * static_cast<double>(std::max<std::size_t>(1U, lines.size()));
    }
    // The cell's grid line is inside its height. Row heights are kept in
    // the row index's 1/64 units, so the preferred height is given as stored.
    const double result = DataGridViewRowHeights::stored_height(content + padding.top + padding.bottom + 1.0);
    return result;
}

double DataGridView::preferred_column_headers_height() const {
    if (shown_order_.empty()) {
        return column_headers_height.read();
    }
    const double scale = effective_text_scale();
    double tallest = 0.0;
    for (const std::size_t column : shown_order_) {
        const DataGridViewCellStyle style = inherited_column_header_style(column);
        const FontSpec face = cell_face(style);
        const Insets padding = content_padding(style, 1.0);
        const double height = text_line_height(face) / scale + padding.top + padding.bottom + 1.0;
        tallest = std::max(tallest, height);
    }
    return tallest;
}

void DataGridView::auto_resize_column_headers_height() {
    require_mutable();
    const double wanted = std::clamp(preferred_column_headers_height(), 4.0, 256.0);
    if (wanted != column_headers_height.read()) {
        column_headers_height = wanted;
    }
}

void DataGridView::apply_column_headers_auto_size() {
    if (column_headers_height_size_mode.read() != DataGridViewColumnHeadersHeightSizeMode::auto_size) {
        return;
    }
    const double wanted = std::clamp(preferred_column_headers_height(), 4.0, 256.0);
    // Written only when it differs, and without restarting layout: this
    // arrange places the band at the new height (header_auto_size_writing_).
    if (wanted == column_headers_height.read()) {
        return;
    }
    header_auto_size_writing_ = true;
    column_headers_height = wanted;
}

double DataGridView::preferred_row_header_height(DataGridViewRowPosition row) const {
    if (row.value >= row_count()) {
        throw std::out_of_range("DataGridView row is past the end");
    }
    const DataGridViewCellStyle style = inherited_row_header_style();
    const double scale = effective_text_scale();
    const FontSpec face = cell_face(style);
    const Insets padding = content_padding(style, 1.0);
    // As stored by the row index (see preferred_cell_height).
    const double result = DataGridViewRowHeights::stored_height(text_line_height(face) / scale + padding.top + padding.bottom + 1.0);
    return result;
}

stxlib::Optional<double> DataGridView::automatic_height(std::size_t position, DataGridViewAutoSizeRowMode mode) const {
    const DataGridViewRowPosition row{position};
    const std::uint64_t revision = structure_revision_;
    double tallest = 0.0;
    const bool header = mode == DataGridViewAutoSizeRowMode::row_header ||
                        (mode == DataGridViewAutoSizeRowMode::all_cells && row_headers_visible.read());
    if (header) {
        tallest = preferred_row_header_height(row);
    }
    if (mode != DataGridViewAutoSizeRowMode::row_header) {
        for (std::size_t column = 0U; column < columns_.size(); ++column) {
            tallest = std::max(tallest, preferred_cell_height(row, column));
            // A formatting handler changed the grid: the rows are not these.
            if (structure_revision_ != revision) {
                return stxlib::Optional<double>::none();
            }
        }
    }
    if (tallest <= 0.0) {
        tallest = row_height.read();
    }
    const double result = std::clamp(tallest, minimum_row_height.read(), 4096.0);
    return stxlib::Optional<double>::of(result);
}

void DataGridView::apply_row_auto_sizes() {
    if (auto_size_rows_mode.read() == DataGridViewAutoSizeRowsMode::none) {
        return;
    }
    const double scale = effective_text_scale();
    if (scale != row_auto_size_scale_) {
        row_auto_size_scale_ = scale;
        size_validity_.row_sizes_changed();
    }
    // Wrapped cells' heights follow their columns' widths, automatic ones
    // included.
    bool widths_changed = row_auto_size_widths_.size() != columns_.size();
    for (std::size_t column = 0U; column < columns_.size() && !widths_changed; ++column) {
        widths_changed = row_auto_size_widths_[column] != columns_[column].width;
    }
    if (widths_changed) {
        row_auto_size_widths_.resize(columns_.size());
        for (std::size_t column = 0U; column < columns_.size(); ++column) {
            row_auto_size_widths_[column] = columns_[column].width;
        }
        size_validity_.row_sizes_changed();
    }
    const std::size_t count = row_count();
    const DataGridViewAutoSizeRowMode each = row_mode(auto_size_rows_mode.read());
    const std::uint64_t revision = structure_revision_;
    if (!displayed_rows_only(auto_size_rows_mode.read())) {
        if (!size_validity_.row_sizes_stale() && row_heights_.count() == count &&
            row_heights_.default_height() == row_height.read()) {
            return;
        }
        // Every row measured, and the index built from the heights at once.
        row_height_scratch_.clear();
        row_height_scratch_.reserve(count);
        for (std::size_t position = 0U; position < count; ++position) {
            const stxlib::Optional<double> height = automatic_height(position, each);
            if (structure_revision_ != revision) {
                return;
            }
            if (height.present()) {
                row_height_scratch_.push_back(DataGridViewRowHeight{position, *height.value()});
            }
        }
        row_heights_.reset(count, row_height.read(), row_height_scratch_);
        row_index_validity_.resolved();
        size_validity_.row_sizes_applied();
        return;
    }
    // The displayed modes: from the first displayed row down, each row
    // measured before the next is placed, until the viewport is full.
    const DataGridViewRowHeights& heights = row_heights();
    const GridLayout layout = grid_layout();
    const double data_height = layout.data.height / layout.scale;
    // The frozen rows first, those whose top is in the data area; the
    // scrolling rows then fill what the frozen ones leave.
    const std::size_t frozen = frozen_rows();
    for (std::size_t position = 0U; position < frozen && heights.top(position) < data_height; ++position) {
        const stxlib::Optional<double> height = automatic_height(position, each);
        if (structure_revision_ != revision) {
            return;
        }
        if (height.present()) {
            row_heights_.set_height(position, *height.value());
        }
    }
    const double viewport = data_height - heights.top(frozen);
    const std::size_t first = scroll_first_row();
    // The first row may stand partly scrolled away (top_row_scroll).
    const double first_top = heights.top(first) + top_row_scroll(layout);
    for (std::size_t position = first; position < count && heights.top(position) - first_top < viewport; ++position) {
        const stxlib::Optional<double> height = automatic_height(position, each);
        if (structure_revision_ != revision) {
            return;
        }
        if (height.present()) {
            row_heights_.set_height(position, *height.value());
        }
    }
    size_validity_.row_sizes_applied();
}

void DataGridView::prepare_write(const decltype(auto_size_rows_mode)&, DataGridViewAutoSizeRowsMode& incoming) {
    require_mutable();
    if (static_cast<std::uint8_t>(incoming) > static_cast<std::uint8_t>(DataGridViewAutoSizeRowsMode::displayed_cells)) {
        throw std::invalid_argument("DataGridView auto size rows mode is outside the enumeration");
    }
}

void DataGridView::written(const decltype(auto_size_rows_mode)&) {
    // The index is rebuilt from the own heights, and measured again.
    rows_changed();
    on_auto_size_rows_mode_changed();
}

void DataGridView::auto_resize_row(DataGridViewRowPosition row, DataGridViewAutoSizeRowMode mode) {
    require_mutable();
    if (row.value >= row_count()) {
        throw std::out_of_range("DataGridView row is past the end");
    }
    if (static_cast<std::uint8_t>(mode) > static_cast<std::uint8_t>(DataGridViewAutoSizeRowMode::row_header)) {
        throw std::invalid_argument("DataGridView auto size row mode is outside the enumeration");
    }
    const stxlib::Optional<double> height = automatic_height(row.value, mode);
    // A formatting handler may have changed the rows.
    if (height.absent() || !is_alive() || row.value >= row_count()) {
        return;
    }
    set_row_height_at(row, *height.value());
}

void DataGridView::auto_resize_rows(DataGridViewAutoSizeRowsMode mode) {
    require_mutable();
    if (mode == DataGridViewAutoSizeRowsMode::none ||
        static_cast<std::uint8_t>(mode) > static_cast<std::uint8_t>(DataGridViewAutoSizeRowsMode::displayed_cells)) {
        throw std::invalid_argument("DataGridView auto_resize_rows takes a header or cell mode");
    }
    const DataGridViewAutoSizeRowMode each = row_mode(mode);
    IndexSpan span{0U, 0U, row_count()};
    if (displayed_rows_only(mode)) {
        span = row_span(grid_layout());
    }
    // Read the count each time: a handler may change the rows.
    for (std::size_t position = span.start(); is_alive() && position < span.end && position < row_count();
         position = span.next(position)) {
        auto_resize_row(DataGridViewRowPosition{position}, each);
    }
}

void DataGridView::auto_resize_columns(DataGridViewAutoSizeColumnsMode mode) {
    require_mutable();
    const DataGridViewAutoSizeColumnMode each = column_mode(mode);
    if (!measures(each)) {
        throw std::invalid_argument("DataGridView auto_resize_columns takes a cell mode or column_header");
    }
    // Read the count each time: a handler may change the columns.
    for (std::size_t column = 0U; is_alive() && column < columns_.size(); ++column) {
        auto_resize_column(column, each);
    }
}

// -- layout ------------------------------------------------------------------

double DataGridView::content_width() const noexcept {
    return column_strip().total();
}

void DataGridView::columns_placed_changed() {
    // The frozen run reaches through the last frozen shown column.
    column_strip_widths_.resize(shown_order_.size());
    std::size_t frozen = 0U;
    for (std::size_t position = 0U; position < shown_order_.size(); ++position) {
        const std::size_t column = shown_order_[position];
        column_strip_widths_[position] = columns_[column].width;
        if (columns_[column].frozen) {
            frozen = position + 1U;
        }
    }
    column_strip_.assign(column_strip_widths_, frozen);
}

DataGridView::GridLayout DataGridView::grid_layout() const {
    GridLayout layout;
    const double scale = effective_text_scale();
    layout.scale = scale;
    layout.client = client_rectangle();
    layout.row_height = row_height.read() * scale;
    const double width = layout.client.width;
    const double height = layout.client.height;
    const double header_height = column_headers_visible.read() ? column_headers_height.read() * scale : 0.0;
    const double header_width = row_headers_visible.read() ? row_headers_width.read() * scale : 0.0;
    const double bar = scroll_bar_thickness * scale;
    const double content_x = content_width() * scale;
    const double content_y = row_heights().total() * scale;
    // A bar on one axis narrows the other; three passes settle both.
    bool horizontal = false;
    bool vertical = false;
    for (std::int32_t pass = 0; pass < 3; ++pass) {
        const double available_width = std::max(0.0, width - header_width - (vertical ? bar : 0.0));
        const double available_height = std::max(0.0, height - header_height - (horizontal ? bar : 0.0));
        const bool next_horizontal = content_x > available_width + fit_tolerance;
        const bool next_vertical = content_y > available_height + fit_tolerance;
        if (next_horizontal == horizontal && next_vertical == vertical) {
            break;
        }
        horizontal = next_horizontal;
        vertical = next_vertical;
    }
    const double horizontal_bar = horizontal ? bar : 0.0;
    const double vertical_bar = vertical ? bar : 0.0;
    layout.data = {header_width, header_height, std::max(0.0, width - header_width - vertical_bar),
                   std::max(0.0, height - header_height - horizontal_bar)};
    if (column_headers_visible.read()) {
        layout.column_header_band = {header_width, 0.0, std::max(0.0, width - header_width), header_height};
    }
    if (row_headers_visible.read()) {
        layout.row_header_band = {0.0, header_height, header_width, layout.data.height};
    }
    if (column_headers_visible.read() && row_headers_visible.read()) {
        layout.top_left = {0.0, 0.0, header_width, header_height};
    }
    // The vertical bar runs beside the rows, under the column headers; the
    // horizontal bar runs the full width short of the corner.
    if (vertical) {
        layout.vertical_bar = {width - bar, header_height, bar, layout.data.height};
    }
    if (horizontal) {
        layout.horizontal_bar = {0.0, height - bar, std::max(0.0, width - vertical_bar), bar};
    }
    if (vertical && horizontal) {
        layout.scroll_corner = {width - bar, height - bar, bar, bar};
    }
    // Right to left the grid mirrors whole, as Windows Forms' DataGridView
    // does under RightToLeft: row headers and the vertical bar at the right
    // edge are at the left, and columns run from the right (column_left).
    layout.mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    if (layout.mirrored) {
        const Rect frame = layout.client;
        layout.data = horizontally_mirrored(layout.data, frame);
        if (!layout.column_header_band.empty()) {
            layout.column_header_band = horizontally_mirrored(layout.column_header_band, frame);
        }
        if (!layout.row_header_band.empty()) {
            layout.row_header_band = horizontally_mirrored(layout.row_header_band, frame);
        }
        if (!layout.top_left.empty()) {
            layout.top_left = horizontally_mirrored(layout.top_left, frame);
        }
        if (!layout.vertical_bar.empty()) {
            layout.vertical_bar = horizontally_mirrored(layout.vertical_bar, frame);
        }
        if (!layout.horizontal_bar.empty()) {
            layout.horizontal_bar = horizontally_mirrored(layout.horizontal_bar, frame);
        }
        if (!layout.scroll_corner.empty()) {
            layout.scroll_corner = horizontally_mirrored(layout.scroll_corner, frame);
        }
    }
    return layout;
}

double DataGridView::column_left(std::size_t column, const GridLayout& layout) const noexcept {
    // The columns shown before this one, in display order, from the data
    // band's reading start: its left, or its right edge right to left.
    const double frame_sum = layout.client.x * 2.0 + layout.client.width;
    const double reading_start = layout.mirrored ? frame_sum - layout.data.x - layout.data.width : layout.data.x;
    const std::size_t display = column < shown_indices_.size() ? shown_indices_[column] : shown_order_.size();
    const ColumnStrip& strip = column_strip();
    // Frozen columns do not scroll.
    double x = reading_start;
    if (display >= strip.frozen()) {
        x -= horizontal_offset_ * layout.scale;
    }
    x += strip.start(display) * layout.scale;
    if (layout.mirrored) {
        const double drawn = frame_sum - x - shown_width(column) * layout.scale;
        return drawn;
    }
    return x;
}

Rect DataGridView::column_header_bounds(std::size_t column, const GridLayout& layout) const noexcept {
    const Rect bounds{column_left(column, layout), 0.0, shown_width(column) * layout.scale,
                      layout.column_header_band.height};
    return bounds;
}

Rect DataGridView::row_header_bounds(DataGridViewRowPosition row, const GridLayout& layout) const {
    const double height = row_heights().height(row.value) * layout.scale;
    const Rect bounds{layout.row_header_band.x, layout.data.y + row_offset(row.value, layout),
                      layout.row_header_band.width, height};
    return bounds;
}

Rect DataGridView::cell_bounds(DataGridViewRowPosition row, std::size_t column, const GridLayout& layout) const {
    const double height = row_heights().height(row.value) * layout.scale;
    const Rect bounds{column_left(column, layout), layout.data.y + row_offset(row.value, layout),
                      shown_width(column) * layout.scale, height};
    return bounds;
}

// Both by the strip's descent, in logical units from the data band's
// reading start: the scrolling columns show past the frozen ones.
std::size_t DataGridView::first_visible_display(const GridLayout& layout) const noexcept {
    const ColumnStrip& strip = column_strip();
    // The first scrolling column whose right edge, scrolled, passes the
    // frozen columns' end.
    const double boundary = strip.frozen_width() + horizontal_offset_;
    const std::size_t result = strip.first_end_past(boundary, strip.frozen(), strip.count());
    static_cast<void>(layout);
    return result;
}

std::size_t DataGridView::visible_display_end(const GridLayout& layout) const noexcept {
    const ColumnStrip& strip = column_strip();
    const double right = layout.data.width / layout.scale;
    // A frozen column starting past the band ends the shown columns; else
    // the first scrolling column whose scrolled left edge does.
    const std::size_t frozen_end = strip.first_start_at_or_past(right, 0U, strip.frozen());
    if (frozen_end < strip.frozen()) {
        return frozen_end;
    }
    const std::size_t result = strip.first_start_at_or_past(right + horizontal_offset_, strip.frozen(), strip.count());
    return result;
}

DataGridView::IndexSpan DataGridView::display_span(const GridLayout& layout) const noexcept {
    IndexSpan span;
    span.end = visible_display_end(layout);
    span.frozen_end = std::min(frozen_display_count(), span.end);
    span.first = std::clamp(first_visible_display(layout), span.frozen_end, span.end);
    return span;
}

std::size_t DataGridView::frozen_display_count() const noexcept {
    return column_strip().frozen();
}

double DataGridView::frozen_columns_width() const noexcept {
    return column_strip().frozen_width();
}

std::size_t DataGridView::frozen_rows() const noexcept {
    const std::size_t result = std::min(frozen_row_count.read(), row_count());
    return result;
}

std::size_t DataGridView::scroll_first_row() const noexcept {
    const std::size_t result = std::min(std::max(first_row_, frozen_rows()), row_count());
    return result;
}

bool DataGridView::has_frozen_panes() const noexcept {
    const bool result = frozen_rows() != 0U || frozen_display_count() != 0U;
    return result;
}

Rect DataGridView::column_pane(bool frozen, Rect band, const GridLayout& layout) const noexcept {
    const double width = std::min(band.width, frozen_columns_width() * layout.scale);
    // The frozen columns take the band's reading start: its left, or its
    // right edge right to left; the scrolling columns take the rest.
    const double pane_width = frozen ? width : band.width - width;
    double left = band.x;
    if (frozen && layout.mirrored) {
        left = band.x + band.width - width;
    }
    if (!frozen && !layout.mirrored) {
        left = band.x + width;
    }
    const Rect pane{left, band.y, pane_width, band.height};
    return pane;
}

Rect DataGridView::row_pane(bool frozen, Rect band, const GridLayout& layout) const {
    const DataGridViewRowHeights& heights = row_heights();
    const double height = std::min(band.height, heights.top(frozen_rows()) * layout.scale);
    const Rect pane = frozen ? Rect{band.x, band.y, band.width, height}
                             : Rect{band.x, band.y + height, band.width, band.height - height};
    return pane;
}

Rect DataGridView::cell_pane(DataGridViewRowPosition row, std::size_t column, const GridLayout& layout) const {
    const std::size_t display = column < shown_indices_.size() ? shown_indices_[column] : shown_order_.size();
    const Rect columns = column_pane(display < frozen_display_count(), layout.data, layout);
    const Rect pane = row_pane(row.value < frozen_rows(), columns, layout);
    return pane;
}

DataGridViewDisplayIndex DataGridView::order_target_at(double x, const GridLayout& layout) const {
    // The boundary the pointer is nearest: past every column whose middle
    // is before it. Taking the dragged column out of its place shifts the
    // boundaries after it by one.
    // Positions count the shown columns; the answer is the display index of
    // the shown column the dragged one would take the place of, so hidden
    // columns keep their places around it.
    const std::size_t from = pressed_column_.present() && *pressed_column_.value() < shown_indices_.size()
        ? shown_indices_[*pressed_column_.value()]
        : 0U;
    std::size_t boundary = 0U;
    for (std::size_t position = 0; position < shown_order_.size(); ++position) {
        const std::size_t column = shown_order_[position];
        const double middle = column_left(column, layout) + columns_[column].width * layout.scale * 0.5;
        // Before the pointer in reading order: to its left, or to its right
        // right to left.
        const bool before = layout.mirrored ? middle > x : middle < x;
        if (before) {
            boundary = position + 1U;
        }
    }
    if (shown_order_.empty()) {
        const DataGridViewDisplayIndex none{0U};
        return none;
    }
    std::size_t target = boundary > from ? boundary - 1U : boundary;
    target = std::min(target, shown_order_.size() - 1U);
    const DataGridViewDisplayIndex result{display_indices_[shown_order_[target]]};
    return result;
}

// -- row heights ---------------------------------------------------------------

const DataGridViewRowHeights& DataGridView::row_heights() const {
    const std::size_t count = row_count();
    // Heights below the minimum row height are laid out at it.
    const double minimum = minimum_row_height.read();
    const double default_height = std::max(row_height.read(), minimum);
    const bool current = !row_index_validity_.stale() && row_heights_.count() == count &&
                         row_heights_.default_height() == default_height;
    if (current) {
        return row_heights_;
    }
    return resolve_row_heights(count, minimum, default_height);
}

// The lazy step of row_heights: the index built again from the rows' own
// heights, the one write a const query makes (the cache is mutable).
const DataGridViewRowHeights& DataGridView::resolve_row_heights(const std::size_t count, const double minimum,
                                                                const double default_height) const {
    // Each own height at its row's present position; rows gone are skipped
    // (drop_missing_rows erases them).
    row_height_scratch_.clear();
    for (const RowHeightsById::value_type& own : own_row_heights_) {
        const stxlib::Optional<std::size_t> position = find_row(own.first);
        if (position.absent() || *position.value() >= count) {
            continue;
        }
        const DataGridViewRowHeight given{*position.value(), std::max(own.second, minimum)};
        row_height_scratch_.push_back(given);
    }
    row_heights_.reset(count, default_height, row_height_scratch_);
    row_index_validity_.resolved();
    return row_heights_;
}

void DataGridView::rows_changed() {
    row_index_validity_.invalidate();
    size_validity_.row_sizes_changed();
    structure_changed();
}

double DataGridView::row_offset(std::size_t position, const GridLayout& layout) const {
    const DataGridViewRowHeights& heights = row_heights();
    const std::size_t frozen = frozen_rows();
    if (position < frozen) {
        return heights.top(position) * layout.scale;
    }
    const std::size_t first = scroll_first_row();
    // The scrolling rows stand top_row_scroll higher than a whole-row
    // scroll.
    const double result =
        (heights.top(frozen) + heights.top(position) - heights.top(first) - top_row_scroll(layout)) * layout.scale;
    return result;
}

std::size_t DataGridView::first_row_ending_at(std::size_t last, const GridLayout& layout) const {
    const DataGridViewRowHeights& heights = row_heights();
    const std::size_t frozen = frozen_rows();
    // The scrolling rows' viewport: the data area under the frozen rows.
    const double viewport = layout.data.height / layout.scale - heights.top(frozen);
    // The first row must start at or below `target` for `last` to end at
    // the viewport's bottom.
    const double target = heights.top(last + 1U) - viewport;
    if (target <= heights.top(frozen)) {
        return std::min(frozen, last);
    }
    std::size_t first = heights.position_at(target);
    if (first < heights.count() && heights.top(first) < target) {
        ++first;
    }
    const std::size_t result = std::min(first, last);
    return result;
}

std::size_t DataGridView::visible_row_end(const GridLayout& layout) const {
    const DataGridViewRowHeights& heights = row_heights();
    const std::size_t count = heights.count();
    const std::size_t first = scroll_first_row();
    const double room = layout.data.height / layout.scale - heights.top(frozen_rows());
    if (first >= count || layout.data.height <= 0.0 || room <= 0.0) {
        return first;
    }
    // Rows whose top lies inside the viewport, the last one perhaps cut off.
    const double bottom = heights.top(first) + top_row_scroll(layout) + room;
    const std::size_t last = heights.position_at(bottom);
    if (last >= count) {
        return count;
    }
    const std::size_t end = heights.top(last) < bottom ? last + 1U : last;
    return end;
}

DataGridViewRowPosition DataGridView::displayed_row_end() const {
    const DataGridViewRowPosition end{visible_row_end(grid_layout())};
    return end;
}

std::size_t DataGridView::fully_visible_rows(const GridLayout& layout) const {
    const DataGridViewRowHeights& heights = row_heights();
    const std::size_t count = heights.count();
    const std::size_t first = scroll_first_row();
    const double room = layout.data.height / layout.scale - heights.top(frozen_rows());
    if (first >= count || layout.data.height <= 0.0 || room <= 0.0) {
        return 0U;
    }
    // The row holding the viewport's bottom is cut off, or starts there.
    const double bottom = heights.top(first) + top_row_scroll(layout) + room;
    const std::size_t last = heights.position_at(bottom);
    const std::size_t result = last > first ? last - first : 0U;
    return result;
}

DataGridView::IndexSpan DataGridView::row_span(const GridLayout& layout) const {
    const DataGridViewRowHeights& heights = row_heights();
    IndexSpan span;
    span.end = visible_row_end(layout);
    span.first = std::min(scroll_first_row(), span.end);
    const std::size_t frozen = frozen_rows();
    if (frozen != 0U && layout.data.height > 0.0) {
        // The frozen rows whose top lies inside the data area.
        const double viewport = layout.data.height / layout.scale;
        const std::size_t last = heights.position_at(viewport);
        const std::size_t shown = last >= heights.count() ? heights.count()
                                                           : (heights.top(last) < viewport ? last + 1U : last);
        span.frozen_end = std::min(frozen, shown);
    }
    span.first = std::max(span.first, span.frozen_end);
    span.end = std::max(span.end, span.first);
    return span;
}

std::size_t DataGridView::maximum_first_row(const GridLayout& layout) const {
    const std::size_t count = row_count();
    if (count == 0U) {
        return 0U;
    }
    const std::size_t result = first_row_ending_at(count - 1U, layout);
    return result;
}

double DataGridView::maximum_horizontal_offset(const GridLayout& layout) const noexcept {
    const double viewport = layout.data.width / layout.scale;
    const double result = std::max(0.0, content_width() - viewport);
    return result;
}

// -- part geometry -------------------------------------------------------------

DataGridView::Parts DataGridView::grid_parts(const GridLayout& layout) const {
    Parts record;
    record.region = PartGeometry::from_bounds(layout.client);
    record.well = PartGeometry::from_bounds(layout.client);
    // The background colour stands where no cell is; on_paint keeps the
    // theme's ground under the cells.
    record.well.authored_background = background_color.read();
    if (border_style.read() != BorderStyle::none) {
        record.edge = PartGeometry::from_bounds(layout.client);
    }
    record.column_header_band = PartGeometry::from_bounds(layout.column_header_band);
    record.row_header_band = PartGeometry::from_bounds(layout.row_header_band);
    record.top_left_header = PartGeometry::from_bounds(layout.top_left);
    record.horizontal_scroll_bar = PartGeometry::from_bounds(layout.horizontal_bar);
    record.vertical_scroll_bar = PartGeometry::from_bounds(layout.vertical_bar);
    record.scroll_corner = PartGeometry::from_bounds(layout.scroll_corner);
    // The editor covers the current cell inside its grid lines, at its row's
    // present position.
    stxlib::Optional<DataGridViewCellAddress> current{};
    if (editing_ && edit_kind_ == EditKind::text) {
        current = current_cell();
    }
    if (current.present() && (*current.value()).column < columns_.size()) {
        const Rect cell = cell_bounds((*current.value()).row, (*current.value()).column, layout);
        const Rect inside{cell.x, cell.y, std::max(0.0, cell.width - 1.0), std::max(0.0, cell.height - 1.0)};
        record.editor = visible_part(inside, layout.data);
    }
    record.focus = PartGeometry::from_bounds(layout.client);
    // A dragged header's destination: a bar on the boundary the column
    // would take, before the column now at its target or, moving right,
    // after it.
    if (ordering_ && order_target_.present() && pressed_column_.present() && *pressed_column_.value() < columns_.size() &&
        (*order_target_.value()).value < display_order_.size()) {
        // The target is a display index (order_target_at names a shown
        // column's).
        const std::size_t from = display_indices_[*pressed_column_.value()];
        const std::size_t target = (*order_target_.value()).value;
        const std::size_t neighbour = display_order_[target];
        // The neighbour's reading-start edge, or its reading end moving on:
        // its left and right, exchanged right to left.
        const double left = column_left(neighbour, layout);
        const double right = left + columns_[neighbour].width * layout.scale;
        const bool past = target > from;
        const double x = past != layout.mirrored ? right : left;
        const double half = drop_indicator_half_width * layout.scale;
        const Rect bar{x - half, 0.0, half * 2.0, layout.column_header_band.height};
        const Rect clip = layout.column_header_band;
        record.column_drop_indicator = visible_part(bar, clip);
    }
    return record;
}

DataGridView::RowParts DataGridView::row_parts(DataGridViewRowPosition row, const GridLayout& layout) const {
    RowParts record;
    if (!row_headers_visible.read()) {
        return record;
    }
    // A scrolling row's header passes under the frozen rows' headers.
    const Rect clip = row_pane(row.value < frozen_rows(), layout.row_header_band, layout);
    const Rect header = row_header_bounds(row, layout);
    record.row_header = visible_part(header, clip);
    const double glyph_side = row_glyph_size * layout.scale;
    const double glyph_margin = row_glyph_margin * layout.scale;
    // The row glyph sits at the header's start: the current row's arrow or
    // pencil, or the new row's star.
    if (is_current_row(row) || is_new_row(row)) {
        const Rect reading_lane{header.x + glyph_margin, header.y, glyph_side, header.height};
        const Rect lane = layout.mirrored ? horizontally_mirrored(reading_lane, header) : reading_lane;
        record.row_glyph = visible_part(centred_square(lane, glyph_side), clip);
    }
    if (show_row_errors.read() && !row_error_text(row).empty()) {
        const double error_side = error_glyph_size * layout.scale;
        const Rect reading_lane{header.x + std::max(0.0, header.width - glyph_margin - error_side), header.y,
                                error_side, header.height};
        const Rect lane = layout.mirrored ? horizontally_mirrored(reading_lane, header) : reading_lane;
        record.row_error = visible_part(centred_square(lane, error_side), clip);
    }
    if (row_source_ == DataGridViewRowSource::unbound && row.value < rows.read().size() &&
        !rows.read()[row.value].header_text.empty()) {
        const double start = glyph_margin * 2.0 + glyph_side;
        const Rect reading_label{header.x + start, header.y, std::max(0.0, header.width - start - glyph_margin),
                                 std::max(0.0, header.height - 1.0)};
        const Rect label = layout.mirrored ? horizontally_mirrored(reading_label, header) : reading_label;
        record.row_header_label = visible_part(label, clip);
    }
    if (row_headers_border_style.read() != DataGridViewHeaderBorderStyle::none) {
        const Rect rule{header.x, header.y + header.height - 1.0, header.width, 1.0};
        record.row_rule = visible_part(rule, clip);
    }
    if (row_resizable()) {
        const double half = grip_half_width * layout.scale;
        const double edge = header.y + header.height;
        record.row_grip = visible_part({header.x, edge - half, header.width, half * 2.0}, clip);
    }
    // Without header visual styles the row header style's colours stand on
    // the header, its label and its glyph (owner decision T4-1).
    if (!enable_headers_visual_styles.read()) {
        const DataGridViewCellStyle style = inherited_row_header_style();
        const AuthoredColours colours = authored_colours(style, is_row_selected(row));
        record.row_header.authored_background = colours.background;
        record.row_header_label.authored_foreground = colours.foreground;
        record.row_glyph.authored_foreground = colours.foreground;
    }
    // The header's parts are drawn in the row's states.
    const AnatomyStateSet drawn_states = row_states(row);
    record.row_header.drawn_states.set(drawn_states);
    record.row_header_label.drawn_states.set(drawn_states);
    record.row_glyph.drawn_states.set(drawn_states);
    record.row_error.drawn_states.set(drawn_states);
    record.row_rule.drawn_states.set(drawn_states);
    return record;
}

DataGridView::CellParts DataGridView::cell_parts(DataGridViewRowPosition row, std::size_t column,
                                                 const GridLayout& layout) const {
    const CellLayout placed = cell_layout(row, column, layout);
    return placed.parts;
}

DataGridView::CellLayout DataGridView::cell_layout(DataGridViewRowPosition row, std::size_t column,
                                                   const GridLayout& layout) const {
    CellLayout result = cell_layout(row, column, layout, false);
    return result;
}

DataGridView::CellLayout DataGridView::cell_layout(DataGridViewRowPosition row, std::size_t column,
                                                   const GridLayout& layout, bool provide_text) const {
    CellLayout result;
    // A provided cell's text is the region's: its value is not asked for and
    // cell_formatting is not raised, so its style is the inherited one. A
    // wrapped cell needs its text here, for its lines.
    if (provide_text && column < columns_.size() && columns_[column].kind == DataGridViewColumnKind::text) {
        DataGridViewCellStyle inherited = inherited_cell_style(row, column);
        if (!inherited.wrap_mode.value_or(false)) {
            result.content.style = std::move(inherited);
            result.text_provided = true;
        }
    }
    if (!result.text_provided) {
        const std::uint64_t revision = structure_revision_;
        result.content = formatted_cell(row, column);
        // A formatting handler that changed the grid leaves no parts to lay out.
        if (structure_revision_ != revision) {
            return result;
        }
        result.content.text = shown_text(row, column, std::move(result.content.text));
    }
    const DataGridViewCellStyle& style = result.content.style;
    CellParts& record = result.parts;
    // A scrolling cell passes under the frozen rows and columns.
    const Rect clip = cell_pane(row, column, layout);
    const Rect cell = cell_bounds(row, column, layout);
    const double scale = layout.scale;
    const Rect inside = cell_inside(cell);
    const Insets padding_insets = content_padding(style, scale);
    result.content_box = padded_rect(inside, padding_insets);
    record.cell = visible_part(cell, clip);
    record.cell_selection = visible_part(inside, clip);
    record.cell_focus = record.cell_selection;
    const double padding = cell_padding * scale;
    const DataGridViewColumnKind kind = columns_[column].kind;
    // The error glyph takes the cell's end; text content stops before it.
    double error_reserved = 0.0;
    if (show_cell_errors.read() && !cell_error_text(row, column).empty()) {
        const double error_side = error_glyph_size * scale;
        const Rect lane{inside.x + std::max(0.0, inside.width - padding - error_side), inside.y, error_side,
                        inside.height};
        record.cell_error = visible_part(centred_square(lane, error_side), clip);
        error_reserved = error_side + padding;
    }
    if (kind == DataGridViewColumnKind::check_box) {
        const Rect well = centred_square(inside, check_box_size * scale);
        record.cell_check_well = visible_part(well, clip);
        record.cell_check_indicator = visible_part(inset_rect(well, check_mark_inset * scale), clip);
    } else if (kind == DataGridViewColumnKind::button) {
        const Rect face = inset_rect(inside, button_inset * scale);
        record.cell_button_face = visible_part(face, clip);
        record.cell_button_label = visible_part(inset_rect(face, padding * 0.5), clip);
    } else if (kind == DataGridViewColumnKind::image) {
        // The part is the image as it is seen: cut at the cell's edges.
        const stxlib::Optional<CellImage> placed_image = cell_image(row, column, inside);
        const CellImage* const image = placed_image.value();
        if (image != nullptr) {
            record.cell_image = visible_part((*image).bounds, Rect::intersection(inside, clip));
        }
    } else {
        double reserved = 0.0;
        if (kind == DataGridViewColumnKind::combo_box && shows_drop_down(row, column)) {
            reserved = drop_down_width * scale;
            const Rect button{inside.x + std::max(0.0, inside.width - reserved), inside.y,
                              std::min(reserved, inside.width), inside.height};
            record.cell_drop_down = visible_part(button, clip);
            record.cell_drop_down_glyph = visible_part(centred_square(button, glyph_size * scale), clip);
        }
        const Rect padded = result.content_box;
        const Rect content{padded.x, padded.y,
                           std::max(0.0, padded.width - reserved - error_reserved), padded.height};
        const FontSpec face = cell_face(style);
        const LinePlacement placement = line_placement(style.alignment);
        if (kind == DataGridViewColumnKind::text && style.wrap_mode.value_or(false)) {
            // Wrapped text (WrapMode): lines at the content's width, breaking
            // at the text engine's opportunities and at line ends; the
            // content part is the lines' box, cut to the cell.
            const std::string_view text(result.content.text);
            std::vector<LineBreakOpportunity> opportunities(text.size(), LineBreakOpportunity::prohibited);
            if (!text.empty()) {
                static_cast<void>(fill_line_break_opportunities_utf8(
                    text, std::span<LineBreakOpportunity>(opportunities)));
            }
            const line_wrapping_detail::ControlRunWidth measure{this, face};
            line_wrapping_detail::wrap_lines_greedy(text, std::span<const LineBreakOpportunity>(opportunities),
                                                    content.width, measure, result.lines);
            result.line_height = text_line_height(face);
            result.lines_box = lines_box(content, placement, result.line_height, result.lines.size());
            record.cell_content = visible_part(result.lines_box, Rect::intersection(content, clip));
        } else {
            const double line_height = placement == LinePlacement::middle ? 0.0 : text_line_height(face);
            const Rect line = line_box(content, placement, line_height);
            record.cell_content = visible_part(line, clip);
            if (kind == DataGridViewColumnKind::link) {
                const stxlib::Optional<CellLink> placed_link =
                    cell_link(result.content.text, text_alignment(style.alignment, *this), face, line);
                const CellLink* const link = placed_link.value();
                if (link != nullptr) {
                    record.cell_link = visible_part((*link).text, clip);
                    record.cell_link_underline = visible_part((*link).underline, clip);
                }
            }
        }
    }
    if (draws_vertical_lines(cell_border_style.read())) {
        const Rect vertical_rule{cell.x + cell.width - 1.0, cell.y, 1.0, cell.height};
        record.cell_vertical_rule = visible_part(vertical_rule, clip);
    }
    if (draws_horizontal_lines(cell_border_style.read())) {
        const Rect horizontal_rule{cell.x, cell.y + cell.height - 1.0, cell.width, 1.0};
        record.cell_horizontal_rule = visible_part(horizontal_rule, clip);
    }
    // The inherited style's colours (owner decision T4-1): the background
    // on the selection plate, the foreground on the text a text, combo box
    // or button cell shows, and the grid colour on the lines. A link keeps
    // its link colours, and a check box its theme's.
    const AuthoredColours colours = authored_colours(style, is_cell_selected(row, column));
    record.cell_selection.authored_background = colours.background;
    if (kind != DataGridViewColumnKind::link) {
        record.cell_content.authored_foreground = colours.foreground;
    }
    record.cell_button_label.authored_foreground = colours.foreground;
    record.cell_vertical_rule.authored_foreground = grid_color.read();
    record.cell_horizontal_rule.authored_foreground = grid_color.read();
    // Drawn in the cell's states, less what the row's last row_pre_paint
    // answer took away (apply_row_paint's erasures). The answers are kept
    // until the next paint asks again (row_paints_), so the declaration
    // reads the ones the paint draws with.
    AnatomyStateSet drawn_states = cell_states(row, column);
    const DataGridViewRowPrePaintEvent* const answer = row_paint_of(row);
    if (answer != nullptr && !(*answer).handled) {
        if (!(*answer).parts.selection) {
            drawn_states.erase(AnatomyState::selected);
        }
        if (!(*answer).parts.focus) {
            drawn_states.erase(AnatomyState::focus_visible);
        }
    }
    record.cell.drawn_states.set(drawn_states);
    record.cell_selection.drawn_states.set(drawn_states);
    record.cell_content.drawn_states.set(drawn_states);
    record.cell_image.drawn_states.set(drawn_states);
    record.cell_link.drawn_states.set(drawn_states);
    record.cell_link_underline.drawn_states.set(drawn_states);
    record.cell_check_well.drawn_states.set(drawn_states);
    record.cell_check_indicator.drawn_states.set(drawn_states);
    record.cell_button_face.drawn_states.set(drawn_states);
    record.cell_button_label.drawn_states.set(drawn_states);
    record.cell_drop_down.drawn_states.set(drawn_states);
    record.cell_drop_down_glyph.drawn_states.set(drawn_states);
    record.cell_vertical_rule.drawn_states.set(drawn_states);
    record.cell_horizontal_rule.drawn_states.set(drawn_states);
    record.cell_focus.drawn_states.set(drawn_states);
    record.cell_error.drawn_states.set(drawn_states);
    return result;
}

FontSpec DataGridView::cell_face(const DataGridViewCellStyle& style) const {
    const FontSpec* const authored = style.font.value();
    const FontSpec result = authored != nullptr ? effective_font(*authored) : text_font(font.read());
    return result;
}

stxlib::Optional<DataGridView::CellLink> DataGridView::cell_link(std::string_view text, PartTextAlignment alignment,
                                                                 FontSpec face, Rect content) const {
    if (content.empty() || text.empty()) {
        return stxlib::Optional<CellLink>::none();
    }
    // The link is as wide as its text, measured with the font it is drawn
    // in, and no wider than the content area, which cuts it as it cuts a
    // text cell's text.
    const ResolvedTextLayout measured = resolve_text_layout_utf8(text, face);
    const double width = std::min(content.width, measured.logical_size.width);
    double x = content.x;
    if (alignment == PartTextAlignment::center) {
        x = content.x + (content.width - width) * 0.5;
    } else if (alignment == PartTextAlignment::end) {
        x = content.x + content.width - width;
    }
    // The baseline is where the content role sets a line of text: its line
    // box centred across the content area. The underline lies 1.5 units
    // below it, as LinkLabel's does.
    const double line_height = std::max(measured.logical_size.height, face.size * 1.2);
    const double ascent = std::max(face.size, line_height * 0.82);
    const double baseline = content.y + (content.height - line_height) * 0.5 + ascent;
    const CellLink placed{{x, content.y, width, content.height}, {x, baseline + 1.5, width, 1.0}};
    const stxlib::Optional<CellLink> result = stxlib::Optional<CellLink>::of(placed);
    return result;
}

stxlib::Optional<DataGridView::CellImage> DataGridView::cell_image(DataGridViewRowPosition row, std::size_t column,
                                                                   Rect inside) const {
    const DataGridViewColumn& definition = columns_[column];
    if (definition.kind != DataGridViewColumnKind::image) {
        return stxlib::Optional<CellImage>::none();
    }
    const BindingValue value = stored_value(row, column);
    const ImageId* const image = std::get_if<ImageId>(&value);
    const Window* const host = attached_window();
    if (image == nullptr || (*image).value == 0U || host == nullptr || inside.empty()) {
        return stxlib::Optional<CellImage>::none();
    }
    const stxlib::Optional<ImageResourceView> resource = (*host).image_resources().find(*image);
    if (resource.absent()) {
        return stxlib::Optional<CellImage>::none();
    }
    // An image's pixels are logical units, as in PictureBox; the grid's text
    // scale does not apply to them.
    const double width = static_cast<double>(((*resource.value())).metadata.width);
    const double height = static_cast<double>(((*resource.value())).metadata.height);
    if (width <= 0.0 || height <= 0.0) {
        return stxlib::Optional<CellImage>::none();
    }
    CellImage result;
    result.image = *image;
    if (definition.image_layout == DataGridViewImageLayout::stretch) {
        result.bounds = inside;
        return stxlib::Optional<CellImage>::of(result);
    }
    double placed_width = width;
    double placed_height = height;
    if (definition.image_layout == DataGridViewImageLayout::zoom) {
        const double fit = std::min(inside.width / width, inside.height / height);
        placed_width = width * fit;
        placed_height = height * fit;
    }
    result.bounds = {inside.x + (inside.width - placed_width) * 0.5, inside.y + (inside.height - placed_height) * 0.5,
                     placed_width, placed_height};
    return stxlib::Optional<CellImage>::of(result);
}

DataGridView::ColumnParts DataGridView::column_parts(std::size_t column, const GridLayout& layout) const {
    ColumnParts record;
    if (!column_headers_visible.read()) {
        return record;
    }
    // Column headers scroll with the cells, between the row headers (or
    // the frozen columns' headers) and the grid's right edge.
    const std::size_t display = column < shown_indices_.size() ? shown_indices_[column] : shown_order_.size();
    const Rect clip = column_pane(display < frozen_display_count(), layout.column_header_band, layout);
    const Rect header = column_header_bounds(column, layout);
    const double scale = layout.scale;
    record.column_header = visible_part(header, clip);
    const bool sorted = columns_[column].sort_glyph != DataGridViewSortDirection::none;
    // The header style's padding (else the grid's margins) surrounds the
    // label; the sort glyph's lane is kept clear at the end.
    const DataGridViewCellStyle style = inherited_column_header_style(column);
    const Insets padding = content_padding(style, scale);
    const double glyph_lane = sorted ? sort_glyph_margin * scale : 0.0;
    const Rect padded = padded_rect(header, padding);
    // The sort glyph's lane is at the header's reading end: its right, or
    // its left right to left.
    const double label_x = layout.mirrored ? padded.x + glyph_lane : padded.x;
    const Rect labelled{label_x, padded.y, std::max(0.0, padded.width - glyph_lane), padded.height};
    const LinePlacement placement = line_placement(style.alignment);
    const double line_height =
        placement == LinePlacement::middle ? 0.0 : text_line_height(cell_face(style));
    record.column_label = visible_part(line_box(labelled, placement, line_height), clip);
    if (sorted) {
        const Rect reading_lane{header.x + header.width - sort_glyph_margin * scale, header.y,
                                sort_glyph_size * scale, header.height};
        const Rect lane = layout.mirrored ? horizontally_mirrored(reading_lane, header) : reading_lane;
        record.sort_glyph = visible_part(centred_square(lane, sort_glyph_size * scale), clip);
    }
    // The divider and its grip are at the header's reading end.
    const double edge = layout.mirrored ? header.x + 1.0 : header.x + header.width;
    if (column_headers_border_style.read() != DataGridViewHeaderBorderStyle::none) {
        record.column_divider = visible_part({edge - 1.0, header.y, 1.0, header.height}, clip);
    }
    if (column_resizable(column)) {
        const double half = grip_half_width * scale;
        record.column_grip = visible_part({edge - half, header.y, half * 2.0, header.height}, clip);
    }
    // Without header visual styles the header style's colours stand on the
    // header, its label and its sort glyph (owner decision T4-1).
    if (!enable_headers_visual_styles.read()) {
        const bool selected = column_states(column).contains(AnatomyState::selected);
        const AuthoredColours colours = authored_colours(style, selected);
        record.column_header.authored_background = colours.background;
        record.column_label.authored_foreground = colours.foreground;
        record.sort_glyph.authored_foreground = colours.foreground;
    }
    // The header's parts are drawn in the column's states.
    const AnatomyStateSet drawn_states = column_states(column);
    record.column_header.drawn_states.set(drawn_states);
    record.column_label.drawn_states.set(drawn_states);
    record.sort_glyph.drawn_states.set(drawn_states);
    record.column_divider.drawn_states.set(drawn_states);
    return record;
}

DataGridView::AuthoredColours DataGridView::authored_colours(const DataGridViewCellStyle& style, bool selected) {
    // A selected cell or header shows the selection colours; an unset one
    // leaves the theme's selection look, not the unselected colour.
    AuthoredColours result;
    if (selected) {
        result.background = style.selection_back_color;
        result.foreground = style.selection_fore_color;
    } else {
        result.background = style.back_color;
        result.foreground = style.fore_color;
    }
    return result;
}

// -- states --------------------------------------------------------------------

namespace {

// Application-defined column states, as ObjectView declares them.
constexpr CustomStateIndex sorted_ascending_state{0U};
constexpr CustomStateIndex sorted_descending_state{1U};
// The cell system's own state: a link cell whose link is visited.
constexpr CustomStateIndex visited_state{0U};

} // namespace

AnatomyStateSet DataGridView::row_states(DataGridViewRowPosition row) const {
    AnatomyStateSet states;
    if (is_row_selected(row)) {
        states.insert(AnatomyState::selected);
    }
    if (is_current_row(row)) {
        states.insert(AnatomyState::current);
    }
    if (read_only.read() || row_read_only(row)) {
        states.insert(AnatomyState::read_only);
    }
    if (!row_error_text(row).empty()) {
        states.insert(AnatomyState::invalid);
    }
    if (resizing_row_.present() && *resizing_row_.value() == row_id(row)) {
        states.insert(AnatomyState::captured);
    }
    return states;
}

AnatomyStateSet DataGridView::cell_states(DataGridViewRowPosition row, std::size_t column) const {
    AnatomyStateSet states;
    const bool current = is_current_cell(row, column);
    if (is_cell_selected(row, column)) {
        states.insert(AnatomyState::selected);
    }
    if (current) {
        states.insert(AnatomyState::current);
    }
    if (cell_read_only(row, column)) {
        states.insert(AnatomyState::read_only);
    }
    const bool edit_invalid = current && editing_ && edit_invalid_;
    if (edit_invalid || !cell_error_text(row, column).empty()) {
        states.insert(AnatomyState::invalid);
    }
    const DataGridViewColumnKind kind = columns_[column].kind;
    if (kind == DataGridViewColumnKind::check_box) {
        const stxlib::Optional<bool> state = check_state(row, column);
        if (state == stxlib::Optional<bool>::of(true)) {
            states.insert(AnatomyState::checked);
        }
        if (state.absent()) {
            states.insert(AnatomyState::indeterminate);
        }
    }
    const bool pressed = pressed_content_.present() && ((*pressed_content_.value())).column == column &&
                         ((*pressed_content_.value())).row_id == row_id_text(row);
    if (pressed) {
        states.insert(AnatomyState::pressed);
    }
    if (kind == DataGridViewColumnKind::link && is_link_visited(row_id_text(row), column)) {
        states.insert(visited_state);
    }
    if (current && edit_kind_ == EditKind::choice) {
        states.insert(AnatomyState::open);
    }
    const bool cue = surface_focus_cue_visible();
    if (current && focused_ && cue && !editing_) {
        states.insert(AnatomyState::focus_visible);
    }
    return states;
}

AnatomyStateSet DataGridView::column_states(std::size_t column) const {
    AnatomyStateSet states;
    if (hot_column_ == stxlib::Optional<std::size_t>::of(column)) {
        states.insert(AnatomyState::hot);
    }
    if (pressed_column_ == stxlib::Optional<std::size_t>::of(column)) {
        states.insert(AnatomyState::pressed);
    }
    if (resizing_column_ == stxlib::Optional<std::size_t>::of(column)) {
        states.insert(AnatomyState::captured);
    }
    if (columns_[column].sort_glyph == DataGridViewSortDirection::ascending) {
        states.insert(sorted_ascending_state);
    } else if (columns_[column].sort_glyph == DataGridViewSortDirection::descending) {
        states.insert(sorted_descending_state);
    }
    return states;
}

AnatomyStateSet DataGridView::anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    if (read_only.read()) {
        states.insert(AnatomyState::read_only);
    }
    return states;
}

// -- hit testing ---------------------------------------------------------------

DataGridView::HitResult DataGridView::hit_test(Point local) const {
    const GridLayout layout = grid_layout();
    HitResult result;
    if (!layout.top_left.empty() && layout.top_left.contains(local)) {
        result.zone = HitZone::top_left;
        return result;
    }
    // Display positions run frozen first, so a frozen column wins over a
    // scrolling one passing under it; a scrolling column is also taken
    // only in its own pane.
    const IndexSpan displays = display_span(layout);
    const Rect scrolling_columns = column_pane(false, layout.client, layout);
    if (!layout.column_header_band.empty() && layout.column_header_band.contains(local)) {
        // The band's bottom edge, while the user may drag it: a strip inside
        // the band, so cells below keep their hits.
        const Rect band = layout.column_header_band;
        const double edge = band.y + band.height;
        const bool resizable = column_headers_height_size_mode.read() == DataGridViewColumnHeadersHeightSizeMode::enable_resizing;
        if (resizable && local.y >= edge - column_headers_grip * layout.scale) {
            // The column under the strip as well, for the mouse events.
            result.zone = HitZone::column_headers_divider;
            for (std::size_t display = displays.start(); display < displays.end; display = displays.next(display)) {
                if (display >= displays.frozen_end && !scrolling_columns.contains(local)) {
                    continue;
                }
                const std::size_t column = shown_order_[display];
                const ColumnParts placed = column_parts(column, layout);
                if (placed.column_header.present && placed.column_header.bounds.contains(local)) {
                    result.column = column;
                    result.edge_column = true;
                    break;
                }
            }
            return result;
        }
        for (std::size_t display = displays.start(); display < displays.end; display = displays.next(display)) {
            if (display >= displays.frozen_end && !scrolling_columns.contains(local)) {
                continue;
            }
            const std::size_t column = shown_order_[display];
            const ColumnParts placed = column_parts(column, layout);
            if (placed.column_grip.present && placed.column_grip.bounds.contains(local)) {
                result.zone = HitZone::column_divider;
                result.column = column;
                return result;
            }
        }
        for (std::size_t display = displays.start(); display < displays.end; display = displays.next(display)) {
            if (display >= displays.frozen_end && !scrolling_columns.contains(local)) {
                continue;
            }
            const std::size_t column = shown_order_[display];
            const ColumnParts placed = column_parts(column, layout);
            if (placed.column_header.present && placed.column_header.bounds.contains(local)) {
                result.zone = HitZone::column_header;
                result.column = column;
                return result;
            }
        }
        return result;
    }
    // The row under the point: among the frozen rows by offset from the
    // data area's top, else by offset from the first scrolling row's top.
    const IndexSpan rows = row_span(layout);
    const DataGridViewRowHeights& heights = row_heights();
    const double frozen_height = heights.top(frozen_rows());
    const double down = std::max(0.0, local.y - layout.data.y) / layout.scale;
    const std::size_t first_row = rows.first;
    DataGridViewRowPosition row{first_row};
    if (down < frozen_height) {
        row = DataGridViewRowPosition{heights.position_at(down)};
    } else {
        // Measured from the first row's own top, top_row_scroll above the
        // scrolling pane.
        const double offset = heights.top(first_row) + top_row_scroll(layout) + down - frozen_height;
        row = DataGridViewRowPosition{std::max(first_row, heights.position_at(offset))};
    }
    if (!layout.row_header_band.empty() && layout.row_header_band.contains(local)) {
        // A row's grip reaches half into the row below, so the row above
        // the one under the point is tried as well.
        const std::size_t above = row.value > 0U ? row.value - 1U : row.value;
        for (std::size_t position = above; position <= row.value; ++position) {
            if (!rows.contains(position)) {
                continue;
            }
            const RowParts placed = row_parts(DataGridViewRowPosition{position}, layout);
            if (placed.row_grip.present && placed.row_grip.bounds.contains(local)) {
                result.zone = HitZone::row_divider;
                result.row = DataGridViewRowPosition{position};
                return result;
            }
        }
        if (rows.contains(row.value)) {
            result.zone = HitZone::row_header;
            result.row = row;
        }
        return result;
    }
    if (!layout.data.contains(local)) {
        return result;
    }
    if (!rows.contains(row.value)) {
        return result;
    }
    for (std::size_t display = displays.start(); display < displays.end; display = displays.next(display)) {
        if (display >= displays.frozen_end && !scrolling_columns.contains(local)) {
            continue;
        }
        const std::size_t column = shown_order_[display];
        if (cell_bounds(row, column, layout).contains(local)) {
            result.zone = HitZone::cell;
            result.row = row;
            result.column = column;
            return result;
        }
    }
    return result;
}

// -- paint ---------------------------------------------------------------------

void DataGridView::paint_row(Painter& painter, DataGridViewRowPosition row, const GridLayout& layout) const {
    // A row_pre_paint handler may keep the row header from being painted.
    const DataGridViewRowPrePaintEvent* const answer = row_paint_of(row);
    if (answer != nullptr && ((*answer).handled || !(*answer).parts.row_header)) {
        return;
    }
    const RowParts parts = row_parts(row, layout);
    const std::string row_id = row_id_text(row);
    const stxlib::Optional<std::size_t> row_index = stxlib::Optional<std::size_t>::of(row.value);
    const DataGridViewCellStyle style = inherited_row_header_style();
    PartPaint part;
    part.family = ControlVisualRole::panel;
    part.states = parts.row_header.drawn_state_set();
    part.font = cell_face(style);
    part.role = PartRole::face;
    part.bounds = parts.row_header.bounds;
    part.authored_background = parts.row_header.authored_background;
    part.key.set(PartKey{"row_header", row_id, row_index});
    paint_part(painter, *this, part);
    part.authored_background.reset();
    if (parts.row_glyph.present) {
        // Owner decision B1-3: the arrow, the pencil and the star are glyph
        // marks, their look the theme's (T4).
        PartMark mark = PartMark::asterisk;
        if (is_current_row(row)) {
            // The current row's arrow points into the row: leftward right to left.
            const PartMark arrow = layout.mirrored ? PartMark::arrow_left : PartMark::arrow_right;
            mark = show_editing_icon.read() && is_current_row_dirty() ? PartMark::pencil : arrow;
        }
        part.role = PartRole::glyph;
        part.bounds = parts.row_glyph.bounds;
        part.mark = mark;
        part.authored_foreground = parts.row_glyph.authored_foreground;
        part.key.set(PartKey{"row_glyph", row_id, row_index});
        paint_part(painter, *this, part);
        part.authored_foreground.reset();
        part.mark = PartMark::none;
    }
    if (parts.row_error.present) {
        part.role = PartRole::glyph;
        part.bounds = parts.row_error.bounds;
        part.mark = PartMark::error;
        part.key.set(PartKey{"row_error", row_id, row_index});
        paint_part(painter, *this, part);
        part.mark = PartMark::none;
    }
    if (parts.row_header_label.present) {
        part.role = PartRole::label;
        part.bounds = parts.row_header_label.bounds;
        part.text = lend_paint_text(rows.read()[row.value].header_text);
        part.alignment = text_alignment(style.alignment, *this);
        part.authored_foreground = parts.row_header_label.authored_foreground;
        part.key.set(PartKey{"row_header_label", row_id, row_index});
        paint_part(painter, *this, part);
        part.authored_foreground.reset();
        part.text = {};
        part.alignment = PartTextAlignment::start;
    }
    if (parts.row_rule.present) {
        part.role = PartRole::divider;
        part.bounds = parts.row_rule.bounds;
        part.key.set(PartKey{"row_rule", row_id, row_index});
        paint_part(painter, *this, part);
    }
}

namespace {

// A part, a rectangle, moved by `offset` (the cell region's origin).
[[nodiscard]] PartGeometry moved_part(PartGeometry part, Point offset) noexcept {
    part.bounds.x += offset.x;
    part.bounds.y += offset.y;
    return part;
}

[[nodiscard]] Rect moved_rect(Rect rect, Point offset) noexcept {
    const Rect result{rect.x + offset.x, rect.y + offset.y, rect.width, rect.height};
    return result;
}

} // namespace

bool DataGridView::resolve_cell(DataGridViewRowPosition row, std::size_t column, const GridLayout& layout,
                                Point offset, CellTextSource source, DataGridViewCellsSnapshot& into,
                                DataGridViewCellsCell& resolved) {
    const std::uint64_t revision = structure_revision_;
    const CellLayout placed = cell_layout(row, column, layout, source.provided);
    if (structure_revision_ != revision) {
        return false;
    }
    const CellParts& parts = placed.parts;
    resolved = DataGridViewCellsCell{};
    DataGridViewCellsParts& out = resolved.parts;
    out.cell = moved_part(parts.cell, offset);
    if (!parts.cell.present) {
        return true;
    }
    out.selection = moved_part(parts.cell_selection, offset);
    out.content = moved_part(parts.cell_content, offset);
    out.link = moved_part(parts.cell_link, offset);
    out.link_underline = moved_part(parts.cell_link_underline, offset);
    out.check_well = moved_part(parts.cell_check_well, offset);
    out.check_indicator = moved_part(parts.cell_check_indicator, offset);
    out.button_face = moved_part(parts.cell_button_face, offset);
    out.button_label = moved_part(parts.cell_button_label, offset);
    out.drop_down = moved_part(parts.cell_drop_down, offset);
    out.drop_down_glyph = moved_part(parts.cell_drop_down_glyph, offset);
    out.vertical_rule = moved_part(parts.cell_vertical_rule, offset);
    out.horizontal_rule = moved_part(parts.cell_horizontal_rule, offset);
    out.focus = moved_part(parts.cell_focus, offset);
    out.error = moved_part(parts.cell_error, offset);
    const DataGridViewCellStyle& style = placed.content.style;
    resolved.states = cell_states(row, column);
    resolved.visited = resolved.states.contains(visited_state);
    resolved.editing_text = editing_ && edit_kind_ == EditKind::text && is_current_cell(row, column);
    resolved.font = cell_face(style);
    resolved.alignment = text_alignment(style.alignment, *this);
    const std::size_t text_begin = into.text.size();
    into.text.append(placed.content.text);
    resolved.text = DataGridViewCellsTextRange{text_begin, into.text.size()};
    // Wrapped lines are byte ranges of the cell's text; in the snapshot they
    // are ranges of its shared buffer.
    resolved.lines.first = into.lines.size();
    resolved.lines.count = placed.lines.size();
    for (const WrappedTextLine& line : placed.lines) {
        into.lines.push_back(DataGridViewCellsTextRange{text_begin + line.begin_byte, text_begin + line.end_byte});
    }
    // A provided cell's empty range is filled on the region's thread.
    if (placed.text_provided) {
        resolved.provided = DataGridViewCellsProvided{.provided = true, .row = source.row, .column = column};
    }
    resolved.lines_box = moved_rect(placed.lines_box, offset);
    resolved.line_height = placed.line_height;
    resolved.content_box = moved_rect(placed.content_box, offset);
    if (parts.cell_image.present) {
        // Drawn whole at its own bounds and cut at the cell's inside.
        const Rect inside = cell_inside(cell_bounds(row, column, layout));
        const stxlib::Optional<CellImage> placed_image = cell_image(row, column, inside);
        const CellImage* const image = placed_image.value();
        if (image != nullptr) {
            out.image = PartGeometry::from_bounds(moved_rect((*image).bounds, offset));
            out.image.drawn_states = parts.cell_image.drawn_states;
            resolved.image = (*image).image;
            resolved.image_clip = moved_rect(inside, offset);
        }
    }
    // The row's row_pre_paint answer, when a paint is drawing it.
    const DataGridViewRowPrePaintEvent* const answer = row_paint_of(row);
    if (answer != nullptr) {
        apply_row_paint(*answer, resolved);
    }
    return true;
}

// -- row paint hooks -----------------------------------------------------------

Rect DataGridView::row_paint_bounds(DataGridViewRowPosition row, const GridLayout& layout) const {
    const double top = layout.data.y + row_offset(row.value, layout);
    const double height = row_heights().height(row.value) * layout.scale;
    const bool header = !layout.row_header_band.empty();
    const double left = header ? std::min(layout.row_header_band.x, layout.data.x) : layout.data.x;
    const double width = layout.data.width + (header ? layout.row_header_band.width : 0.0);
    const Rect bounds{left, top, width, height};
    return bounds;
}

bool DataGridView::prepare_row_paints(const GridLayout& layout) {
    row_paints_.clear();
    const IndexSpan rows = row_span(layout);
    const std::uint64_t revision = structure_revision_;
    row_paints_revision_ = revision;
    const stxlib::Optional<std::size_t> current = current_position();
    row_paints_.reserve(rows.count());
    for (std::size_t position = rows.start(); position < rows.end; position = rows.next(position)) {
        const DataGridViewRowPosition row{position};
        DataGridViewRowPrePaintEvent answer{};
        answer.row_id.value = row_id_text(row);
        answer.row = row;
        answer.bounds = row_paint_bounds(row, layout);
        answer.selected = is_row_selected(row);
        answer.current = current.present() && *current.value() == position;
        if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                         row_pre_paint_, answer)) {
            return false;
        }
        if (!is_alive() || structure_revision_ != revision) {
            return false;
        }
        // The answer is found by the row it was asked for.
        answer.row = row;
        row_paints_.push_back(std::move(answer));
    }
    return true;
}

const DataGridViewRowPrePaintEvent* DataGridView::row_paint_of(DataGridViewRowPosition row) const noexcept {
    // The answers stand for the rows they were asked under: once the rows
    // change (structure_revision_), a position names another row and no
    // answer is kept for it (audit 2026-12-20 Q29-003).
    if (row_paints_revision_ != structure_revision_) {
        return nullptr;
    }
    for (const DataGridViewRowPrePaintEvent& answer : row_paints_) {
        if (answer.row == row) {
            return &answer;
        }
    }
    return nullptr;
}

void DataGridView::apply_row_paint(const DataGridViewRowPrePaintEvent& answer, DataGridViewCellsCell& cell) const {
    DataGridViewCellsParts& parts = cell.parts;
    if (answer.handled) {
        // Nothing of the row is painted: an absent cell part paints nothing.
        parts.cell = PartGeometry{};
        return;
    }
    if (!answer.parts.content) {
        parts.content = PartGeometry{};
        parts.image = PartGeometry{};
        parts.link = PartGeometry{};
        parts.link_underline = PartGeometry{};
        parts.check_well = PartGeometry{};
        parts.check_indicator = PartGeometry{};
        parts.button_face = PartGeometry{};
        parts.button_label = PartGeometry{};
        parts.drop_down = PartGeometry{};
        parts.drop_down_glyph = PartGeometry{};
    }
    if (!answer.parts.selection) {
        cell.states.erase(AnatomyState::selected);
    }
    if (!answer.parts.background) {
        parts.selection.authored_background.reset();
    } else if (answer.background.present()) {
        parts.selection.authored_background = answer.background;
    }
    if (!answer.parts.focus) {
        parts.focus = PartGeometry{};
        cell.states.erase(AnatomyState::focus_visible);
    }
    if (!answer.parts.error_glyph) {
        parts.error = PartGeometry{};
    }
}

bool DataGridView::gather_row_overlays(const GridLayout& layout, Point offset) {
    row_overlays_.clear();
    const std::uint64_t revision = structure_revision_;
    const Rect data{layout.data.x + offset.x, layout.data.y + offset.y, layout.data.width, layout.data.height};
    for (std::size_t index = 0U; index < row_paints_.size(); ++index) {
        const DataGridViewRowPrePaintEvent& answer = row_paints_[index];
        DataGridViewRowPostPaintEvent post{answer.row_id, answer.row, answer.bounds, answer.selected, answer.current, {}};
        if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                         row_post_paint_, post)) {
            return false;
        }
        if (!is_alive() || structure_revision_ != revision) {
            return false;
        }
        for (const DataGridViewRowOverlayPart& overlay : post.overlays) {
            const Rect given = overlay.bounds;
            if (!std::isfinite(given.x) || !std::isfinite(given.y) || !std::isfinite(given.width) ||
                !std::isfinite(given.height)) {
                continue;
            }
            DataGridViewRowOverlayPart placed = overlay;
            placed.bounds = Rect::intersection(Rect{given.x + offset.x, given.y + offset.y, given.width, given.height}, data);
            if (placed.bounds.empty()) {
                continue;
            }
            row_overlays_.push_back(placed);
        }
    }
    return true;
}

bool DataGridView::paint_cell(Painter& painter, DataGridViewRowPosition row, std::size_t column,
                              const GridLayout& layout) {
    const std::uint64_t revision = structure_revision_;
    paint_scratch_.text.clear();
    paint_scratch_.lines.clear();
    DataGridViewCellsCell resolved{};
    if (!resolve_cell(row, column, layout, Point{}, CellTextSource{}, paint_scratch_, resolved)) {
        return false;
    }
    if (!resolved.parts.cell.present) {
        return true;
    }
    // The cell's identity: its parts' keys borrow it, and draw_item_content's
    // handlers see it, through the whole raise.
    paint_stable_id_ = cell_stable_id(row, column);
    paint_data_grid_view_cell_selection_keyed(painter, *this, resolved, paint_stable_id_);
    // Owner drawing (owner decision W-Q6) replaces the content parts unless
    // a handler asks for them.
    bool default_content = true;
    if (draw_mode.read() == ItemDrawMode::owner_draw || columns_[column].owner_draw) {
        ItemContentPaint request{.painter = painter,
                                 .index = row.value,
                                 .column = column,
                                 .stable_id = paint_stable_id_,
                                 .content = Rect::intersection(resolved.content_box, layout.data),
                                 .states = resolved.states,
                                 .font = resolved.font,
                                 .text = item_content_text(*this, ControlVisualRole::editor, resolved.states)};
        default_content = raise_item_content_paint(draw_item_content_, request);
        if (!is_alive() || structure_revision_ != revision) {
            return false;
        }
    }
    // A sparkline cell draws its series in place of its text.
    const bool sparkline = columns_[column].kind == DataGridViewColumnKind::sparkline;
    paint_data_grid_view_cell_parts_keyed(painter, *this, paint_scratch_, resolved, layout.data,
                                          default_content && !sparkline, paint_stable_id_);
    if (default_content && sparkline && !resolved.editing_text) {
        paint_sparkline_cell(painter, row, column, Rect::intersection(resolved.content_box, layout.data), layout);
    }
    return true;
}

void DataGridView::gather_sparkline_values(DataGridViewRowPosition row, std::size_t column) {
    sparkline_values_.clear();
    const BindingValue value = stored_value(row, column);
    const PropertyCollectionValue* const collection = std::get_if<PropertyCollectionValue>(&value);
    if (collection == nullptr) {
        return;
    }
    const std::span<const BindingValue> items = property_collection_items(*collection);
    sparkline_values_.reserve(items.size());
    for (std::size_t index = 0U; index < items.size(); ++index) {
        const BindingValue& item = items[index];
        double number = std::numeric_limits<double>::quiet_NaN();
        if (const double* const real = std::get_if<double>(&item)) {
            number = *real;
        } else if (const std::int64_t* const signed_number = std::get_if<std::int64_t>(&item)) {
            number = static_cast<double>(*signed_number);
        } else if (const std::uint64_t* const unsigned_number = std::get_if<std::uint64_t>(&item)) {
            number = static_cast<double>(*unsigned_number);
        }
        // An infinity is a gap too: paint_sparkline takes finite values or NaN.
        if (std::isinf(number)) {
            number = std::numeric_limits<double>::quiet_NaN();
        }
        sparkline_values_.push_back(number);
    }
}

void DataGridView::paint_sparkline_cell(Painter& painter, DataGridViewRowPosition row, std::size_t column,
                                        Rect content, const GridLayout& layout) {
    gather_sparkline_values(row, column);
    if (sparkline_values_.empty() || content.width <= 0.0 || content.height <= 0.0) {
        return;
    }
    if (sparkline_workspaces_.size() < columns_.size()) {
        sparkline_workspaces_.resize(columns_.size());
    }
    SparklineStyle style{};
    style.line = product::accent_colour(*this, sparkline_accent);
    style.line.alpha = 255U;
    plots::SeriesSpans<double> values{};
    values.first = std::span<const double>(sparkline_values_);
    const std::size_t slots = std::max<std::size_t>(2U, sparkline_values_.size());
    paint_sparkline(painter, content, values, slots, layout.scale, style, sparkline_workspaces_[column]);
}

void DataGridView::paint_column_header(Painter& painter, std::size_t column, const GridLayout& layout) const {
    const ColumnParts parts = column_parts(column, layout);
    const DataGridViewCellStyle style = inherited_column_header_style(column);
    const std::string column_id = column_stable_id(column);
    const stxlib::Optional<std::size_t> column_index = stxlib::Optional<std::size_t>::of(column);
    PartPaint part;
    part.family = ControlVisualRole::panel;
    part.states = parts.column_header.drawn_state_set();
    part.font = cell_face(style);
    part.role = PartRole::face;
    part.bounds = parts.column_header.bounds;
    part.authored_background = parts.column_header.authored_background;
    part.key.set(PartKey{"column_header", column_id, column_index});
    paint_part(painter, *this, part);
    part.authored_background.reset();
    if (parts.column_label.present) {
        const DataGridViewColumn& definition = columns_[column];
        part.role = PartRole::label;
        part.bounds = parts.column_label.bounds;
        part.text = lend_paint_text(definition.header_text);
        part.alignment = text_alignment(style.alignment, *this);
        part.authored_foreground = parts.column_label.authored_foreground;
        part.key.set(PartKey{"column_label", column_id, column_index});
        paint_part(painter, *this, part);
        part.authored_foreground.reset();
        part.text = {};
        part.alignment = PartTextAlignment::start;
    }
    if (parts.sort_glyph.present) {
        part.role = PartRole::glyph;
        part.bounds = parts.sort_glyph.bounds;
        part.mark = columns_[column].sort_glyph == DataGridViewSortDirection::ascending ? PartMark::arrow_up
                                                                                        : PartMark::arrow_down;
        part.authored_foreground = parts.sort_glyph.authored_foreground;
        part.key.set(PartKey{"sort_glyph", column_id, column_index});
        paint_part(painter, *this, part);
        part.authored_foreground.reset();
        part.mark = PartMark::none;
    }
    // The grip is the divider's resize hit region; the divider is its visible
    // form, so the grip is published but not drawn.
    if (parts.column_divider.present) {
        part.role = PartRole::divider;
        part.bounds = parts.column_divider.bounds;
        part.key.set(PartKey{"column_divider", column_id, column_index});
        paint_part(painter, *this, part);
    }
}

void DataGridView::on_paint(Painter& painter, Rect) {
    const GridLayout layout = grid_layout();
    const Parts grid = grid_parts(layout);
    PartPaint surface;
    surface.family = ControlVisualRole::editor;
    surface.role = PartRole::well;
    surface.bounds = grid.well.bounds;
    surface.authored_background = grid.well.authored_background;
    surface.key.set(PartKey{"well", {}, {}});
    paint_part(painter, *this, surface);
    surface.authored_background.reset();
    // The well again under the cells is the same part cut to them, not the
    // part itself: keyed by what it draws (stage C, 2.10).
    surface.key.set(PartKey{"cells_ground", {}, {}});
    const IndexSpan rows = row_span(layout);
    const IndexSpan displays = display_span(layout);
    // The rows' pre-paint hooks, before any row is drawn; a handler that
    // changed the grid invalidated it, and the next paint draws it whole.
    if (!prepare_row_paints(layout)) {
        return;
    }
    if (grid.well.authored_background.present() && rows.count() != 0U && displays.count() != 0U) {
        // Under the cells the well keeps the theme's ground, as Windows
        // Forms' cells keep their own back colour over BackgroundColor: the
        // same well painted again, cut to the cells' extent, so that its
        // border stays where it was.
        const Rect last = cell_bounds(DataGridViewRowPosition{rows.last()}, shown_order_[displays.last()], layout);
        const Rect extent{layout.data.x, layout.data.y, last.x + last.width - layout.data.x,
                          last.y + last.height - layout.data.y};
        painter.save();
        painter.clip_rect(Rect::intersection(extent, layout.data));
        paint_part(painter, *this, surface);
        painter.restore();
    }
    if (!layout.data.empty() && cells_on_region()) {
        // The cell region paints the cells, off this thread (stage S7).
        if (!send_cells_snapshot(layout, grid)) {
            return;
        }
    } else if (!layout.data.empty()) {
        // Four panes, each cut to its own rectangle so that scrolling cells
        // pass under the frozen ones: scrolling rows and columns, frozen
        // columns, frozen rows, and both frozen. Without frozen columns or
        // rows only the first has cells and it is the whole data area.
        const stx::Array<PaneRange, 4> panes{{
            {rows.first, rows.end, displays.first, displays.end, false, false},
            {rows.first, rows.end, 0U, displays.frozen_end, false, true},
            {0U, rows.frozen_end, displays.first, displays.end, true, false},
            {0U, rows.frozen_end, 0U, displays.frozen_end, true, true},
        }};
        bool unchanged = true;
        std::size_t next_panes_position = 0;
        for (const PaneRange& panes_item : panes.view()) {
            const std::size_t pane_index = next_panes_position;
            ++next_panes_position;
            const PaneRange& pane = panes_item;
            if (!unchanged) {
                break;
            }
            if (pane.row_begin >= pane.row_end || pane.display_begin >= pane.display_end) {
                continue;
            }
            painter.save();
            const Rect pane_clip = row_pane(pane.rows_frozen, column_pane(pane.columns_frozen, layout.data, layout), layout);
            painter.clip_rect(pane_clip);
            for (std::size_t position = pane.row_begin; unchanged && position < pane.row_end; ++position) {
                const DataGridViewRowPosition row{position};
                // The row's band in this pane is an item piece (stage C,
                // 2.9): a vertical scroll keeps the bands it specified before.
                const Rect first_cell = cell_bounds(row, shown_order_[pane.display_begin], layout);
                const Rect row_band{pane_clip.x, first_cell.y, pane_clip.width, first_cell.height};
                PartItemScope scope(painter, *this, PartItemIdentity{position * 4U + pane_index, structure_revision_},
                                    row_band);
                if (scope.keep()) {
                    continue;
                }
                for (std::size_t display = pane.display_begin; unchanged && display < pane.display_end; ++display) {
                    unchanged = paint_cell(painter, row, shown_order_[display], layout);
                }
            }
            painter.restore();
        }
        // A handler changed the grid: the change invalidated it, and the
        // next paint draws it whole.
        if (!unchanged) {
            return;
        }
        // The rows' overlay parts, over every cell.
        if (!gather_row_overlays(layout, Point{})) {
            return;
        }
        painter.save();
        painter.clip_rect(layout.data);
        for (std::size_t index = 0U; index < row_overlays_.size(); ++index) {
            paint_data_grid_view_row_overlay_keyed(painter, *this, row_overlays_[index],
                                                   stxlib::Optional<std::size_t>::of(index));
        }
        painter.restore();
    }
    surface.family = ControlVisualRole::panel;
    surface.role = PartRole::face;
    if (grid.column_header_band.present) {
        surface.bounds = grid.column_header_band.bounds;
        surface.key.set(PartKey{"column_header_band", {}, {}});
        paint_part(painter, *this, surface);
        painter.save();
        painter.clip_rect(column_pane(false, layout.column_header_band, layout));
        for (std::size_t display = displays.first; display < displays.end; ++display) {
            paint_column_header(painter, shown_order_[display], layout);
        }
        painter.restore();
        painter.save();
        painter.clip_rect(column_pane(true, layout.column_header_band, layout));
        for (std::size_t display = 0U; display < displays.frozen_end; ++display) {
            paint_column_header(painter, shown_order_[display], layout);
        }
        painter.restore();
        painter.save();
        painter.clip_rect(layout.column_header_band);
        if (grid.column_drop_indicator.present) {
            surface.role = PartRole::drop;
            surface.bounds = grid.column_drop_indicator.bounds;
            surface.key.set(PartKey{"column_drop_indicator", {}, {}});
            paint_part(painter, *this, surface);
            surface.role = PartRole::face;
        }
        painter.restore();
    }
    if (grid.row_header_band.present) {
        surface.bounds = grid.row_header_band.bounds;
        surface.key.set(PartKey{"row_header_band", {}, {}});
        paint_part(painter, *this, surface);
        painter.save();
        painter.clip_rect(row_pane(false, layout.row_header_band, layout));
        for (std::size_t position = rows.first; position < rows.end; ++position) {
            paint_row(painter, DataGridViewRowPosition{position}, layout);
        }
        painter.restore();
        painter.save();
        painter.clip_rect(row_pane(true, layout.row_header_band, layout));
        for (std::size_t position = 0U; position < rows.frozen_end; ++position) {
            paint_row(painter, DataGridViewRowPosition{position}, layout);
        }
        painter.restore();
    }
    if (grid.top_left_header.present) {
        surface.bounds = grid.top_left_header.bounds;
        surface.key.set(PartKey{"top_left_header", {}, {}});
        paint_part(painter, *this, surface);
    }
    if (grid.scroll_corner.present) {
        surface.bounds = grid.scroll_corner.bounds;
        surface.key.set(PartKey{"scroll_corner", {}, {}});
        paint_part(painter, *this, surface);
    }
}

// -- anatomy -------------------------------------------------------------------

namespace {

constexpr stx::Array<PartField<DataGridView::Parts>, 12> grid_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &DataGridView::Parts::region},
    {.declaration = {.name = "well", .role = PartRole::well, .composed_from = {}, .states = {}},
     .member = &DataGridView::Parts::well},
    {.declaration = {.name = "edge", .role = PartRole::edge, .composed_from = {}, .states = {}},
     .member = &DataGridView::Parts::edge},
    {.declaration = {.name = "column_header_band", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &DataGridView::Parts::column_header_band},
    {.declaration = {.name = "row_header_band", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &DataGridView::Parts::row_header_band},
    {.declaration = {.name = "top_left_header", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &DataGridView::Parts::top_left_header},
    {.declaration = {.name = "horizontal_scroll_bar", .role = PartRole::track, .composed_from = "h_scroll_bar", .states = {}},
     .member = &DataGridView::Parts::horizontal_scroll_bar},
    {.declaration = {.name = "vertical_scroll_bar", .role = PartRole::track, .composed_from = "v_scroll_bar", .states = {}},
     .member = &DataGridView::Parts::vertical_scroll_bar},
    {.declaration = {.name = "scroll_corner", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &DataGridView::Parts::scroll_corner},
    {.declaration = {.name = "editor", .role = PartRole::well, .composed_from = "text_box", .states = {}},
     .member = &DataGridView::Parts::editor},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &DataGridView::Parts::focus},
    {.declaration = {.name = "column_drop_indicator", .role = PartRole::drop, .composed_from = {}, .states = {}},
     .member = &DataGridView::Parts::column_drop_indicator},
}};

constexpr stx::Array<StateField<DataGridView::States>, 6> grid_state_fields{{
    {.state = AnatomyState::normal, .member = &DataGridView::States::normal},
    {.state = AnatomyState::enabled, .member = &DataGridView::States::enabled},
    {.state = AnatomyState::disabled, .member = &DataGridView::States::disabled},
    {.state = AnatomyState::focused, .member = &DataGridView::States::focused},
    {.state = AnatomyState::focus_visible, .member = &DataGridView::States::focus_visible},
    {.state = AnatomyState::read_only, .member = &DataGridView::States::read_only},
}};

constexpr stx::Array<PartField<DataGridView::RowParts>, 6> row_part_fields{{
    {.declaration = {.name = "row_header", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &DataGridView::RowParts::row_header},
    {.declaration = {.name = "row_header_label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &DataGridView::RowParts::row_header_label},
    {.declaration = {.name = "row_glyph", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &DataGridView::RowParts::row_glyph},
    {.declaration = {.name = "row_error", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &DataGridView::RowParts::row_error},
    {.declaration = {.name = "row_rule", .role = PartRole::divider, .composed_from = {}, .states = {}},
     .member = &DataGridView::RowParts::row_rule},
    {.declaration = {.name = "row_grip", .role = PartRole::grip, .composed_from = {}, .states = {}},
     .member = &DataGridView::RowParts::row_grip},
}};

constexpr stx::Array<StateField<DataGridView::RowStates>, 5> row_state_fields{{
    {.state = AnatomyState::selected, .member = &DataGridView::RowStates::selected},
    {.state = AnatomyState::current, .member = &DataGridView::RowStates::current},
    {.state = AnatomyState::read_only, .member = &DataGridView::RowStates::read_only},
    {.state = AnatomyState::invalid, .member = &DataGridView::RowStates::invalid},
    {.state = AnatomyState::captured, .member = &DataGridView::RowStates::captured},
}};

constexpr stx::Array<PartField<DataGridView::CellParts>, 16> cell_part_fields{{
    {.declaration = {.name = "cell", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell},
    {.declaration = {.name = "cell_selection", .role = PartRole::selection, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell_selection},
    {.declaration = {.name = "cell_content", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell_content},
    {.declaration = {.name = "cell_image", .role = PartRole::image, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell_image},
    {.declaration = {.name = "cell_link", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell_link},
    {.declaration = {.name = "cell_link_underline", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell_link_underline},
    {.declaration = {.name = "cell_check_well", .role = PartRole::well, .composed_from = "check_box", .states = {}},
     .member = &DataGridView::CellParts::cell_check_well},
    {.declaration = {.name = "cell_check_indicator", .role = PartRole::indicator, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell_check_indicator},
    {.declaration = {.name = "cell_button_face", .role = PartRole::face, .composed_from = "button", .states = {}},
     .member = &DataGridView::CellParts::cell_button_face},
    {.declaration = {.name = "cell_button_label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell_button_label},
    {.declaration = {.name = "cell_drop_down", .role = PartRole::actuator, .composed_from = "button", .states = {}},
     .member = &DataGridView::CellParts::cell_drop_down},
    {.declaration = {.name = "cell_drop_down_glyph", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell_drop_down_glyph},
    {.declaration = {.name = "cell_vertical_rule", .role = PartRole::divider, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell_vertical_rule},
    {.declaration = {.name = "cell_horizontal_rule", .role = PartRole::divider, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell_horizontal_rule},
    {.declaration = {.name = "cell_focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell_focus},
    {.declaration = {.name = "cell_error", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &DataGridView::CellParts::cell_error},
}};

constexpr stx::Array<StateField<DataGridView::CellStates>, 9> cell_state_fields{{
    {.state = AnatomyState::selected, .member = &DataGridView::CellStates::selected},
    {.state = AnatomyState::current, .member = &DataGridView::CellStates::current},
    {.state = AnatomyState::read_only, .member = &DataGridView::CellStates::read_only},
    {.state = AnatomyState::invalid, .member = &DataGridView::CellStates::invalid},
    {.state = AnatomyState::checked, .member = &DataGridView::CellStates::checked},
    {.state = AnatomyState::indeterminate, .member = &DataGridView::CellStates::indeterminate},
    {.state = AnatomyState::pressed, .member = &DataGridView::CellStates::pressed},
    {.state = AnatomyState::open, .member = &DataGridView::CellStates::open},
    {.state = AnatomyState::focus_visible, .member = &DataGridView::CellStates::focus_visible},
}};

constexpr stx::Array<PartField<DataGridView::ColumnParts>, 5> column_part_fields{{
    {.declaration = {.name = "column_header", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &DataGridView::ColumnParts::column_header},
    {.declaration = {.name = "column_label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &DataGridView::ColumnParts::column_label},
    {.declaration = {.name = "sort_glyph", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &DataGridView::ColumnParts::sort_glyph},
    {.declaration = {.name = "column_divider", .role = PartRole::divider, .composed_from = {}, .states = {}},
     .member = &DataGridView::ColumnParts::column_divider},
    {.declaration = {.name = "column_grip", .role = PartRole::grip, .composed_from = {}, .states = {}},
     .member = &DataGridView::ColumnParts::column_grip},
}};

constexpr stx::Array<StateField<DataGridView::ColumnStates>, 3> column_state_fields{{
    {.state = AnatomyState::hot, .member = &DataGridView::ColumnStates::hot},
    {.state = AnatomyState::pressed, .member = &DataGridView::ColumnStates::pressed},
    {.state = AnatomyState::captured, .member = &DataGridView::ColumnStates::captured},
}};

// "visited" has no counterpart in the design language's state set, so a
// link cell declares it as the grid's own, as LinkLabel does.
constexpr stx::Array<CustomStateDeclaration, 1> cell_custom_states{{
    {.name = "visited"},
}};

constexpr stx::Array<CustomStateDeclaration, 2> column_custom_states{{
    {.name = "sorted_ascending"},
    {.name = "sorted_descending"},
}};

constexpr stx::Array<PartDeclaration, 12> grid_parts_declared = part_declarations(grid_part_fields);
constexpr stx::Array<AnatomyState, 6> grid_states_declared = state_declarations(grid_state_fields);
constexpr stx::Array<PartDeclaration, 6> row_parts_declared = part_declarations(row_part_fields);
constexpr stx::Array<AnatomyState, 5> row_states_declared = state_declarations(row_state_fields);
constexpr stx::Array<PartDeclaration, 16> cell_parts_declared = part_declarations(cell_part_fields);
constexpr stx::Array<AnatomyState, 9> cell_states_declared = state_declarations(cell_state_fields);
constexpr stx::Array<PartDeclaration, 5> column_parts_declared = part_declarations(column_part_fields);
constexpr stx::Array<AnatomyState, 3> column_states_declared = state_declarations(column_state_fields);

constexpr ItemSystemIndex row_system{0U};
constexpr ItemSystemIndex cell_system{1U};
constexpr ItemSystemIndex column_system{2U};

constexpr stx::Array<ItemSystemDeclaration, 3> grid_item_systems{{
    {.name = "row", .parts = row_parts_declared, .states = row_states_declared, .custom_states = {}},
    {.name = "cell", .parts = cell_parts_declared, .states = cell_states_declared,
     .custom_states = cell_custom_states},
    {.name = "column", .parts = column_parts_declared, .states = column_states_declared,
     .custom_states = column_custom_states},
}};

constexpr ControlAnatomy data_grid_view_anatomy{
    .control_id = "data_grid_view",
    .parts = grid_parts_declared,
    .states = grid_states_declared,
    .custom_states = {},
    .item_systems = grid_item_systems,
};

} // namespace

const ControlAnatomy& DataGridView::anatomy() const noexcept {
    return data_grid_view_anatomy;
}

void DataGridView::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Parts record = grid_parts(grid_layout());
    write_parts(anatomy(), grid_part_fields, record, geometry);
}

DataGridView::Parts DataGridView::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), grid_part_fields, published.parts(), record);
    return record;
}

DataGridView::States DataGridView::states() const {
    States record;
    read_states(grid_state_fields, anatomy_states(), record);
    return record;
}

// Realized items, in paint order: the visible rows, then their visible cells
// row by row, then the visible column headers.
std::size_t DataGridView::realized_row_count(const GridLayout& layout) const {
    const std::size_t result = row_span(layout).count();
    return result;
}

std::size_t DataGridView::realized_column_count(const GridLayout& layout) const noexcept {
    const std::size_t result = display_span(layout).count();
    return result;
}

std::size_t DataGridView::realized_item_count() const {
    const GridLayout layout = grid_layout();
    const std::size_t rows = realized_row_count(layout);
    const std::size_t columns = realized_column_count(layout);
    const std::size_t headers = column_headers_visible.read() ? columns : 0U;
    const std::size_t result = rows + rows * columns + headers;
    return result;
}

DataGridView::RealizedSlot DataGridView::realized_slot(const GridLayout& layout, std::size_t item) const {
    // Frozen rows and columns first, then the scrolling ones.
    const IndexSpan row_run = row_span(layout);
    const IndexSpan display_run = display_span(layout);
    const std::size_t rows = row_run.count();
    const std::size_t columns = display_run.count();
    const std::size_t cells = rows * columns;
    RealizedSlot slot;
    if (item < rows) {
        slot.system = row_system;
        slot.row = DataGridViewRowPosition{row_run.at(item)};
        return slot;
    }
    if (item < rows + cells) {
        // A nonzero cell count has columns: cells run row by row.
        const std::size_t position = item - rows;
        slot.system = cell_system;
        slot.row = DataGridViewRowPosition{row_run.at(position / columns)};
        slot.column = shown_order_[display_run.at(position % columns)];
        return slot;
    }
    // An item past the realized ones (column headers hidden, or a count
    // read before the grid changed) is refused before it indexes anything
    // (A-gf-controls-03-F4).
    const std::size_t headers = column_headers_visible.read() ? columns : 0U;
    if (item - rows - cells >= headers) {
        throw std::out_of_range("DataGridView realized item is past the realized items");
    }
    slot.system = column_system;
    slot.column = shown_order_[display_run.at(item - rows - cells)];
    return slot;
}

ItemSystemIndex DataGridView::publish_realized_item_system(std::size_t item) const {
    const RealizedSlot slot = realized_slot(grid_layout(), item);
    return slot.system;
}

std::string DataGridView::realized_item_stable_id(std::size_t item) const {
    const RealizedSlot slot = realized_slot(grid_layout(), item);
    if (slot.system == row_system) {
        return row_id_text(slot.row);
    }
    if (slot.system == cell_system) {
        return cell_stable_id(slot.row, slot.column);
    }
    return column_stable_id(slot.column);
}

AnatomyStateSet DataGridView::realized_item_anatomy_states(std::size_t item) const {
    const RealizedSlot slot = realized_slot(grid_layout(), item);
    if (slot.system == row_system) {
        return row_states(slot.row);
    }
    if (slot.system == cell_system) {
        return cell_states(slot.row, slot.column);
    }
    return column_states(slot.column);
}

void DataGridView::publish_realized_item_geometry(std::size_t item, std::span<PartGeometry> geometry) const {
    const GridLayout layout = grid_layout();
    const RealizedSlot slot = realized_slot(layout, item);
    const ItemSystemDeclaration& system = anatomy().item_systems[slot.system.value];
    if (slot.system == row_system) {
        const RowParts record = row_parts(slot.row, layout);
        write_item_parts(system, row_part_fields, record, geometry);
    } else if (slot.system == cell_system) {
        const CellParts record = cell_parts(slot.row, slot.column, layout);
        write_item_parts(system, cell_part_fields, record, geometry);
    } else {
        const ColumnParts record = column_parts(slot.column, layout);
        write_item_parts(system, column_part_fields, record, geometry);
    }
}

std::vector<DataGridView::Row> DataGridView::realized_rows() const {
    const GridLayout layout = grid_layout();
    const IndexSpan row_run = row_span(layout);
    const std::size_t count = row_run.count();
    std::vector<Row> records;
    records.reserve(count);
    // One layout serves every row (audit N93): the parts are made from it
    // directly, as the published geometry would make them per item.
    for (std::size_t item = 0; item < count; ++item) {
        Row record;
        record.position = DataGridViewRowPosition{row_run.at(item)};
        record.stable_id = row_id_text(record.position);
        record.parts = row_parts(record.position, layout);
        read_states(row_state_fields, row_states(record.position), record.states);
        records.push_back(record);
    }
    return records;
}

std::vector<DataGridView::Cell> DataGridView::realized_cells() const {
    const GridLayout layout = grid_layout();
    const IndexSpan row_run = row_span(layout);
    const IndexSpan display_run = display_span(layout);
    const std::size_t rows = row_run.count();
    const std::size_t columns = display_run.count();
    std::vector<Cell> records;
    records.reserve(rows * columns);
    // One layout serves every cell (audit N93).
    for (std::size_t position = 0; position < rows * columns; ++position) {
        Cell record;
        record.address = {DataGridViewRowPosition{row_run.at(position / columns)},
                          shown_order_[display_run.at(position % columns)]};
        record.stable_id = cell_stable_id(record.address.row, record.address.column);
        record.parts = cell_parts(record.address.row, record.address.column, layout);
        const AnatomyStateSet states = cell_states(record.address.row, record.address.column);
        read_states(cell_state_fields, states, record.states);
        record.states.visited = states.contains(visited_state);
        records.push_back(record);
    }
    return records;
}

std::vector<DataGridView::Column> DataGridView::realized_columns() const {
    const GridLayout layout = grid_layout();
    if (!column_headers_visible.read()) {
        return {};
    }
    const IndexSpan display_run = display_span(layout);
    const std::size_t count = display_run.count();
    std::vector<Column> records;
    records.reserve(count);
    for (std::size_t position = 0; position < count; ++position) {
        Column record;
        record.index = shown_order_[display_run.at(position)];
        record.stable_id = column_stable_id(record.index);
        record.parts = column_parts(record.index, layout);
        const AnatomyStateSet states = column_states(record.index);
        read_states(column_state_fields, states, record.states);
        record.states.sorted_ascending = states.contains(sorted_ascending_state);
        record.states.sorted_descending = states.contains(sorted_descending_state);
        records.push_back(record);
    }
    return records;
}

namespace {

// The events DataGridView adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 53> data_grid_view_interactions{{
    {.name = "draw_item_content", .payload = "ItemContentPaint", .mutable_payload = true},
    {.name = "selection_changed", .payload = "", .mutable_payload = false},
    {.name = "current_cell_changed", .payload = "stxlib::Optional<DataGridViewCellAddress>", .mutable_payload = false},
    {.name = "cell_begin_edit", .payload = "DataGridViewCellCancelEvent", .mutable_payload = true},
    {.name = "cell_end_edit", .payload = "DataGridViewCellEvent", .mutable_payload = false},
    {.name = "cell_validating", .payload = "DataGridViewCellValidatingEvent", .mutable_payload = true},
    {.name = "cell_value_changed", .payload = "DataGridViewCellEvent", .mutable_payload = false},
    {.name = "cell_content_click", .payload = "DataGridViewCellEvent", .mutable_payload = false},
    {.name = "cell_click", .payload = "DataGridViewCellEvent", .mutable_payload = false},
    {.name = "cell_double_click", .payload = "DataGridViewCellEvent", .mutable_payload = false},
    {.name = "row_header_click", .payload = "DataGridViewRowEvent", .mutable_payload = false},
    {.name = "row_pre_paint", .payload = "DataGridViewRowPrePaintEvent", .mutable_payload = true},
    {.name = "row_post_paint", .payload = "DataGridViewRowPostPaintEvent", .mutable_payload = true},
    {.name = "rows_added", .payload = "DataGridViewRowsChangedEvent", .mutable_payload = false},
    {.name = "rows_removed", .payload = "DataGridViewRowsChangedEvent", .mutable_payload = false},
    {.name = "column_added", .payload = "DataGridViewColumnChangedEvent", .mutable_payload = false},
    {.name = "column_removed", .payload = "DataGridViewColumnChangedEvent", .mutable_payload = false},
    {.name = "editing_control_showing", .payload = "DataGridViewEditingControlShowingEvent", .mutable_payload = false},
    {.name = "cell_mouse_enter", .payload = "DataGridViewCellMouseEvent", .mutable_payload = false},
    {.name = "cell_mouse_leave", .payload = "DataGridViewCellMouseEvent", .mutable_payload = false},
    {.name = "cell_mouse_move", .payload = "DataGridViewCellMouseEvent", .mutable_payload = false},
    {.name = "cell_mouse_down", .payload = "DataGridViewCellMouseEvent", .mutable_payload = false},
    {.name = "cell_mouse_up", .payload = "DataGridViewCellMouseEvent", .mutable_payload = false},
    {.name = "cell_mouse_click", .payload = "DataGridViewCellMouseEvent", .mutable_payload = false},
    {.name = "cell_mouse_double_click", .payload = "DataGridViewCellMouseEvent", .mutable_payload = false},
    {.name = "cell_tool_tip_text_needed", .payload = "DataGridViewCellToolTipTextNeededEvent", .mutable_payload = true},
    {.name = "row_order_mode_changed", .payload = "DataGridViewRowOrderModeChange", .mutable_payload = false},
    {.name = "data_error", .payload = "DataGridViewDataErrorEvent", .mutable_payload = true},
    {.name = "cell_validated", .payload = "DataGridViewCellEvent", .mutable_payload = false},
    {.name = "current_cell_dirty_state_changed", .payload = "bool", .mutable_payload = false},
    {.name = "row_validating", .payload = "DataGridViewRowCancelEvent", .mutable_payload = true},
    {.name = "row_validated", .payload = "DataGridViewRowEvent", .mutable_payload = false},
    {.name = "cell_enter", .payload = "DataGridViewCellEvent", .mutable_payload = false},
    {.name = "cell_leave", .payload = "DataGridViewCellEvent", .mutable_payload = false},
    {.name = "row_enter", .payload = "DataGridViewRowEvent", .mutable_payload = false},
    {.name = "row_leave", .payload = "DataGridViewRowEvent", .mutable_payload = false},
    {.name = "default_values_needed", .payload = "DataGridViewRowValuesEvent", .mutable_payload = true},
    {.name = "user_added_row", .payload = "DataGridViewRowEvent", .mutable_payload = false},
    {.name = "user_deleting_row", .payload = "DataGridViewRowCancelEvent", .mutable_payload = true},
    {.name = "user_deleted_row", .payload = "DataGridViewRowEvent", .mutable_payload = false},
    {.name = "row_edit_cancelled", .payload = "DataGridViewRowEvent", .mutable_payload = false},
    {.name = "cell_error_text_changed", .payload = "DataGridViewCellEvent", .mutable_payload = false},
    {.name = "row_error_text_changed", .payload = "DataGridViewRowEvent", .mutable_payload = false},
    {.name = "cell_error_text_needed", .payload = "DataGridViewCellErrorTextNeededEvent", .mutable_payload = true},
    {.name = "row_error_text_needed", .payload = "DataGridViewRowErrorTextNeededEvent", .mutable_payload = true},
    {.name = "column_header_click", .payload = "std::size_t", .mutable_payload = false},
    {.name = "sort_compare", .payload = "DataGridViewSortCompareEvent", .mutable_payload = true},
    {.name = "sorted", .payload = "", .mutable_payload = false},
    {.name = "column_width_changed", .payload = "std::size_t", .mutable_payload = false},
    {.name = "column_display_index_changed", .payload = "std::size_t", .mutable_payload = false},
    {.name = "row_height_changed", .payload = "DataGridViewRowEvent", .mutable_payload = false},
    {.name = "cell_formatting", .payload = "DataGridViewCellFormattingEvent", .mutable_payload = true},
    {.name = "cell_parsing", .payload = "DataGridViewCellParsingEvent", .mutable_payload = true},
}};

} // namespace

void DataGridView::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), data_grid_view_interactions.begin(),
                        data_grid_view_interactions.end());
}

} // namespace gui_forms
