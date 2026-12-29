#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/layout/types/layout_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace gui_forms {

// The typed layout style of one element:
// what the admitted CSS layout declarations of a form document or a fixture
// mean, read by the layout style reader and consumed by the flex,
// grid and block containers (L3 to L5). Every field starts at its CSS initial
// value, so a default LayoutStyle is an element with no layout declarations.
// Names and keywords are CSS's; lengths are logical units. The reader applies
// declarations on top of the style it is given, so a caller that wants an
// element's own defaults (a fixture `div` is `display: block`) sets them
// first.

class LengthExpressions;
namespace detail {
struct LengthExpressionBlock;
class LengthExpressionBuilder;
} // namespace detail

// What a length's font-relative units are worth for one element (layout
// study, stage B), read at arrange from the fonts the settle resolved,
// never at the write: `em` is the element's layout font size
// (Control::layout_font, the text scale applied), `rem` the root's (the
// topmost ancestor's layout font size) and `ch` the advance of "0" in the
// element's layout font. A container resolves its own style against its
// own basis and an item style against the item's. `device_pixel` is no
// font's: the size of one device pixel in logical units (1 / the surface's
// display scale), what a physical length (`dpx`, gui-study item 25) is
// counted in. Zero reads as a scale of 1 (one logical unit), so a
// physical length never resolves to nothing.
//
// `expressions` is the bounded-length expressions of the holder whose
// values are resolved against this basis (LengthExpressions): a container's
// own for its style, an item layout's for its item. Borrowed for the layout
// pass that made the basis; null resolves a bounded value as its linear
// part only, unless its handle is shared.
struct GUI_FORMS_API FontRelativeBasis final {
    double em{};
    double rem{};
    double ch{};
    double device_pixel{};
    const LengthExpressions* expressions{};

    friend constexpr bool operator==(const FontRelativeBasis& left, const FontRelativeBasis& right) noexcept {
        return left.em == right.em && left.rem == right.rem && left.ch == right.ch &&
               left.device_pixel == right.device_pixel && left.expressions == right.expressions;
    }
};

// Which relative units some lengths use: what a container must resolve
// before it lays out, whether a root font change owes it a layout (rem),
// and whether a display scale change does (dpx).
struct GUI_FORMS_API FontUnitUse final {
    bool em{};
    bool rem{};
    bool ch{};
    bool dpx{};

    friend constexpr bool operator==(const FontUnitUse& left, const FontUnitUse& right) noexcept {
        return left.em == right.em && left.rem == right.rem && left.ch == right.ch && left.dpx == right.dpx;
    }
    [[nodiscard]] constexpr bool any() const noexcept { return em || rem || ch || dpx; }
};

// A bounded length's expression (LengthExpression, below), by handle. Index
// zero is none: a linear value. Otherwise the handle is one of two kinds:
//
// - owned (shared_bit clear): a position in the LengthExpressions of the
//   value's holder, the style, item layout or panel style the value was
//   read into (owner ruling R-118: whoever holds the values owns their
//   expressions). The low 16 bits are the position from one; the bits
//   above them summarise the expression's terms (owned_percent and the
//   rest below), so font_units, depends_on_percent and finite_length need
//   no lookup. It resolves against the holder's expressions, which reach
//   resolve_length through FontRelativeBasis::expressions.
// - shared (shared_bit set): an entry of the process's table, for a value
//   handed out of its holder (share_length). The table is bounded
//   (65,536 distinct expressions) and never gives an entry back.
//
// An owned handle means its holder's expression only, so a bounded value
// moves to another holder together with its expression: adopt_length
// copies it into the destination's set, share_length into the process
// table. Every holder write (an item layout's set_item_layout, a panel's
// typed gap and track properties) refuses a value whose expression the
// holder does not hold, so a value moved without it is an error at the
// write, never a wrong layout. `check` is the expression's own hash (its
// low 32 bits), which a set compares with the entry at the position before
// it answers it, so a value is never read as another expression that
// happens to sit at the same position. The hash is of the
// expression's content, so two reads of the same text make equal handles.
// The field sits in what was LengthPercentage's tail padding: the struct
// keeps its size.
struct GUI_FORMS_API LengthExpressionHandle final {
    std::uint32_t index{};
    std::uint32_t check{};

