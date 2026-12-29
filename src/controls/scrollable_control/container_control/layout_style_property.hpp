#pragma once

// A CSS layout container's settings written as one inline style (the
// panel's `style` property) and each child's item settings as another (the
// `item_style` child property), read by the core layout style reader. A
// panel admits only the declarations it carries: the rest are refused, and
// so are the reader's warnings, so a declaration is never dropped silently.
// Internal to the controls library.
//
// One source of truth per fact: a child's margin lengths stay its own
// `margin` property (an item style admits only `auto` margins), and a grid
// child's placement stays its `area` and `cell` child properties with
// spans written as span blocks (a grid's style refuses
// grid-template-areas and an item style the placement lines).

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/layout/style/layout_style.hpp"
#include "../../../core/theme_language/diagnostics/theme_diagnostics.hpp"

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::layout_style_property {

// The declarations of `text` applied on top of `base`. Throws
// std::invalid_argument, naming `property` ("GridPanel.style") and each
// diagnostic, when the reader reports any error or warning; the caller's
// state is untouched then.
[[nodiscard]] LayoutStyle read(std::string_view text, const LayoutStyle& base, std::string_view property);

// As `read`, for a checker (the form model's E831, form_style_check.hpp):
// the reader's diagnostics go to `diagnostics` instead of a throw, and the
// style is none when it reported any.
[[nodiscard]] std::optional<LayoutStyle> read_reporting(std::string_view text, const LayoutStyle& base,
                                                        std::string_view property,
                                                        theme_language::ThemeDiagnosticList& diagnostics);

// A panel's refusal of a style as a checker reports it: from "does not
// admit" on when the refusal is require_admitted's, else the whole text.
[[nodiscard]] std::string refusal_text(const std::invalid_argument& refusal);

// Refuses what `read` declares beyond what the panel kept: `kept` is the
// base with the admitted fields copied from `read`. Throws
// std::invalid_argument naming `property`, the refused declarations and
// `guidance` when the two differ.
void require_admitted(const LayoutStyle& read, const LayoutStyle& kept, std::string_view property,
                      std::string_view guidance);

// The declarations of `style` that differ from `base`, as the reader
// spells them ("" when none).
[[nodiscard]] std::string describe(const LayoutStyle& style, const LayoutStyle& base);

// Copies the sides of `read`'s margin that are `auto` into `kept` and
// answers them; a side with a length is left for require_admitted to
// refuse unless it is zero.
[[nodiscard]] BoxSides<bool> keep_auto_margins(const LayoutStyle& read, LayoutStyle& kept);

// The margin a style describes for `auto_margin`: `auto` on the marked
// sides, zero elsewhere.
[[nodiscard]] BoxSides<AutoLengthPercentage> auto_margin_sides(const BoxSides<bool>& auto_margin) noexcept;

// The box fields every item layout shares (FlexItemLayout, GridItemLayout,
// BlockFlowItemLayout): width, height, their minimums and maximums, the
// `auto` margins, `position` and the insets. keep_item_box copies them from
// `read` into `item` and `kept`; describe_item_box writes `item`'s into
// `style`.
// What `element`'s font-relative units are worth (layout study, stage B):
// `em` its layout font's size, `ch` the advance of "0" in that font, `rem`
// its root's layout font size (the topmost ancestor's, the element itself
// at the top), and a device pixel (`dpx`, gui-study item 25) 1 / `scale`,
// the surface's display scale the container reads (Control::surface_scale;
// one surface has one scale, so the container's serves its items). Only
// the units `use` names are measured; the rest are zero. Read at layout
// from the fonts and the scale the settle resolved.
[[nodiscard]] FontRelativeBasis font_relative_basis(const Control& element, const FontUnitUse& use, double scale);
// The units a size uses (a length's or a fit-content limit's).
void add_size_units(FontUnitUse& use, const SizeValue& size) noexcept;
// The units an item record's box fields use: sizes and insets.
template <typename ItemLayout> [[nodiscard]] FontUnitUse item_box_units(const ItemLayout& item) noexcept {
    FontUnitUse use{};
    add_size_units(use, item.width);
    add_size_units(use, item.height);
    add_size_units(use, item.min_width);
    add_size_units(use, item.min_height);
    add_size_units(use, item.max_width);
    add_size_units(use, item.max_height);
    add_font_units(use, item.positioning.inset.top.value);
    add_font_units(use, item.positioning.inset.right.value);
    add_font_units(use, item.positioning.inset.bottom.value);
    add_font_units(use, item.positioning.inset.left.value);
    add_font_units(use, item.positioning.inset_inline.start.value);
    add_font_units(use, item.positioning.inset_inline.end.value);
    return use;
}
template <typename ItemLayout> [[nodiscard]] FontUnitUse absolute_item_units(const ItemLayout& item) noexcept {
    const FontUnitUse use = item_box_units(item);
    return use;
}
// `size` with an aspect ratio's transfer (CSS Sizing 4, 5.1): with
// `ratio` above zero, an `auto` width takes the definite height times the
// ratio, else an `auto` height takes the definite width over it. A size is
// definite when it is a length without a percentage, or with one against a
// definite basis. Width and height come back as lengths when transferred.
void transfer_aspect_ratio(double ratio, SizeValue& width, SizeValue& height, double width_basis,
                           bool width_basis_definite, double height_basis, bool height_basis_definite,
                           const FontRelativeBasis& font);

template <typename ItemLayout>
void keep_item_box(const LayoutStyle& read, LayoutStyle& kept, ItemLayout& item) {
    item.width = read.width;
    item.height = read.height;
    item.min_width = read.min_width;
    item.min_height = read.min_height;
    item.max_width = read.max_width;
    item.max_height = read.max_height;
    item.auto_margin = keep_auto_margins(read, kept);
    item.positioning.position = read.position;
    item.positioning.inset = read.inset;
    item.positioning.inset_inline = read.inset_inline;
    item.aspect_ratio = read.aspect_ratio;
    kept.width = read.width;
    kept.height = read.height;
    kept.min_width = read.min_width;
    kept.min_height = read.min_height;
    kept.max_width = read.max_width;
    kept.max_height = read.max_height;
    kept.position = read.position;
    kept.inset = read.inset;
    kept.inset_inline = read.inset_inline;
    kept.aspect_ratio = read.aspect_ratio;
    // The values' expressions go with them (LengthExpressions): the item
    // takes the read's whole set, replacing the one it had.
    item.expressions = read.expressions;
    kept.expressions = read.expressions;
}

// Refuses `value` when `expressions` does not hold its expression
// (LengthExpressions::holds): a bounded value moved without it. Throws
// std::invalid_argument naming `property`.
void require_held(const LengthPercentage& value, const LengthExpressions& expressions, std::string_view property);
void require_held(const SizeValue& value, const LengthExpressions& expressions, std::string_view property);
void require_held(const std::vector<GridTrackSize>& tracks, const LengthExpressions& expressions,
                  std::string_view property);
void require_held(const GridTrackList& tracks, const LengthExpressions& expressions, std::string_view property);

// Refuses an item record holding a bounded value its own `expressions` do
// not hold: every length an item record keeps, its sizes, insets and (a
// flex item's) basis.
template <typename ItemLayout> void require_item_held(const ItemLayout& item, std::string_view property) {
    const LengthExpressions& held = item.expressions;
    require_held(item.width, held, property);
    require_held(item.height, held, property);
    require_held(item.min_width, held, property);
    require_held(item.min_height, held, property);
    require_held(item.max_width, held, property);
    require_held(item.max_height, held, property);
    require_held(item.positioning.inset.top.value, held, property);
    require_held(item.positioning.inset.right.value, held, property);
    require_held(item.positioning.inset.bottom.value, held, property);
    require_held(item.positioning.inset.left.value, held, property);
    require_held(item.positioning.inset_inline.start.value, held, property);
    require_held(item.positioning.inset_inline.end.value, held, property);
    if constexpr (requires { item.flex.basis; }) {
        require_held(item.flex.basis, held, property);
    }
}

template <typename ItemLayout>
void describe_item_box(const ItemLayout& item, LayoutStyle& style) {
    style.width = item.width;
    style.height = item.height;
    style.min_width = item.min_width;
    style.min_height = item.min_height;
    style.max_width = item.max_width;
    style.max_height = item.max_height;
    style.margin = auto_margin_sides(item.auto_margin);
    style.position = item.positioning.position;
    style.inset = item.positioning.inset;
    style.inset_inline = item.positioning.inset_inline;
    style.aspect_ratio = item.aspect_ratio;
    style.expressions = item.expressions;
}

} // namespace gui_forms::layout_style_property
