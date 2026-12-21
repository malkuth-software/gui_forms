#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/help/helpbook_section/helpbook_section.hpp"
#include "gui_forms/text/markdown/markdown.hpp"

#include <stxlib/optional.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// One help page as the paper pane shows and prints it (help system study,
// section 3): the record's title and its body read as markdown, with the
// help dialect's block attribute lines.
//
// - `{callout=note}`, `{callout=tip}` and `{callout=caution}` alone on a line
//   make the next block a callout on darker paper.
// - `{collapsible}` alone on a line before a heading folds the heading's
//   section (up to the next heading of the same or a higher level) under a
//   topic bar, closed; `{collapsible open}` starts it open.
// - `{#name}` gives the next block the anchor `name`, which a link's
//   fragment and F1 scroll to; a heading's own anchor is replaced.
// - `{kind=signature}`, `{kind=term}`, `{kind=definition}`, `{kind=card}`
//   and `{kind=caption}` make the next paragraph that kind of block (the
//   kinds an application's reference pages use, below). A card's text up to
//   its first hard line break is its title, the rest the line under it.
// - `{indent=N}` indents the next block N levels (0 to 16), as the members
//   under a declaration are.
// - `{language=cpp}` colors the next code block or signature as C++;
//   `{language=plain}` leaves it plain.
//
// One line may hold several of these, separated by spaces
// (`{#create kind=signature indent=1 language=cpp}`), and several lines
// before one block add up. A line holding any other token is the markdown
// engine's ({align=...}). A table takes none of them.
//
// A pipe table (a header row, a delimiter row of dashes, then body rows,
// each row's cells between '|' characters) becomes table rows; a cell's
// text is read as inline markdown.

enum class HelpCalloutKind : std::uint8_t { none, note, tip, caution };

[[nodiscard]] GUI_FORMS_API std::string_view help_callout_name(HelpCalloutKind kind) noexcept;

// What a block is. Pages built from markdown use the first six and table
// rows, and the rest through the attribute lines above; an application that
// builds a page itself may use every kind directly.
//
// - table_row: one row of a table, its cells in HelpPageModel::cells.
//   Consecutive rows at the same quote depth and indent are one table.
// - term, definition: a definition list's term, then what it defines,
//   indented under it.
// - card: a linked card, its runs the title and its first cell, when it has
//   one, the line under the title. Consecutive cards are one grid.
// - signature: one declaration, on a bar, colored as code and wrapped.
// - caption: the line under an image, small and in the muted ink.
enum class HelpPageBlockKind : std::uint8_t {
    paragraph,
    heading,
    list_item,
    code,
    rule,
    image,
    table_row,
    term,
    definition,
    card,
    signature,
    caption,
};

// The language a code block or signature is colored as (stxlib::syntax).
// Plain text is not colored.
enum class HelpCodeLanguage : std::uint8_t { plain, cpp };

// A piece of a block's text in one style. `link` indexes the page's links,
// `image` its images for a run of an image's alternative text. `source` is
// where the text stands in the strings the page was built from (the body,
// or for a listed control's line its contents line) when those bytes read
// as the text exactly, and empty otherwise (a character reference, an
// escaped pipe in a table cell, a line break, text the page supplies): a
// view valid while those strings are, which the help index reads in place
// of a copy (help_index_source).
struct GUI_FORMS_API HelpPageRun final {
    std::string text{};
    bool bold{};
    bool italic{};
    bool code{};
    bool underline{};
    bool strikethrough{};
    bool line_break{};
    stxlib::Optional<std::size_t> link{};
    stxlib::Optional<std::size_t> image{};
    std::string_view source{};
};

// A table cell or a card's line: HelpPageModel::runs from first_run,
// run_count of them. An empty cell has no runs.
struct GUI_FORMS_API HelpPageCell final {
    std::size_t first_run{};
    std::size_t run_count{};
};