    static constexpr std::uint32_t shared_bit = 1U << 31U;
    static constexpr std::uint32_t owned_position_mask = 0xFFFFU;
    static constexpr std::uint32_t owned_percent = 1U << 16U;
    static constexpr std::uint32_t owned_em = 1U << 17U;
    static constexpr std::uint32_t owned_rem = 1U << 18U;
    static constexpr std::uint32_t owned_ch = 1U << 19U;
    static constexpr std::uint32_t owned_nonfinite = 1U << 20U;

    [[nodiscard]] constexpr bool present() const noexcept { return index != 0U; }
    [[nodiscard]] constexpr bool shared() const noexcept { return (index & shared_bit) != 0U; }
    [[nodiscard]] constexpr bool owned() const noexcept { return present() && !shared(); }
    friend constexpr bool operator==(const LengthExpressionHandle& left,
                                     const LengthExpressionHandle& right) noexcept {
        return left.index == right.index && left.check == right.check;
    }
};

// A length, a percentage of the box CSS names for the property and the
// font-relative units, summed: `24px` is {24, 0}, `50%` is {0, 50},
// `calc(100% - 24px)` is {-24, 100}, `calc(2em + 4px)` is {4, 0, 2}. A
// value bounded by min(), max() or clamp() adds `expression`, the handle of
// its expression in its holder's LengthExpressions (or, handed out, in the
// process's table), read by resolve_length; none for a linear value.
//
// Every length follows the display scale and the text scale (a scaled
// length), except a physical one (gui-study item 25): `dpx`, a whole
// number of device pixels at least one, written `1dpx`, which stays that
// many device pixels at every scale (a hairline, a seam, a ring's offset).
// A physical length stands alone: the reader refuses it in a sum, a
// calc() or a bounded expression, so `dpx` is never mixed with another
// unit and its resolved value is exactly `dpx` device pixels.
// Trivially copyable: copying a length copies six numbers and its handle
// and allocates nothing.
struct GUI_FORMS_API LengthPercentage final {
    LogicalLength length{};
    // Percent, not a fraction: 50 means half.
    double percent{};
    // Multiples of the font-relative units (FontRelativeBasis).
    double em{};
    double rem{};
    double ch{};
    // Device pixels (FontRelativeBasis::device_pixel): zero, or a whole
    // number at least one and alone in the length.
    double dpx{};
    LengthExpressionHandle expression{};
};

static_assert(std::is_trivially_copyable_v<LengthPercentage>,
              "a LengthPercentage is a plain value: its expression is a handle, not an owner");

// One step of a bounded length's expression, in postfix order: a term
// pushes a linear length (its own expression none); a sum adds the two
// values on top; a scale multiplies the top by `factor`; minimum and
// maximum replace the top `operands` values by the least or the greatest;
// clamp replaces the top three (lower bound, preferred, upper bound) by
// CSS's max(lower, min(preferred, upper)).
enum class LengthExpressionOperation : std::uint8_t { term, sum, scale, minimum, maximum, clamp };

struct GUI_FORMS_API LengthExpressionNode final {
    LengthExpressionOperation operation{LengthExpressionOperation::term};
    // minimum and maximum: the operand count, 1 to
    // maximum_length_expression_nodes.
    std::uint8_t operands{};
    // scale: the factor.
    double factor{};
    // term: the linear length.
    LengthPercentage term{};
};

// The most nodes one bounded length holds; the reader refuses a longer
// expression (E403), so the evaluation stack is a fixed array.
inline constexpr std::size_t maximum_length_expression_nodes = 16U;

