// The layout style reader (stage L, phase L2; PLAN sections 2.2 to 2.5).
// One pass over the declarations of an inline style:
// - the declaration scanner walks the tokens once, splitting declarations at
//   top-level semicolons and matching brackets on a fixed stack of
//   maximum_nesting_depth entries, so each value arrives as a list of its
//   significant tokens with each opener's closer already known;
// - the property readers then consume one value each, left to right, into
//   the scratch style. Only calc(), min(), max() and clamp() nest, and
//   their readers recurse at most maximum_nesting_depth deep, the depth the
//   scanner admits.

#include "../../collections/array.hpp"
#include <stxlib/inline_vector.hpp>
#include "layout_style_reader.hpp"
#include "../style/length_expression_table.hpp"

#include "../../failure/proven_calls.hpp"
#include "../../theme_language/syntax_tree/theme_syntax_tree.hpp"

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/layout/spacing/spacing.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <utility>

// Identical bits on every host need the same operations in the same order:
// no fused multiply-add in calc() (as theme_value.cpp).
// Off in every build, whatever GUI_FORMS_REFERENCE_ARITHMETIC says
// (CMakeLists.txt, "Floating-point contraction").
#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace gui_forms::layout_style {

namespace {

using theme_language::ByteOffset;
using theme_language::DiagnosticCode;
using theme_language::SourcePositionCursor;
using theme_language::ThemeDiagnostic;
using theme_language::ThemeDiagnosticList;
using theme_language::ThemeNumber;
using theme_language::ThemeSource;
using theme_language::Token;
using theme_language::TokenKind;
using theme_language::clipped_theme_detail;
using theme_language::equals_ascii_folded;

// -- properties -----------------------------------------------------------------

enum class PropertyId : std::uint8_t {
    display,
    position,
    inset,
    top,
    right,
    bottom,
    left,
    width,
    height,
    min_width,
    min_height,
    max_width,
    max_height,
    margin,
    margin_top,
    margin_right,
    margin_bottom,
    margin_left,
    padding,
    padding_top,
    padding_right,
    padding_bottom,
    padding_left,
    box_sizing,
    gap,
    row_gap,
    column_gap,
    place_content,
    flex_direction,
    flex_wrap,
    flex_flow,
    flex,
    flex_grow,
    flex_shrink,
    flex_basis,
    order,
    justify_content,
    align_content,
    justify_items,
    align_items,
    justify_self,
    align_self,
    place_items,
    place_self,
    grid_template_columns,
    grid_template_rows,
    grid_template_areas,
    grid_auto_flow,
    grid_auto_columns,
    grid_auto_rows,
    grid_column,
    grid_row,
    grid_area,
    grid_column_start,
    grid_column_end,
    grid_row_start,
    grid_row_end,
    text_align,
    vertical_align,
    // Stage B: aspect-ratio and the logical properties.
    aspect_ratio,
    inline_size,
    block_size,
    min_inline_size,
    min_block_size,
    max_inline_size,
    max_block_size,
    inset_inline,
    inset_block,
    inset_inline_start,
    inset_inline_end,
    inset_block_start,
    inset_block_end,
    margin_inline,
    margin_block,
    margin_inline_start,
    margin_inline_end,
    margin_block_start,
    margin_block_end,
    padding_inline,
    padding_block,
    padding_inline_start,
    padding_inline_end,
    padding_block_start,
    padding_block_end,
};

struct PropertyEntry final {
    std::string_view name{};
    PropertyId id{PropertyId::display};
};

inline constexpr std::size_t admitted_property_count = 84U;

constexpr stx::Array<PropertyEntry, admitted_property_count> admitted_properties{{
    {"display", PropertyId::display},
    {"position", PropertyId::position},
    {"inset", PropertyId::inset},
    {"top", PropertyId::top},
    {"right", PropertyId::right},
    {"bottom", PropertyId::bottom},
    {"left", PropertyId::left},
    {"width", PropertyId::width},
    {"height", PropertyId::height},
    {"min-width", PropertyId::min_width},
    {"min-height", PropertyId::min_height},
    {"max-width", PropertyId::max_width},
    {"max-height", PropertyId::max_height},
    {"margin", PropertyId::margin},
    {"margin-top", PropertyId::margin_top},
    {"margin-right", PropertyId::margin_right},
    {"margin-bottom", PropertyId::margin_bottom},
    {"margin-left", PropertyId::margin_left},
    {"padding", PropertyId::padding},
    {"padding-top", PropertyId::padding_top},
    {"padding-right", PropertyId::padding_right},
    {"padding-bottom", PropertyId::padding_bottom},
    {"padding-left", PropertyId::padding_left},
    {"box-sizing", PropertyId::box_sizing},
    {"gap", PropertyId::gap},
    {"row-gap", PropertyId::row_gap},
    {"column-gap", PropertyId::column_gap},
    {"place-content", PropertyId::place_content},
    {"flex-direction", PropertyId::flex_direction},
    {"flex-wrap", PropertyId::flex_wrap},
    {"flex-flow", PropertyId::flex_flow},
    {"flex", PropertyId::flex},
    {"flex-grow", PropertyId::flex_grow},
    {"flex-shrink", PropertyId::flex_shrink},
    {"flex-basis", PropertyId::flex_basis},
    {"order", PropertyId::order},
    {"justify-content", PropertyId::justify_content},
    {"align-content", PropertyId::align_content},
    {"justify-items", PropertyId::justify_items},
    {"align-items", PropertyId::align_items},
    {"justify-self", PropertyId::justify_self},
    {"align-self", PropertyId::align_self},
    {"place-items", PropertyId::place_items},
    {"place-self", PropertyId::place_self},
    {"grid-template-columns", PropertyId::grid_template_columns},
    {"grid-template-rows", PropertyId::grid_template_rows},
    {"grid-template-areas", PropertyId::grid_template_areas},
    {"grid-auto-flow", PropertyId::grid_auto_flow},
    {"grid-auto-columns", PropertyId::grid_auto_columns},
    {"grid-auto-rows", PropertyId::grid_auto_rows},
    {"grid-column", PropertyId::grid_column},
    {"grid-row", PropertyId::grid_row},
    {"grid-area", PropertyId::grid_area},
    {"grid-column-start", PropertyId::grid_column_start},
    {"grid-column-end", PropertyId::grid_column_end},
    {"grid-row-start", PropertyId::grid_row_start},
    {"grid-row-end", PropertyId::grid_row_end},
    {"text-align", PropertyId::text_align},
    {"vertical-align", PropertyId::vertical_align},
    {"aspect-ratio", PropertyId::aspect_ratio},
    {"inline-size", PropertyId::inline_size},
    {"block-size", PropertyId::block_size},
    {"min-inline-size", PropertyId::min_inline_size},
    {"min-block-size", PropertyId::min_block_size},
    {"max-inline-size", PropertyId::max_inline_size},
    {"max-block-size", PropertyId::max_block_size},
    {"inset-inline", PropertyId::inset_inline},
    {"inset-block", PropertyId::inset_block},
    {"inset-inline-start", PropertyId::inset_inline_start},
    {"inset-inline-end", PropertyId::inset_inline_end},
    {"inset-block-start", PropertyId::inset_block_start},
    {"inset-block-end", PropertyId::inset_block_end},
    {"margin-inline", PropertyId::margin_inline},
    {"margin-block", PropertyId::margin_block},
    {"margin-inline-start", PropertyId::margin_inline_start},
    {"margin-inline-end", PropertyId::margin_inline_end},
    {"margin-block-start", PropertyId::margin_block_start},
    {"margin-block-end", PropertyId::margin_block_end},
    {"padding-inline", PropertyId::padding_inline},
    {"padding-block", PropertyId::padding_block},
    {"padding-inline-start", PropertyId::padding_inline_start},
    {"padding-inline-end", PropertyId::padding_inline_end},
    {"padding-block-start", PropertyId::padding_block_start},
    {"padding-block-end", PropertyId::padding_block_end},
}};

// The array's count is written out, so a missing entry would be an empty
// name at the end.
static_assert(!admitted_properties.at<admitted_property_count - 1U>().name.empty());

// CSS layout properties L leaves out (PLAN sections 2.2 to 2.5): each drops
// its declaration with W107 rather than W101, so an author sees that the
// name is known and not admitted.
constexpr stx::Array<std::string_view, 25U> left_out_properties{{
    "float",
    "clear",
    "grid",
    "grid-template",
    "grid-gap",
    "grid-row-gap",
    "grid-column-gap",
    "writing-mode",
    "direction",
    "columns",
    "column-count",
    "column-width",
    "column-span",
    "column-fill",
    "contain",
    "container",
    "container-type",
    "container-name",
    "z-index",
    "visibility",
    "overflow",
    "overflow-x",
    "overflow-y",
    "white-space",
    "justify-tracks",
}};

static_assert(!left_out_properties.back().empty());

// -- keywords -------------------------------------------------------------------

template <typename Value> struct KeywordEntry final {
    std::string_view name{};
    Value value{};
};

constexpr stx::Array<KeywordEntry<DisplayKind>, 9U> display_keywords{{
    {"block", DisplayKind::block},
    {"inline", DisplayKind::inline_level},
    {"inline-block", DisplayKind::inline_block},
    {"flex", DisplayKind::flex},
    {"grid", DisplayKind::grid},
    {"none", DisplayKind::none},
    {"inline-flex", DisplayKind::inline_flex},
    {"inline-grid", DisplayKind::inline_grid},
    {"contents", DisplayKind::contents},
}};

constexpr stx::Array<std::string_view, 16U> display_left_out{{
    "flow",
    "flow-root",
    "list-item",
    "run-in",
    "ruby",
    "table",
    "inline-table",
    "table-row",
    "table-cell",
    "table-column",
    "table-caption",
    "table-row-group",
    "table-header-group",
    "table-footer-group",
    "table-column-group",
    "math",
}};

constexpr stx::Array<KeywordEntry<PositionKind>, 3U> position_keywords{{
    {"static", PositionKind::static_position},
    {"relative", PositionKind::relative},
    {"absolute", PositionKind::absolute},
}};

constexpr stx::Array<std::string_view, 2U> position_left_out{{"fixed", "sticky"}};

constexpr stx::Array<KeywordEntry<FlexDirection>, 4U> flex_direction_keywords{{
    {"row", FlexDirection::row},
    {"row-reverse", FlexDirection::row_reverse},
    {"column", FlexDirection::column},
    {"column-reverse", FlexDirection::column_reverse},
}};

constexpr stx::Array<KeywordEntry<FlexWrap>, 3U> flex_wrap_keywords{{
    {"nowrap", FlexWrap::nowrap},
    {"wrap", FlexWrap::wrap},
    {"wrap-reverse", FlexWrap::wrap_reverse},
}};

// justify-content and align-content: CSS's content distribution and
// position values, `left` and `right` and the overflow and baseline forms
// left out.
constexpr stx::Array<KeywordEntry<LayoutAlignment>, 10U> content_alignment_keywords{{
    {"normal", LayoutAlignment::normal},
    {"stretch", LayoutAlignment::stretch},
    {"start", LayoutAlignment::start},
    {"end", LayoutAlignment::end},
    {"flex-start", LayoutAlignment::flex_start},
    {"flex-end", LayoutAlignment::flex_end},
    {"center", LayoutAlignment::center},
    {"space-between", LayoutAlignment::space_between},
    {"space-around", LayoutAlignment::space_around},
    {"space-evenly", LayoutAlignment::space_evenly},
}};

constexpr stx::Array<std::string_view, 4U> justify_content_left_out{{"left", "right", "safe", "unsafe"}};
constexpr stx::Array<std::string_view, 5U> align_content_left_out{{"baseline", "first", "last", "safe", "unsafe"}};

// align-items and justify-items; align-self and justify-self add `auto`.
constexpr stx::Array<KeywordEntry<LayoutAlignment>, 8U> item_alignment_keywords{{
    {"normal", LayoutAlignment::normal},
    {"stretch", LayoutAlignment::stretch},
    {"start", LayoutAlignment::start},
    {"end", LayoutAlignment::end},
    {"flex-start", LayoutAlignment::flex_start},
    {"flex-end", LayoutAlignment::flex_end},
    {"center", LayoutAlignment::center},
    {"baseline", LayoutAlignment::baseline},
}};

constexpr stx::Array<KeywordEntry<LayoutAlignment>, 9U> self_alignment_keywords{{
    {"auto", LayoutAlignment::automatic},
    {"normal", LayoutAlignment::normal},
    {"stretch", LayoutAlignment::stretch},
    {"start", LayoutAlignment::start},
    {"end", LayoutAlignment::end},
    {"flex-start", LayoutAlignment::flex_start},
    {"flex-end", LayoutAlignment::flex_end},
    {"center", LayoutAlignment::center},
    {"baseline", LayoutAlignment::baseline},
}};

constexpr stx::Array<std::string_view, 7U> align_item_left_out{
    {"self-start", "self-end", "first", "last", "safe", "unsafe", "anchor-center"}};
constexpr stx::Array<std::string_view, 10U> justify_items_left_out{
    {"self-start", "self-end", "first", "last", "safe", "unsafe", "anchor-center", "left", "right", "legacy"}};
constexpr stx::Array<std::string_view, 9U> justify_self_left_out{
    {"self-start", "self-end", "first", "last", "safe", "unsafe", "anchor-center", "left", "right"}};

// Every alignment value's name, for the serializer.
constexpr stx::Array<KeywordEntry<LayoutAlignment>, 12U> alignment_names{{
    {"auto", LayoutAlignment::automatic},
    {"normal", LayoutAlignment::normal},
    {"stretch", LayoutAlignment::stretch},
    {"start", LayoutAlignment::start},
    {"end", LayoutAlignment::end},
    {"flex-start", LayoutAlignment::flex_start},
    {"flex-end", LayoutAlignment::flex_end},
    {"center", LayoutAlignment::center},
    {"baseline", LayoutAlignment::baseline},
    {"space-between", LayoutAlignment::space_between},
    {"space-around", LayoutAlignment::space_around},
    {"space-evenly", LayoutAlignment::space_evenly},
}};

constexpr stx::Array<KeywordEntry<TextAlignment>, 5U> text_align_keywords{{
    {"start", TextAlignment::start},
    {"end", TextAlignment::end},
    {"left", TextAlignment::left},
    {"right", TextAlignment::right},
    {"center", TextAlignment::center},
}};

constexpr stx::Array<std::string_view, 3U> text_align_left_out{{"justify", "justify-all", "match-parent"}};

constexpr stx::Array<KeywordEntry<InlineVerticalAlignment>, 4U> vertical_align_keywords{{
    {"baseline", InlineVerticalAlignment::baseline},
    {"middle", InlineVerticalAlignment::middle},
    {"top", InlineVerticalAlignment::top},
    {"bottom", InlineVerticalAlignment::bottom},
}};

constexpr stx::Array<std::string_view, 4U> vertical_align_left_out{{"sub", "super", "text-top", "text-bottom"}};

constexpr stx::Array<KeywordEntry<GridAutoFlow>, 4U> grid_auto_flow_names{{
    {"row", GridAutoFlow::row},
    {"column", GridAutoFlow::column},
    {"row dense", GridAutoFlow::row_dense},
    {"column dense", GridAutoFlow::column_dense},
}};

// CSS-wide keywords and the functions L leaves out, refused wherever they
// are written (question 14).
constexpr stx::Array<std::string_view, 5U> global_keywords{{"inherit", "initial", "unset", "revert", "revert-layer"}};
constexpr stx::Array<std::string_view, 3U> refused_functions{{"var", "env", "attr"}};

constexpr std::span<const std::string_view> nothing_left_out{};

// -- the value under reading ------------------------------------------------------

// One declaration's value and where its diagnostics go, borrowed for the
// declaration. Positions are indices into `value_tokens` (significant
// tokens only); `closers[i]` is the index of the bracket closing token i.
struct ValueReader final {
    std::string_view text;
    std::span<const Token> tokens;
    std::span<const ThemeNumber> numbers;
    std::span<const std::uint32_t> value_tokens;
    std::span<const std::uint32_t> closers;
    std::vector<TemplateAreaCell>& template_cells;
    std::string_view file;
    std::string_view property;
    SourcePositionCursor& positions;
    ThemeDiagnosticList& diagnostics;
    // The read's bounded-length expressions (length_expression_table.hpp).
    gui_forms::detail::LengthExpressionBuilder& expressions;
};

std::string_view token_text(std::string_view text GUI_FORMS_LIFETIMEBOUND, const Token& token) noexcept {
    const std::string_view written = text_slice(text, token.offset.value, token.length.value);
    return written;
}

const Token& value_token(const ValueReader& reader, std::size_t index) noexcept {
    const std::uint32_t position = reader.value_tokens[index];
    return reader.tokens[position];
}

std::string_view value_text(const ValueReader& reader GUI_FORMS_LIFETIMEBOUND, std::size_t index) noexcept {
    const std::string_view written = token_text(reader.text, value_token(reader, index));
    return written;
}

// A function token's name, without its `(`.
std::string_view function_name(const ValueReader& reader GUI_FORMS_LIFETIMEBOUND, std::size_t index) noexcept {
    const std::string_view written = value_text(reader, index);
    return text_slice(written, 0U, written.size() - 1U);
}

// A dimension's unit: its text after the number.
std::string_view dimension_unit(const ValueReader& reader GUI_FORMS_LIFETIMEBOUND, std::size_t index) noexcept {
    const Token& token = value_token(reader, index);
    const ThemeNumber& number = reader.numbers[token.number];
    const std::string_view written = token_text(reader.text, token);
    return text_slice(written, number.numeric_length.value);
}

double token_number(const ValueReader& reader, std::size_t index) noexcept {
    const Token& token = value_token(reader, index);
    return reader.numbers[token.number].value;
}

bool token_is_integer(const ValueReader& reader, std::size_t index) noexcept {
    const Token& token = value_token(reader, index);
    return reader.numbers[token.number].integer;
}

bool is_kind(const ValueReader& reader, std::size_t index, std::size_t last, TokenKind kind) noexcept {
    return index < last && value_token(reader, index).kind == kind;
}

bool is_delim(const ValueReader& reader, std::size_t index, std::size_t last, char delim) noexcept {
    if (!is_kind(reader, index, last, TokenKind::delim)) {
        return false;
    }
    const std::string_view written = value_text(reader, index);
    return written.size() == 1U && written[0] == delim;
}

bool is_ident(const ValueReader& reader, std::size_t index, std::size_t last, std::string_view lower_name) noexcept {
    if (!is_kind(reader, index, last, TokenKind::ident)) {
        return false;
    }
    return equals_ascii_folded(value_text(reader, index), lower_name);
}

bool is_function(const ValueReader& reader, std::size_t index, std::size_t last,
                 std::string_view lower_name) noexcept {
    if (!is_kind(reader, index, last, TokenKind::function)) {
        return false;
    }
    return equals_ascii_folded(function_name(reader, index), lower_name);
}

// Whether whitespace or a comment separates value token `index` from the
// one before it: the two are not neighbours in the token buffer.
bool separated_from_previous(const ValueReader& reader, std::size_t index) noexcept {
    if (index == 0U) {
        return true;
    }
    return reader.value_tokens[index] != reader.value_tokens[index - 1U] + 1U;
}

bool contains_folded(std::span<const std::string_view> names, std::string_view written) noexcept {
    for (const std::string_view name : names) {
        if (equals_ascii_folded(written, name)) {
            return true;
        }
    }
    return false;
}

void report(ThemeDiagnosticList& diagnostics, SourcePositionCursor& positions, std::string_view file,
            DiagnosticCode code, ByteOffset offset, std::string_view property, std::string_view detail) {
    ThemeDiagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.file = std::string(file);
    diagnostic.position = positions.locate(offset);
    diagnostic.property = clipped_theme_detail(property);
    diagnostic.detail = clipped_theme_detail(detail);
    diagnostics.add(std::move(diagnostic));
}

// Reports an error at value token `index`, or just after the value when
// `index` is past its end, and returns false for the reader to return.
bool refuse(ValueReader& reader, DiagnosticCode code, std::size_t index, std::string_view detail) {
    ByteOffset offset{};
    if (index < reader.value_tokens.size()) {
        offset = value_token(reader, index).offset;
    } else {
        const Token& final_token = value_token(reader, reader.value_tokens.size() - 1U);
        offset = ByteOffset{final_token.offset.value + final_token.length.value};
    }
    report(reader.diagnostics, reader.positions, reader.file, code, offset, reader.property, detail);
    return false;
}

bool refuse_token(ValueReader& reader, DiagnosticCode code, std::size_t index) {
    const std::string_view detail = index < reader.value_tokens.size() ? value_text(reader, index) : "";
    return refuse(reader, code, index, detail);
}

bool refuse_missing(ValueReader& reader, std::size_t index) {
    return refuse(reader, DiagnosticCode::value_syntax, index, "a value is missing");
}

// -- keywords, numbers and lengths ------------------------------------------------

// Reads one ident from `admitted`. A name in `left_out` is E405; any other
// name is E406; a token that is not a name is E402.
template <typename Value>
bool read_keyword(ValueReader& reader, std::size_t& index, std::size_t last,
                  std::span<const KeywordEntry<Value>> admitted, std::span<const std::string_view> left_out,
                  Value& value) {
    if (index == last) {
        return refuse_missing(reader, index);
    }
    if (!is_kind(reader, index, last, TokenKind::ident)) {
        return refuse_token(reader, DiagnosticCode::value_wrong_kind, index);
    }
    const std::string_view written = value_text(reader, index);
    for (const KeywordEntry<Value>& entry : admitted) {
        if (!equals_ascii_folded(written, entry.name)) {
            continue;
        }
        value = entry.value;
        ++index;
        return true;
    }
    if (contains_folded(left_out, written)) {
        return refuse_token(reader, DiagnosticCode::value_form_not_admitted, index);
    }
    return refuse_token(reader, DiagnosticCode::keyword_unknown, index);
}

// Whether token `index` is a name in `admitted`, without reporting.
template <typename Value>
bool match_keyword(const ValueReader& reader, std::size_t index, std::size_t last,
                   std::span<const KeywordEntry<Value>> admitted, Value& value) noexcept {
    if (!is_kind(reader, index, last, TokenKind::ident)) {
        return false;
    }
    const std::string_view written = value_text(reader, index);
    for (const KeywordEntry<Value>& entry : admitted) {
        if (!equals_ascii_folded(written, entry.name)) {
            continue;
        }
        value = entry.value;
        return true;
    }
    return false;
}

// Refuses a token in a slot for a number or a length that is not one: a
// name is a keyword the property lacks (E406), calc() of a number is left
// out (E405), anything else is the wrong kind (E402).
bool refuse_not_a_quantity(ValueReader& reader, std::size_t index) {
    if (is_kind(reader, index, reader.value_tokens.size(), TokenKind::ident)) {
        return refuse_token(reader, DiagnosticCode::keyword_unknown, index);
    }
    return refuse_token(reader, DiagnosticCode::value_wrong_kind, index);
}

bool read_number(ValueReader& reader, std::size_t& index, std::size_t last, double& value) {
    if (index == last) {
        return refuse_missing(reader, index);
    }
    if (is_function(reader, index, last, "calc")) {
        return refuse(reader, DiagnosticCode::value_form_not_admitted, index, "calc() of a number");
    }
    if (!is_kind(reader, index, last, TokenKind::number)) {
        return refuse_not_a_quantity(reader, index);
    }
    const double number = token_number(reader, index);
    if (number < 0.0) {
        return refuse_token(reader, DiagnosticCode::value_out_of_range, index);
    }
    value = number;
    ++index;
    return true;
}

bool read_integer(ValueReader& reader, std::size_t& index, std::size_t last, std::int32_t& value) {
    if (index == last) {
        return refuse_missing(reader, index);
    }
    if (is_function(reader, index, last, "calc")) {
        return refuse(reader, DiagnosticCode::value_form_not_admitted, index, "calc() of a number");
    }
    if (!is_kind(reader, index, last, TokenKind::number) || !token_is_integer(reader, index)) {
        return refuse_not_a_quantity(reader, index);
    }
    const double number = token_number(reader, index);
    const double lowest = static_cast<double>(std::numeric_limits<std::int32_t>::min());
    const double highest = static_cast<double>(std::numeric_limits<std::int32_t>::max());
    if (number < lowest || number > highest) {
        return refuse_token(reader, DiagnosticCode::value_out_of_range, index);
    }
    value = static_cast<std::int32_t>(number);
    ++index;
    return true;
}

// calc()'s operands: a number, or a length (its linear part and, under
// min(), max() or clamp(), its bounded expression).
struct CalcValue final {
    bool number{};
    double scalar{};
    LengthPercentage value{};
};

bool read_calc_sum(ValueReader& reader, std::size_t& index, std::size_t last, CalcValue& value);

bool finite_calc_value(const CalcValue& value) noexcept {
    return std::isfinite(value.scalar) && finite_length(value.value);
}

// The units a length may be written in, and the component of the linear
// sum each sets: `px`, the font-relative `em`, `rem` and `ch` (layout
// study, stage B), and the physical `dpx` (gui-study item 25), which its
// readers check further (physical_admitted). False for any other unit.
bool read_length_unit(std::string_view unit, double number, LengthPercentage& value) noexcept {
    LengthPercentage read{};
    if (equals_ascii_folded(unit, "px")) {
        read.length = LogicalLength{number};
    } else if (equals_ascii_folded(unit, "dpx")) {
        read.dpx = number;
    } else if (equals_ascii_folded(unit, "em")) {
        read.em = number;
    } else if (equals_ascii_folded(unit, "rem")) {
        read.rem = number;
    } else if (equals_ascii_folded(unit, "ch")) {
        read.ch = number;
    } else {
        return false;
    }
    value = read;
    return true;
}

// A spacing name (gui-study item 22: optical, part, related, group,
// groups, section, region) as the fixed length it stands for, in logical
// pixels: it follows no font. False for any other word.
bool read_spacing_name(const ValueReader& reader, std::size_t index, LengthPercentage& value) noexcept {
    const std::string_view written = value_text(reader, index);
    for (const SpacingName& entry : spacing_names) {
        if (equals_ascii_folded(written, entry.name)) {
            LengthPercentage read{};
            read.length = LogicalLength{entry.length};
            value = read;
            return true;
        }
    }
    return false;
}

bool length_function(const ValueReader& reader, std::size_t index, std::size_t last) noexcept {
    return is_function(reader, index, last, "min") || is_function(reader, index, last, "max") ||
           is_function(reader, index, last, "clamp");
}

LengthPercentage linear_part(const LengthPercentage& value) {
    LengthPercentage linear = value;
    linear.expression = LengthExpressionHandle{};
    return linear;
}

bool zero_linear(const LengthPercentage& value) noexcept {
    return value.length.value() == 0.0 && value.percent == 0.0 && value.em == 0.0 && value.rem == 0.0 &&
           value.ch == 0.0 && value.dpx == 0.0;
}

void scale_linear(LengthPercentage& value, double factor) noexcept {
    value.length = LogicalLength{value.length.value() * factor};
    value.percent = value.percent * factor;
    value.em = value.em * factor;
    value.rem = value.rem * factor;
    value.ch = value.ch * factor;
    value.dpx = value.dpx * factor;
}

void divide_linear(LengthPercentage& value, double divisor) noexcept {
    value.length = LogicalLength{value.length.value() / divisor};
    value.percent = value.percent / divisor;
    value.em = value.em / divisor;
    value.rem = value.rem / divisor;
    value.ch = value.ch / divisor;
    value.dpx = value.dpx / divisor;
}

void add_linear(LengthPercentage& value, const LengthPercentage& operand, double sign) noexcept {
    value.length = LogicalLength{value.length.value() + sign * operand.length.value()};
    value.percent = value.percent + sign * operand.percent;
    value.em = value.em + sign * operand.em;
    value.rem = value.rem + sign * operand.rem;
    value.ch = value.ch + sign * operand.ch;
    value.dpx = value.dpx + sign * operand.dpx;
}

// Appends one node; false when the expression is full.
bool append_node(LengthExpression& into, const LengthExpressionNode& node) {
    if (into.count >= maximum_length_expression_nodes) {
        return false;
    }
    into.nodes[into.count] = node;
    ++into.count;
    return true;
}

// `from` is never `into`. Its count is read once: a node stored into `into`
// could alias `from`, so its count would be loaded again per node.
bool append_nodes(LengthExpression& into, const LengthExpression& from) {
    const std::size_t added = from.count;
    for (std::size_t node = 0U; node < added; ++node) {
        if (!append_node(into, from.nodes[node])) {
            return false;
        }
    }
    return true;
}

LengthExpressionNode operation_node(LengthExpressionOperation operation, std::uint8_t operands, double factor) {
    LengthExpressionNode node{};
    node.operation = operation;
    node.operands = operands;
    node.factor = factor;
    return node;
}

// Appends the nodes that leave `operand`'s whole value: its expression,
// then its linear part as a term added to it. A value without an
// expression is one term.
bool append_operand(LengthExpression& into, const LengthPercentage& operand,
                    const gui_forms::detail::LengthExpressionBuilder& expressions) {
    const LengthExpression* const expression = expressions.find(operand.expression);
    if (expression != nullptr && !append_nodes(into, *expression)) {
        return false;
    }
    if (expression != nullptr && zero_linear(operand)) {
        return true;
    }
    LengthExpressionNode term{};
    term.term = linear_part(operand);
    if (!append_node(into, term)) {
        return false;
    }
    if (expression == nullptr) {
        return true;
    }
    return append_node(into, operation_node(LengthExpressionOperation::sum, 0U, 0.0));
}

bool refuse_long_expression(ValueReader& reader, std::size_t index) {
    return refuse(reader, DiagnosticCode::value_out_of_range, index, "more than 16 terms in a bounded length");
}

// Gives `value` `expression`, owned by the style being read
// (length_expression_table.hpp): an equal one already read in it is shared.
// Refuses past maximum_owned_length_expressions in one style.
bool intern_expression(ValueReader& reader, std::size_t index, LengthPercentage& value,
                       const LengthExpression& expression) {
    const LengthExpressionHandle handle = reader.expressions.add(expression);
    if (!handle.present()) {
        return refuse(reader, DiagnosticCode::value_out_of_range, index,
                      "more distinct bounded lengths than one style holds");
    }
    value.expression = handle;
    return true;
}

// `value`'s expression followed by a scale node, interned. A leaf, kept out
// of the recursive readers so the expression it builds is not in their
// frames.
__attribute__((noinline)) bool intern_scaled(ValueReader& reader, std::size_t index, LengthPercentage& value,
                                             double factor) {
    const LengthExpression* const expression = reader.expressions.find(value.expression);
    if (expression == nullptr) {
        return true;
    }
    LengthExpression scaled = *expression;
    if (!append_node(scaled, operation_node(LengthExpressionOperation::scale, 0U, factor))) {
        return refuse_long_expression(reader, index);
    }
    return intern_expression(reader, index, value, scaled);
}

// `kept`'s expression (if any), then `added`'s, negated when subtracted and
// joined by a sum node when both are present, interned as `value`'s. A
// leaf, as intern_scaled is.
__attribute__((noinline)) bool intern_combined(ValueReader& reader, std::size_t index, LengthPercentage& value,
                                               LengthExpressionHandle added, bool subtract) {
    const LengthExpression* const kept = reader.expressions.find(value.expression);
    const LengthExpression* const joined = reader.expressions.find(added);
    if (joined == nullptr) {
        return true;
    }
    LengthExpression combined{};
    bool fits = kept == nullptr || append_nodes(combined, *kept);
    fits = fits && append_nodes(combined, *joined);
    if (fits && subtract) {
        fits = append_node(combined, operation_node(LengthExpressionOperation::scale, 0U, -1.0));
    }
    if (fits && kept != nullptr) {
        fits = append_node(combined, operation_node(LengthExpressionOperation::sum, 0U, 0.0));
    }
    if (!fits) {
        return refuse_long_expression(reader, index);
    }
    return intern_expression(reader, index, value, combined);
}

// Multiplies a length by `factor`: its linear part, and its expression by
// a scale node.
bool scale_calc_value(ValueReader& reader, std::size_t index, CalcValue& value, double factor) {
    value.scalar = value.scalar * factor;
    scale_linear(value.value, factor);
    return intern_scaled(reader, index, value.value, factor);
}

// recursion-bound: maximum_nesting_depth; stack 208 bytes per level
bool read_calc_factor(ValueReader& reader, std::size_t& index, std::size_t last, CalcValue& value);

// A parenthesised sum, `( ... )` or a nested `calc( ... )`; `index` is at
// the opener.
// recursion-bound: maximum_nesting_depth; stack 176 bytes per level
bool read_calc_group(ValueReader& reader, std::size_t& index, CalcValue& value) {
    const std::size_t closer = reader.closers[index];
    std::size_t inner = index + 1U;
    if (inner == closer) {
        return refuse_missing(reader, closer);
    }
    if (!read_calc_sum(reader, inner, closer, value)) {
        return false;
    }
    if (inner != closer) {
        return refuse_token(reader, DiagnosticCode::value_syntax, inner);
    }
    index = closer + 1U;
    return true;
}

// The end of one comma-separated argument from `index`: the next comma at
// this level, or `last`. Nested brackets are stepped over by their closers.
std::size_t argument_end(const ValueReader& reader, std::size_t index, std::size_t last) noexcept {
    std::size_t end = index;
    while (end < last && !is_kind(reader, end, last, TokenKind::comma)) {
        const TokenKind kind = value_token(reader, end).kind;
        const bool opener =
            kind == TokenKind::function || kind == TokenKind::left_paren || kind == TokenKind::left_square;
        end = opener ? reader.closers[end] + 1U : end + 1U;
    }
    return end;
}

// `min(...)`, `max(...)` or `clamp(min, preferred, max)` of lengths (CSS
// Values 4 10.2); `index` is at the function. Each argument is a calc()
// sum. The result is a length whose linear part is zero and whose
// expression holds the arguments and the comparison.
// The expression is built in this frame across the arguments' reads: about
// a kilobyte (maximum_length_expression_nodes nodes) on each level.
// recursion-bound: maximum_nesting_depth; stack 1280 bytes per level
bool read_calc_function(ValueReader& reader, std::size_t& index, CalcValue& value) {
    const std::size_t opener = index;
    const std::size_t closer = reader.closers[index];
    const bool clamp = is_function(reader, index, closer, "clamp");
    const LengthExpressionOperation operation = clamp ? LengthExpressionOperation::clamp
                                                : is_function(reader, index, closer, "min")
                                                    ? LengthExpressionOperation::minimum
                                                    : LengthExpressionOperation::maximum;
    LengthExpression expression{};
    std::size_t inner = index + 1U;
    std::size_t operands = 0U;
    while (true) {
        const std::size_t end = argument_end(reader, inner, closer);
        if (inner == end) {
            return refuse_missing(reader, inner);
        }
        CalcValue argument{};
        const std::size_t argument_index = inner;
        if (!read_calc_sum(reader, inner, end, argument)) {
            return false;
        }
        if (inner != end) {
            return refuse_token(reader, DiagnosticCode::value_syntax, inner);
        }
        if (argument.number) {
            return refuse(reader, DiagnosticCode::value_form_not_admitted, argument_index,
                          "min(), max() and clamp() of a number");
        }
        if (!append_operand(expression, argument.value, reader.expressions)) {
            return refuse_long_expression(reader, argument_index);
        }
        ++operands;
        if (end == closer) {
            break;
        }
        inner = end + 1U;
        if (inner == closer) {
            return refuse_missing(reader, inner);
        }
    }
    if (clamp && operands != 3U) {
        return refuse(reader, DiagnosticCode::value_syntax, opener, "clamp() takes three lengths");
    }
    if (!append_node(expression,
                     operation_node(operation, static_cast<std::uint8_t>(clamp ? 3U : operands), 0.0))) {
        return refuse_long_expression(reader, opener);
    }
    value = CalcValue{};
    if (!intern_expression(reader, opener, value.value, expression)) {
        return false;
    }
    index = closer + 1U;
    return true;
}

// recursion-bound: maximum_nesting_depth; stack 208 bytes per level
bool read_calc_factor(ValueReader& reader, std::size_t& index, std::size_t last, CalcValue& value) {
    if (index == last) {
        return refuse_missing(reader, index);
    }
    const TokenKind kind = value_token(reader, index).kind;
    if (kind == TokenKind::number) {
        value = CalcValue{true, token_number(reader, index), {}};
        ++index;
        return true;
    }
    if (kind == TokenKind::percentage) {
        value = CalcValue{};
        value.value.percent = token_number(reader, index);
        ++index;
        return true;
    }
    if (kind == TokenKind::dimension) {
        value = CalcValue{};
        if (!read_length_unit(dimension_unit(reader, index), token_number(reader, index), value.value)) {
            return refuse(reader, DiagnosticCode::unit_not_admitted, index, dimension_unit(reader, index));
        }
        // A physical length stands alone (gui-study item 25): in a sum or
        // a bound it would mix device pixels with scaled units.
        if (physical_length(value.value)) {
            return refuse(reader, DiagnosticCode::value_form_not_admitted, index,
                          "a dpx length in calc(), min(), max() or clamp(): a physical length stands alone");
        }
        ++index;
        return true;
    }
    if (kind == TokenKind::ident) {
        value = CalcValue{};
        if (read_spacing_name(reader, index, value.value)) {
            ++index;
            return true;
        }
    }
    if (kind == TokenKind::left_paren || is_function(reader, index, last, "calc")) {
        const bool read = read_calc_group(reader, index, value);
        return read;
    }
    if (length_function(reader, index, last)) {
        const bool read = read_calc_function(reader, index, value);
        return read;
    }
    return refuse_token(reader, DiagnosticCode::value_syntax, index);
}

// recursion-bound: maximum_nesting_depth; stack 176 bytes per level
bool read_calc_product(ValueReader& reader, std::size_t& index, std::size_t last, CalcValue& value) {
    if (!read_calc_factor(reader, index, last, value)) {
        return false;
    }
    while (is_delim(reader, index, last, '*') || is_delim(reader, index, last, '/')) {
        const bool divide = is_delim(reader, index, last, '/');
        const std::size_t operator_index = index;
        ++index;
        CalcValue operand{};
        if (!read_calc_factor(reader, index, last, operand)) {
            return false;
        }
        if (divide) {
            if (!operand.number) {
                return refuse(reader, DiagnosticCode::value_wrong_kind, operator_index, "divide by a number");
            }
            if (operand.scalar == 0.0) {
                return refuse(reader, DiagnosticCode::value_out_of_range, operator_index, "division by zero");
            }
            value.scalar = value.scalar / operand.scalar;
            divide_linear(value.value, operand.scalar);
            if (!intern_scaled(reader, operator_index, value.value, 1.0 / operand.scalar)) {
                return false;
            }
        } else if (value.number) {
            const double factor = value.scalar;
            value = operand;
            if (!scale_calc_value(reader, operator_index, value, factor)) {
                return false;
            }
        } else {
            if (!operand.number) {
                return refuse(reader, DiagnosticCode::value_wrong_kind, operator_index, "multiply by a number");
            }
            if (!scale_calc_value(reader, operator_index, value, operand.scalar)) {
                return false;
            }
        }
        if (!finite_calc_value(value)) {
            return refuse(reader, DiagnosticCode::value_out_of_range, operator_index, "calc() overflows");
        }
    }
    return true;
}

// The sum of products. CSS requires whitespace on both sides of `+` and
// `-` (`100%-24px` is a percentage and a negative length, not a
// difference). The linear parts add up; the bounded expressions are joined
// by sum nodes, a subtracted one scaled by -1 first.
// recursion-bound: maximum_nesting_depth; stack 0 bytes per level (inlined into its caller at -O3)
bool read_calc_sum(ValueReader& reader, std::size_t& index, std::size_t last, CalcValue& value) {
    if (!read_calc_product(reader, index, last, value)) {
        return false;
    }
    while (index < last) {
        const bool add = is_delim(reader, index, last, '+');
        const bool subtract = is_delim(reader, index, last, '-');
        if (!add && !subtract) {
            return true;
        }
        const std::size_t operator_index = index;
        if (!separated_from_previous(reader, index) || index + 1U >= last ||
            !separated_from_previous(reader, index + 1U)) {
            return refuse(reader, DiagnosticCode::value_syntax, operator_index,
                          "+ and - need whitespace on both sides");
        }
        ++index;
        CalcValue operand{};
        if (!read_calc_product(reader, index, last, operand)) {
            return false;
        }
        if (operand.number != value.number) {
            return refuse(reader, DiagnosticCode::value_wrong_kind, operator_index, "a number and a length");
        }
        const double sign = add ? 1.0 : -1.0;
        value.scalar = value.scalar + sign * operand.scalar;
        add_linear(value.value, operand.value, sign);
        if (!intern_combined(reader, operator_index, value.value, operand.value.expression, subtract)) {
            return false;
        }
        if (!finite_calc_value(value)) {
            return refuse(reader, DiagnosticCode::value_out_of_range, operator_index, "calc() overflows");
        }
    }
    return true;
}

// A length-percentage: `<n>px`, `<n>em`, `<n>rem`, `<n>ch`, a unitless 0,
// `<n>%`, calc(), or min(), max() or clamp() of lengths. A literal negative
// is E403 unless `negative_admitted`; a calc() result is kept as written
// and clamped where it is used, as CSS does.
bool read_length_percentage(ValueReader& reader, std::size_t& index, std::size_t last, bool negative_admitted,
                            LengthPercentage& value) {
    if (index == last) {
        return refuse_missing(reader, index);
    }
    const TokenKind kind = value_token(reader, index).kind;
    if (is_function(reader, index, last, "calc") || length_function(reader, index, last)) {
        CalcValue calculated{};
        const std::size_t opener = index;
        if (!read_calc_factor(reader, index, last, calculated)) {
            return false;
        }
        if (calculated.number) {
            return refuse(reader, DiagnosticCode::value_wrong_kind, opener, "calc() of a number");
        }
        value = calculated.value;
        return true;
    }
    double number = 0.0;
    LengthPercentage read{};
    if (kind == TokenKind::dimension) {
        number = token_number(reader, index);
        if (!read_length_unit(dimension_unit(reader, index), number, read)) {
            return refuse(reader, DiagnosticCode::unit_not_admitted, index, dimension_unit(reader, index));
        }
        // A physical length is a whole number of device pixels, at least
        // one (gui-study item 25). The unit decides, not the value: 0dpx
        // holds no device pixels yet is a physical length.
        if (equals_ascii_folded(dimension_unit(reader, index), "dpx") && !admitted_physical_length(number)) {
            return refuse(reader, DiagnosticCode::value_out_of_range, index,
                          "a dpx length is a whole number of device pixels from 1 to 64");
        }
    } else if (kind == TokenKind::percentage) {
        number = token_number(reader, index);
        read = LengthPercentage{LogicalLength{0.0}, number};
    } else if (kind == TokenKind::number) {
        number = token_number(reader, index);
        if (number != 0.0) {
            return refuse(reader, DiagnosticCode::value_wrong_kind, index, "a length needs a unit");
        }
    } else if (kind == TokenKind::ident && read_spacing_name(reader, index, read)) {
        // A spacing name: its fixed length.
    } else {
        return refuse_not_a_quantity(reader, index);
    }
    if (number < 0.0 && !negative_admitted) {
        return refuse_token(reader, DiagnosticCode::value_out_of_range, index);
    }
    value = read;
    ++index;
    return true;
}

// -- sizes, boxes and gaps ----------------------------------------------------------

enum class SizeSlot : std::uint8_t { size, minimum, maximum, flex_basis };

bool read_size(ValueReader& reader, std::size_t& index, std::size_t last, SizeSlot slot, SizeValue& value) {
    if (index == last) {
        return refuse_missing(reader, index);
    }
    if (is_kind(reader, index, last, TokenKind::ident)) {
        const std::string_view written = value_text(reader, index);
        const bool content_keywords_admitted = slot != SizeSlot::flex_basis;
        SizeKind kind = SizeKind::automatic;
        bool admitted = false;
        if (equals_ascii_folded(written, "auto") && slot != SizeSlot::maximum) {
            kind = SizeKind::automatic;
            admitted = true;
        } else if (equals_ascii_folded(written, "none") && slot == SizeSlot::maximum) {
            kind = SizeKind::none;
            admitted = true;
        } else if (equals_ascii_folded(written, "content") && slot == SizeSlot::flex_basis) {
            kind = SizeKind::content;
            admitted = true;
        } else if (equals_ascii_folded(written, "min-content") && content_keywords_admitted) {
            kind = SizeKind::min_content;
            admitted = true;
        } else if (equals_ascii_folded(written, "max-content") && content_keywords_admitted) {
            kind = SizeKind::max_content;
            admitted = true;
        }
        if (admitted) {
            value = SizeValue{kind, {}};
            ++index;
            return true;
        }
        // A spacing name is a fixed length in every size slot, as in a
        // margin or a gap (gui-study item 22).
        LengthPercentage named{};
        if (read_spacing_name(reader, index, named)) {
            value = SizeValue{SizeKind::length_percentage, named};
            ++index;
            return true;
        }
        // CSS Sizing's other keywords, and the content keywords in
        // flex-basis, which PLAN section 2.2 leaves out there.
        constexpr stx::Array<std::string_view, 6U> size_left_out{
            {"stretch", "fit-content", "-webkit-fill-available", "-moz-available", "min-content", "max-content"}};
        if (contains_folded(size_left_out, written)) {
            return refuse_token(reader, DiagnosticCode::value_form_not_admitted, index);
        }
        return refuse_token(reader, DiagnosticCode::keyword_unknown, index);
    }
    if (is_function(reader, index, last, "fit-content")) {
        if (slot == SizeSlot::flex_basis) {
            return refuse(reader, DiagnosticCode::value_form_not_admitted, index, "fit-content()");
        }
        const std::size_t closer = reader.closers[index];
        std::size_t inner = index + 1U;
        LengthPercentage limit{};
        if (!read_length_percentage(reader, inner, closer, false, limit)) {
            return false;
        }
        if (inner != closer) {
            return refuse_token(reader, DiagnosticCode::value_syntax, inner);
        }
        value = SizeValue{SizeKind::fit_content, limit};
        index = closer + 1U;
        return true;
    }
    LengthPercentage length{};
    if (!read_length_percentage(reader, index, last, false, length)) {
        return false;
    }
    value = SizeValue{SizeKind::length_percentage, length};
    return true;
}

// `auto` or a length-percentage, which may be negative: a margin or an
// inset.
bool read_auto_length_percentage(ValueReader& reader, std::size_t& index, std::size_t last,
                                 AutoLengthPercentage& value) {
    if (is_ident(reader, index, last, "auto")) {
        value = AutoLengthPercentage{true, {}};
        ++index;
        return true;
    }
    LengthPercentage length{};
    if (!read_length_percentage(reader, index, last, true, length)) {
        return false;
    }
    value = AutoLengthPercentage{false, length};
    return true;
}

bool read_padding_length(ValueReader& reader, std::size_t& index, std::size_t last, LengthPercentage& value) {
    const bool read = read_length_percentage(reader, index, last, false, value);
    return read;
}

// CSS's box shorthand: one to four values, top, right, bottom, left, with
// missing ones copied from their opposite sides.
template <typename Value>
void expand_box_sides(const stx::Array<Value, 4U>& values, std::size_t count, BoxSides<Value>& sides) {
    sides.top = values.template at<0>();
    sides.right = count >= 2U ? values.template at<1>() : values.template at<0>();
    sides.bottom = count >= 3U ? values.template at<2>() : values.template at<0>();
    sides.left = count >= 4U ? values.template at<3>() : sides.right;
}

bool read_margin_box(ValueReader& reader, std::size_t& index, std::size_t last,
                     BoxSides<AutoLengthPercentage>& sides) {
    stx::Array<AutoLengthPercentage, 4U> values{};
    stx::View<AutoLengthPercentage> remaining = values.mutable_view();
    std::size_t count = 0U;
    while (index < last) {
        if (remaining.empty()) {
            return refuse_token(reader, DiagnosticCode::value_syntax, index);
        }
        if (!read_auto_length_percentage(reader, index, last, *remaining.peek())) {
            return false;
        }
        static_cast<void>(remaining.take(1));
        ++count;
    }
    expand_box_sides(values, count, sides);
    return true;
}

bool read_padding_box(ValueReader& reader, std::size_t& index, std::size_t last, BoxSides<LengthPercentage>& sides) {
    stx::Array<LengthPercentage, 4U> values{};
    stx::View<LengthPercentage> remaining = values.mutable_view();
    std::size_t count = 0U;
    while (index < last) {
        if (remaining.empty()) {
            return refuse_token(reader, DiagnosticCode::value_syntax, index);
        }
        if (!read_padding_length(reader, index, last, *remaining.peek())) {
            return false;
        }
        static_cast<void>(remaining.take(1));
        ++count;
    }
    expand_box_sides(values, count, sides);
    return true;
}

// `normal` (zero) or a non-negative length-percentage.
bool read_gap(ValueReader& reader, std::size_t& index, std::size_t last, LengthPercentage& value) {
    if (is_ident(reader, index, last, "normal")) {
        value = LengthPercentage{};
        ++index;
        return true;
    }
    const bool read = read_length_percentage(reader, index, last, false, value);
    return read;
}

// -- flex -------------------------------------------------------------------------

bool read_flex_flow(ValueReader& reader, std::size_t& index, std::size_t last, FlexContainerStyle& flex,
                    bool allow_direction = true) {
    bool direction_read = !allow_direction;
    bool balance = false;
    bool wrap_read = false;
    FlexContainerStyle read{};
    while (index < last) {
        FlexDirection direction{};
        FlexWrap wrap{};
        if (!balance && is_ident(reader, index, last, "balance")) {
            balance = true;
        } else if (!direction_read && match_keyword<FlexDirection>(reader, index, last, flex_direction_keywords, direction)) {
            read.direction = direction;
            direction_read = true;
        } else if (!wrap_read && match_keyword<FlexWrap>(reader, index, last, flex_wrap_keywords, wrap)) {
            read.wrap = wrap;
            wrap_read = true;
        } else if (is_kind(reader, index, last, TokenKind::ident) &&
                   !match_keyword<FlexDirection>(reader, index, last, flex_direction_keywords, direction) &&
                   !match_keyword<FlexWrap>(reader, index, last, flex_wrap_keywords, wrap)) {
            return refuse_token(reader, DiagnosticCode::keyword_unknown, index);
        } else {
            return refuse_token(reader, DiagnosticCode::value_syntax, index);
        }
        ++index;
    }
    if (balance) {
        if (wrap_read && read.wrap == FlexWrap::nowrap) {
            return refuse_token(reader, DiagnosticCode::value_syntax, index - 1U);
        }
        read.wrap = read.wrap == FlexWrap::wrap_reverse ? FlexWrap::balance_reverse : FlexWrap::balance;
    }
    if (!allow_direction) { read.direction = flex.direction; }
    flex = read;
    return true;
}

// The flex shorthand, CSS's grammar: `none`, `auto`, or
// `<grow> <shrink>? || <basis>`. An omitted grow or shrink is 1 and an
// omitted basis is 0; a unitless zero after both factors is the basis.
bool read_flex(ValueReader& reader, std::size_t& index, std::size_t last, FlexItemStyle& item) {
    if (index + 1U == last && is_ident(reader, index, last, "none")) {
        item.grow = FlexFactor{0.0};
        item.shrink = FlexFactor{0.0};
        item.basis = SizeValue{};
        ++index;
        return true;
    }
    if (index + 1U == last && is_ident(reader, index, last, "auto")) {
        item.grow = FlexFactor{1.0};
        item.shrink = FlexFactor{1.0};
        item.basis = SizeValue{};
        ++index;
        return true;
    }
    bool grow_read = false;
    bool shrink_read = false;
    bool basis_read = false;
    double grow = 1.0;
    double shrink = 1.0;
    SizeValue basis{SizeKind::length_percentage, {}};
    while (index < last) {
        const bool number = is_kind(reader, index, last, TokenKind::number);
        if (number && !grow_read) {
            // The factors are adjacent: a number right after grow is shrink.
            if (!read_number(reader, index, last, grow)) {
                return false;
            }
            grow_read = true;
            if (is_kind(reader, index, last, TokenKind::number)) {
                if (!read_number(reader, index, last, shrink)) {
                    return false;
                }
                shrink_read = true;
            }
            continue;
        }
        if (number && grow_read && shrink_read && !basis_read && token_number(reader, index) == 0.0) {
            basis = SizeValue{SizeKind::length_percentage, {}};
            basis_read = true;
            ++index;
            continue;
        }
        if (number || basis_read) {
            return refuse_token(reader, DiagnosticCode::value_syntax, index);
        }
        if (!read_size(reader, index, last, SizeSlot::flex_basis, basis)) {
            return false;
        }
        basis_read = true;
    }
    item.grow = FlexFactor{grow};
    item.shrink = FlexFactor{shrink};
    item.basis = basis;
    return true;
}

// -- grid tracks --------------------------------------------------------------------

bool read_track_breadth(ValueReader& reader, std::size_t& index, std::size_t last, bool fraction_admitted,
                        TrackBreadth& breadth) {
    if (index == last) {
        return refuse_missing(reader, index);
    }
    if (is_kind(reader, index, last, TokenKind::ident)) {
        const std::string_view written = value_text(reader, index);
        TrackBreadthKind kind = TrackBreadthKind::automatic;
        if (equals_ascii_folded(written, "auto")) {
            kind = TrackBreadthKind::automatic;
        } else if (equals_ascii_folded(written, "min-content")) {
            kind = TrackBreadthKind::min_content;
        } else if (equals_ascii_folded(written, "max-content")) {
            kind = TrackBreadthKind::max_content;
        } else if (equals_ascii_folded(written, "subgrid") || equals_ascii_folded(written, "masonry")) {
            return refuse_token(reader, DiagnosticCode::value_form_not_admitted, index);
        } else {
            return refuse_token(reader, DiagnosticCode::keyword_unknown, index);
        }
        breadth = TrackBreadth{kind, {}, FractionFactor{}};
        ++index;
        return true;
    }
    if (is_kind(reader, index, last, TokenKind::dimension) &&
        equals_ascii_folded(dimension_unit(reader, index), "fr")) {
        if (!fraction_admitted) {
            return refuse(reader, DiagnosticCode::value_wrong_kind, index, "a fraction is not a minimum");
        }
        const double fraction = token_number(reader, index);
        if (fraction < 0.0) {
            return refuse_token(reader, DiagnosticCode::value_out_of_range, index);
        }
        breadth = TrackBreadth{TrackBreadthKind::fraction, {}, FractionFactor{fraction}};
        ++index;
        return true;
    }
    LengthPercentage length{};
    if (!read_length_percentage(reader, index, last, false, length)) {
        return false;
    }
    breadth = TrackBreadth{TrackBreadthKind::length_percentage, length, FractionFactor{}};
    return true;
}

bool read_track_size(ValueReader& reader, std::size_t& index, std::size_t last, GridTrackSize& size) {
    if (index == last) {
        return refuse_missing(reader, index);
    }
    if (is_function(reader, index, last, "minmax")) {
        const std::size_t closer = reader.closers[index];
        std::size_t inner = index + 1U;
        GridTrackSize read{};
        if (!read_track_breadth(reader, inner, closer, false, read.minimum)) {
            return false;
        }
        if (!is_kind(reader, inner, closer, TokenKind::comma)) {
            return refuse_token(reader, DiagnosticCode::value_syntax, inner);
        }
        ++inner;
        if (!read_track_breadth(reader, inner, closer, true, read.maximum)) {
            return false;
        }
        if (inner != closer) {
            return refuse_token(reader, DiagnosticCode::value_syntax, inner);
        }
        size = read;
        index = closer + 1U;
        return true;
    }
    if (is_function(reader, index, last, "fit-content")) {
        const std::size_t closer = reader.closers[index];
        std::size_t inner = index + 1U;
        GridTrackSize read{};
        if (!read_length_percentage(reader, inner, closer, false, read.fit_content_limit)) {
            return false;
        }
        if (inner != closer) {
            return refuse_token(reader, DiagnosticCode::value_syntax, inner);
        }
        read.minimum = TrackBreadth{TrackBreadthKind::automatic, {}, FractionFactor{}};
        read.maximum = TrackBreadth{TrackBreadthKind::max_content, {}, FractionFactor{}};
        read.fit_content = true;
        size = read;
        index = closer + 1U;
        return true;
    }
    if (is_kind(reader, index, last, TokenKind::left_square)) {
        return refuse(reader, DiagnosticCode::value_form_not_admitted, index, "named grid lines");
    }
    if (is_kind(reader, index, last, TokenKind::function) && !is_function(reader, index, last, "calc") &&
        !length_function(reader, index, last)) {
        return refuse_token(reader, DiagnosticCode::value_syntax, index);
    }
    TrackBreadth breadth{};
    if (!read_track_breadth(reader, index, last, true, breadth)) {
        return false;
    }
    GridTrackSize read{};
    read.maximum = breadth;
    read.minimum = breadth.kind == TrackBreadthKind::fraction ? TrackBreadth{} : breadth;
    size = read;
    return true;
}

// CSS's <fixed-size>: a track with a length-percentage at one end and no
// fraction at its minimum. Automatic repeats need nothing else (CSS Grid
// 7.2.3).
bool fixed_track(const GridTrackSize& size) noexcept {
    if (size.fit_content) {
        return false;
    }
    return size.minimum.kind == TrackBreadthKind::length_percentage ||
           size.maximum.kind == TrackBreadthKind::length_percentage;
}

bool append_track(ValueReader& reader, std::size_t index, std::size_t counted, std::vector<GridTrackSize>& tracks,
                  const GridTrackSize& size) {
    if (counted >= maximum_grid_tracks) {
        return refuse(reader, DiagnosticCode::value_out_of_range, index, "more than 10000 tracks");
    }
    tracks.push_back(size);
    return true;
}

// Whether `name` may name a grid line: any identifier but the keywords
// placement gives a meaning (CSS Grid 8.3).
bool line_name_admitted(std::string_view name) noexcept {
    return !equals_ascii_folded(name, "span") && !equals_ascii_folded(name, "auto");
}

// `[<name>*]` at `index` (its opening bracket): each name is added to
// `names` for `line`, in the order written (layout study, stage B).
bool read_line_names(ValueReader& reader, std::size_t& index, std::vector<GridLineName>& names, std::uint32_t line,
                     bool after_auto_repeat, std::size_t counted) {
    const std::size_t closer = reader.closers[index];
    std::size_t inner = index + 1U;
    std::size_t added = counted;
    while (inner < closer) {
        if (!is_kind(reader, inner, closer, TokenKind::ident)) {
            return refuse_token(reader, DiagnosticCode::value_wrong_kind, inner);
        }
        const std::string_view name = value_text(reader, inner);
        if (!line_name_admitted(name)) {
            return refuse_token(reader, DiagnosticCode::value_syntax, inner);
        }
        if (added >= maximum_grid_line_names) {
            return refuse(reader, DiagnosticCode::value_out_of_range, inner, "more than 1024 line names");
        }
        names.push_back(GridLineName{std::string(name), line, after_auto_repeat});
        ++added;
        ++inner;
    }
    index = closer + 1U;
    return true;
}

// `repeat(<n> | auto-fill | auto-fit, <track-size>+)`; `index` is at the
// function. Line names inside a counted repeat are given to every copy;
// inside an automatic repeat they are left out.
bool read_repeat(ValueReader& reader, std::size_t& index, GridTrackList& list) {
    const std::size_t opener = index;
    const std::size_t closer = reader.closers[index];
    std::size_t inner = index + 1U;
    AutoRepeatKind automatic = AutoRepeatKind::none;
    double count = 0.0;
    if (is_ident(reader, inner, closer, "auto-fill")) {
        automatic = AutoRepeatKind::auto_fill;
    } else if (is_ident(reader, inner, closer, "auto-fit")) {
        automatic = AutoRepeatKind::auto_fit;
    } else if (is_kind(reader, inner, closer, TokenKind::number)) {
        if (!token_is_integer(reader, inner)) {
            return refuse_token(reader, DiagnosticCode::value_wrong_kind, inner);
        }
        count = token_number(reader, inner);
        if (count < 1.0 || count > static_cast<double>(maximum_grid_tracks)) {
            return refuse_token(reader, DiagnosticCode::value_out_of_range, inner);
        }
    } else if (inner == closer) {
        return refuse_missing(reader, inner);
    } else if (is_kind(reader, inner, closer, TokenKind::ident)) {
        return refuse_token(reader, DiagnosticCode::keyword_unknown, inner);
    } else {
        return refuse_token(reader, DiagnosticCode::value_wrong_kind, inner);
    }
    ++inner;
    if (!is_kind(reader, inner, closer, TokenKind::comma)) {
        return refuse_token(reader, DiagnosticCode::value_syntax, inner);
    }
    ++inner;
    if (inner == closer) {
        return refuse_missing(reader, inner);
    }
    if (automatic != AutoRepeatKind::none && list.auto_repeat != AutoRepeatKind::none) {
        return refuse(reader, DiagnosticCode::value_syntax, opener, "a second automatic repeat");
    }
    const std::size_t counted_before = list.tracks.size() + list.auto_repeat_tracks.size();
    std::vector<GridTrackSize>& destination = automatic == AutoRepeatKind::none ? list.tracks : list.auto_repeat_tracks;
    const std::size_t first_repeated = destination.size();
    // The repeated names, by line from the repeat's first line.
    std::vector<GridLineName> repeated_names{};
    while (inner < closer) {
        if (is_function(reader, inner, closer, "repeat")) {
            return refuse(reader, DiagnosticCode::value_syntax, inner, "repeat() inside repeat()");
        }
        if (is_kind(reader, inner, closer, TokenKind::left_square)) {
            if (automatic != AutoRepeatKind::none) {
                return refuse(reader, DiagnosticCode::value_form_not_admitted, inner,
                              "line names inside an automatic repeat");
            }
            const std::uint32_t relative = static_cast<std::uint32_t>(destination.size() - first_repeated);
            if (!read_line_names(reader, inner, repeated_names, relative, false,
                                 list.line_names.size() + repeated_names.size())) {
                return false;
            }
            continue;
        }
        GridTrackSize size{};
        const std::size_t size_index = inner;
        if (!read_track_size(reader, inner, closer, size)) {
            return false;
        }
        const std::size_t counted = counted_before + destination.size() - first_repeated;
        if (!append_track(reader, size_index, counted, destination, size)) {
            return false;
        }
    }
    if (automatic != AutoRepeatKind::none) {
        list.auto_repeat = automatic;
        list.auto_repeat_index = static_cast<std::uint32_t>(list.tracks.size());
        index = closer + 1U;
        return true;
    }
    // Expand `repeat(<n>, ...)`: n copies of the tracks just read, within
    // the track limit (both factors are at most maximum_grid_tracks, so the
    // product cannot overflow).
    const std::size_t repeated = destination.size() - first_repeated;
    const std::size_t copies = static_cast<std::size_t>(count);
    const std::size_t total = counted_before + repeated * copies;
    if (total > maximum_grid_tracks) {
        return refuse(reader, DiagnosticCode::value_out_of_range, opener, "more than 10000 tracks");
    }
    if (list.line_names.size() + repeated_names.size() * copies > maximum_grid_line_names) {
        return refuse(reader, DiagnosticCode::value_out_of_range, opener, "more than 1024 line names");
    }
    destination.reserve(first_repeated + repeated * copies);
    for (std::size_t copy = 1U; copy < copies; ++copy) {
        for (std::size_t track = 0U; track < repeated; ++track) {
            destination.push_back(destination[first_repeated + track]);
        }
    }
    // Each copy's names at its own lines; the automatic repeat, if one
    // came before, sits at auto_repeat_index.
    const bool automatic_before = list.auto_repeat != AutoRepeatKind::none;
    for (std::size_t copy = 0U; copy < copies; ++copy) {
        for (const GridLineName& name : repeated_names) {
            const std::uint32_t line =
                static_cast<std::uint32_t>(first_repeated + copy * repeated) + name.line;
            const bool after = automatic_before && line == list.auto_repeat_index;
            list.line_names.push_back(GridLineName{name.name, line, after});
        }
    }
    index = closer + 1U;
    return true;
}

bool read_track_list(ValueReader& reader, std::size_t& index, std::size_t last, GridTrackList& list) {
    list.tracks.clear();
    list.auto_repeat_tracks.clear();
    list.auto_repeat = AutoRepeatKind::none;
    list.auto_repeat_index = 0U;
    list.line_names.clear();
    if (index + 1U == last && is_ident(reader, index, last, "none")) {
        ++index;
        return true;
    }
    std::size_t automatic_repeat_index = 0U;
    while (index < last) {
        if (is_kind(reader, index, last, TokenKind::left_square)) {
            const std::uint32_t line = static_cast<std::uint32_t>(list.tracks.size());
            const bool after = list.auto_repeat != AutoRepeatKind::none && line == list.auto_repeat_index;
            if (!read_line_names(reader, index, list.line_names, line, after, list.line_names.size())) {
                return false;
            }
            continue;
        }
        if (is_function(reader, index, last, "repeat")) {
            const std::size_t repeat_index = index;
            const AutoRepeatKind repeat_before = list.auto_repeat;
            if (!read_repeat(reader, index, list)) {
                return false;
            }
            if (repeat_before != list.auto_repeat) {
                automatic_repeat_index = repeat_index;
            }
            continue;
        }
        GridTrackSize size{};
        const std::size_t size_index = index;
        if (!read_track_size(reader, index, last, size)) {
            return false;
        }
        const std::size_t counted = list.tracks.size() + list.auto_repeat_tracks.size();
        if (!append_track(reader, size_index, counted, list.tracks, size)) {
            return false;
        }
    }
    if (list.auto_repeat == AutoRepeatKind::none) {
        return true;
    }
    // CSS's <auto-track-list>: with an automatic repeat, every track is
    // fixed.
    const bool repeated_fixed = std::all_of(list.auto_repeat_tracks.begin(), list.auto_repeat_tracks.end(), fixed_track);
    const bool others_fixed = std::all_of(list.tracks.begin(), list.tracks.end(), fixed_track);
    if (!repeated_fixed || !others_fixed) {
        return refuse(reader, DiagnosticCode::value_wrong_kind, automatic_repeat_index,
                      "an automatic repeat needs fixed tracks");
    }
    return true;
}

bool read_auto_tracks(ValueReader& reader, std::size_t& index, std::size_t last, std::vector<GridTrackSize>& tracks) {
    tracks.clear();
    while (index < last) {
        if (is_function(reader, index, last, "repeat")) {
            return refuse(reader, DiagnosticCode::value_syntax, index, "repeat() in implicit tracks");
        }
        GridTrackSize size{};
        const std::size_t size_index = index;
        if (!read_track_size(reader, index, last, size)) {
            return false;
        }
        if (!append_track(reader, size_index, tracks.size(), tracks, size)) {
            return false;
        }
    }
    return true;
}

// -- grid-template-areas ------------------------------------------------------------

bool area_name_byte(char byte) noexcept {
    const unsigned char value = static_cast<unsigned char>(byte);
    const bool letter = (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
    const bool digit = value >= '0' && value <= '9';
    return letter || digit || value == '-' || value == '_' || value >= 0x80U;
}

bool area_space_byte(char byte) noexcept {
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r' || byte == '\f';
}

bool template_cell_before(const TemplateAreaCell& left, const TemplateAreaCell& right) noexcept {
    if (left.name != right.name) {
        return left.name < right.name;
    }
    if (left.row != right.row) {
        return left.row < right.row;
    }
    return left.column < right.column;
}

bool area_written_before(const GridNamedArea& left, const GridNamedArea& right) noexcept {
    if (left.row_start != right.row_start) {
        return left.row_start < right.row_start;
    }
    return left.column_start < right.column_start;
}

// One row string's cells: names and runs of `.` (null cells), separated by
// whitespace. Appends its named cells; `columns` is its cell count, at most
// 2,048 since a string holds at most maximum_string_bytes (E505).
bool read_area_row(ValueReader& reader, std::size_t index, std::uint32_t row, std::uint32_t& columns) {
    const std::string_view written = value_text(reader, index);
    const std::string_view content = written.substr(1U, written.size() - 2U);
    std::uint32_t column = 0U;
    std::size_t position = 0U;
    while (position < content.size()) {
        const char byte = content[position];
        if (area_space_byte(byte)) {
            ++position;
            continue;
        }
        const std::size_t start = position;
        if (byte == '.') {
            while (position < content.size() && content[position] == '.') {
                ++position;
            }
        } else if (area_name_byte(byte)) {
            while (position < content.size() && area_name_byte(content[position])) {
                ++position;
            }
            reader.template_cells.push_back(TemplateAreaCell{content.substr(start, position - start), row, column});
        } else {
            return refuse(reader, DiagnosticCode::value_syntax, index, written);
        }
        ++column;
    }
    if (column == 0U) {
        return refuse(reader, DiagnosticCode::value_syntax, index, "a row without cells");
    }
    columns = column;
    return true;
}

bool read_template_areas(ValueReader& reader, std::size_t& index, std::size_t last, GridTemplateAreas& areas) {
    areas.rows = 0U;
    areas.columns = 0U;
    areas.areas.clear();
    if (index + 1U == last && is_ident(reader, index, last, "none")) {
        ++index;
        return true;
    }
    reader.template_cells.clear();
    std::uint32_t rows = 0U;
    std::uint32_t columns = 0U;
    const std::size_t first = index;
    for (; index < last; ++index) {
        if (!is_kind(reader, index, last, TokenKind::string)) {
            if (is_kind(reader, index, last, TokenKind::ident)) {
                return refuse_token(reader, DiagnosticCode::keyword_unknown, index);
            }
            return refuse_token(reader, DiagnosticCode::value_wrong_kind, index);
        }
        if (rows == maximum_grid_tracks) {
            return refuse(reader, DiagnosticCode::value_out_of_range, index, "more than 10000 rows");
        }
        std::uint32_t row_columns = 0U;
        if (!read_area_row(reader, index, rows, row_columns)) {
            return false;
        }
        if (index != first && row_columns != columns) {
            return refuse(reader, DiagnosticCode::value_syntax, index, "rows of different lengths");
        }
        columns = row_columns;
        ++rows;
    }
    // Group the named cells by name; each name's cells must fill the
    // rectangle they span.
    std::sort(reader.template_cells.begin(), reader.template_cells.end(), template_cell_before);
    std::size_t group = 0U;
    while (group < reader.template_cells.size()) {
        const TemplateAreaCell& first_cell = reader.template_cells[group];
        std::size_t end = group;
        GridNamedArea area{};
        area.row_start = first_cell.row;
        area.row_end = first_cell.row + 1U;
        area.column_start = first_cell.column;
        area.column_end = first_cell.column + 1U;
        while (end < reader.template_cells.size() && reader.template_cells[end].name == first_cell.name) {
            const TemplateAreaCell& cell = reader.template_cells[end];
            area.row_end = std::max(area.row_end, cell.row + 1U);
            area.column_start = std::min(area.column_start, cell.column);
            area.column_end = std::max(area.column_end, cell.column + 1U);
            ++end;
        }
        const std::size_t spanned = static_cast<std::size_t>(area.row_end - area.row_start) *
                                    static_cast<std::size_t>(area.column_end - area.column_start);
        if (spanned != end - group) {
            return refuse(reader, DiagnosticCode::value_syntax, first, first_cell.name);
        }
        area.name = std::string(first_cell.name);
        areas.areas.push_back(std::move(area));
        group = end;
    }
    std::sort(areas.areas.begin(), areas.areas.end(), area_written_before);
    areas.rows = rows;
    areas.columns = columns;
    return true;
}

// -- grid placement -----------------------------------------------------------------

bool read_grid_auto_flow(ValueReader& reader, std::size_t& index, std::size_t last, GridAutoFlow& flow) {
    bool direction_read = false;
    bool dense = false;
    bool column = false;
    while (index < last) {
        if (!direction_read && is_ident(reader, index, last, "row")) {
            direction_read = true;
        } else if (!direction_read && is_ident(reader, index, last, "column")) {
            direction_read = true;
            column = true;
        } else if (!dense && is_ident(reader, index, last, "dense")) {
            dense = true;
        } else if (is_kind(reader, index, last, TokenKind::ident) && !is_ident(reader, index, last, "row") &&
                   !is_ident(reader, index, last, "column") && !is_ident(reader, index, last, "dense")) {
            return refuse_token(reader, DiagnosticCode::keyword_unknown, index);
        } else {
            return refuse_token(reader, DiagnosticCode::value_syntax, index);
        }
        ++index;
    }
    if (column) {
        flow = dense ? GridAutoFlow::column_dense : GridAutoFlow::column;
    } else {
        flow = dense ? GridAutoFlow::row_dense : GridAutoFlow::row;
    }
    return true;
}

// The end of one grid line reference: the next `/` or `last`.
std::size_t grid_line_end(const ValueReader& reader, std::size_t index, std::size_t last) noexcept {
    std::size_t end = index;
    while (end < last && !is_delim(reader, end, last, '/')) {
        ++end;
    }
    return end;
}

// One line reference, [index, last): `auto`, a non-zero integer, `span
// <n>` (either order), a name (an area's, or a line's), or the nth line of
// a name, `<name> <n>` (either order; layout study, stage B). `span
// <name>` is left out.
bool read_grid_line(ValueReader& reader, std::size_t index, std::size_t last, GridLine& line) {
    const std::size_t count = last - index;
    if (count == 0U) {
        return refuse_missing(reader, index);
    }
    if (count == 1U) {
        if (is_ident(reader, index, last, "auto")) {
            line = GridLine{};
            return true;
        }
        if (is_ident(reader, index, last, "span")) {
            return refuse(reader, DiagnosticCode::value_syntax, index, "span needs a count");
        }
        if (is_kind(reader, index, last, TokenKind::ident)) {
            line = GridLine{GridLineKind::area, 0, std::string(value_text(reader, index))};
            return true;
        }
        std::size_t position = index;
        std::int32_t number = 0;
        if (!read_integer(reader, position, last, number)) {
            return false;
        }
        if (number == 0) {
            return refuse_token(reader, DiagnosticCode::value_out_of_range, index);
        }
        line = GridLine{GridLineKind::line, number, {}};
        return true;
    }
    if (count == 2U) {
        const bool span_first = is_ident(reader, index, last, "span");
        const bool span_second = is_ident(reader, index + 1U, last, "span");
        if (span_first || span_second) {
            const std::size_t count_index = span_first ? index + 1U : index;
            if (is_kind(reader, count_index, last, TokenKind::ident)) {
                return refuse(reader, DiagnosticCode::value_form_not_admitted, count_index, "span to a named line");
            }
            std::size_t position = count_index;
            std::int32_t number = 0;
            if (!read_integer(reader, position, count_index + 1U, number)) {
                return false;
            }
            if (number < 1) {
                return refuse_token(reader, DiagnosticCode::value_out_of_range, count_index);
            }
            line = GridLine{GridLineKind::span, number, {}};
            return true;
        }
        const bool name_first = is_kind(reader, index, last, TokenKind::ident);
        const bool name_second = is_kind(reader, index + 1U, last, TokenKind::ident);
        if (name_first != name_second) {
            const std::size_t name_index = name_first ? index : index + 1U;
            const std::size_t number_index = name_first ? index + 1U : index;
            const std::string_view name = value_text(reader, name_index);
            if (!line_name_admitted(name)) {
                return refuse_token(reader, DiagnosticCode::value_syntax, name_index);
            }
            std::size_t position = number_index;
            std::int32_t number = 0;
            if (!read_integer(reader, position, number_index + 1U, number)) {
                return false;
            }
            if (number == 0) {
                return refuse_token(reader, DiagnosticCode::value_out_of_range, number_index);
            }
            line = GridLine{GridLineKind::named, number, std::string(name)};
            return true;
        }
        return refuse_token(reader, DiagnosticCode::value_syntax, index + 1U);
    }
    const bool any_name = is_kind(reader, index, last, TokenKind::ident);
    if (count == 3U && any_name) {
        return refuse(reader, DiagnosticCode::value_form_not_admitted, index, "span to a named line");
    }
    return refuse_token(reader, DiagnosticCode::value_syntax, index + 2U);
}

// An omitted end line: the start's area when it names one, else `auto`.
GridLine omitted_grid_line(const GridLine& given) {
    if (given.kind == GridLineKind::area) {
        return given;
    }
    return GridLine{};
}

// `<line> [/ <line>]{0, parts - 1}` into `lines`; `count` is the number
// read.
bool read_grid_lines(ValueReader& reader, std::size_t& index, std::size_t last, stx::Array<GridLine, 4U>& lines,
                     std::size_t parts, std::size_t& count) {
    stx::View<GridLine> remaining = lines.mutable_view();
    count = 0U;
    while (true) {
        if (count == parts || remaining.empty()) {
            return refuse_token(reader, DiagnosticCode::value_syntax, index - 1U);
        }
        const std::size_t end = grid_line_end(reader, index, last);
        if (!read_grid_line(reader, index, end, *remaining.peek())) {
            return false;
        }
        static_cast<void>(remaining.take(1));
        ++count;
        index = end;
        if (index == last) {
            return true;
        }
        ++index;
        if (index == last) {
            return refuse_missing(reader, index);
        }
    }
}

bool read_grid_line_pair(ValueReader& reader, std::size_t& index, std::size_t last, GridLine& start, GridLine& end) {
    stx::Array<GridLine, 4U> lines{};
    std::size_t count = 0U;
    if (!read_grid_lines(reader, index, last, lines, 2U, count)) {
        return false;
    }
    start = lines.at<0>();
    end = count == 2U ? lines.at<1>() : omitted_grid_line(lines.at<0>());
    return true;
}

// grid-area: row-start / column-start / row-end / column-end.
bool read_grid_area(ValueReader& reader, std::size_t& index, std::size_t last, GridItemStyle& item) {
    stx::Array<GridLine, 4U> lines{};
    std::size_t count = 0U;
    if (!read_grid_lines(reader, index, last, lines, 4U, count)) {
        return false;
    }
    item.row_start = lines.at<0>();
    item.column_start = count >= 2U ? lines.at<1>() : omitted_grid_line(lines.at<0>());
    item.row_end = count >= 3U ? lines.at<2>() : omitted_grid_line(lines.at<0>());
    item.column_end = count >= 4U ? lines.at<3>() : omitted_grid_line(item.column_start);
    return true;
}

bool read_single_grid_line(ValueReader& reader, std::size_t& index, std::size_t last, GridLine& line) {
    const std::size_t slash = grid_line_end(reader, index, last);
    if (slash != last) {
        return refuse_token(reader, DiagnosticCode::value_syntax, slash);
    }
    if (!read_grid_line(reader, index, last, line)) {
        return false;
    }
    index = last;
    return true;
}

// -- one declaration ------------------------------------------------------------------

template <typename Value>
bool read_alignment_pair(ValueReader& reader, std::size_t& index, std::size_t last,
                         std::span<const KeywordEntry<Value>> admitted, std::span<const std::string_view> align_left_out,
                         std::span<const std::string_view> justify_left_out, Value& align, Value& justify) {
    Value first{};
    if (!read_keyword<Value>(reader, index, last, admitted, align_left_out, first)) {
        return false;
    }
    Value second = first;
    if (index < last && !read_keyword<Value>(reader, index, last, admitted, justify_left_out, second)) {
        return false;
    }
    align = first;
    justify = second;
    return true;
}

bool read_display(ValueReader& reader, std::size_t& index, std::size_t last, DisplayKind& display) {
    if (index + 1U < last && is_kind(reader, index, last, TokenKind::ident) &&
        is_kind(reader, index + 1U, last, TokenKind::ident)) {
        return refuse(reader, DiagnosticCode::value_form_not_admitted, index, "two-keyword display");
    }
    const bool read = read_keyword<DisplayKind>(reader, index, last, display_keywords, display_left_out, display);
    return read;
}

bool read_vertical_align(ValueReader& reader, std::size_t& index, std::size_t last,
                         InlineVerticalAlignment& alignment) {
    const bool quantity = is_kind(reader, index, last, TokenKind::dimension) ||
                          is_kind(reader, index, last, TokenKind::percentage) ||
                          is_kind(reader, index, last, TokenKind::number) || is_function(reader, index, last, "calc") ||
                          length_function(reader, index, last);
    if (quantity) {
        return refuse(reader, DiagnosticCode::value_form_not_admitted, index, "a length in vertical-align");
    }
    const bool read = read_keyword<InlineVerticalAlignment>(reader, index, last, vertical_align_keywords,
                                                            vertical_align_left_out, alignment);
    return read;
}

bool read_box_sizing(ValueReader& reader, std::size_t& index, std::size_t last) {
    if (is_ident(reader, index, last, "border-box")) {
        ++index;
        return true;
    }
    if (is_ident(reader, index, last, "content-box")) {
        return refuse_token(reader, DiagnosticCode::value_form_not_admitted, index);
    }
    if (is_kind(reader, index, last, TokenKind::ident)) {
        return refuse_token(reader, DiagnosticCode::keyword_unknown, index);
    }
    return refuse_token(reader, DiagnosticCode::value_wrong_kind, index);
}

// `aspect-ratio`: `auto`, or a ratio `<width> [/ <height>]` of positive
// numbers, kept as width over height (zero for auto). `auto <ratio>`, which
// prefers the content's own ratio, is left out.
bool read_aspect_ratio(ValueReader& reader, std::size_t& index, std::size_t last, double& ratio) {
    if (is_ident(reader, index, last, "auto")) {
        if (index + 1U < last) {
            return refuse(reader, DiagnosticCode::value_form_not_admitted, index, "auto with a ratio");
        }
        ratio = 0.0;
        ++index;
        return true;
    }
    const std::size_t first = index;
    double width = 0.0;
    if (!read_number(reader, index, last, width)) {
        return false;
    }
    double height = 1.0;
    if (is_delim(reader, index, last, '/')) {
        ++index;
        if (!read_number(reader, index, last, height)) {
            return false;
        }
    }
    if (index < last && is_ident(reader, index, last, "auto")) {
        return refuse(reader, DiagnosticCode::value_form_not_admitted, index, "auto with a ratio");
    }
    const double read = width / height;
    if (!(width > 0.0) || !(height > 0.0) || !std::isfinite(read) || !(read > 0.0)) {
        return refuse_token(reader, DiagnosticCode::value_out_of_range, first);
    }
    ratio = read;
    return true;
}

// A two-side shorthand (`margin-inline`, `padding-block`, ...): the first
// value for the start side and the second, or the first again, for the
// end.
template <typename Value>
bool read_side_pair(ValueReader& reader, std::size_t& index, std::size_t last,
                    bool (*read_side)(ValueReader&, std::size_t&, std::size_t, Value&), Value& start, Value& end) {
    Value first{};
    if (!read_side(reader, index, last, first)) {
        return false;
    }
    Value second = first;
    if (index < last && !read_side(reader, index, last, second)) {
        return false;
    }
    start = first;
    end = second;
    return true;
}

bool read_property_value(ValueReader& reader, PropertyId property, std::size_t& index, std::size_t last,
                         LayoutStyle& style) {
    switch (property) {
    case PropertyId::display:
        return read_display(reader, index, last, style.display);
    case PropertyId::position:
        return read_keyword<PositionKind>(reader, index, last, position_keywords, position_left_out, style.position);
    case PropertyId::inset: {
        BoxSides<AutoLengthPercentage> sides{};
        if (!read_margin_box(reader, index, last, sides)) {
            return false;
        }
        style.inset = sides;
        return true;
    }
    case PropertyId::top:
        return read_auto_length_percentage(reader, index, last, style.inset.top);
    case PropertyId::right:
        return read_auto_length_percentage(reader, index, last, style.inset.right);
    case PropertyId::bottom:
        return read_auto_length_percentage(reader, index, last, style.inset.bottom);
    case PropertyId::left:
        return read_auto_length_percentage(reader, index, last, style.inset.left);
    case PropertyId::width:
        return read_size(reader, index, last, SizeSlot::size, style.width);
    case PropertyId::height:
        return read_size(reader, index, last, SizeSlot::size, style.height);
    case PropertyId::min_width:
        return read_size(reader, index, last, SizeSlot::minimum, style.min_width);
    case PropertyId::min_height:
        return read_size(reader, index, last, SizeSlot::minimum, style.min_height);
    case PropertyId::max_width:
        return read_size(reader, index, last, SizeSlot::maximum, style.max_width);
    case PropertyId::max_height:
        return read_size(reader, index, last, SizeSlot::maximum, style.max_height);
    case PropertyId::margin: {
        BoxSides<AutoLengthPercentage> sides{};
        if (!read_margin_box(reader, index, last, sides)) {
            return false;
        }
        style.margin = sides;
        return true;
    }
    case PropertyId::margin_top:
        return read_auto_length_percentage(reader, index, last, style.margin.top);
    case PropertyId::margin_right:
        return read_auto_length_percentage(reader, index, last, style.margin.right);
    case PropertyId::margin_bottom:
        return read_auto_length_percentage(reader, index, last, style.margin.bottom);
    case PropertyId::margin_left:
        return read_auto_length_percentage(reader, index, last, style.margin.left);
    case PropertyId::padding: {
        BoxSides<LengthPercentage> sides{};
        if (!read_padding_box(reader, index, last, sides)) {
            return false;
        }
        style.padding = sides;
        return true;
    }
    case PropertyId::padding_top:
        return read_padding_length(reader, index, last, style.padding.top);
    case PropertyId::padding_right:
        return read_padding_length(reader, index, last, style.padding.right);
    case PropertyId::padding_bottom:
        return read_padding_length(reader, index, last, style.padding.bottom);
    case PropertyId::padding_left:
        return read_padding_length(reader, index, last, style.padding.left);
    case PropertyId::box_sizing:
        return read_box_sizing(reader, index, last);
    case PropertyId::gap: {
        LengthPercentage row{};
        if (!read_gap(reader, index, last, row)) {
            return false;
        }
        LengthPercentage column = row;
        if (index < last && !read_gap(reader, index, last, column)) {
            return false;
        }
        style.row_gap = row;
        style.column_gap = column;
        return true;
    }
    case PropertyId::row_gap:
        return read_gap(reader, index, last, style.row_gap);
    case PropertyId::column_gap:
        return read_gap(reader, index, last, style.column_gap);
    case PropertyId::flex_direction:
        return read_keyword<FlexDirection>(reader, index, last, flex_direction_keywords, nothing_left_out,
                                           style.flex.direction);
    case PropertyId::flex_wrap:
        return read_flex_flow(reader, index, last, style.flex, false);
    case PropertyId::flex_flow:
        return read_flex_flow(reader, index, last, style.flex);
    case PropertyId::flex:
        return read_flex(reader, index, last, style.flex_item);
    case PropertyId::flex_grow: {
        double grow = 0.0;
        if (!read_number(reader, index, last, grow)) {
            return false;
        }
        style.flex_item.grow = FlexFactor{grow};
        return true;
    }
    case PropertyId::flex_shrink: {
        double shrink = 0.0;
        if (!read_number(reader, index, last, shrink)) {
            return false;
        }
        style.flex_item.shrink = FlexFactor{shrink};
        return true;
    }
    case PropertyId::flex_basis:
        return read_size(reader, index, last, SizeSlot::flex_basis, style.flex_item.basis);
    case PropertyId::order:
        return read_integer(reader, index, last, style.flex_item.order);
    case PropertyId::place_content:
        return read_alignment_pair<LayoutAlignment>(reader, index, last, content_alignment_keywords,
                                                    align_content_left_out, justify_content_left_out,
                                                    style.alignment.align_content, style.alignment.justify_content);
    case PropertyId::justify_content:
        return read_keyword<LayoutAlignment>(reader, index, last, content_alignment_keywords, justify_content_left_out,
                                             style.alignment.justify_content);
    case PropertyId::align_content:
        return read_keyword<LayoutAlignment>(reader, index, last, content_alignment_keywords, align_content_left_out,
                                             style.alignment.align_content);
    case PropertyId::justify_items:
        return read_keyword<LayoutAlignment>(reader, index, last, item_alignment_keywords, justify_items_left_out,
                                             style.alignment.justify_items);
    case PropertyId::align_items:
        return read_keyword<LayoutAlignment>(reader, index, last, item_alignment_keywords, align_item_left_out,
                                             style.alignment.align_items);
    case PropertyId::justify_self:
        return read_keyword<LayoutAlignment>(reader, index, last, self_alignment_keywords, justify_self_left_out,
                                             style.alignment.justify_self);
    case PropertyId::align_self:
        return read_keyword<LayoutAlignment>(reader, index, last, self_alignment_keywords, align_item_left_out,
                                             style.alignment.align_self);
    case PropertyId::place_items:
        return read_alignment_pair<LayoutAlignment>(reader, index, last, item_alignment_keywords, align_item_left_out,
                                                    justify_items_left_out, style.alignment.align_items,
                                                    style.alignment.justify_items);
    case PropertyId::place_self:
        return read_alignment_pair<LayoutAlignment>(reader, index, last, self_alignment_keywords, align_item_left_out,
                                                    justify_self_left_out, style.alignment.align_self,
                                                    style.alignment.justify_self);
    case PropertyId::grid_template_columns:
        return read_track_list(reader, index, last, style.grid.template_columns);
    case PropertyId::grid_template_rows:
        return read_track_list(reader, index, last, style.grid.template_rows);
    case PropertyId::grid_template_areas:
        return read_template_areas(reader, index, last, style.grid.template_areas);
    case PropertyId::grid_auto_flow:
        return read_grid_auto_flow(reader, index, last, style.grid.auto_flow);
    case PropertyId::grid_auto_columns:
        return read_auto_tracks(reader, index, last, style.grid.auto_columns);
    case PropertyId::grid_auto_rows:
        return read_auto_tracks(reader, index, last, style.grid.auto_rows);
    case PropertyId::grid_column:
        return read_grid_line_pair(reader, index, last, style.grid_item.column_start, style.grid_item.column_end);
    case PropertyId::grid_row:
        return read_grid_line_pair(reader, index, last, style.grid_item.row_start, style.grid_item.row_end);
    case PropertyId::grid_area:
        return read_grid_area(reader, index, last, style.grid_item);
    case PropertyId::grid_column_start:
        return read_single_grid_line(reader, index, last, style.grid_item.column_start);
    case PropertyId::grid_column_end:
        return read_single_grid_line(reader, index, last, style.grid_item.column_end);
    case PropertyId::grid_row_start:
        return read_single_grid_line(reader, index, last, style.grid_item.row_start);
    case PropertyId::grid_row_end:
        return read_single_grid_line(reader, index, last, style.grid_item.row_end);
    case PropertyId::text_align:
        return read_keyword<TextAlignment>(reader, index, last, text_align_keywords, text_align_left_out,
                                           style.text_align);
    case PropertyId::vertical_align:
        return read_vertical_align(reader, index, last, style.vertical_align);
    case PropertyId::aspect_ratio:
        return read_aspect_ratio(reader, index, last, style.aspect_ratio);
    // With horizontal-tb the only writing mode, the inline axis is the
    // horizontal one and the block axis the vertical one: the logical sizes
    // and block sides read as their physical properties.
    case PropertyId::inline_size:
        return read_size(reader, index, last, SizeSlot::size, style.width);
    case PropertyId::block_size:
        return read_size(reader, index, last, SizeSlot::size, style.height);
    case PropertyId::min_inline_size:
        return read_size(reader, index, last, SizeSlot::minimum, style.min_width);
    case PropertyId::min_block_size:
        return read_size(reader, index, last, SizeSlot::minimum, style.min_height);
    case PropertyId::max_inline_size:
        return read_size(reader, index, last, SizeSlot::maximum, style.max_width);
    case PropertyId::max_block_size:
        return read_size(reader, index, last, SizeSlot::maximum, style.max_height);
    case PropertyId::inset_block:
        return read_side_pair<AutoLengthPercentage>(reader, index, last, &read_auto_length_percentage,
                                                    style.inset.top, style.inset.bottom);
    case PropertyId::inset_block_start:
        return read_auto_length_percentage(reader, index, last, style.inset.top);
    case PropertyId::inset_block_end:
        return read_auto_length_percentage(reader, index, last, style.inset.bottom);
    case PropertyId::margin_block:
        return read_side_pair<AutoLengthPercentage>(reader, index, last, &read_auto_length_percentage,
                                                    style.margin.top, style.margin.bottom);
    case PropertyId::margin_block_start:
        return read_auto_length_percentage(reader, index, last, style.margin.top);
    case PropertyId::margin_block_end:
        return read_auto_length_percentage(reader, index, last, style.margin.bottom);
    case PropertyId::padding_block:
        return read_side_pair<LengthPercentage>(reader, index, last, &read_padding_length, style.padding.top,
                                                style.padding.bottom);
    case PropertyId::padding_block_start:
        return read_padding_length(reader, index, last, style.padding.top);
    case PropertyId::padding_block_end:
        return read_padding_length(reader, index, last, style.padding.bottom);
    case PropertyId::inset_inline:
        return read_side_pair<AutoLengthPercentage>(reader, index, last, &read_auto_length_percentage,
                                                    style.inset_inline.start, style.inset_inline.end);
    case PropertyId::inset_inline_start:
        return read_auto_length_percentage(reader, index, last, style.inset_inline.start);
    case PropertyId::inset_inline_end:
        return read_auto_length_percentage(reader, index, last, style.inset_inline.end);
    case PropertyId::margin_inline:
        return read_side_pair<AutoLengthPercentage>(reader, index, last, &read_auto_length_percentage,
                                                    style.margin_inline.start, style.margin_inline.end);
    case PropertyId::margin_inline_start:
        return read_auto_length_percentage(reader, index, last, style.margin_inline.start);
    case PropertyId::margin_inline_end:
        return read_auto_length_percentage(reader, index, last, style.margin_inline.end);
    case PropertyId::padding_inline:
        return read_side_pair<LengthPercentage>(reader, index, last, &read_padding_length,
                                                style.padding_inline.start, style.padding_inline.end);
    case PropertyId::padding_inline_start:
        return read_padding_length(reader, index, last, style.padding_inline.start);
    case PropertyId::padding_inline_end:
        return read_padding_length(reader, index, last, style.padding_inline.end);
    }
    return refuse_token(reader, DiagnosticCode::value_syntax, index);
}

// Which inline sides a declaration wrote, for the order InlineSides keeps.
struct InlineSidesWritten final {
    bool left{};
    bool right{};
    bool start{};
    bool end{};
};

template <typename Value> void record_inline_order(InlineSides<Value>& sides, const InlineSidesWritten& written) {
    if (written.start) {
        sides.start_written = true;
        sides.start_after_left = true;
        sides.start_after_right = true;
    }
    if (written.end) {
        sides.end_written = true;
        sides.end_after_left = true;
        sides.end_after_right = true;
    }
    if (written.left) {
        sides.start_after_left = false;
        sides.end_after_left = false;
    }
    if (written.right) {
        sides.start_after_right = false;
        sides.end_after_right = false;
    }
    // A logical side both physical sides were written after never applies:
    // it is dropped, so equal styles compare equal.
    if (sides.start_written && !sides.start_after_left && !sides.start_after_right) {
        sides.start = Value{};
        sides.start_written = false;
    }
    if (sides.end_written && !sides.end_after_left && !sides.end_after_right) {
        sides.end = Value{};
        sides.end_written = false;
    }
}

// After a declaration is read: the order of the inline sides it wrote, so
// that a later declaration of a side wins whichever form it takes (CSS's
// cascade within one declaration block).
void record_declaration_order(PropertyId property, LayoutStyle& style) {
    switch (property) {
    case PropertyId::inset:
        record_inline_order(style.inset_inline, InlineSidesWritten{true, true, false, false});
        return;
    case PropertyId::left:
        record_inline_order(style.inset_inline, InlineSidesWritten{true, false, false, false});
        return;
    case PropertyId::right:
        record_inline_order(style.inset_inline, InlineSidesWritten{false, true, false, false});
        return;
    case PropertyId::inset_inline:
        record_inline_order(style.inset_inline, InlineSidesWritten{false, false, true, true});
        return;
    case PropertyId::inset_inline_start:
        record_inline_order(style.inset_inline, InlineSidesWritten{false, false, true, false});
        return;
    case PropertyId::inset_inline_end:
        record_inline_order(style.inset_inline, InlineSidesWritten{false, false, false, true});
        return;
    case PropertyId::margin:
        record_inline_order(style.margin_inline, InlineSidesWritten{true, true, false, false});
        return;
    case PropertyId::margin_left:
        record_inline_order(style.margin_inline, InlineSidesWritten{true, false, false, false});
        return;
    case PropertyId::margin_right:
        record_inline_order(style.margin_inline, InlineSidesWritten{false, true, false, false});
        return;
    case PropertyId::margin_inline:
        record_inline_order(style.margin_inline, InlineSidesWritten{false, false, true, true});
        return;
    case PropertyId::margin_inline_start:
        record_inline_order(style.margin_inline, InlineSidesWritten{false, false, true, false});
        return;
    case PropertyId::margin_inline_end:
        record_inline_order(style.margin_inline, InlineSidesWritten{false, false, false, true});
        return;
    case PropertyId::padding:
        record_inline_order(style.padding_inline, InlineSidesWritten{true, true, false, false});
        return;
    case PropertyId::padding_left:
        record_inline_order(style.padding_inline, InlineSidesWritten{true, false, false, false});
        return;
    case PropertyId::padding_right:
        record_inline_order(style.padding_inline, InlineSidesWritten{false, true, false, false});
        return;
    case PropertyId::padding_inline:
        record_inline_order(style.padding_inline, InlineSidesWritten{false, false, true, true});
        return;
    case PropertyId::padding_inline_start:
        record_inline_order(style.padding_inline, InlineSidesWritten{false, false, true, false});
        return;
    case PropertyId::padding_inline_end:
        record_inline_order(style.padding_inline, InlineSidesWritten{false, false, false, true});
        return;
    default:
        // Every other property writes no inline side, so it has no order to
        // keep.
        return;
    }
}

// Forms refused wherever they appear, found before the property's own
// reader: the global keywords, the functions L leaves out, `!important`.
bool refuse_left_out_forms(ValueReader& reader) {
    const std::size_t count = reader.value_tokens.size();
    if (count == 1U && is_kind(reader, 0U, count, TokenKind::ident) &&
        contains_folded(global_keywords, value_text(reader, 0U))) {
        return refuse_token(reader, DiagnosticCode::value_form_not_admitted, 0U);
    }
    for (std::size_t index = 0U; index < count; ++index) {
        if (is_kind(reader, index, count, TokenKind::function) &&
            contains_folded(refused_functions, function_name(reader, index))) {
            return refuse_token(reader, DiagnosticCode::value_form_not_admitted, index);
        }
        if (is_delim(reader, index, count, '!')) {
            if (is_ident(reader, index + 1U, count, "important")) {
                return refuse(reader, DiagnosticCode::value_form_not_admitted, index, "!important");
            }
            return refuse_token(reader, DiagnosticCode::value_syntax, index);
        }
    }
    return true;
}

bool read_declaration_value(ValueReader& reader, PropertyId property, LayoutStyle& style) {
    // A theme sets no length (owner ruling, 2026-12-13): spacing is literal
    // in the form. The theme-bound gaps of earlier releases are refused
    // with their replacement named.
    const bool gap = property == PropertyId::gap || property == PropertyId::row_gap ||
                     property == PropertyId::column_gap;
    if (gap && reader.value_tokens.size() >= 3U && is_function(reader, 0U, reader.value_tokens.size(), "var")) {
        // Within maximum_detail_bytes, which a diagnostic's detail is cut to.
        return refuse(reader, DiagnosticCode::value_form_not_admitted, 0U,
                      "a theme sets no gap: write a length or spacing name in the form");
    }
    if (!refuse_left_out_forms(reader)) {
        return false;
    }
    const std::size_t last = reader.value_tokens.size();
    std::size_t index = 0U;
    if (!read_property_value(reader, property, index, last, style)) {
        return false;
    }
    if (index != last) {
        return refuse_token(reader, DiagnosticCode::value_syntax, index);
    }
    record_declaration_order(property, style);
    return true;
}

// A byte per bucket, zero for empty. These five samples distinguish the
// current vocabulary with multiplier 109 over 1,024 buckets. The static check fails on a
// collision after an edit. A bucket is only a candidate: compare the whole
// name so unrecognised or non-ASCII input cannot alias a property.
using PropertyBucket = stx::Index<1'024U>;
using PropertyOrdinal = stx::Index<admitted_property_count>;

constexpr PropertyBucket property_bucket(std::string_view name) noexcept {
    std::size_t key = name.size();
    constexpr std::size_t multiplier = 109U;
    key = (key * multiplier) ^ (static_cast<unsigned char>(name.front()) | 32U);
    key = (key * multiplier) ^ (static_cast<unsigned char>(name[1]) | 32U);
    key = (key * multiplier) ^ (static_cast<unsigned char>(name.back()) | 32U);
    key = (key * multiplier) ^ (static_cast<unsigned char>(name[name.size() / 2U]) | 32U);
    key = (key * multiplier) ^ (static_cast<unsigned char>(name[name.size() - 3U]) | 32U);
    return PropertyBucket::wrapped(key);
}

using PropertyIndex = stx::Array<std::uint8_t, 1'024U>;
static_assert(admitted_property_count <= 255U);

constexpr PropertyIndex index_properties() noexcept {
    PropertyIndex buckets{};
    for (const PropertyOrdinal i : stx::indices<admitted_property_count>()) {
        const std::string_view name = admitted_properties[i].name;
        if (name.size() < 3U) {
            return {};
        }
        buckets[property_bucket(name)] = static_cast<std::uint8_t>(i.value() + 1U);
    }
    return buckets;
}

constexpr PropertyIndex property_index = index_properties();

constexpr bool complete_index() noexcept {
    for (const PropertyOrdinal i : stx::indices<admitted_property_count>()) {
        const std::string_view name = admitted_properties[i].name;
        if (name.size() < 3U || property_index[property_bucket(name)] != i.value() + 1U) {
            return false;
        }
    }
    return true;
}
static_assert(complete_index());

bool find_property(std::string_view written, PropertyId& property) noexcept {
    if (written.size() < 3U) {
        return false;
    }
    const std::size_t ordinal = property_index[property_bucket(written)];
    if (ordinal == 0U) {
        return false;
    }
    // A nonzero bucket holds an ordinal 1 to admitted_property_count (index_properties).
    const PropertyEntry& entry = admitted_properties[PropertyOrdinal::wrapped(ordinal - 1U)];
    if (!equals_ascii_folded(written, entry.name)) {
        return false;
    }
    property = entry.id;
    return true;
}

bool insignificant_token(TokenKind kind) noexcept {
    return kind == TokenKind::whitespace || kind == TokenKind::comment || kind == TokenKind::byte_order_mark;
}

bool opens_block(TokenKind kind) noexcept {
    return kind == TokenKind::function || kind == TokenKind::left_paren || kind == TokenKind::left_square;
}

bool closes_block(TokenKind kind) noexcept {
    return kind == TokenKind::right_paren || kind == TokenKind::right_square;
}

bool closer_matches(TokenKind opener, TokenKind closer) noexcept {
    if (opener == TokenKind::left_square) {
        return closer == TokenKind::right_square;
    }
    return closer == TokenKind::right_paren;
}

// -- the serializer ---------------------------------------------------------------

void append_number(std::string& text, double value) {
    const double normalized = value == 0.0 ? 0.0 : value;
    stx::Array<char, 32U> buffer{};
    const std::to_chars_result written = std::to_chars(buffer.data(), buffer.data() + buffer.size(), normalized);
    text.append(buffer.data(), written.ptr);
}

// One component of a linear length: its coefficient and unit.
struct LinearComponent final {
    double coefficient{};
    std::string_view unit{};
};

// The nonzero components of a linear length, in the order written back:
// percent, em, rem, ch, px, dpx.
using LinearComponents = stxlib::InlineVector<LinearComponent, 6U>;

LinearComponents linear_components(const LengthPercentage& value) {
    const stx::Array<LinearComponent, 6U> all{{
        {value.percent, "%"},
        {value.em, "em"},
        {value.rem, "rem"},
        {value.ch, "ch"},
        {value.length.value(), "px"},
        {value.dpx, "dpx"},
    }};
    LinearComponents components{};
    for (const LinearComponent& component : all) {
        if (component.coefficient == 0.0) {
            continue;
        }
        // At most the six of `all`.
        static_cast<void>(components.push(component));
    }
    return components;
}

// A linear length as a sum without calc(): `4px`, `2em - 4px`, or `0px`.
void append_linear_sum(std::string& text, const LengthPercentage& value) {
    const LinearComponents components = linear_components(value);
    if (components.empty()) {
        text += "0px";
        return;
    }
    bool first = true;
    for (const LinearComponent& component : components) {
        if (first) {
            first = false;
            append_number(text, component.coefficient);
        } else {
            text += component.coefficient < 0.0 ? " - " : " + ";
            append_number(text, std::abs(component.coefficient));
        }
        text += component.unit;
    }
}

bool single_component(const LengthPercentage& value) {
    return linear_components(value).count() <= 1U;
}

// One entry of the infix stack: its text, and whether it is a sum (which
// a scale must bracket).
struct InfixEntry final {
    std::string text{};
    bool sum{};
};

// A bounded expression written back in infix (calc() syntax without the
// calc): terms as linear sums, `a + b`, `(a + b) * f`, `min(a, b)`,
// `clamp(a, b, c)`. Read again, it gives the same nodes.
void append_expression(std::string& text, const LengthExpression& expression) {
    // A push past the bound refuses; operands are the stack's tail, empty
    // when fewer are held, and an operation short of them writes nothing.
    stxlib::InlineVector<InfixEntry, maximum_length_expression_nodes> stack{};
    const std::size_t count = std::min<std::size_t>(expression.count, maximum_length_expression_nodes);
    for (std::size_t index = 0U; index < count; ++index) {
        const LengthExpressionNode& node = expression.nodes[index];
        switch (node.operation) {
        case LengthExpressionOperation::term: {
            if (stack.full()) {
                break;
            }
            InfixEntry entry{};
            append_linear_sum(entry.text, node.term);
            entry.sum = !single_component(node.term);
            static_cast<void>(stack.push(std::move(entry)));
            break;
        }
        case LengthExpressionOperation::sum: {
            const stxlib::MutableView<InfixEntry> pair = stack.tail(2U);
            if (pair.empty()) {
                break;
            }
            pair[0].text += " + ";
            pair[0].text += pair[1].text;
            pair[0].sum = true;
            stack.remove_last();
            break;
        }
        case LengthExpressionOperation::scale: {
            InfixEntry* const held = stack.last();
            if (held == nullptr) {
                break;
            }
            InfixEntry& top = *held;
            std::string scaled{};
            if (top.sum) {
                scaled += '(';
                scaled += top.text;
                scaled += ')';
            } else {
                scaled += top.text;
            }
            scaled += " * ";
            append_number(scaled, node.factor);
            top.text = std::move(scaled);
            top.sum = false;
            break;
        }
        case LengthExpressionOperation::minimum:
        case LengthExpressionOperation::maximum:
        case LengthExpressionOperation::clamp: {
            const stxlib::MutableView<InfixEntry> operands =
                stack.tail(node.operation == LengthExpressionOperation::clamp ? 3U : node.operands);
            if (operands.empty()) {
                break;
            }
            std::string call = node.operation == LengthExpressionOperation::minimum   ? "min("
                               : node.operation == LengthExpressionOperation::maximum ? "max("
                                                                                       : "clamp(";
            for (stxlib::usize operand = 0U; operand < operands.count(); ++operand) {
                if (operand != 0U) {
                    call += ", ";
                }
                call += operands[operand].text;
            }
            call += ')';
            operands[0].text = std::move(call);
            operands[0].sum = false;
            stack.truncate(stack.count() - operands.count() + 1U);
            break;
        }
        default:
            // An operation outside the enumeration writes nothing.
            break;
        }
    }
    if (!stack.empty()) {
        text += (*stack.begin()).text;
    }
}

// Whether the expression's last node is a comparison, which may stand
// without calc().
bool bare_function(const LengthExpression& expression) noexcept {
    if (expression.count == 0U) {
        return false;
    }
    const LengthExpressionOperation last = expression.nodes[expression.count - 1U].operation;
    return last == LengthExpressionOperation::minimum || last == LengthExpressionOperation::maximum ||
           last == LengthExpressionOperation::clamp;
}

// A length as the reader reads it back to the same value: one component
// bare (`24px`, `50%`, `1.5em`), more inside calc(), and a bounded
// expression bare when nothing is added to it.
// The expressions of the style describe_layout_style describes, for the
// helpers below it (each describes one value, and the set is the style's).
// Set for the call by DescribedExpressions; null elsewhere.
thread_local const LengthExpressions* described_expressions = nullptr;

class DescribedExpressions final {
public:
    explicit DescribedExpressions(const LengthExpressions& expressions) noexcept : previous_(described_expressions) {
        described_expressions = &expressions;
    }
    ~DescribedExpressions() { described_expressions = previous_; }
    DescribedExpressions(const DescribedExpressions&) = delete;
    DescribedExpressions& operator=(const DescribedExpressions&) = delete;
    DescribedExpressions(DescribedExpressions&&) = delete;
    DescribedExpressions& operator=(DescribedExpressions&&) = delete;

private:
    const LengthExpressions* previous_;
};

// The expression `handle` names in the described style, or the process
// table's for a shared handle.
const LengthExpression* described_expression(const LengthExpressionHandle handle) noexcept {
    if (handle.shared()) {
        return detail::length_expression(handle);
    }
    return described_expressions != nullptr ? (*described_expressions).find(handle) : nullptr;
}

void append_length_percentage(std::string& text, const LengthPercentage& value) {
    const LengthExpression* const expression = described_expression(value.expression);
    if (expression == nullptr) {
        if (single_component(value)) {
            append_linear_sum(text, value);
            return;
        }
        text += "calc(";
        append_linear_sum(text, value);
        text += ')';
        return;
    }
    if (zero_linear(value) && bare_function(*expression)) {
        append_expression(text, *expression);
        return;
    }
    text += "calc(";
    if (!zero_linear(value)) {
        append_linear_sum(text, value);
        text += " + ";
    }
    append_expression(text, *expression);
    text += ')';
}

void append_size(std::string& text, const SizeValue& value) {
    switch (value.kind) {
    case SizeKind::automatic:
        text += "auto";
        return;
    case SizeKind::none:
        text += "none";
        return;
    case SizeKind::min_content:
        text += "min-content";
        return;
    case SizeKind::max_content:
        text += "max-content";
        return;
    case SizeKind::content:
        text += "content";
        return;
    case SizeKind::fit_content:
        text += "fit-content(";
        append_length_percentage(text, value.value);
        text += ')';
        return;
    case SizeKind::length_percentage:
        append_length_percentage(text, value.value);
        return;
    default: // Not a SizeKind: no keyword names it, so nothing is written.
        return;
    }
}

void append_auto_length_percentage(std::string& text, const AutoLengthPercentage& value) {
    if (value.automatic) {
        text += "auto";
        return;
    }
    append_length_percentage(text, value.value);
}

// A box side's value, for describe_inline_sides.
void append_side(std::string& text, const AutoLengthPercentage& value) {
    append_auto_length_percentage(text, value);
}

void append_side(std::string& text, const LengthPercentage& value) {
    append_length_percentage(text, value);
}

template <typename Value> std::string_view keyword_name(std::span<const KeywordEntry<Value>> names GUI_FORMS_LIFETIMEBOUND, Value value) noexcept {
    for (const KeywordEntry<Value>& entry : names) {
        if (entry.value == value) {
            return entry.name;
        }
    }
    return "?";
}

void append_breadth(std::string& text, const TrackBreadth& breadth) {
    switch (breadth.kind) {
    case TrackBreadthKind::automatic:
        text += "auto";
        return;
    case TrackBreadthKind::min_content:
        text += "min-content";
        return;
    case TrackBreadthKind::max_content:
        text += "max-content";
        return;
    case TrackBreadthKind::fraction:
        append_number(text, breadth.fraction.value());
        text += "fr";
        return;
    case TrackBreadthKind::length_percentage:
        append_length_percentage(text, breadth.length);
        return;
    default: // Not a TrackBreadthKind: no keyword names it, so nothing is written.
        return;
    }
}

void append_track_size(std::string& text, const GridTrackSize& size) {
    if (size.fit_content) {
        text += "fit-content(";
        append_length_percentage(text, size.fit_content_limit);
        text += ')';
        return;
    }
    const bool lone_fraction = size.minimum.kind == TrackBreadthKind::automatic &&
                               size.maximum.kind == TrackBreadthKind::fraction;
    if (size.minimum == size.maximum || lone_fraction) {
        append_breadth(text, size.maximum);
        return;
    }
    text += "minmax(";
    append_breadth(text, size.minimum);
    text += ", ";
    append_breadth(text, size.maximum);
    text += ')';
}

void append_track_sizes(std::string& text, std::span<const GridTrackSize> tracks) {
    for (std::size_t index = 0U; index < tracks.size(); ++index) {
        if (index != 0U) {
            text += ' ';
        }
        append_track_size(text, tracks[index]);
    }
}

// The names of line `line` (before or after the automatic repeat) as one
// bracketed group, in the order they were read; nothing when it has none.
void append_line_names(std::string& text, const GridTrackList& list, std::size_t line, bool after_auto_repeat,
                       bool& written) {
    bool opened = false;
    for (const GridLineName& name : list.line_names) {
        if (name.line != line || name.after_auto_repeat != after_auto_repeat) {
            continue;
        }
        if (!opened) {
            if (written) {
                text += ' ';
            }
            text += '[';
            opened = true;
        } else {
            text += ' ';
        }
        text += name.name;
    }
    if (opened) {
        text += ']';
        written = true;
    }
}

void append_track_list(std::string& text, const GridTrackList& list) {
    if (list.tracks.empty() && list.auto_repeat == AutoRepeatKind::none && list.line_names.empty()) {
        text += "none";
        return;
    }
    bool written = false;
    for (std::size_t index = 0U; index <= list.tracks.size(); ++index) {
        append_line_names(text, list, index, false, written);
        if (list.auto_repeat != AutoRepeatKind::none && index == list.auto_repeat_index) {
            if (written) {
                text += ' ';
            }
            text += list.auto_repeat == AutoRepeatKind::auto_fill ? "repeat(auto-fill, " : "repeat(auto-fit, ";
            append_track_sizes(text, list.auto_repeat_tracks);
            text += ')';
            written = true;
            append_line_names(text, list, index, true, written);
        }
        if (index == list.tracks.size()) {
            break;
        }
        if (written) {
            text += ' ';
        }
        append_track_size(text, list.tracks[index]);
        written = true;
    }
}

void append_template_areas(std::string& text, const GridTemplateAreas& areas) {
    if (areas.rows == 0U) {
        text += "none";
        return;
    }
    const std::size_t cell_count = static_cast<std::size_t>(areas.rows) * areas.columns;
    std::vector<std::string_view> cells(cell_count, ".");
    for (const GridNamedArea& area : areas.areas) {
        for (std::uint32_t row = area.row_start; row < area.row_end; ++row) {
            for (std::uint32_t column = area.column_start; column < area.column_end; ++column) {
                cells[static_cast<std::size_t>(row) * areas.columns + column] = area.name;
            }
        }
    }
    for (std::uint32_t row = 0U; row < areas.rows; ++row) {
        if (row != 0U) {
            text += ' ';
        }
        text += '"';
        for (std::uint32_t column = 0U; column < areas.columns; ++column) {
            if (column != 0U) {
                text += ' ';
            }
            text += cells[static_cast<std::size_t>(row) * areas.columns + column];
        }
        text += '"';
    }
}

void append_grid_line(std::string& text, const GridLine& line) {
    switch (line.kind) {
    case GridLineKind::automatic:
        text += "auto";
        return;
    case GridLineKind::line:
        text += std::to_string(line.number);
        return;
    case GridLineKind::span:
        text += "span ";
        text += std::to_string(line.number);
        return;
    case GridLineKind::area:
        text += line.area;
        return;
    case GridLineKind::named:
        text += line.area;
        text += ' ';
        text += std::to_string(line.number);
        return;
    default: // Not a GridLineKind: no keyword names it, so nothing is written.
        return;
    }
}

// Appends `name: ` and opens the declaration, separating it from the one
// before.
void begin_declaration(std::string& text, std::string_view name) {
    if (!text.empty()) {
        text += "; ";
    }
    text += name;
    text += ": ";
}

void describe_size(std::string& text, std::string_view name, const SizeValue& value, const SizeValue& base) {
    if (value == base) {
        return;
    }
    begin_declaration(text, name);
    append_size(text, value);
}

void describe_auto_length(std::string& text, std::string_view name, const AutoLengthPercentage& value,
                          const AutoLengthPercentage& base) {
    if (value == base) {
        return;
    }
    begin_declaration(text, name);
    append_auto_length_percentage(text, value);
}

void describe_length(std::string& text, std::string_view name, const LengthPercentage& value,
                     const LengthPercentage& base) {
    if (value == base) {
        return;
    }
    begin_declaration(text, name);
    append_length_percentage(text, value);
}

void describe_alignment(std::string& text, std::string_view name, LayoutAlignment value, LayoutAlignment base) {
    if (value == base) {
        return;
    }
    begin_declaration(text, name);
    text += keyword_name<LayoutAlignment>(alignment_names, value);
}

void describe_grid_line(std::string& text, std::string_view name, const GridLine& value, const GridLine& base) {
    if (value == base) {
        return;
    }
    begin_declaration(text, name);
    append_grid_line(text, value);
}

void describe_number(std::string& text, std::string_view name, double value, double base) {
    if (value == base) {
        return;
    }
    begin_declaration(text, name);
    append_number(text, value);
}

// The declarations of one box's sides: top, bottom, left, right,
// inline-start, inline-end.
struct InlineSideNames final {
    std::string_view top{};
    std::string_view bottom{};
    std::string_view left{};
    std::string_view right{};
    std::string_view start{};
    std::string_view end{};
};

constexpr InlineSideNames inset_side_names{"top", "bottom", "left", "right", "inset-inline-start",
                                           "inset-inline-end"};
constexpr InlineSideNames margin_side_names{"margin-top", "margin-bottom", "margin-left", "margin-right",
                                            "margin-inline-start", "margin-inline-end"};
constexpr InlineSideNames padding_side_names{"padding-top", "padding-bottom", "padding-left", "padding-right",
                                             "padding-inline-start", "padding-inline-end"};

// Whether writing the sides in `order` (0 left, 1 right, 2 start, 3 end)
// gives `logical`'s precedence.
template <typename Value>
bool order_keeps_precedence(const stx::Array<std::uint8_t, 4U>& order, const InlineSides<Value>& logical) noexcept {
    stx::Array<std::uint8_t, 4U> position{};
    // `order` is a permutation of 0 to 3 (the caller's), so each side lands in its own place.
    for (const stx::Index<4U> place : stx::indices<4U>()) {
        position[stx::Index<4U>::wrapped(order[place])] = static_cast<std::uint8_t>(place.value());
    }
    const std::uint8_t left = position.at<0U>();
    const std::uint8_t right = position.at<1U>();
    const std::uint8_t start = position.at<2U>();
    const std::uint8_t end = position.at<3U>();
    if (logical.start_written && ((start > left) != logical.start_after_left ||
                                  (start > right) != logical.start_after_right)) {
        return false;
    }
    if (logical.end_written &&
        ((end > left) != logical.end_after_left || (end > right) != logical.end_after_right)) {
        return false;
    }
    return true;
}

// One box's sides and its logical inline sides. Without logical sides,
// the four are described as any side, top, right, bottom, left; with
// them, top and bottom come first, then the four inline declarations in
// an order that keeps which was written later (InlineSides), so that the
// description reads back to the same style.
template <typename Value>
void describe_box_sides(std::string& text, const InlineSideNames& names, const BoxSides<Value>& sides,
                        const InlineSides<Value>& logical, const BoxSides<Value>& base,
                        const InlineSides<Value>& base_logical,
                        void (*describe)(std::string&, std::string_view, const Value&, const Value&)) {
    if (logical == base_logical) {
        describe(text, names.top, sides.top, base.top);
        describe(text, names.right, sides.right, base.right);
        describe(text, names.bottom, sides.bottom, base.bottom);
        describe(text, names.left, sides.left, base.left);
        return;
    }
    describe(text, names.top, sides.top, base.top);
    describe(text, names.bottom, sides.bottom, base.bottom);
    const Value& left = sides.left;
    const Value& right = sides.right;
    // The first of the 24 orders that keeps the precedence; the order the
    // sides were written in is one, so the search ends.
    stx::Array<std::uint8_t, 4U> order{{0U, 1U, 2U, 3U}};
    for (std::size_t attempt = 0U; attempt < 24U; ++attempt) {
        if (order_keeps_precedence(order, logical)) {
            break;
        }
        static_cast<void>(std::next_permutation(order.begin(), order.end()));
    }
    for (const std::uint8_t side : order) {
        switch (side) {
        case 0U:
            begin_declaration(text, names.left);
            append_side(text, left);
            break;
        case 1U:
            begin_declaration(text, names.right);
            append_side(text, right);
            break;
        case 2U:
            if (logical.start_written) {
                begin_declaration(text, names.start);
                append_side(text, logical.start);
            }
            break;
        default:
            if (logical.end_written) {
                begin_declaration(text, names.end);
                append_side(text, logical.end);
            }
            break;
        }
    }
}

} // namespace

StyleReadOutcome LayoutStyleReader::read_inline_style(const ThemeSource& source, LayoutStyle& style,
                                                      ThemeDiagnosticList& diagnostics) {
    const std::size_t errors_before = diagnostics.error_count();
    const theme_language::TokenizeOutcome tokenized =
        theme_language::tokenize_theme_sheet(source, tokens_, lines_, diagnostics);
    if (tokenized == theme_language::TokenizeOutcome::refused_too_large) {
        return StyleReadOutcome::refused;
    }
    if (diagnostics.error_count() != errors_before) {
        return StyleReadOutcome::refused;
    }
    scratch_ = style;
    // The read's expressions start from the style's own, so the values it
    // keeps keep their handles; a refused read drops what it made.
    expressions_.start(style.expressions);
    SourcePositionCursor positions(lines_, source.text);
    const std::vector<Token>& tokens = tokens_.tokens;
    const std::size_t token_count = tokens.size();
    std::size_t position = 0U;
    std::size_t declarations = 0U;
    // Openers on the stack, by value-token index; at most
    // maximum_nesting_depth deep (E504 beyond).
    stx::Array<std::uint32_t, theme_language::maximum_nesting_depth> open_blocks{};
    while (true) {
        while (position < token_count &&
               (insignificant_token(tokens[position].kind) || tokens[position].kind == TokenKind::semicolon)) {
            ++position;
        }
        if (position == token_count) {
            break;
        }
        const Token& name_token = tokens[position];
        const std::string_view name = token_text(source.text, name_token);
        if (name_token.kind != TokenKind::ident) {
            report(diagnostics, positions, source.file, DiagnosticCode::unexpected_token, name_token.offset, "", name);
            break;
        }
        ++declarations;
        if (declarations > theme_language::maximum_declarations_per_rule) {
            report(diagnostics, positions, source.file, DiagnosticCode::too_many_declarations, name_token.offset, "",
                   std::to_string(theme_language::maximum_declarations_per_rule));
            break;
        }
        ++position;
        while (position < token_count && insignificant_token(tokens[position].kind)) {
            ++position;
        }
        if (position == token_count || tokens[position].kind != TokenKind::colon) {
            const ByteOffset offset = position == token_count ? ByteOffset{static_cast<std::uint32_t>(source.text.size())}
                                                              : tokens[position].offset;
            const std::string_view detail =
                position == token_count ? std::string_view{"end of style"} : token_text(source.text, tokens[position]);
            report(diagnostics, positions, source.file, DiagnosticCode::unexpected_token, offset, name, detail);
            break;
        }
        ++position;
        // The value: significant tokens up to a semicolon outside brackets.
        value_tokens_.clear();
        value_closers_.clear();
        stx::View<std::uint32_t>::Iterator top = open_blocks.begin();
        bool structure_failed = false;
        while (position < token_count && !(tokens[position].kind == TokenKind::semicolon && top == open_blocks.begin())) {
            const Token& token = tokens[position];
            if (insignificant_token(token.kind)) {
                ++position;
                continue;
            }
            const std::uint32_t value_index = static_cast<std::uint32_t>(value_tokens_.size());
            if (token.kind == TokenKind::left_brace || token.kind == TokenKind::right_brace) {
                report(diagnostics, positions, source.file, DiagnosticCode::unexpected_token, token.offset, name,
                       token_text(source.text, token));
                structure_failed = true;
                break;
            }
            value_tokens_.push_back(static_cast<std::uint32_t>(position));
            value_closers_.push_back(value_index);
            if (opens_block(token.kind)) {
                if (top == open_blocks.end()) {
                    report(diagnostics, positions, source.file, DiagnosticCode::nesting_too_deep, token.offset, name,
                           std::to_string(theme_language::maximum_nesting_depth));
                    structure_failed = true;
                    break;
                }
                *top = value_index;
                ++top;
            } else if (closes_block(token.kind)) {
                const bool matched =
                    top != open_blocks.begin() && closer_matches(tokens[value_tokens_[*(top - 1)]].kind, token.kind);
                if (!matched) {
                    report(diagnostics, positions, source.file, DiagnosticCode::unbalanced_block, token.offset, name,
                           token_text(source.text, token));
                    structure_failed = true;
                    break;
                }
                --top;
                value_closers_[*top] = value_index;
            }
            ++position;
        }
        if (structure_failed) {
            break;
        }
        if (top != open_blocks.begin()) {
            const Token& opener = tokens[value_tokens_[*(top - 1)]];
            report(diagnostics, positions, source.file, DiagnosticCode::unbalanced_block, opener.offset, name,
                   token_text(source.text, opener));
            break;
        }
        PropertyId property = PropertyId::display;
        // A rule between rows or columns is a seam the form declares (owner
        // ruling, decision 7): the old spelling is refused, naming it.
        const bool row_rule = equals_ascii_folded(name, "row-rule");
        if (row_rule || equals_ascii_folded(name, "column-rule")) {
            report(diagnostics, positions, source.file, DiagnosticCode::property_not_admitted, name_token.offset, name,
                   row_rule ? "a seam: declare <seam gaps=\"rows\"/> in the panel"
                            : "a seam: declare <seam gaps=\"columns\"/> in the panel");
            continue;
        }
        if (!find_property(name, property)) {
            const DiagnosticCode code = contains_folded(left_out_properties, name)
                                            ? DiagnosticCode::property_not_admitted
                                            : DiagnosticCode::unknown_property;
            report(diagnostics, positions, source.file, code, name_token.offset, name, "");
            continue;
        }
        if (value_tokens_.empty()) {
            const ByteOffset offset = position == token_count ? ByteOffset{static_cast<std::uint32_t>(source.text.size())}
                                                              : tokens[position].offset;
            report(diagnostics, positions, source.file, DiagnosticCode::value_syntax, offset, name, "an empty value");
            continue;
        }
        ValueReader reader{source.text,    tokens,      tokens_.numbers, value_tokens_, value_closers_,
                           template_cells_, source.file, name,            positions,     diagnostics,
                           expressions_};
        static_cast<void>(read_declaration_value(reader, property, scratch_));
    }
    if (diagnostics.error_count() != errors_before) {
        return StyleReadOutcome::refused;
    }
    scratch_.expressions = expressions_.finish();
    style = scratch_;
    return StyleReadOutcome::applied;
}

std::string describe_layout_style(const LayoutStyle& style, const LayoutStyle& base) {
    const DescribedExpressions described(style.expressions);
    std::string text;
    if (style.display != base.display) {
        begin_declaration(text, "display");
        text += keyword_name<DisplayKind>(display_keywords, style.display);
    }
    if (style.position != base.position) {
        begin_declaration(text, "position");
        text += keyword_name<PositionKind>(position_keywords, style.position);
    }
    describe_box_sides<AutoLengthPercentage>(text, inset_side_names, style.inset, style.inset_inline, base.inset,
                                             base.inset_inline, &describe_auto_length);
    describe_size(text, "width", style.width, base.width);
    describe_size(text, "height", style.height, base.height);
    describe_size(text, "min-width", style.min_width, base.min_width);
    describe_size(text, "min-height", style.min_height, base.min_height);
    describe_size(text, "max-width", style.max_width, base.max_width);
    describe_size(text, "max-height", style.max_height, base.max_height);
    describe_box_sides<AutoLengthPercentage>(text, margin_side_names, style.margin, style.margin_inline,
                                             base.margin, base.margin_inline, &describe_auto_length);
    describe_box_sides<LengthPercentage>(text, padding_side_names, style.padding, style.padding_inline, base.padding,
                                         base.padding_inline, &describe_length);
    describe_length(text, "row-gap", style.row_gap, base.row_gap);
    describe_length(text, "column-gap", style.column_gap, base.column_gap);
    describe_number(text, "aspect-ratio", style.aspect_ratio, base.aspect_ratio);
    if (style.flex.direction != base.flex.direction) {
        begin_declaration(text, "flex-direction");
        text += keyword_name<FlexDirection>(flex_direction_keywords, style.flex.direction);
    }
    if (style.flex.wrap != base.flex.wrap) {
        begin_declaration(text, "flex-wrap");
        if (balances_lines(style.flex.wrap)) {
            text += reverses_lines(style.flex.wrap) ? "wrap-reverse balance" : "balance";
        } else {
            text += keyword_name<FlexWrap>(flex_wrap_keywords, style.flex.wrap);
        }
    }
    describe_number(text, "flex-grow", style.flex_item.grow.value(), base.flex_item.grow.value());
    describe_number(text, "flex-shrink", style.flex_item.shrink.value(), base.flex_item.shrink.value());
    describe_size(text, "flex-basis", style.flex_item.basis, base.flex_item.basis);
    if (style.flex_item.order != base.flex_item.order) {
        begin_declaration(text, "order");
        text += std::to_string(style.flex_item.order);
    }
    describe_alignment(text, "justify-content", style.alignment.justify_content, base.alignment.justify_content);
    describe_alignment(text, "align-content", style.alignment.align_content, base.alignment.align_content);
    describe_alignment(text, "justify-items", style.alignment.justify_items, base.alignment.justify_items);
    describe_alignment(text, "align-items", style.alignment.align_items, base.alignment.align_items);
    describe_alignment(text, "justify-self", style.alignment.justify_self, base.alignment.justify_self);
    describe_alignment(text, "align-self", style.alignment.align_self, base.alignment.align_self);
    if (!(style.grid.template_columns == base.grid.template_columns)) {
        begin_declaration(text, "grid-template-columns");
        append_track_list(text, style.grid.template_columns);
    }
    if (!(style.grid.template_rows == base.grid.template_rows)) {
        begin_declaration(text, "grid-template-rows");
        append_track_list(text, style.grid.template_rows);
    }
    if (!(style.grid.template_areas == base.grid.template_areas)) {
        begin_declaration(text, "grid-template-areas");
        append_template_areas(text, style.grid.template_areas);
    }
    if (style.grid.auto_flow != base.grid.auto_flow) {
        begin_declaration(text, "grid-auto-flow");
        text += keyword_name<GridAutoFlow>(grid_auto_flow_names, style.grid.auto_flow);
    }
    if (!(style.grid.auto_columns == base.grid.auto_columns)) {
        begin_declaration(text, "grid-auto-columns");
        append_track_sizes(text, style.grid.auto_columns);
    }
    if (!(style.grid.auto_rows == base.grid.auto_rows)) {
        begin_declaration(text, "grid-auto-rows");
        append_track_sizes(text, style.grid.auto_rows);
    }
    describe_grid_line(text, "grid-column-start", style.grid_item.column_start, base.grid_item.column_start);
    describe_grid_line(text, "grid-column-end", style.grid_item.column_end, base.grid_item.column_end);
    describe_grid_line(text, "grid-row-start", style.grid_item.row_start, base.grid_item.row_start);
    describe_grid_line(text, "grid-row-end", style.grid_item.row_end, base.grid_item.row_end);
    if (style.text_align != base.text_align) {
        begin_declaration(text, "text-align");
        text += keyword_name<TextAlignment>(text_align_keywords, style.text_align);
    }
    if (style.vertical_align != base.vertical_align) {
        begin_declaration(text, "vertical-align");
        text += keyword_name<InlineVerticalAlignment>(vertical_align_keywords, style.vertical_align);
    }
    return text;
}

} // namespace gui_forms::layout_style