// One block. `level` is a heading's level (1 to 6) or a list item's
// nesting. `indent` counts nesting levels besides quotes and lists (the
// members under a declaration, say), each indented as a quote is. `section` is the innermost collapsible section the block lies in
// (a section's heading is not in its own section). `anchor` is a heading's
// fragment name (help_heading_anchor), or a listed control's stable ID for a
// help-line entry, so a link or F1 can scroll to it. `image` indexes the
// page's images for an image block.
struct GUI_FORMS_API HelpPageBlock final {
    HelpPageBlockKind kind{HelpPageBlockKind::paragraph};
    std::size_t level{};
    std::size_t quote_depth{};
    MarkdownListMarker marker{MarkdownListMarker::bullet};
    std::uint32_t ordinal{};
    MarkdownAlignment alignment{MarkdownAlignment::left};
    HelpCalloutKind callout{HelpCalloutKind::none};
    stxlib::Optional<std::size_t> section{};
    std::string anchor{};
    stxlib::Optional<std::size_t> image{};
    std::size_t indent{};
    // A table row of header cells.
    bool header{};
    // A code block's or a signature's language.
    HelpCodeLanguage language{HelpCodeLanguage::plain};
    // The block's runs: HelpPageModel::runs from first_run, run_count of them.
    std::size_t first_run{};
    std::size_t run_count{};
    // A table row's cells, or a card's line: HelpPageModel::cells from
    // first_cell, cell_count of them.
    std::size_t first_cell{};
    std::size_t cell_count{};
};

// A collapsible section: its heading block, the first block after it, and
// whether it starts open.
struct GUI_FORMS_API HelpPageSection final {
    std::size_t heading{};
    std::size_t end{};
    bool initially_open{};
};

struct GUI_FORMS_API HelpPageLink final {
    HelpLinkKind kind{HelpLinkKind::external};
    std::string target{};
    std::string fragment{};
    // A topic or popup link's target title, when the page was built from a
    // section: printing shows it in brackets after the link.
    std::string target_title{};
};

struct GUI_FORMS_API HelpPageImage final {
    std::string source{};
    std::string alternative{};
};

struct GUI_FORMS_API HelpPageModel final {
    std::string stable_id{};
    std::string title{};
    // A field came from the built-in language while a translation is in
    // force: the page marks it.
    bool fallback{};
    std::vector<HelpPageBlock> blocks{};
    std::vector<HelpPageRun> runs{};
    std::vector<HelpPageCell> cells{};
    std::vector<HelpPageLink> links{};
    std::vector<HelpPageImage> images{};
    std::vector<HelpPageSection> sections{};

    // The block whose anchor is `anchor`, or none.
    [[nodiscard]] stxlib::Optional<std::size_t> find_anchor(std::string_view anchor) const noexcept;
    // Ends every element's lifetime; capacity remains.
    void clear() noexcept;
};

// A heading's fragment name: ASCII letters folded to lower case, digits
// and non-ASCII bytes kept, every other run of bytes one '-', with no '-'
// at either end. `anchor` is replaced.
GUI_FORMS_API void help_heading_anchor(std::string_view heading, std::string& anchor);

// Builds `page` from a record's title and body. On a markdown failure the
// page holds the title only and the result says why. `page` is replaced.
[[nodiscard]] GUI_FORMS_API MarkdownParseResult build_help_page(std::string_view stable_id, std::string_view title,
                                                  std::string_view body, HelpPageModel& page,
                                                  const MarkdownLimits& limits = {});

// Builds the page of record `record` of `section`: its body, then one list
// entry per control listed on the page (HelpContentsLine), with the
// control's title in bold and its help line, anchored at its stable ID.
[[nodiscard]] GUI_FORMS_API MarkdownParseResult build_help_page(const HelpBookSection& section, std::size_t record,
                                                  HelpPageModel& page, const MarkdownLimits& limits = {});

} // namespace gui_forms