// A bounded length's expression: `count` live nodes of the fixed array, in
// postfix order, leaving exactly one value. Made by the layout style reader
// into its holder's LengthExpressions, and never changed after.
struct GUI_FORMS_API LengthExpression final {
    std::array<LengthExpressionNode, maximum_length_expression_nodes> nodes{};
    std::uint8_t count{};
};

// The most expressions one holder's LengthExpressions holds (the owned
// handle's 16 position bits); the reader refuses a style past it (E403).
inline constexpr std::size_t maximum_owned_length_expressions = 65'535U;

// The bounded-length expressions a holder owns (owner ruling R-118): the
// layout style the reader filled, and each holder its values are kept in
// (FlexItemLayout, BlockFlowItemLayout, GridItemLayout, a panel's own
// style), which takes the set its values came with and replaces it whole
// on every write. Immutable once the reader has made it, and carried by
// value: a copy shares the same storage (a reference count, 16 bytes,
// nothing allocated), and the storage goes with its last holder. A
// default set is empty and allocates nothing. Equality is by content, so a
// holder whose values compare equal by handle compares its expressions
// too.
class GUI_FORMS_API LengthExpressions final {
public:
    // The expression an owned `handle` names; null for none, a shared
    // handle, or a position this set does not hold.
    [[nodiscard]] const LengthExpression* find(LengthExpressionHandle handle) const noexcept;
    [[nodiscard]] std::size_t count() const noexcept;
    [[nodiscard]] bool empty() const noexcept { return count() == 0U; }
    // Whether `value` resolves exactly against this set: a linear value, a
    // shared one the process table holds, or an owned one this set holds.
    // A holder refuses a write of a value for which this is false.
    [[nodiscard]] bool holds(const LengthPercentage& value) const noexcept;

    friend GUI_FORMS_API bool operator==(const LengthExpressions& left, const LengthExpressions& right) noexcept;

private:
    friend class detail::LengthExpressionBuilder;
    std::shared_ptr<const detail::LengthExpressionBlock> block_{};
};

// Value equality: the linear parts, and the expressions: two absent ones
// are equal, two shared ones compare node by node, two owned ones by
// handle (their holders compare their LengthExpressions), and an owned one
// never equals a shared one.
[[nodiscard]] GUI_FORMS_API bool operator==(const LengthPercentage& left, const LengthPercentage& right) noexcept;
// Bit-equal fields (same_representation.hpp): a compare-and-skip test.
[[nodiscard]] GUI_FORMS_API bool same_representation(const LengthPercentage& left,
                                                     const LengthPercentage& right) noexcept;

// Whether `value` is physical: a nonzero `dpx` (gui-study item 25).
[[nodiscard]] constexpr bool physical_length(const LengthPercentage& value) noexcept { return value.dpx != 0.0; }
// The most device pixels one physical length holds, as the readers admit it.
inline constexpr double maximum_physical_length = 64.0;
// Whether `count` is a physical length the readers admit: a whole number
// from 1 to maximum_physical_length.
[[nodiscard]] GUI_FORMS_API bool admitted_physical_length(double count) noexcept;

// The relative units `value` uses, its expression's terms included.
[[nodiscard]] GUI_FORMS_API FontUnitUse font_units(const LengthPercentage& value) noexcept;
// Adds the units `value` uses to `use`.
GUI_FORMS_API void add_font_units(FontUnitUse& use, const LengthPercentage& value) noexcept;
// Whether `value` reads its percentage basis: a percent coefficient, in
// its linear part or a term. A value that does not is definite against an
// indefinite basis.
[[nodiscard]] GUI_FORMS_API bool depends_on_percent(const LengthPercentage& value) noexcept;
// Whether every coefficient, and every expression term and factor, is
// finite.
[[nodiscard]] GUI_FORMS_API bool finite_length(const LengthPercentage& value) noexcept;
// Whether the linear coefficients are nonnegative: what a gap, a padding or
// a size admits as written. An expression may still resolve below zero;
// its user clamps the resolved value, as CSS does.
[[nodiscard]] GUI_FORMS_API bool nonnegative_length(const LengthPercentage& value) noexcept;
// The value in logical units against `percent_basis` (the extent the
// property's percentage is of; pass zero when it is indefinite) and the
// element's font basis. An expression is evaluated on a fixed stack of
// maximum_length_expression_nodes doubles, allocating nothing.
[[nodiscard]] GUI_FORMS_API double resolve_length(const LengthPercentage& value, double percent_basis,
                                                  const FontRelativeBasis& font) noexcept;
