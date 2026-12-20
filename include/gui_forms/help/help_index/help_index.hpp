#pragma once

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/help/helpbook_section/helpbook_section.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms {

// HelpIndex: the help book's address space and search engine, and the four
// calls a model makes on it (outline, read, search, symbol). It is Pocket
// Reference's engine (ReferenceIndex), moved into GUI.Forms so one engine
// serves the help window, Pocket Reference and the help tools a model calls
// (helpbook_search): people and models get the same results. Built once
// from a HelpIndexSource; never changed after, so it may be read from any
// thread.
//
// The section model:
//
// - a section is a row of the source; its parent is the nearest row above
//   it one level up, so a section's subtree is one run of rows;
// - a section's blocks are the source's blocks that name it, in source
//   order.
//
// The search has no relevance number. Names: the folded title of every
// section and the qualified and last names of every symbol, sorted,
// matched exactly, from the first letter, or one letter away. Words: an
// index from each folded word to the sections that hold it; which block
// holds all the words, the phrase and the snippet are then decided by
// reading those sections' own text. A word and its plural are read as one
// word, by the source's plural suffixes (a short list per language, empty
// by default: nothing guesses); a word the text never uses is offered its
// one-letter neighbours, as corrections marked apart from exact hits
// (HelpSearchHit::corrected). One-letter slips are a scan of the sorted names
// or words with a length filter and a linear check, no index. The phrasing
// table leads from the words people bring to where the book speaks of
// them. Results come in labelled groups in document order, each hit saying
// why it is there, and a reply says what was searched, the count of each
// group and that it is complete.
//
// Folding is fold_help_text's (Unicode case folding, compatibility
// decomposition, Latin diacritics dropped). A word is a run of word code
// points: ASCII letters and digits, and every other code point that does
// not fold to a separator. A run of ASCII alone is cut at its CamelCase
// joins as [A-Z]+(?![a-z])|[A-Z]?[a-z]+|[0-9]+, each piece a word, the run
// joined also a word at its first piece; any other run is folded whole and
// split where folding made separators. One-letter slips count bytes;
// snippets and cuts count code points. tools/help_index_oracle.py reads the
// same rules from the same fold tables.

// One row of a reply: its kind, then its fields.
using HelpReplyRow = std::vector<std::string>;

// A reply of the model calls: the first row `generation <generation>`,
// the last `ok <call>` or `error <message>`.
struct GUI_FORMS_API HelpReply final {
    std::vector<HelpReplyRow> rows{};
};

[[nodiscard]] GUI_FORMS_API bool help_reply_succeeded(const HelpReply& reply) noexcept;
// The rows as text: fields joined by tabs, rows by newlines, every control
// byte inside a field (tab and newline among them) a space, so no text of
// the book can begin a row or forge a line of the protocol it travels in.
[[nodiscard]] GUI_FORMS_API std::string help_reply_text(const HelpReply& reply);
// The same rows as one JSON object, {"rows":[["generation","..."],...]}.
[[nodiscard]] GUI_FORMS_API std::string help_reply_json(const HelpReply& reply);

// The groups of a search's results, in the order a reply gives them.
enum class HelpSearchGroup : std::uint8_t {
    address,
    name,
    name_begins,
    name_near,
    title,
    phrase,
    paragraph,
    section,
    phrasing,
};
inline constexpr std::size_t help_search_group_count = 9U;
// A group's id ("name-begins") and label ("name begins with it").
[[nodiscard]] GUI_FORMS_API std::string_view help_search_group_id(HelpSearchGroup group) noexcept;
[[nodiscard]] GUI_FORMS_API std::string_view help_search_group_label(HelpSearchGroup group) noexcept;

inline constexpr std::size_t help_no_section = static_cast<std::size_t>(-1);
// A hit's block when it was found in the section's title.
inline constexpr std::ptrdiff_t help_title_block = -1;

// One hit: its section, the block it was found in (help_title_block for
// the section's title), the word position its snippet starts from, and why
// it is there.
struct GUI_FORMS_API HelpSearchHit final {
    std::size_t section{};
    std::ptrdiff_t block{help_title_block};
    std::size_t position{};
    std::string why{};
    // A correction: the hit reads a query word the text does not hold as
    // its spelling neighbour (`why` ends "(near spelling: typed → word)"),
    // or is a name one letter away. Never an exact hit.
    bool corrected{};
};

inline constexpr std::size_t help_default_search_limit = 5U;

// What to search for. Empty scope, group and cursor mean none. A cursor is
// one a reply's `more` row gave; `names_only` (the window's as-you-type
// list) leaves out every group after the names.
struct GUI_FORMS_API HelpSearchRequest final {
    std::string query{};
    std::string scope{};
    std::string group{};
    std::string cursor{};
    std::size_t limit{help_default_search_limit};
    bool names_only{};
};

// A search that ran: the query as searched, the sections it covered (first
// to last), every group's hits, the notes (a word read with its plural, a
// word not in the text) and where the cursor's group starts.
struct GUI_FORMS_API HelpSearchFound final {
    std::string query{};
    bool scoped{};
    std::size_t first{};
    std::size_t last{};
    std::array<std::vector<HelpSearchHit>, help_search_group_count> groups{};
    std::vector<std::string> notes{};
    std::size_t cursor_start{};

    // Every hit of every group, the empty groups left out.
    [[nodiscard]] std::size_t hit_count() const noexcept;
};

// A search that was refused: why, and the addresses it might have meant.
struct GUI_FORMS_API HelpSearchRefusal final {
    std::string message{};
    std::vector<std::string> suggestions{};
};

class GUI_FORMS_API HelpSearchOutcome final {
public:
    [[nodiscard]] static HelpSearchOutcome found(HelpSearchFound result);
    [[nodiscard]] static HelpSearchOutcome refused(HelpSearchRefusal refusal);
    [[nodiscard]] const HelpSearchFound* found_result() const noexcept;
    [[nodiscard]] const HelpSearchRefusal* refusal() const noexcept;

private:
    explicit HelpSearchOutcome(std::variant<HelpSearchFound, HelpSearchRefusal> state) : state_(std::move(state)) {}
    std::variant<HelpSearchFound, HelpSearchRefusal> state_;
};

// Where a section is shown: its page, and the anchor in it ("" for the
// page's top).
struct GUI_FORMS_API HelpIndexPlace final {
    std::string page{};
    std::string anchor{};
};

// The kinds of block the index keeps, named as replies name them.
enum class HelpIndexTextKind : std::uint8_t {
    para,
    item,
    row,
    code,
    sig,
    member,
    note,
    figure,
};

// One section of the source, in reading order. `symbol` is the qualified
// name a symbol's section documents (Pocket Reference's C++ names), empty
// for any other section.
struct GUI_FORMS_API HelpIndexSectionRow final {
    std::size_t depth{};
    std::string address{};
    std::string page{};
    std::string anchor{};
    std::string kind{};
    std::string title{};
    std::string symbol{};
};

// One piece of a block's text. `view` is text its owner keeps (a help
// section's records and contents: help_index_source), which the index reads
// in place and never copies: the owner keeps it alive and unchanged while
// the index lives. With an empty `view`, `kept` is text the index keeps
// itself: the few bytes the owner spells otherwise than the text reads (a
// character reference's character, a line break, a table's cell separator)
// and a source that owns no text of its own (a test's).
struct GUI_FORMS_API HelpIndexPiece final {
    std::string_view view{};
    std::string kept{};
};

// One block of text, given to section `section` (an index into the
// source's sections). `name` is a list item's level, a note's kind, a
// figure's target or a member's name. The text is `pieces` end to end, or
// `text` (which the index keeps) for a block without pieces; a block with
// both is refused (HelpIndex::build).
struct GUI_FORMS_API HelpIndexBlock final {
    std::size_t section{};
    HelpIndexTextKind kind{HelpIndexTextKind::para};
    std::string name{};
    std::string text{};
    std::vector<HelpIndexPiece> pieces{};
};

// A row of the phrasing table: words people bring, the address where the
// book speaks of them, and what says so.
struct GUI_FORMS_API HelpPhrasingRow final {
    std::string say{};
    std::string means{};
    std::string via{};
};

// What an index is built from.
struct GUI_FORMS_API HelpIndexSource final {
    // Every reply names it, and a cursor of another generation is refused.
    std::string generation{};
    std::vector<HelpIndexSectionRow> sections{};
    // Blocks of one section in its reading order; the sections in any order.
    std::vector<HelpIndexBlock> blocks{};
    std::vector<HelpPhrasingRow> phrasing{};
    // The language's plural suffixes, folded ("s", "es"): a word of four
    // bytes or more and the word with a suffix added or taken away are read
    // as one when both are in the text. Empty reads every word exactly.
    std::vector<std::string> plural_suffixes{};
};

// The folded words of `text` as the index reads them, in order, one entry a
// word position (a CamelCase run's joined form is not a position). Fills
// `words`, cleared first.
GUI_FORMS_API void help_index_words(std::string_view text, std::vector<std::string>& words);

class GUI_FORMS_API HelpIndex final {
public:
    // The index of `source`. Takes the addresses, titles, names and kept
    // text it holds, and reads each piece's view in place (HelpIndexPiece):
    // the views' owner outlives the index and does not change them. Throws
    // std::length_error when the source has more sections than an index
    // holds (2^32 - 1), and std::invalid_argument when a block names a
    // section the source does not have or has both text and pieces.
    [[nodiscard]] static HelpIndex build(HelpIndexSource source);

    [[nodiscard]] const std::string& generation() const& noexcept { return generation_; }
    const std::string& generation() const&& = delete;
    [[nodiscard]] std::size_t section_count() const noexcept { return sections_.size(); }
    [[nodiscard]] std::span<const std::string> plural_suffixes() const& noexcept { return plural_suffixes_; }
    std::span<const std::string> plural_suffixes() const&& = delete;

    // The section `address` names exactly; help_no_section when none does.
    [[nodiscard]] std::size_t section_at(std::string_view address) const noexcept;
    // The section `address` names: exactly, or a name only one section has.
    [[nodiscard]] std::size_t resolve(std::string_view address) const;
    [[nodiscard]] HelpIndexPlace place(std::size_t section) const;
    [[nodiscard]] const std::string& address(std::size_t section) const& { return sections_[section].address; }
    const std::string& address(std::size_t section) const&& = delete;
    [[nodiscard]] const std::string& title(std::size_t section) const& { return sections_[section].title; }
    const std::string& title(std::size_t section) const&& = delete;
    [[nodiscard]] std::size_t depth(std::size_t section) const { return sections_[section].depth; }
    // The titles from the book's top down to the section, the top left out.
    [[nodiscard]] std::string crumb(std::size_t section) const;
    // The text around a hit, at most 150 code points.
    [[nodiscard]] std::string snippet(const HelpSearchHit& hit) const;

    // The four calls. Each reply's rows are the oracle's.
    [[nodiscard]] HelpReply outline(std::string_view address, std::int64_t depth) const;
    [[nodiscard]] HelpReply read(std::string_view address, std::int64_t offset, std::int64_t budget, bool deep) const;
    [[nodiscard]] HelpReply search(const HelpSearchRequest& request) const;
    [[nodiscard]] HelpReply symbol(std::string_view name) const;
    // A refusal that is not a search's: the generation and `error message`.
    [[nodiscard]] HelpReply refuse(std::string message) const;

    // The search the window shows and search() puts in rows.
    [[nodiscard]] HelpSearchOutcome find(const HelpSearchRequest& request) const;

private:
    // A block's text is pieces_[first_piece, first_piece + piece_count)
    // end to end, `length` bytes in all.
    struct IndexedBlock final {
        HelpIndexTextKind kind{HelpIndexTextKind::para};
        std::string name{};
        std::size_t first_piece{};
        std::size_t piece_count{};
        std::size_t length{};
    };
    // A piece: `length` bytes at `view` (the owner's text) or, with a null
    // `view`, at kept_[begin].
    struct IndexedPiece final {
        const char* view{};
        std::size_t begin{};
        std::size_t length{};
    };
    struct IndexedSection final {
        std::size_t depth{};
        std::size_t parent{help_no_section};
        // The last section of its subtree.
        std::size_t end{};
        std::string address{};
        std::string page{};
        std::string anchor{};
        std::string kind{};
        std::string title{};
        std::string symbol{};
        std::size_t first_block{};
        std::size_t block_count{};
    };
    // A folded name or word and the sections that hold it, ascending.
    struct Postings final {
        std::string key{};
        std::vector<std::uint32_t> sections{};
    };
    struct AddressEntry final {
        std::string address{};
        std::size_t section{};
    };
    struct PhrasingKey final {
        std::string key{};
        std::size_t row{};
    };
    // One query word and what it is read as: itself, with its plural, or
    // its one-letter neighbours (`missing`).
    struct Term final {
        std::string word{};
        std::vector<std::string> alternatives{};
        bool missing{};
    };

    // A block's text: in place for a block of one piece, else its pieces
    // read end to end into `scratch` (a reading buffer, overwritten).
    [[nodiscard]] std::string_view block_text(const IndexedBlock& held,
                                              std::string& scratch GUI_FORMS_LIFETIMEBOUND) const GUI_FORMS_LIFETIMEBOUND;
    // A section's blocks, in reading order.
    [[nodiscard]] std::span<const IndexedBlock> blocks_of(const IndexedSection& section) const noexcept
        GUI_FORMS_LIFETIMEBOUND;
    [[nodiscard]] std::string_view text_of(std::size_t section, std::ptrdiff_t block,
                                           std::string& scratch GUI_FORMS_LIFETIMEBOUND) const GUI_FORMS_LIFETIMEBOUND;
    [[nodiscard]] static std::string_view kind_name(HelpIndexTextKind kind) noexcept;
    [[nodiscard]] const Postings* names_for(std::string_view key) const noexcept;
    [[nodiscard]] const Postings* words_for(std::string_view key) const noexcept;
    // The keys one letter away from `typed` among the sorted names or
    // words, in their order.
    [[nodiscard]] std::vector<std::string> near(std::string_view typed, bool names) const;
    [[nodiscard]] std::vector<std::string> suggest(std::string_view text) const;
    [[nodiscard]] std::vector<std::size_t> children(std::size_t section) const;
    [[nodiscard]] std::size_t subtree_bytes(std::size_t section) const noexcept;
    void lines_of(std::size_t section, std::vector<HelpReplyRow>& lines) const;
    void find_names(const std::vector<std::string>& words, std::string_view raw, HelpSearchFound& found) const;
    void find_words(const std::vector<Term>& terms, std::size_t word_count, HelpSearchFound& found) const;
    void find_phrasing(const std::vector<std::string>& words, HelpSearchFound& found) const;
    // `word` and its plural readings that the text holds, `word` first when
    // the text holds it; none when the text holds neither.
    void plural_readings(const std::string& word, Term& term, HelpSearchFound& found) const;
    [[nodiscard]] HelpReply done(std::string_view call, std::vector<HelpReplyRow> rows) const;
    [[nodiscard]] HelpReply fail(std::string message, const std::vector<std::string>& suggestions) const;

    std::string generation_{};
    std::vector<IndexedSection> sections_{};
    std::vector<IndexedBlock> blocks_{};
    std::vector<IndexedPiece> pieces_{};
    // The text the index keeps itself (HelpIndexPiece::kept, and the text
    // of a block without pieces), end to end.
    std::string kept_{};
    // prefix_bytes_[k] is the text bytes of sections before k, so a
    // subtree's is a difference.
    std::vector<std::size_t> prefix_bytes_{};
    std::vector<AddressEntry> addresses_{};
    std::vector<Postings> names_{};
    std::vector<Postings> words_{};
    std::vector<HelpPhrasingRow> phrasing_{};
    std::vector<PhrasingKey> phrasing_keys_{};
    std::vector<std::string> plural_suffixes_{};
};

struct HelpPageModel;

// An entry of add_help_index_blocks' `opens`: the block is not indexed.
inline constexpr std::size_t help_index_skip_block = help_no_section - 1U;

// Gives the blocks of `page`, as build_help_page lays them out from a help
// section's record, to `source`'s sections, as views of the record's text
// (HelpPageRun::source; the bytes the source spells otherwise are kept):
// paragraphs, headings that open no section, list items, table rows (cells
// joined " | "), code, signatures, terms as members, callouts as notes and
// images as figures; rules and cards are not indexed. Each block goes to
// the section last opened in the page: `page_section` first, then
// opens[b] for each block b that has one there (a heading that opens a
// section is not a block itself; a signature is). help_index_skip_block
// leaves a block out; help_no_section opens nothing. The page's strings and
// the record's stay alive and unchanged while the index made from `source`
// lives.
GUI_FORMS_API void add_help_index_blocks(const HelpPageModel& page, std::size_t page_section,
                                         std::span<const std::size_t> opens, HelpIndexSource& source);

// The source of a help section's index: one section per page of the
// contents, in contents order at the page's depth, then one per heading of
// its body with an anchor (levels 1 to 3) below it, addressed
// `<stable id>#<anchor>`; the page's blocks (add_help_index_blocks), the
// listed controls' lines as items. Records without a page are left out. The
// phrasing table is the records' keywords, each leading to its record
// (`via` "keyword"). The generation is the section's language, its catalog
// revision and its format version. The blocks are views of `section`'s
// records and contents: the index made from the source lives inside the
// section (HelpBookSection::index), which owns the text.
[[nodiscard]] GUI_FORMS_API HelpIndexSource help_index_source(const HelpBookSection& section);

} // namespace gui_forms