// `value`, handed out of its holder `owner`, made to resolve on its own: an
// owned expression is interned into the process's table and the handle made
// shared. The table is bounded (65,536 distinct expressions, never given
// back), so this is for a value that leaves its holder, never for a value
// written again and again. False, `value` unchanged, when the table is full
// or the allocator refuses; true at once for a linear or shared value.
[[nodiscard]] GUI_FORMS_API bool share_length(LengthPercentage& value, const LengthExpressions& owner) noexcept;
// `value`, held by `source`, moved into the holder whose set is
// `destination`: its expression is copied into `destination` (a new set,
// the earlier values keeping their positions; an equal expression already
// there is reused) and its handle made the one there. This is the typed
// transfer between holders: copy an item layout's bounded value into
// another item layout with it, the destination layout's `expressions` as
// `destination`. False, both unchanged, when `source` does not hold the
// value, the set is full (maximum_owned_length_expressions) or the
// allocator refuses; true at once for a linear or shared value, or one
// `destination` already holds.
[[nodiscard]] GUI_FORMS_API bool adopt_length(LengthPercentage& value, const LengthExpressions& source,
                                              LengthExpressions& destination) noexcept;

// `width`, `height`, their minimums and maximums, and `flex-basis`.
enum class SizeKind : std::uint8_t {
    // `auto`: for a minimum, the automatic minimum size (CSS Flexbox 4.5).
    automatic,
    // `none`, a maximum only.
    none,
    length_percentage,
    min_content,
    max_content,
    // `fit-content(<length-percentage>)`.
    fit_content,
    // `content`, `flex-basis` only.
    content,
};

struct GUI_FORMS_API SizeValue final {
    SizeKind kind{SizeKind::automatic};
    // Read for length_percentage and fit_content.
    LengthPercentage value{};

    friend bool operator==(const SizeValue& left, const SizeValue& right) noexcept {
        return left.kind == right.kind && left.value == right.value;
    }
};

// A margin or an inset: `auto` or a length-percentage, which may be negative.
struct GUI_FORMS_API AutoLengthPercentage final {
    bool automatic{};
    LengthPercentage value{};

    friend bool operator==(const AutoLengthPercentage& left, const AutoLengthPercentage& right) noexcept {
        return left.automatic == right.automatic && left.value == right.value;
    }
};

// Top, right, bottom and left, CSS's shorthand order.
template <typename Value> struct BoxSides final {
    Value top{};
    Value right{};
    Value bottom{};
    Value left{};

    friend bool operator==(const BoxSides& left_sides, const BoxSides& right_sides) noexcept {
        return left_sides.top == right_sides.top && left_sides.right == right_sides.right &&
               left_sides.bottom == right_sides.bottom && left_sides.left == right_sides.left;
    }
};

// The inline-axis sides of a box as logical properties wrote them
// (`margin-inline-start`, `inset-inline-end`, ...; layout study, stage B):
// inline-start and inline-end, which a container maps onto left and right
// by its effective direction when it lays out, never at the write
// (physical_sides). The block axis needs none: with horizontal-tb the only
// writing mode, block-start is top and block-end bottom, so those
// properties are read as top and bottom. As in CSS's cascade, the side
// written last wins: for each logical side and each physical side it can
// map onto, whether the logical one was written after it (a side never
// written counts as first).
template <typename Value> struct InlineSides final {
    Value start{};
    Value end{};
    bool start_written{};
    bool end_written{};
    bool start_after_left{};
    bool start_after_right{};
    bool end_after_left{};
    bool end_after_right{};

    friend bool operator==(const InlineSides& left_sides, const InlineSides& right_sides) noexcept {
        return left_sides.start == right_sides.start && left_sides.end == right_sides.end &&
               left_sides.start_written == right_sides.start_written &&
               left_sides.end_written == right_sides.end_written &&
               left_sides.start_after_left == right_sides.start_after_left &&
               left_sides.start_after_right == right_sides.start_after_right &&
               left_sides.end_after_left == right_sides.end_after_left &&
               left_sides.end_after_right == right_sides.end_after_right;
    }
};

// `sides` with the logical inline sides mapped on for `direction`: left to
// right, inline-start is left and inline-end right; right to left the
// reverse. A logical side replaces the physical one only where it was
// written after it.
template <typename Value>
[[nodiscard]] BoxSides<Value> physical_sides(const BoxSides<Value>& sides, const InlineSides<Value>& logical,
                                             LayoutDirection direction) {
    BoxSides<Value> used = sides;
    const bool right_to_left = direction == LayoutDirection::right_to_left;
    const bool left_from_start = !right_to_left && logical.start_written && logical.start_after_left;
    const bool left_from_end = right_to_left && logical.end_written && logical.end_after_left;
    const bool right_from_end = !right_to_left && logical.end_written && logical.end_after_right;
    const bool right_from_start = right_to_left && logical.start_written && logical.start_after_right;
    if (left_from_start) {
        used.left = logical.start;
    } else if (left_from_end) {
        used.left = logical.end;
    }
    if (right_from_end) {
        used.right = logical.end;
    } else if (right_from_start) {
        used.right = logical.start;
    }
    return used;
}

// `display`. inline_flex and inline_grid (layout study, stage A) are admitted
// only in a BlockPanel item style, on a FlexPanel and a GridPanel child
// (Control::inline_display); contents (stage B) only in a FlexPanel and a
// GridPanel item style, on a FlexPanel, GridPanel or BlockPanel child
// (Control::admits_contents_display). New values come last so the earlier
// ones keep their numbers.
enum class DisplayKind : std::uint8_t {
    block,
    inline_level,
    inline_block,
    flex,
    grid,
    none,
    inline_flex,
    inline_grid,
    contents,
};

enum class PositionKind : std::uint8_t { static_position, relative, absolute };

// The keywords of every alignment property. Each property admits its own
// subset (the reader refuses the rest): justify-content and align-content
// the content distribution, align-items and justify-items the item
// alignment, align-self and justify-self those plus `auto`.
enum class LayoutAlignment : std::uint8_t {
    automatic,
    normal,
    stretch,
    start,
    end,
    flex_start,
    flex_end,
    center,
    baseline,
    space_between,
    space_around,
    space_evenly,
};

enum class FlexDirection : std::uint8_t { row, row_reverse, column, column_reverse };
enum class FlexWrap : std::uint8_t { nowrap, wrap, wrap_reverse, balance, balance_reverse };

[[nodiscard]] constexpr bool balances_lines(FlexWrap wrap) noexcept {
    return wrap == FlexWrap::balance || wrap == FlexWrap::balance_reverse;
}

[[nodiscard]] constexpr bool reverses_lines(FlexWrap wrap) noexcept {
    return wrap == FlexWrap::wrap_reverse || wrap == FlexWrap::balance_reverse;
}

// Flex factors and grid fractions are unitless and never added to lengths.
class GUI_FORMS_API FlexFactor final {
public:
    explicit constexpr FlexFactor(double value = 0.0) noexcept : value_(value) {}
    [[nodiscard]] constexpr double value() const noexcept { return value_; }
    friend constexpr bool operator==(const FlexFactor& left, const FlexFactor& right) noexcept {
        return left.value_ == right.value_;
    }

private:
    double value_{};
};

class GUI_FORMS_API FractionFactor final {
public:
    explicit constexpr FractionFactor(double value = 0.0) noexcept : value_(value) {}
    [[nodiscard]] constexpr double value() const noexcept { return value_; }
    friend constexpr bool operator==(const FractionFactor& left, const FractionFactor& right) noexcept {
        return left.value_ == right.value_;
    }

private:
    double value_{};
};

// CSS Box Alignment's six properties, shared by flex and grid containers
// and their items.
struct GUI_FORMS_API BoxAlignment final {
    LayoutAlignment justify_content{LayoutAlignment::normal};
    LayoutAlignment align_content{LayoutAlignment::normal};
    LayoutAlignment justify_items{LayoutAlignment::normal};
    LayoutAlignment align_items{LayoutAlignment::normal};
    LayoutAlignment justify_self{LayoutAlignment::automatic};
    LayoutAlignment align_self{LayoutAlignment::automatic};

    friend constexpr bool operator==(const BoxAlignment& left, const BoxAlignment& right) noexcept {
        return left.justify_content == right.justify_content &&
               left.align_content == right.align_content && left.justify_items == right.justify_items &&
               left.align_items == right.align_items && left.justify_self == right.justify_self &&
               left.align_self == right.align_self;
    }
};

struct GUI_FORMS_API FlexContainerStyle final {
    FlexDirection direction{FlexDirection::row};
    FlexWrap wrap{FlexWrap::nowrap};

    friend constexpr bool operator==(const FlexContainerStyle& left,
                                     const FlexContainerStyle& right) noexcept {
        return left.direction == right.direction && left.wrap == right.wrap;
    }
};

struct GUI_FORMS_API FlexItemStyle final {
    FlexFactor grow{0.0};
    FlexFactor shrink{1.0};
    SizeValue basis{};
    std::int32_t order{};

    friend bool operator==(const FlexItemStyle& left, const FlexItemStyle& right) noexcept {
        return left.grow == right.grow && left.shrink == right.shrink && left.basis == right.basis &&
               left.order == right.order;
    }
};

// One end of a grid track's size: a length-percentage, a fraction (`fr`,
// a maximum only), or a content keyword.
enum class TrackBreadthKind : std::uint8_t { length_percentage, fraction, min_content, max_content, automatic };

struct GUI_FORMS_API TrackBreadth final {
    TrackBreadthKind kind{TrackBreadthKind::automatic};
    LengthPercentage length{};
    FractionFactor fraction{};

    friend bool operator==(const TrackBreadth& left, const TrackBreadth& right) noexcept {
        return left.kind == right.kind && left.length == right.length && left.fraction == right.fraction;
    }
};

// A track size: one breadth (both ends equal, except that a lone `<n>fr` is
// CSS's `minmax(auto, <n>fr)`), `minmax(minimum, maximum)`, or
// `fit-content(<length-percentage>)`, whose limit is `fit_content_limit`
// with minimum `auto` and maximum `max-content`.
struct GUI_FORMS_API GridTrackSize final {
    TrackBreadth minimum{};
    TrackBreadth maximum{};
    bool fit_content{};
    LengthPercentage fit_content_limit{};

    friend bool operator==(const GridTrackSize& left, const GridTrackSize& right) noexcept {
        return left.minimum == right.minimum && left.maximum == right.maximum &&
               left.fit_content == right.fit_content && left.fit_content_limit == right.fit_content_limit;
    }
};

enum class AutoRepeatKind : std::uint8_t { none, auto_fill, auto_fit };

// The most tracks one grid-template-columns or -rows value may expand to,
// `repeat()` counted, and the most sizes one grid-auto-columns or -rows
// value may list (PLAN section 5).
inline constexpr std::size_t maximum_grid_tracks = 10'000U;

// One name a track list gives a line (`[label-start]`; layout study,
// stage B). `line` counts the lines of the written list from zero, with
// `repeat(<n>, ...)` expanded and an automatic repeat counted as no
// tracks; the line at auto_repeat_index is the one before the automatic
// repeat unless `after_auto_repeat`, which follows its tracks. Names inside
// an automatic repeat are refused when read (E405).
struct GUI_FORMS_API GridLineName final {
    std::string name{};
    std::uint32_t line{};
    bool after_auto_repeat{};

    friend bool operator==(const GridLineName& left, const GridLineName& right) {
        return left.name == right.name && left.line == right.line &&
               left.after_auto_repeat == right.after_auto_repeat;
    }
};

// The most names one track list may give its lines.
inline constexpr std::size_t maximum_grid_line_names = 1'024U;

// A grid-template-columns or -rows value. `repeat(<n>, ...)` is expanded
// into `tracks` when read; the one `repeat(auto-fill | auto-fit, ...)` a list
// may hold is kept apart, to be repeated against the container's size, and
// is inserted before `tracks[auto_repeat_index]`. `line_names` are the
// names written in brackets, in the order written.
struct GUI_FORMS_API GridTrackList final {
    std::vector<GridTrackSize> tracks{};
    AutoRepeatKind auto_repeat{AutoRepeatKind::none};
    std::uint32_t auto_repeat_index{};
    std::vector<GridTrackSize> auto_repeat_tracks{};
    std::vector<GridLineName> line_names{};

    friend bool operator==(const GridTrackList& left, const GridTrackList& right) noexcept {
        return left.tracks == right.tracks && left.auto_repeat == right.auto_repeat &&
               left.auto_repeat_index == right.auto_repeat_index &&
               left.auto_repeat_tracks == right.auto_repeat_tracks && left.line_names == right.line_names;
    }
};

// One named area of grid-template-areas, as zero-based half-open line
// ranges of the template's cells.
struct GUI_FORMS_API GridNamedArea final {
    std::string name{};
    std::uint32_t row_start{};
    std::uint32_t row_end{};
    std::uint32_t column_start{};
    std::uint32_t column_end{};

    friend bool operator==(const GridNamedArea& left, const GridNamedArea& right) {
        return left.name == right.name && left.row_start == right.row_start &&
               left.row_end == right.row_end && left.column_start == right.column_start &&
               left.column_end == right.column_end;
    }
};

// grid-template-areas: its dimensions in cells and its areas in the order
// their first cells are written. Zero rows is `none`.
struct GUI_FORMS_API GridTemplateAreas final {
    std::uint32_t rows{};
    std::uint32_t columns{};
    std::vector<GridNamedArea> areas{};

    friend bool operator==(const GridTemplateAreas& left, const GridTemplateAreas& right) {
        return left.rows == right.rows && left.columns == right.columns && left.areas == right.areas;
    }
};

enum class GridAutoFlow : std::uint8_t { row, column, row_dense, column_dense };

struct GUI_FORMS_API GridContainerStyle final {
    GridTrackList template_columns{};
    GridTrackList template_rows{};
    GridTemplateAreas template_areas{};
    GridAutoFlow auto_flow{GridAutoFlow::row};
    // grid-auto-columns and grid-auto-rows; CSS's initial value is one `auto`.
    std::vector<GridTrackSize> auto_columns{GridTrackSize{}};
    std::vector<GridTrackSize> auto_rows{GridTrackSize{}};

    friend bool operator==(const GridContainerStyle& left, const GridContainerStyle& right) {
        return left.template_columns == right.template_columns &&
               left.template_rows == right.template_rows && left.template_areas == right.template_areas &&
               left.auto_flow == right.auto_flow && left.auto_columns == right.auto_columns &&
               left.auto_rows == right.auto_rows;
    }
};

// One grid line reference: `auto`, a line number (one-based, negative from
// the end, never zero), `span <n>`, a single name (`area`: a named area's
// edge, else the `<name>-start` or `<name>-end` line, else the first line
// of that name), or `named`: the `number`th line named `area` (`<name>
// <n>`, negative counting from the end; layout study, stage B).
enum class GridLineKind : std::uint8_t { automatic, line, span, area, named };

struct GUI_FORMS_API GridLine final {
    GridLineKind kind{GridLineKind::automatic};
    std::int32_t number{};
    // The name, for `area` and `named`.
    std::string area{};

    friend bool operator==(const GridLine& left, const GridLine& right) {
        return left.kind == right.kind && left.number == right.number && left.area == right.area;
    }
};

struct GUI_FORMS_API GridItemStyle final {
    GridLine column_start{};
    GridLine column_end{};
    GridLine row_start{};
    GridLine row_end{};

    friend bool operator==(const GridItemStyle& left, const GridItemStyle& right) {
        return left.column_start == right.column_start && left.column_end == right.column_end &&
               left.row_start == right.row_start && left.row_end == right.row_end;
    }
};

enum class TextAlignment : std::uint8_t { start, end, left, right, center };
enum class InlineVerticalAlignment : std::uint8_t { baseline, middle, top, bottom };

struct GUI_FORMS_API LayoutStyle final {
    DisplayKind display{DisplayKind::inline_level};
    PositionKind position{PositionKind::static_position};
    BoxSides<AutoLengthPercentage> inset{
        AutoLengthPercentage{true, {}}, AutoLengthPercentage{true, {}},
        AutoLengthPercentage{true, {}}, AutoLengthPercentage{true, {}}};
    SizeValue width{};
    SizeValue height{};
    SizeValue min_width{};
    SizeValue min_height{};
    SizeValue max_width{SizeKind::none, {}};
    SizeValue max_height{SizeKind::none, {}};
    BoxSides<AutoLengthPercentage> margin{};
    BoxSides<LengthPercentage> padding{};
    // The inline-axis sides logical properties wrote (InlineSides): the
    // inset's, the margin's and the padding's.
    InlineSides<AutoLengthPercentage> inset_inline{};
    InlineSides<AutoLengthPercentage> margin_inline{};
    InlineSides<LengthPercentage> padding_inline{};
    // `aspect-ratio`: width over height, zero for `auto` (stage B).
    double aspect_ratio{};
    // row-gap and column-gap; `normal` is zero. Literal in the form: a
    // theme sets no length (owner ruling, 2026-12-13).
    LengthPercentage row_gap{};
    LengthPercentage column_gap{};
    BoxAlignment alignment{};
    FlexContainerStyle flex{};
    FlexItemStyle flex_item{};
    GridContainerStyle grid{};
    GridItemStyle grid_item{};
    TextAlignment text_align{TextAlignment::start};
    InlineVerticalAlignment vertical_align{InlineVerticalAlignment::baseline};
    // The expressions of this style's bounded lengths (LengthExpressions):
    // what the reader made while it read the style, from those of the style
    // it read over. A holder taking this style's values takes these too.
    LengthExpressions expressions{};

    friend bool operator==(const LayoutStyle& left, const LayoutStyle& right) {
        return left.display == right.display && left.position == right.position &&
               left.inset == right.inset && left.width == right.width && left.height == right.height &&
               left.min_width == right.min_width && left.min_height == right.min_height &&
               left.max_width == right.max_width && left.max_height == right.max_height &&
               left.margin == right.margin && left.padding == right.padding &&
               left.inset_inline == right.inset_inline && left.margin_inline == right.margin_inline &&
               left.padding_inline == right.padding_inline && left.aspect_ratio == right.aspect_ratio &&
               left.row_gap == right.row_gap && left.column_gap == right.column_gap &&
               left.alignment == right.alignment && left.flex == right.flex &&
               left.flex_item == right.flex_item && left.grid == right.grid &&
               left.grid_item == right.grid_item && left.text_align == right.text_align &&
               left.vertical_align == right.vertical_align && left.expressions == right.expressions;
    }
};

} // namespace gui_forms
