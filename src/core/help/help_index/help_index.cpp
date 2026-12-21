#include "gui_forms/help/help_index/help_index.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"

#include "gui_forms/help/help_page/help_page.hpp"

#include <stxlib/numeric_text.hpp>
#include <stxlib/optional.hpp>
#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace gui_forms {
namespace {

// A count in decimal, as STXlib writes numbers (the C locale's digits,
// no locale state).
[[nodiscard]] std::string decimal(const std::uint64_t value) {
    const stxlib::text::NumberText number = stxlib::text::to_text(value);
    const stxlib::TextView digits = number.view();
    return std::string(digits.data(), digits.count());
}


constexpr std::string_view crumb_separator = " \xE2\x80\xBA ";
constexpr std::string_view ellipsis = "\xE2\x80\xA6";
constexpr std::string_view arrow = " \xE2\x86\x92 ";
constexpr std::size_t snippet_width = 150U;
constexpr std::size_t snippet_lead = snippet_width / 3U;
constexpr std::size_t symbol_text_cut = 400U;
constexpr std::size_t symbols_shown = 8U;
constexpr std::size_t members_named = 14U;
constexpr std::size_t near_words_named = 6U;
constexpr std::size_t suggestions_shown = 5U;
// A plural reading needs a word this long, as a one-letter slip does.
constexpr std::size_t shortest_reading = 4U;
constexpr std::int64_t minimum_budget = 200;
constexpr std::int64_t maximum_budget = 65536;
constexpr std::int64_t maximum_outline_depth = 64;
constexpr std::size_t maximum_limit = 50U;
// The longest cursor position read: more digits is no position a reply gave.
constexpr std::size_t maximum_cursor_digits = 18U;

constexpr std::array<std::string_view, help_search_group_count> group_ids{
    {"address", "name", "name-begins", "name-near", "title", "phrase", "paragraph", "section", "phrasing"}};
constexpr std::array<std::string_view, help_search_group_count> group_labels{
    {"the address typed", "exact name", "name begins with it", "name one letter away", "words in a title or heading",
     "the phrase in text", "all words in one paragraph", "all words in one section", "related by phrasing"}};

[[nodiscard]] bool is_upper(char c) noexcept { return c >= 'A' && c <= 'Z'; }
[[nodiscard]] bool is_lower(char c) noexcept { return c >= 'a' && c <= 'z'; }
[[nodiscard]] bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }
[[nodiscard]] bool is_word_byte(char c) noexcept { return is_upper(c) || is_lower(c) || is_digit(c); }
[[nodiscard]] bool is_continuation(char c) noexcept { return (static_cast<unsigned char>(c) & 0xC0U) == 0x80U; }
[[nodiscard]] bool is_ascii(char c) noexcept { return static_cast<unsigned char>(c) < 0x80U; }

// fold_help_text into a new string.
[[nodiscard]] std::string fold(std::string_view text) {
    std::string folded;
    fold_help_text(text, folded);
    return folded;
}

// ASCII case folding of an ASCII piece (what fold_help_text does to ASCII).
[[nodiscard]] std::string fold_ascii(std::string_view text) {
    std::string folded(text);
    for (char& c : folded) {
        if (is_upper(c)) {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return folded;
}

// `text` from byte `from` on; empty when `from` is at or past the end.
// Unlike substr, it has no failure to report.
[[nodiscard]] std::string_view bytes_from(std::string_view text GUI_FORMS_LIFETIMEBOUND, std::size_t from) noexcept {
    if (from >= text.size()) {
        return {};
    }
    text.remove_prefix(from);
    return text;
}

// At most `count` bytes of `text` from byte `from`; empty when `from` is at
// or past the end. Unlike substr, it has no failure to report.
[[nodiscard]] std::string_view bytes_part(std::string_view text GUI_FORMS_LIFETIMEBOUND, std::size_t from,
                                          std::size_t count) noexcept {
    std::string_view part = bytes_from(text, from);
    if (count < part.size()) {
        part.remove_suffix(part.size() - count);
    }
    return part;
}

// The byte length of the code point at `at`: 1 for ASCII and for a byte
// that starts no well-formed sequence (which folding keeps as it is).
[[nodiscard]] std::size_t point_length(std::string_view text, std::size_t at) noexcept {
    const unsigned char lead = static_cast<unsigned char>(text[at]);
    std::size_t length = 1U;
    if (lead >= 0xC2U && lead <= 0xDFU) {
        length = 2U;
    } else if (lead >= 0xE0U && lead <= 0xEFU) {
        length = 3U;
    } else if (lead >= 0xF0U && lead <= 0xF4U) {
        length = 4U;
    }
    if (length == 1U || text.size() - at < length) {
        return 1U;
    }
    const std::string_view point = bytes_part(text, at, length);
    for (const char byte : bytes_from(point, 1U)) {
        if (!is_continuation(byte)) {
            return 1U;
        }
    }
    return length;
}

// Whether one code point belongs to a word: an ASCII letter or digit, a
// stray byte (kept as folding keeps it), a mark folding drops (part of the
// word it marks), or a code point whose fold holds a word byte.
[[nodiscard]] bool word_point(std::string_view point, std::string& scratch) {
    if (is_ascii(point[0])) {
        return is_word_byte(point[0]);
    }
    if (point.size() == 1U) {
        return true;
    }
    fold_help_text(point, scratch);
    if (scratch.empty()) {
        return true;
    }
    for (const char c : scratch) {
        if (is_word_byte(c) || !is_ascii(c)) {
            return true;
        }
    }
    return false;
}

// A maximal run of word code points: text[begin, end), and whether it is
// ASCII alone. begin == end == the text's size when there is none.
struct WordRun final {
    std::size_t begin{};
    std::size_t end{};
    bool ascii{true};
};

[[nodiscard]] WordRun next_run(std::string_view text, std::size_t at, std::string& scratch) {
    WordRun run{text.size(), text.size(), true};
    std::size_t scan = at;
    while (scan < text.size()) {
        const std::size_t length = point_length(text, scan);
        if (word_point(text.substr(scan, length), scratch)) {
            break;
        }
        scan += length;
    }
    if (scan >= text.size()) {
        return run;
    }
    run.begin = scan;
    while (scan < text.size()) {
        const std::size_t length = point_length(text, scan);
        if (!word_point(text.substr(scan, length), scratch)) {
            break;
        }
        if (!is_ascii(text[scan])) {
            run.ascii = false;
        }
        scan += length;
    }
    run.end = scan;
    return run;
}

// The pieces of one run of ASCII letters and digits: a run of capitals not
// followed by a small letter, an optional capital and small letters, or
// digits (the oracle's [A-Z]+(?![a-z])|[A-Z]?[a-z]+|[0-9]+). The views point
// into `run`.
void run_pieces(std::string_view run, std::vector<std::string_view>& pieces) {
    pieces.clear();
    std::size_t at = 0U;
    while (at < run.size()) {
        std::size_t end = at;
        if (is_upper(run[at])) {
            while (end < run.size() && is_upper(run[end])) {
                ++end;
            }
            if (end < run.size() && is_lower(run[end])) {
                if (end - at >= 2U) {
                    // The capitals but the last, which starts the next piece.
                    end -= 1U;
                } else {
                    while (end < run.size() && is_lower(run[end])) {
                        ++end;
                    }
                }
            }
        } else if (is_lower(run[at])) {
            while (end < run.size() && is_lower(run[end])) {
                ++end;
            }
        } else {
            while (end < run.size() && is_digit(run[end])) {
                ++end;
            }
        }
        pieces.push_back(run.substr(at, end - at));
        at = end;
    }
}

// One word position: its folded piece and, at the first piece of a
// CamelCase run, the run joined and folded (empty otherwise).
struct Token final {
    std::string piece{};
    std::string joined{};
};

// The scratch storage of a tokenizing pass, reused between texts.
struct TokenScratch final {
    std::string point{};
    std::string folded{};
    std::vector<std::string_view> pieces{};
};

// Appends the tokens of one run to `tokens`.
void run_tokens(std::string_view run, bool ascii, TokenScratch& scratch, std::vector<Token>& tokens) {
    if (ascii) {
        run_pieces(run, scratch.pieces);
        const std::size_t first = tokens.size();
        for (const std::string_view piece : scratch.pieces) {
            tokens.push_back(Token{fold_ascii(piece), std::string()});
        }
        if (scratch.pieces.size() > 1U) {
            tokens[first].joined = fold_ascii(run);
        }
        return;
    }
    fold_help_text(run, scratch.folded);
    split_help_words(scratch.folded, scratch.pieces);
    for (const std::string_view piece : scratch.pieces) {
        tokens.push_back(Token{std::string(piece), std::string()});
    }
}

// The number of word positions one run holds.
[[nodiscard]] std::size_t run_positions(std::string_view run, bool ascii, TokenScratch& scratch) {
    if (ascii) {
        run_pieces(run, scratch.pieces);
        return scratch.pieces.size();
    }
    fold_help_text(run, scratch.folded);
    split_help_words(scratch.folded, scratch.pieces);
    return scratch.pieces.size();
}

// The folded words of `text` in order, one entry a position.
void tokenize(std::string_view text, TokenScratch& scratch, std::vector<Token>& tokens) {
    tokens.clear();
    std::size_t at = 0U;
    while (at < text.size()) {
        const WordRun run = next_run(text, at, scratch.point);
        if (run.begin >= text.size()) {
            break;
        }
        run_tokens(text.substr(run.begin, run.end - run.begin), run.ascii, scratch, tokens);
        at = run.end;
    }
}

[[nodiscard]] bool token_is(const Token& token, std::string_view word) noexcept {
    return token.piece == word || (!token.joined.empty() && token.joined == word);
}

[[nodiscard]] bool token_is_any(const Token& token, const std::vector<std::string>& words) noexcept {
    for (const std::string& word : words) {
        if (token_is(token, word)) {
            return true;
        }
    }
    return false;
}

// True when `b` is `a` with one byte wrong, missing, extra, or two
// neighbours swapped. Linear, no matrix.
[[nodiscard]] bool one_edit(std::string_view a, std::string_view b) noexcept {
    if (a == b) {
        return false;
    }
    const std::size_t la = a.size();
    const std::size_t lb = b.size();
    if ((la > lb ? la - lb : lb - la) > 1U) {
        return false;
    }
    std::size_t i = 0U;
    const std::size_t shorter = std::min(la, lb);
    while (i < shorter && a[i] == b[i]) {
        ++i;
    }
    if (la == lb) {
        if (bytes_from(a, i + 1U) == bytes_from(b, i + 1U)) {
            return true;
        }
        // Two neighbours swapped: a's pair at i is b's pair reversed.
        const std::string_view a_pair = bytes_part(a, i, 2U);
        const std::string_view b_pair = bytes_part(b, i, 2U);
        return a_pair.size() == 2U && b_pair.size() == 2U && a_pair.front() == b_pair.back() &&
               a_pair.back() == b_pair.front() && bytes_from(a, i + 2U) == bytes_from(b, i + 2U);
    }
    if (la > lb) {
        return bytes_from(a, i + 1U) == bytes_from(b, i);
    }
    return bytes_from(a, i) == bytes_from(b, i + 1U);
}

[[nodiscard]] std::string what_changed(std::string_view typed, std::string_view word) {
    if (typed.size() == word.size()) {
        std::size_t i = 0U;
        while (i < typed.size() && typed[i] == word[i]) {
            ++i;
        }
        const bool swapped = typed.substr(i + 1U) != word.substr(i + 1U);
        return swapped ? "two letters swapped" : "one letter different";
    }
    return typed.size() < word.size() ? "one letter missing" : "one letter extra";
}

[[nodiscard]] std::size_t code_points(std::string_view text) noexcept {
    std::size_t count = 0U;
    for (const char c : text) {
        if (!is_continuation(c)) {
            ++count;
        }
    }
    return count;
}

// The byte offset of code point `index` in `text`; its size when `index` is
// at or past the end.
[[nodiscard]] std::size_t byte_of_code_point(std::string_view text, std::size_t index) noexcept {
    std::size_t seen = 0U;
    for (std::size_t at = 0U; at < text.size(); ++at) {
        if (is_continuation(text[at])) {
            continue;
        }
        if (seen == index) {
            return at;
        }
        ++seen;
    }
    return text.size();
}

[[nodiscard]] std::string_view cut_code_points(std::string_view text GUI_FORMS_LIFETIMEBOUND, std::size_t start, std::size_t count) noexcept {
    const std::size_t begin = byte_of_code_point(text, start);
    const std::string_view rest = bytes_from(text, begin);
    return bytes_part(rest, 0U, byte_of_code_point(rest, count));
}

[[nodiscard]] std::string_view trim(std::string_view text GUI_FORMS_LIFETIMEBOUND) noexcept {
    constexpr std::string_view space = " \t\n\r\f\v";
    const std::size_t first = text.find_first_not_of(space);
    if (first == std::string_view::npos) {
        return {};
    }
    const std::size_t last = text.find_last_not_of(space);
    return bytes_part(text, first, last - first + 1U);
}

[[nodiscard]] std::string join(const std::vector<std::string>& parts, std::string_view separator) {
    std::string joined;
    for (std::size_t index = 0U; index < parts.size(); ++index) {
        if (index > 0U) {
            joined += separator;
        }
        joined += parts[index];
    }
    return joined;
}

void add_unique(std::vector<std::string>& list, std::string value) {
    if (std::find(list.begin(), list.end(), value) == list.end()) {
        list.push_back(std::move(value));
    }
}

struct HitBefore final {
    bool operator()(const HelpSearchHit& left, const HelpSearchHit& right) const {
        if (left.section != right.section) {
            return left.section < right.section;
        }
        if (left.block != right.block) {
            return left.block < right.block;
        }
        if (left.position != right.position) {
            return left.position < right.position;
        }
        return left.why < right.why;
    }
};

struct HitSame final {
    bool operator()(const HelpSearchHit& left, const HelpSearchHit& right) const {
        return left.section == right.section && left.block == right.block && left.position == right.position &&
               left.why == right.why;
    }
};

// Sorted by section, block, position and why, each hit once (the oracle's
// sorted set).
void sort_unique(std::vector<HelpSearchHit>& hits) {
    std::sort(hits.begin(), hits.end(), HitBefore{});
    const std::vector<HelpSearchHit>::iterator kept = std::unique(hits.begin(), hits.end(), HitSame{});
    hits.erase(kept, hits.end());
}

// Sorted ascending, each section once.
[[nodiscard]] std::vector<std::uint32_t> merge_unique(const std::vector<std::uint32_t>& left,
                                                      const std::vector<std::uint32_t>& right) {
    std::vector<std::uint32_t> merged;
    merged.reserve(left.size() + right.size());
    std::set_union(left.begin(), left.end(), right.begin(), right.end(), std::back_inserter(merged));
    return merged;
}

[[nodiscard]] std::vector<std::uint32_t> intersect(const std::vector<std::uint32_t>& left,
                                                   const std::vector<std::uint32_t>& right) {
    std::vector<std::uint32_t> both;
    std::set_intersection(left.begin(), left.end(), right.begin(), right.end(), std::back_inserter(both));
    return both;
}

[[nodiscard]] HelpReplyRow row_of(std::initializer_list<std::string_view> fields) {
    HelpReplyRow row;
    row.reserve(fields.size());
    for (const std::string_view field : fields) {
        row.emplace_back(field);
    }
    return row;
}

[[nodiscard]] std::size_t row_bytes(const HelpReplyRow& row) noexcept {
    std::size_t bytes = row.size();
    for (const std::string& field : row) {
        bytes += field.size();
    }
    return bytes;
}

struct NamePair final {
    std::string key{};
    std::uint32_t section{};
};

struct NamePairBefore final {
    bool operator()(const NamePair& left, const NamePair& right) const {
        if (left.key != right.key) {
            return left.key < right.key;
        }
        return left.section < right.section;
    }
};

struct BlockSectionBefore final {
    bool operator()(const HelpIndexBlock& left, const HelpIndexBlock& right) const {
        return left.section < right.section;
    }
};

} // namespace

// ---------------------------------------------------------------- replies

bool help_reply_succeeded(const HelpReply& reply) noexcept {
    return !reply.rows.empty() && !reply.rows.back().empty() && reply.rows.back()[0] == "ok";
}

std::string help_reply_text(const HelpReply& reply) {
    std::string text;
    for (std::size_t row = 0U; row < reply.rows.size(); ++row) {
        if (row > 0U) {
            text.push_back('\n');
        }
        const HelpReplyRow& fields = reply.rows[row];
        for (std::size_t index = 0U; index < fields.size(); ++index) {
            if (index > 0U) {
                text.push_back('\t');
            }
            for (const char c : fields[index]) {
                const unsigned char byte = static_cast<unsigned char>(c);
                text.push_back(byte < 0x20U || byte == 0x7FU ? ' ' : c);
            }
        }
    }
    return text;
}

std::string help_reply_json(const HelpReply& reply) {
    constexpr std::string_view hex = "0123456789abcdef";
    std::string json = "{\"rows\":[";
    for (std::size_t row = 0U; row < reply.rows.size(); ++row) {
        if (row > 0U) {
            json.push_back(',');
        }
        json.push_back('[');
        const HelpReplyRow& fields = reply.rows[row];
        for (std::size_t index = 0U; index < fields.size(); ++index) {
            if (index > 0U) {
                json.push_back(',');
            }
            json.push_back('"');
            for (const char c : fields[index]) {
                const unsigned char byte = static_cast<unsigned char>(c);
                if (c == '"') {
                    json += "\\\"";
                } else if (c == '\\') {
                    json += "\\\\";
                } else if (c == '\n') {
                    json += "\\n";
                } else if (c == '\r') {
                    json += "\\r";
                } else if (c == '\t') {
                    json += "\\t";
                } else if (c == '\b') {
                    json += "\\b";
                } else if (c == '\f') {
                    json += "\\f";
                } else if (byte < 0x20U) {
                    json += "\\u00";
                    json.push_back(hex[byte >> 4U]);
                    json.push_back(hex[byte & 0x0FU]);
                } else {
                    json.push_back(c);
                }
            }
            json.push_back('"');
        }
        json.push_back(']');
    }
    json += "]}";
    return json;
}

std::string_view help_search_group_id(HelpSearchGroup group) noexcept {
    return group_ids[static_cast<std::size_t>(group)];
}

std::string_view help_search_group_label(HelpSearchGroup group) noexcept {
    return group_labels[static_cast<std::size_t>(group)];
}

std::size_t HelpSearchFound::hit_count() const noexcept {
    std::size_t count = 0U;
    for (const std::vector<HelpSearchHit>& group : groups) {
        count += group.size();
    }
    return count;
}

HelpSearchOutcome HelpSearchOutcome::found(HelpSearchFound result) {
    HelpSearchOutcome outcome{
        std::variant<HelpSearchFound, HelpSearchRefusal>(std::in_place_type<HelpSearchFound>, std::move(result))};
    return outcome;
}

HelpSearchOutcome HelpSearchOutcome::refused(HelpSearchRefusal refusal) {
    HelpSearchOutcome outcome{
        std::variant<HelpSearchFound, HelpSearchRefusal>(std::in_place_type<HelpSearchRefusal>, std::move(refusal))};
    return outcome;
}

const HelpSearchFound* HelpSearchOutcome::found_result() const noexcept {
    return std::get_if<HelpSearchFound>(&state_);
}

const HelpSearchRefusal* HelpSearchOutcome::refusal() const noexcept {
    return std::get_if<HelpSearchRefusal>(&state_);
}

void help_index_words(std::string_view text, std::vector<std::string>& words) {
    words.clear();
    TokenScratch scratch{};
    std::vector<Token> tokens;
    tokenize(text, scratch, tokens);
    words.reserve(tokens.size());
    for (Token& token : tokens) {
        words.push_back(std::move(token.piece));
    }
}

// ---------------------------------------------------------------- building

HelpIndex HelpIndex::build(HelpIndexSource source) {
    HelpIndex index;
    index.generation_ = std::move(source.generation);
    const std::vector<HelpIndexSectionRow>& rows = source.sections;
    if (rows.size() >= static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max())) {
        throw std::length_error("The help index source has more sections than an index can hold.");
    }
    for (const HelpIndexBlock& block : source.blocks) {
        if (block.section >= rows.size()) {
            throw std::invalid_argument("A help index block names a section the source does not have.");
        }
        if (!block.text.empty() && !block.pieces.empty()) {
            throw std::invalid_argument("A help index block has both text and pieces.");
        }
    }
    index.sections_.reserve(rows.size());
    index.addresses_.reserve(rows.size());
    std::vector<std::size_t> open;
    for (std::size_t k = 0U; k < rows.size(); ++k) {
        const HelpIndexSectionRow& row = rows[k];
        while (!open.empty() && index.sections_[open.back()].depth >= row.depth) {
            open.pop_back();
        }
        IndexedSection section{};
        section.depth = row.depth;
        section.parent = open.empty() ? help_no_section : open.back();
        section.end = k;
        section.address = row.address;
        section.page = row.page;
        section.anchor = row.anchor;
        section.kind = row.kind;
        section.title = row.title;
        section.symbol = row.symbol;
        index.sections_.push_back(std::move(section));
        open.push_back(k);
        index.addresses_.push_back(AddressEntry{row.address, k});
    }
    for (std::vector<IndexedSection>::const_reverse_iterator walked = index.sections_.crbegin();
         walked != index.sections_.crend(); ++walked) {
        const IndexedSection& section = *walked;
        if (section.parent != help_no_section) {
            index.sections_[section.parent].end = std::max(index.sections_[section.parent].end, section.end);
        }
    }
    struct AddressBefore final {
        bool operator()(const AddressEntry& left, const AddressEntry& right) const {
            if (left.address != right.address) {
                return left.address < right.address;
            }
            return left.section < right.section;
        }
    };
    std::sort(index.addresses_.begin(), index.addresses_.end(), AddressBefore{});
    // A repeated address keeps its last section, as the oracle's table does.
    std::vector<AddressEntry> unique_addresses;
    unique_addresses.reserve(index.addresses_.size());
    for (std::vector<AddressEntry>::iterator entry = index.addresses_.begin(); entry != index.addresses_.end();
         ++entry) {
        const std::vector<AddressEntry>::iterator next = std::next(entry);
        if (next != index.addresses_.end() && (*next).address == (*entry).address) {
            continue;
        }
        unique_addresses.push_back(std::move(*entry));
    }
    index.addresses_ = std::move(unique_addresses);

    // A section's blocks in their reading order, which a stable sort keeps.
    std::stable_sort(source.blocks.begin(), source.blocks.end(), BlockSectionBefore{});
    // The index keeps only text no owner holds: a block's own text and its
    // kept pieces. A view is read in place.
    std::size_t kept_bytes = 0U;
    std::size_t piece_total = 0U;
    for (const HelpIndexBlock& block : source.blocks) {
        kept_bytes += block.text.size();
        piece_total += block.pieces.empty() ? 1U : block.pieces.size();
        for (const HelpIndexPiece& piece : block.pieces) {
            kept_bytes += piece.view.empty() ? piece.kept.size() : 0U;
        }
    }
    index.kept_.reserve(kept_bytes);
    index.pieces_.reserve(piece_total);
    index.blocks_.reserve(source.blocks.size());
    for (HelpIndexBlock& block : source.blocks) {
        IndexedSection& section = index.sections_[block.section];
        if (section.block_count == 0U) {
            section.first_block = index.blocks_.size();
        }
        ++section.block_count;
        IndexedBlock held{block.kind, std::move(block.name), index.pieces_.size(), 0U, 0U};
        if (block.pieces.empty()) {
            index.pieces_.push_back(IndexedPiece{nullptr, index.kept_.size(), block.text.size()});
            index.kept_ += block.text;
            held.length = block.text.size();
        }
        for (const HelpIndexPiece& piece : block.pieces) {
            if (!piece.view.empty()) {
                index.pieces_.push_back(IndexedPiece{piece.view.data(), 0U, piece.view.size()});
                held.length += piece.view.size();
            } else if (!piece.kept.empty()) {
                index.pieces_.push_back(IndexedPiece{nullptr, index.kept_.size(), piece.kept.size()});
                index.kept_ += piece.kept;
                held.length += piece.kept.size();
            }
        }
        held.piece_count = index.pieces_.size() - held.first_piece;
        index.blocks_.push_back(std::move(held));
    }
    source.blocks.clear();
    // prefix_bytes_[k] is the bytes of every section before k.
    index.prefix_bytes_.clear();
    index.prefix_bytes_.reserve(index.sections_.size() + 1U);
    std::size_t before = 0U;
    index.prefix_bytes_.push_back(before);
    for (const IndexedSection& section : index.sections_) {
        for (const IndexedBlock& block : index.blocks_of(section)) {
            before += block.length;
        }
        index.prefix_bytes_.push_back(before);
    }

    // Names: every section's folded title, and a symbol's qualified and last
    // names, each once a section.
    std::vector<NamePair> name_pairs;
    name_pairs.reserve(index.sections_.size() * 2U);
    for (std::size_t k = 0U; k < index.sections_.size(); ++k) {
        const IndexedSection& section = index.sections_[k];
        std::vector<std::string> keys;
        keys.push_back(fold(section.title));
        if (!section.symbol.empty()) {
            add_unique(keys, fold(section.symbol));
            const std::size_t last = section.symbol.rfind("::");
            const std::string_view whole(section.symbol);
            add_unique(keys, fold(last == std::string::npos ? whole : whole.substr(last + 2U)));
        }
        for (std::string& key : keys) {
            name_pairs.push_back(NamePair{std::move(key), static_cast<std::uint32_t>(k)});
        }
    }
    std::sort(name_pairs.begin(), name_pairs.end(), NamePairBefore{});
    for (NamePair& pair : name_pairs) {
        if (index.names_.empty() || index.names_.back().key != pair.key) {
            index.names_.push_back(Postings{std::move(pair.key), {}});
        }
        index.names_.back().sections.push_back(pair.section);
    }

    // Words: each folded word (and CamelCase run) to the sections whose title
    // or text holds it.
    std::unordered_map<std::string, std::vector<std::uint32_t>> words;
    TokenScratch scratch{};
    std::vector<Token> tokens;
    std::string reading;
    for (std::size_t k = 0U; k < index.sections_.size(); ++k) {
        const IndexedSection& section = index.sections_[k];
        const std::uint32_t at = static_cast<std::uint32_t>(k);
        // The title, then each block's text.
        const std::span<const IndexedBlock> section_blocks = index.blocks_of(section);
        for (std::size_t b = 0U; b <= section_blocks.size(); ++b) {
            const std::string_view text = b == 0U ? std::string_view(section.title)
                                                  : index.block_text(section_blocks.subspan(b - 1U).front(), reading);
            tokenize(text, scratch, tokens);
            for (const Token& token : tokens) {
                std::vector<std::uint32_t>& piece = words[token.piece];
                if (piece.empty() || piece.back() != at) {
                    piece.push_back(at);
                }
                if (!token.joined.empty()) {
                    std::vector<std::uint32_t>& joined = words[token.joined];
                    if (joined.empty() || joined.back() != at) {
                        joined.push_back(at);
                    }
                }
            }
        }
    }
    index.words_.reserve(words.size());
    for (std::unordered_map<std::string, std::vector<std::uint32_t>>::iterator entry = words.begin();
         entry != words.end(); ++entry) {
        index.words_.push_back(Postings{(*entry).first, std::move((*entry).second)});
    }
    words.clear();
    struct PostingsBefore final {
        bool operator()(const Postings& left, const Postings& right) const { return left.key < right.key; }
    };
    std::sort(index.words_.begin(), index.words_.end(), PostingsBefore{});

    // The phrasing table, by the words of what people say.
    index.phrasing_ = std::move(source.phrasing);
    index.phrasing_keys_.reserve(index.phrasing_.size());
    for (std::size_t k = 0U; k < index.phrasing_.size(); ++k) {
        tokenize(index.phrasing_[k].say, scratch, tokens);
        std::vector<std::string> said;
        said.reserve(tokens.size());
        for (const Token& token : tokens) {
            said.push_back(token.piece);
        }
        index.phrasing_keys_.push_back(PhrasingKey{join(said, " "), k});
    }
    struct PhrasingBefore final {
        bool operator()(const PhrasingKey& left, const PhrasingKey& right) const { return left.key < right.key; }
    };
    std::stable_sort(index.phrasing_keys_.begin(), index.phrasing_keys_.end(), PhrasingBefore{});

    // The plural suffixes, folded, each once, the empty one left out.
    for (const std::string& suffix : source.plural_suffixes) {
        std::string folded = fold(trim(suffix));
        if (!folded.empty()) {
            add_unique(index.plural_suffixes_, std::move(folded));
        }
    }
    return index;
}

// ---------------------------------------------------------------- lookups

std::span<const HelpIndex::IndexedBlock> HelpIndex::blocks_of(const IndexedSection& section) const noexcept {
    return std::span<const IndexedBlock>(blocks_).subspan(section.first_block, section.block_count);
}

std::string_view HelpIndex::block_text(const IndexedBlock& held, std::string& scratch) const {
    if (held.piece_count == 0U) {
        return {};
    }
    if (held.piece_count == 1U) {
        const IndexedPiece& piece = pieces_[held.first_piece];
        if (piece.view != nullptr) {
            return std::string_view(piece.view, piece.length);
        }
        return std::string_view(kept_).substr(piece.begin, piece.length);
    }
    scratch.clear();
    scratch.reserve(held.length);
    for (const IndexedPiece& piece : std::span<const IndexedPiece>(pieces_).subspan(held.first_piece, held.piece_count)) {
        if (piece.view != nullptr) {
            scratch.append(piece.view, piece.length);
        } else {
            scratch.append(kept_, piece.begin, piece.length);
        }
    }
    return scratch;
}

std::string_view HelpIndex::text_of(std::size_t section, std::ptrdiff_t block, std::string& scratch) const {
    if (block == help_title_block) {
        return sections_[section].title;
    }
    return block_text(blocks_of(sections_[section])[static_cast<std::size_t>(block)], scratch);
}

std::string_view HelpIndex::kind_name(HelpIndexTextKind kind) noexcept {
    switch (kind) {
    case HelpIndexTextKind::para:
        return "para";
    case HelpIndexTextKind::item:
        return "item";
    case HelpIndexTextKind::row:
        return "row";
    case HelpIndexTextKind::code:
        return "code";
    case HelpIndexTextKind::sig:
        return "sig";
    case HelpIndexTextKind::member:
        return "member";
    case HelpIndexTextKind::note:
        return "note";
    case HelpIndexTextKind::figure:
        return "figure";
    default:
        // An enumerator outside the declared set reads as a paragraph.
        break;
    }
    return "para";
}

namespace {

struct KeyBefore final {
    template <typename Entry> bool operator()(const Entry& entry, std::string_view key) const {
        return std::string_view(entry.key) < key;
    }
};

struct AddressKeyBefore final {
    template <typename Entry> bool operator()(const Entry& entry, std::string_view key) const {
        return std::string_view(entry.address) < key;
    }
};

} // namespace

const HelpIndex::Postings* HelpIndex::names_for(std::string_view key) const noexcept {
    const std::vector<Postings>::const_iterator found = std::lower_bound(names_.begin(), names_.end(), key, KeyBefore{});
    if (found == names_.end() || (*found).key != key) {
        return nullptr;
    }
    return &*found;
}

const HelpIndex::Postings* HelpIndex::words_for(std::string_view key) const noexcept {
    const std::vector<Postings>::const_iterator found = std::lower_bound(words_.begin(), words_.end(), key, KeyBefore{});
    if (found == words_.end() || (*found).key != key) {
        return nullptr;
    }
    return &*found;
}

std::size_t HelpIndex::section_at(std::string_view address) const noexcept {
    const std::vector<AddressEntry>::const_iterator found =
        std::lower_bound(addresses_.begin(), addresses_.end(), address, AddressKeyBefore{});
    if (found == addresses_.end() || (*found).address != address) {
        return help_no_section;
    }
    return (*found).section;
}

std::size_t HelpIndex::resolve(std::string_view address) const {
    const std::size_t exact = section_at(address);
    if (exact != help_no_section) {
        return exact;
    }
    const Postings* named = names_for(fold(address));
    if (named == nullptr || (*named).sections.size() != 1U) {
        return help_no_section;
    }
    return (*named).sections[0];
}

HelpIndexPlace HelpIndex::place(std::size_t section) const {
    HelpIndexPlace where{sections_[section].page, sections_[section].anchor};
    return where;
}

std::string HelpIndex::crumb(std::size_t section) const {
    std::vector<std::string> chain;
    std::size_t at = section;
    while (at != help_no_section) {
        chain.push_back(sections_[at].title);
        at = sections_[at].parent;
    }
    if (chain.size() <= 1U) {
        return chain.empty() ? std::string() : chain[0];
    }
    chain.pop_back();
    std::reverse(chain.begin(), chain.end());
    return join(chain, crumb_separator);
}

std::vector<std::string> HelpIndex::near(std::string_view typed, bool names) const {
    const std::vector<Postings>& pool = names ? names_ : words_;
    std::vector<std::string> found;
    const std::size_t n = typed.size();
    for (const Postings& entry : pool) {
        const std::size_t length = entry.key.size();
        if (length + 1U < n || length > n + 1U) {
            continue;
        }
        if (one_edit(typed, entry.key)) {
            found.push_back(entry.key);
        }
    }
    return found;
}

std::vector<std::string> HelpIndex::suggest(std::string_view text) const {
    std::string_view last = text;
    const std::size_t dot = last.rfind('.');
    if (dot != std::string_view::npos) {
        last = last.substr(dot + 1U);
    }
    const std::size_t colons = last.rfind("::");
    if (colons != std::string_view::npos) {
        last = last.substr(colons + 2U);
    }
    const std::string key = fold(last);
    std::vector<std::string> suggestions;
    if (key.size() < shortest_reading) {
        return suggestions;
    }
    const std::vector<std::string> near_names = near(key, true);
    for (std::size_t k = 0U; k < near_names.size() && k < suggestions_shown; ++k) {
        const Postings* named = names_for(near_names[k]);
        suggestions.push_back(sections_[(*named).sections[0]].address);
    }
    return suggestions;
}

std::vector<std::size_t> HelpIndex::children(std::size_t section) const {
    std::vector<std::size_t> kids;
    const std::size_t depth = sections_[section].depth;
    for (std::size_t k = section + 1U; k <= sections_[section].end; ++k) {
        if (sections_[k].parent == section) {
            kids.push_back(k);
        }
        if (sections_[k].depth <= depth) {
            break;
        }
    }
    return kids;
}

std::size_t HelpIndex::subtree_bytes(std::size_t section) const noexcept {
    // The bytes from `section` to the end of its subtree: the prefix after
    // its last section less the prefix before it.
    const std::span<const std::size_t> prefixes(prefix_bytes_);
    return prefixes.subspan(sections_[section].end).subspan(1U).front() - prefixes.subspan(section).front();
}

std::string HelpIndex::snippet(const HelpSearchHit& hit) const {
    std::string reading;
    const std::string_view text = text_of(hit.section, hit.block, reading);
    // The run holding word position `position`: walk the runs counting
    // their positions.
    TokenScratch scratch{};
    std::size_t count = 0U;
    std::size_t at_byte = 0U;
    std::size_t scan = 0U;
    while (scan < text.size()) {
        const WordRun run = next_run(text, scan, scratch.point);
        if (run.begin >= text.size()) {
            break;
        }
        const std::size_t positions = run_positions(text.substr(run.begin, run.end - run.begin), run.ascii, scratch);
        if (count + positions > hit.position) {
            at_byte = run.begin;
            break;
        }
        count += positions;
        scan = run.end;
    }
    const std::size_t at = code_points(text.substr(0U, at_byte));
    const std::size_t start = at > snippet_lead ? at - snippet_lead : 0U;
    std::string cut(cut_code_points(text, start, snippet_width));
    std::replace(cut.begin(), cut.end(), '\n', ' ');
    std::string shown;
    if (start > 0U) {
        shown += ellipsis;
    }
    shown += cut;
    if (start + snippet_width < code_points(text)) {
        shown += ellipsis;
    }
    return shown;
}

// ---------------------------------------------------------------- replies of the calls

HelpReply HelpIndex::done(std::string_view call, std::vector<HelpReplyRow> rows) const {
    HelpReply reply;
    reply.rows.reserve(rows.size() + 2U);
    reply.rows.push_back(row_of({"generation", generation_}));
    for (HelpReplyRow& row : rows) {
        reply.rows.push_back(std::move(row));
    }
    reply.rows.push_back(row_of({"ok", call}));
    return reply;
}

HelpReply HelpIndex::fail(std::string message, const std::vector<std::string>& suggestions) const {
    HelpReply reply;
    reply.rows.push_back(row_of({"generation", generation_}));
    for (const std::string& suggestion : suggestions) {
        reply.rows.push_back(row_of({"did-you-mean", suggestion}));
    }
    reply.rows.push_back(row_of({"error", message}));
    return reply;
}

HelpReply HelpIndex::refuse(std::string message) const { return fail(std::move(message), {}); }

HelpReply HelpIndex::outline(std::string_view address, std::int64_t depth) const {
    const std::size_t at = resolve(address);
    if (at == help_no_section) {
        return fail("no such address: " + std::string(address), suggest(address));
    }
    const std::size_t levels = static_cast<std::size_t>(std::clamp<std::int64_t>(depth, 1, maximum_outline_depth));
    std::vector<HelpReplyRow> rows;
    rows.push_back(row_of({"at", sections_[at].address, sections_[at].title, crumb(at)}));
    for (std::size_t k = at + 1U; k <= sections_[at].end; ++k) {
        const std::size_t down = sections_[k].depth - sections_[at].depth;
        if (down > levels) {
            continue;
        }
        rows.push_back(row_of({"child", decimal(down), sections_[k].address, sections_[k].title,
                               decimal(sections_[k].end - k), decimal(subtree_bytes(k))}));
    }
    return done("outline", std::move(rows));
}

void HelpIndex::lines_of(std::size_t section, std::vector<HelpReplyRow>& lines) const {
    const IndexedSection& held = sections_[section];
    lines.push_back(row_of({"h", decimal(held.depth), held.address, held.title}));
    std::string reading;
    for (const IndexedBlock& block : blocks_of(held)) {
        const std::string_view text = block_text(block, reading);
        switch (block.kind) {
        case HelpIndexTextKind::para:
            lines.push_back(row_of({"p", text}));
            break;
        case HelpIndexTextKind::item:
            lines.push_back(row_of({"-", block.name, text}));
            break;
        case HelpIndexTextKind::row:
            lines.push_back(row_of({"|", text}));
            break;
        case HelpIndexTextKind::code: {
            std::size_t begin = 0U;
            while (true) {
                const std::size_t newline = text.find('\n', begin);
                if (newline == std::string_view::npos) {
                    lines.push_back(row_of({"code", text.substr(begin)}));
                    break;
                }
                lines.push_back(row_of({"code", text.substr(begin, newline - begin)}));
                begin = newline + 1U;
            }
            break;
        }
        case HelpIndexTextKind::sig:
            lines.push_back(row_of({"sig", text}));
            break;
        case HelpIndexTextKind::member:
            lines.push_back(row_of({"member", block.name, text}));
            break;
        case HelpIndexTextKind::note:
            lines.push_back(row_of({"note", block.name, text}));
            break;
        case HelpIndexTextKind::figure:
            lines.push_back(row_of({"figure", block.name, text}));
            break;
        default:
            // An enumerator outside the declared set reads as a paragraph.
            lines.push_back(row_of({"p", text}));
            break;
        }
    }
}

HelpReply HelpIndex::read(std::string_view address, std::int64_t offset, std::int64_t budget, bool deep) const {
    const std::size_t at = resolve(address);
    if (at == help_no_section) {
        return fail("no such address: " + std::string(address), suggest(address));
    }
    const std::size_t allowed =
        static_cast<std::size_t>(std::clamp<std::int64_t>(budget, minimum_budget, maximum_budget));
    const std::size_t from = offset > 0 ? static_cast<std::size_t>(offset) : 0U;
    std::vector<HelpReplyRow> lines;
    const std::size_t last = deep ? sections_[at].end : at;
    for (std::size_t k = at; k <= last; ++k) {
        lines_of(k, lines);
    }
    std::size_t total = 0U;
    for (const HelpReplyRow& line : lines) {
        total += row_bytes(line);
    }
    std::vector<HelpReplyRow> rows;
    rows.push_back(row_of({"at", sections_[at].address, sections_[at].title, crumb(at)}));
    std::size_t position = 0U;
    std::size_t used = 0U;
    bool more = false;
    std::size_t next = total;
    for (HelpReplyRow& line : lines) {
        const std::size_t size = row_bytes(line);
        if (position >= from) {
            if (used > 0U && used + size > allowed) {
                more = true;
                next = position;
                break;
            }
            rows.push_back(std::move(line));
            used += size;
        }
        position += size;
    }
    if (!deep) {
        for (const std::size_t kid : children(at)) {
            rows.push_back(row_of({"below", sections_[kid].address, sections_[kid].title}));
        }
    }
    rows.push_back(
        row_of({"extent", decimal(from), decimal(next), decimal(total), more ? "more" : "end"}));
    return done("read", std::move(rows));
}

HelpReply HelpIndex::symbol(std::string_view name) const {
    const std::string key = fold(name);
    std::vector<std::size_t> hits;
    const Postings* named = names_for(key);
    if (named != nullptr) {
        for (const std::uint32_t section : (*named).sections) {
            if (!sections_[section].symbol.empty()) {
                hits.push_back(section);
            }
        }
    }
    if (hits.empty()) {
        return fail("no symbol named " + std::string(name), suggest(name));
    }
    if (hits.size() > 1U) {
        std::vector<std::size_t> exact;
        for (const std::size_t section : hits) {
            if (fold(sections_[section].symbol) == key) {
                exact.push_back(section);
            }
        }
        if (!exact.empty()) {
            hits = std::move(exact);
        }
    }
    std::vector<HelpReplyRow> rows;
    for (std::size_t h = 0U; h < hits.size() && h < symbols_shown; ++h) {
        const std::size_t at = hits[h];
        const IndexedSection& held = sections_[at];
        rows.push_back(row_of({"symbol", held.symbol, held.kind, held.address, crumb(at)}));
        std::string reading;
        const std::span<const IndexedBlock> symbol_blocks = blocks_of(held);
        for (const IndexedBlock& block : symbol_blocks.first(std::min<std::size_t>(symbol_blocks.size(), 3U))) {
            if (block.kind != HelpIndexTextKind::sig && block.kind != HelpIndexTextKind::para) {
                continue;
            }
            const std::string_view text = cut_code_points(block_text(block, reading), 0U, symbol_text_cut);
            rows.push_back(row_of({block.kind == HelpIndexTextKind::sig ? "sig" : "p", text}));
        }
        const std::vector<std::size_t> kids = children(at);
        if (!kids.empty()) {
            std::vector<std::string> titles;
            for (std::size_t k = 0U; k < kids.size() && k < members_named; ++k) {
                titles.push_back(sections_[kids[k]].title);
            }
            std::string named_members = join(titles, ", ");
            if (kids.size() > members_named) {
                named_members += ellipsis;
            }
            rows.push_back(row_of({"members", decimal(kids.size()), named_members}));
        }
    }
    if (hits.size() > symbols_shown) {
        rows.push_back(
            row_of({"note", decimal(hits.size() - symbols_shown) + " more share this name; give the qualified name"}));
    }
    return done("symbol", std::move(rows));
}

// ---------------------------------------------------------------- search

void HelpIndex::find_names(const std::vector<std::string>& words, std::string_view raw, HelpSearchFound& found) const {
    const std::string key = fold(raw);
    const std::string joined = join(words, "");
    const std::string colons = join(words, "::");
    const std::string unders = join(words, "_");
    const std::size_t lo = found.first;
    const std::size_t hi = found.last;
    std::vector<std::string> exact_keys;
    add_unique(exact_keys, key);
    add_unique(exact_keys, joined);
    add_unique(exact_keys, colons);
    add_unique(exact_keys, unders);
    std::vector<std::size_t> exact;
    for (const std::string& each : exact_keys) {
        const Postings* named = names_for(each);
        if (named == nullptr) {
            continue;
        }
        for (const std::uint32_t section : (*named).sections) {
            if (section >= lo && section <= hi) {
                exact.push_back(section);
            }
        }
    }
    std::sort(exact.begin(), exact.end());
    const std::vector<std::size_t>::iterator exact_end = std::unique(exact.begin(), exact.end());
    exact.erase(exact_end, exact.end());
    std::vector<HelpSearchHit>& name_hits = found.groups[static_cast<std::size_t>(HelpSearchGroup::name)];
    for (const std::size_t section : exact) {
        const IndexedSection& held = sections_[section];
        name_hits.push_back(HelpSearchHit{section, help_title_block, 0U,
                                          "its name is " + (held.symbol.empty() ? held.title : held.symbol)});
    }
    if (joined.size() >= 2U) {
        std::vector<std::string> probes;
        add_unique(probes, key);
        add_unique(probes, joined);
        add_unique(probes, unders);
        std::vector<HelpSearchHit>& begins = found.groups[static_cast<std::size_t>(HelpSearchGroup::name_begins)];
        for (const std::string& probe : probes) {
            std::vector<Postings>::const_iterator at =
                std::lower_bound(names_.begin(), names_.end(), std::string_view(probe), KeyBefore{});
            for (; at != names_.end() && (*at).key.starts_with(probe); ++at) {
                if ((*at).key == probe) {
                    continue;
                }
                for (const std::uint32_t section : (*at).sections) {
                    if (section < lo || section > hi || std::binary_search(exact.begin(), exact.end(), section)) {
                        continue;
                    }
                    begins.push_back(HelpSearchHit{section, help_title_block, 0U, "name begins " + probe});
                }
            }
        }
        sort_unique(begins);
    }
    if (exact.empty() && joined.size() >= shortest_reading) {
        std::vector<std::string> typed_forms;
        add_unique(typed_forms, unders);
        add_unique(typed_forms, joined);
        add_unique(typed_forms, colons);
        std::vector<HelpSearchHit>& near_hits = found.groups[static_cast<std::size_t>(HelpSearchGroup::name_near)];
        for (const std::string& typed : typed_forms) {
            for (const std::string& word : near(typed, true)) {
                const Postings* named = names_for(word);
                for (const std::uint32_t section : (*named).sections) {
                    if (section < lo || section > hi) {
                        continue;
                    }
                    near_hits.push_back(HelpSearchHit{section, help_title_block, 0U,
                                                      typed + std::string(arrow) + word + ": " +
                                                          what_changed(typed, word),
                                                      true});
                }
            }
        }
        sort_unique(near_hits);
    }
}

void HelpIndex::find_words(const std::vector<Term>& terms, std::size_t word_count, HelpSearchFound& found) const {
    for (const Term& term : terms) {
        if (term.alternatives.empty()) {
            return;
        }
    }
    std::vector<std::string> near_used;
    for (const Term& term : terms) {
        if (term.missing) {
            near_used.push_back(term.word + std::string(arrow) + term.alternatives[0]);
        }
    }
    const std::string why_near = near_used.empty() ? std::string() : " (near spelling: " + join(near_used, "; ") + ")";
    // Hits that read a missing word as its spelling neighbour are
    // corrections, never exact hits (HelpSearchHit::corrected).
    const bool corrected = !near_used.empty();
    // The sections that hold every word: the word index, then the text.
    std::vector<std::uint32_t> candidates;
    for (std::size_t k = 0U; k < terms.size(); ++k) {
        std::vector<std::uint32_t> any;
        for (const std::string& alternative : terms[k].alternatives) {
            const Postings* held = words_for(alternative);
            if (held != nullptr) {
                any = merge_unique(any, (*held).sections);
            }
        }
        candidates = k == 0U ? std::move(any) : intersect(candidates, any);
    }
    std::vector<HelpSearchHit>& title_hits = found.groups[static_cast<std::size_t>(HelpSearchGroup::title)];
    std::vector<HelpSearchHit>& phrase_hits = found.groups[static_cast<std::size_t>(HelpSearchGroup::phrase)];
    std::vector<HelpSearchHit>& paragraph_hits = found.groups[static_cast<std::size_t>(HelpSearchGroup::paragraph)];
    std::vector<HelpSearchHit>& section_hits = found.groups[static_cast<std::size_t>(HelpSearchGroup::section)];
    TokenScratch scratch{};
    std::vector<Token> tokens;
    std::vector<std::size_t> first_word;
    std::string reading;
    for (const std::uint32_t candidate : candidates) {
        const std::size_t section = candidate;
        if (section < found.first || section > found.last) {
            continue;
        }
        const IndexedSection& held = sections_[section];
        bool titled = false;
        bool blocked = false;
        bool first_seen = false;
        std::ptrdiff_t first_block = 0;
        std::size_t first_position = 0U;
        for (std::ptrdiff_t b = help_title_block; b < static_cast<std::ptrdiff_t>(held.block_count); ++b) {
            tokenize(text_of(section, b, reading), scratch, tokens);
            // The first word's positions, in the oracle's order: those of its
            // first reading, then those of its plural or next neighbour.
            first_word.clear();
            for (const std::string& alternative : terms[0].alternatives) {
                for (std::size_t p = 0U; p < tokens.size(); ++p) {
                    if (token_is(tokens[p], alternative)) {
                        first_word.push_back(p);
                    }
                }
            }
            if (first_word.empty()) {
                continue;
            }
            const std::size_t lowest = *std::min_element(first_word.begin(), first_word.end());
            if (!first_seen) {
                first_seen = true;
                first_block = b;
                first_position = lowest;
            }
            bool every = true;
            for (std::size_t k = 1U; k < terms.size() && every; ++k) {
                bool present = false;
                for (std::size_t p = 0U; p < tokens.size() && !present; ++p) {
                    present = token_is_any(tokens[p], terms[k].alternatives);
                }
                every = present;
            }
            if (!every) {
                continue;
            }
            bool phrase = false;
            std::size_t phrase_at = 0U;
            if (word_count > 1U) {
                for (const std::size_t p : first_word) {
                    // The words after the first, one a token from p on.
                    const std::span<const Token> after = std::span<const Token>(tokens).subspan(p);
                    bool follows = after.size() >= terms.size();
                    for (std::size_t k = 1U; k < terms.size() && follows; ++k) {
                        follows = token_is_any(after[k], terms[k].alternatives);
                    }
                    if (follows) {
                        phrase = true;
                        phrase_at = p;
                        break;
                    }
                }
            }
            if (b == help_title_block) {
                titled = true;
                title_hits.push_back(HelpSearchHit{
                    section, b, lowest, std::string(phrase ? "the phrase" : "all words") + " in the title" + why_near,
                    corrected});
            } else if (phrase) {
                blocked = true;
                const IndexedBlock& block = blocks_of(held)[static_cast<std::size_t>(b)];
                phrase_hits.push_back(HelpSearchHit{
                    section, b, phrase_at, "the phrase, in a " + std::string(kind_name(block.kind)) + why_near,
                    corrected});
            } else {
                blocked = true;
                const IndexedBlock& block = blocks_of(held)[static_cast<std::size_t>(b)];
                paragraph_hits.push_back(HelpSearchHit{
                    section, b, lowest, "all words in one " + std::string(kind_name(block.kind)) + why_near,
                    corrected});
            }
        }
        if (!titled && !blocked && first_seen) {
            section_hits.push_back(HelpSearchHit{section, first_block, first_position,
                                                 "all words in this section, apart" + why_near, corrected});
        }
    }
}

void HelpIndex::find_phrasing(const std::vector<std::string>& words, HelpSearchFound& found) const {
    const std::string probe = join(words, " ");
    struct PhrasingKeyBefore final {
        bool operator()(const PhrasingKey& entry, std::string_view key) const {
            return std::string_view(entry.key) < key;
        }
    };
    std::vector<PhrasingKey>::const_iterator at =
        std::lower_bound(phrasing_keys_.begin(), phrasing_keys_.end(), std::string_view(probe), PhrasingKeyBefore{});
    std::vector<HelpSearchHit>& hits = found.groups[static_cast<std::size_t>(HelpSearchGroup::phrasing)];
    std::vector<std::string> seen;
    for (; at != phrasing_keys_.end() && (*at).key == probe; ++at) {
        const HelpPhrasingRow& row = phrasing_[(*at).row];
        const std::size_t section = section_at(row.means);
        if (section == help_no_section || section < found.first || section > found.last) {
            continue;
        }
        const std::string mark = decimal(section) + '\t' + row.via;
        if (std::find(seen.begin(), seen.end(), mark) != seen.end()) {
            continue;
        }
        seen.push_back(mark);
        hits.push_back(HelpSearchHit{section, help_title_block, 0U,
                                     "\xE2\x80\x9C" + row.say + "\xE2\x80\x9D is spoken of here (" + row.via + ")"});
    }
}

// Each suffix gives one other reading: the word without it when it ends in
// it (and is longer), else the word with it. English's list is "s": the
// rule Pocket Reference's engine always had.
void HelpIndex::plural_readings(const std::string& word, Term& term, HelpSearchFound& found) const {
    if (words_for(word) != nullptr) {
        term.alternatives.push_back(word);
    }
    if (word.size() < shortest_reading) {
        return;
    }
    for (const std::string& suffix : plural_suffixes_) {
        const bool ends = word.size() > suffix.size() && word.ends_with(suffix);
        const std::string other = ends ? word.substr(0U, word.size() - suffix.size()) : word + suffix;
        if (words_for(other) == nullptr) {
            continue;
        }
        if (std::find(term.alternatives.begin(), term.alternatives.end(), other) != term.alternatives.end()) {
            continue;
        }
        term.alternatives.push_back(other);
        found.notes.push_back(word + " also read as " + other);
    }
}

HelpSearchOutcome HelpIndex::find(const HelpSearchRequest& request) const {
    HelpSearchFound found{};
    found.first = 0U;
    found.last = sections_.empty() ? 0U : sections_.size() - 1U;
    if (sections_.empty()) {
        return HelpSearchOutcome::refused(HelpSearchRefusal{"the book has no sections", {}});
    }
    if (!request.scope.empty()) {
        const std::size_t scope = resolve(request.scope);
        if (scope == help_no_section) {
            return HelpSearchOutcome::refused(
                HelpSearchRefusal{"no such scope: " + request.scope, suggest(request.scope)});
        }
        found.scoped = true;
        found.first = scope;
        found.last = sections_[scope].end;
    }
    if (!request.group.empty() &&
        std::find(group_ids.begin(), group_ids.end(), std::string_view(request.group)) == group_ids.end()) {
        return HelpSearchOutcome::refused(HelpSearchRefusal{"no such group: " + request.group, {}});
    }
    if (!request.cursor.empty()) {
        const std::size_t colon = request.cursor.rfind(':');
        if (colon == std::string::npos || std::string_view(request.cursor).substr(0U, colon) != generation_) {
            return HelpSearchOutcome::refused(
                HelpSearchRefusal{"that cursor belongs to other content; search again", {}});
        }
        const std::string_view digits = std::string_view(request.cursor).substr(colon + 1U);
        bool valid = !digits.empty() && digits.size() <= maximum_cursor_digits;
        std::size_t start = 0U;
        for (const char c : digits) {
            if (!is_digit(c)) {
                valid = false;
                break;
            }
            start = start * 10U + static_cast<std::size_t>(c - '0');
        }
        if (!valid) {
            return HelpSearchOutcome::refused(HelpSearchRefusal{"that cursor is not one this book gave", {}});
        }
        found.cursor_start = start;
    }
    const std::string_view raw = trim(request.query);
    found.query = std::string(raw);
    TokenScratch scratch{};
    std::vector<Token> tokens;
    tokenize(raw, scratch, tokens);
    std::vector<std::string> words;
    words.reserve(tokens.size());
    for (const Token& token : tokens) {
        words.push_back(token.piece);
    }
    if (words.empty()) {
        return HelpSearchOutcome::refused(HelpSearchRefusal{"nothing to search for", {}});
    }
    // An address goes to its place and is not searched.
    const std::size_t addressed = section_at(raw);
    if (addressed != help_no_section && addressed >= found.first && addressed <= found.last) {
        found.groups[static_cast<std::size_t>(HelpSearchGroup::address)].push_back(
            HelpSearchHit{addressed, help_title_block, 0U, "address"});
        return HelpSearchOutcome::found(std::move(found));
    }
    find_names(words, raw, found);
    if (request.names_only) {
        return HelpSearchOutcome::found(std::move(found));
    }
    std::vector<Term> terms;
    terms.reserve(words.size());
    for (const std::string& word : words) {
        Term term{};
        term.word = word;
        // The word and the plural readings its language's list gives, the
        // one reading of endings; only a word with none of them in the text
        // is offered its spelling neighbours.
        plural_readings(word, term, found);
        if (term.alternatives.empty()) {
            term.missing = true;
            if (word.size() >= shortest_reading) {
                term.alternatives = near(word, false);
            }
            std::string note = word + " is not in the text";
            if (!term.alternatives.empty()) {
                std::vector<std::string> named;
                for (std::size_t k = 0U; k < term.alternatives.size() && k < near_words_named; ++k) {
                    named.push_back(term.alternatives[k]);
                }
                note += "; near: " + join(named, ", ");
            }
            found.notes.push_back(std::move(note));
        }
        terms.push_back(std::move(term));
    }
    find_words(terms, words.size(), found);
    find_phrasing(words, found);
    return HelpSearchOutcome::found(std::move(found));
}

HelpReply HelpIndex::search(const HelpSearchRequest& request) const {
    const HelpSearchOutcome outcome = find(request);
    const HelpSearchRefusal* refusal = outcome.refusal();
    if (refusal != nullptr) {
        return fail((*refusal).message, (*refusal).suggestions);
    }
    const HelpSearchFound& found = *outcome.found_result();
    std::vector<HelpReplyRow> rows;
    rows.push_back(row_of(
        {"query", found.query, "scope " + (found.scoped ? sections_[found.first].address : std::string("everything"))}));
    const std::size_t limit = std::clamp<std::size_t>(request.limit, 1U, maximum_limit);
    std::vector<std::string> counts;
    for (std::size_t g = 0U; g < help_search_group_count; ++g) {
        const std::vector<HelpSearchHit>& items = found.groups[g];
        if (!items.empty()) {
            counts.push_back(std::string(group_ids[g]) + " " + decimal(items.size()));
        }
        if (!request.group.empty() && request.group != group_ids[g]) {
            continue;
        }
        if (items.empty()) {
            continue;
        }
        const std::size_t start = (!request.cursor.empty() && request.group == group_ids[g]) ? found.cursor_start : 0U;
        rows.push_back(row_of({"group", group_ids[g], group_labels[g], decimal(items.size())}));
        for (std::size_t k = start; k < items.size() && k < start + limit; ++k) {
            const HelpSearchHit& hit = items[k];
            rows.push_back(row_of({"hit", sections_[hit.section].address, sections_[hit.section].title,
                                   crumb(hit.section), snippet(hit), hit.why}));
        }
        if (start + limit < items.size()) {
            rows.push_back(row_of({"more", group_ids[g], generation_ + ":" + decimal(start + limit),
                                   decimal(items.size() - start - limit)}));
        }
    }
    for (const std::string& note : found.notes) {
        rows.push_back(row_of({"note", note}));
    }
    rows.push_back(row_of({"searched", decimal(found.last - found.first + 1U) + " sections",
                           counts.empty() ? std::string("nothing found") : join(counts, ", "), "complete"}));
    return done("search", std::move(rows));
}

// ---------------------------------------------------------------- a help section's source

namespace {

// Appends `text` the index keeps to `pieces`, joined to a kept piece before
// it.
void append_kept(std::vector<HelpIndexPiece>& pieces, std::string_view text) {
    if (text.empty()) {
        return;
    }
    if (!pieces.empty() && pieces.back().view.empty()) {
        pieces.back().kept.append(text);
        return;
    }
    HelpIndexPiece piece{};
    piece.kept = std::string(text);
    pieces.push_back(std::move(piece));
}

// Appends a view of the page's source to `pieces`.
void append_view(std::vector<HelpIndexPiece>& pieces, std::string_view text) {
    if (text.empty()) {
        return;
    }
    HelpIndexPiece piece{};
    piece.view = text;
    pieces.push_back(std::move(piece));
}

// The plain text of runs first to first + count of `page` as pieces: each
// run read in place where its text stands in the source (HelpPageRun::
// source), the rest kept; a line break is a newline. Only the runs of
// image `image` when it is set.
void append_run_pieces(const HelpPageModel& page, std::size_t first, std::size_t count,
                       const stxlib::Optional<std::size_t>& image, std::vector<HelpIndexPiece>& pieces) {
    const std::size_t end = std::min(first + count, page.runs.size());
    for (std::size_t run = first; run < end; ++run) {
        const HelpPageRun& held = page.runs[run];
        if (image.present() && !(held.image.present() && *held.image.value() == *image.value())) {
            continue;
        }
        if (held.line_break) {
            append_kept(pieces, "\n");
        } else if (!held.source.empty()) {
            append_view(pieces, held.source);
        } else {
            append_kept(pieces, held.text);
        }
    }
}

// A table row's cells joined " | ", as the oracle joins them.
void append_cell_pieces(const HelpPageModel& page, const HelpPageBlock& block, std::vector<HelpIndexPiece>& pieces) {
    const std::size_t end = std::min(block.first_cell + block.cell_count, page.cells.size());
    const stxlib::Optional<std::size_t> every_run{};
    for (std::size_t cell = block.first_cell; cell < end; ++cell) {
        if (cell > block.first_cell) {
            append_kept(pieces, " | ");
        }
        append_run_pieces(page, page.cells[cell].first_run, page.cells[cell].run_count, every_run, pieces);
    }
}

// The plain text of runs first to first + count, copied: a heading's title
// for the address table.
[[nodiscard]] std::string runs_text(const HelpPageModel& page, std::size_t first, std::size_t count) {
    std::string text;
    const std::size_t end = std::min(first + count, page.runs.size());
    for (std::size_t run = first; run < end; ++run) {
        const HelpPageRun& held = page.runs[run];
        if (held.line_break) {
            text.push_back('\n');
            continue;
        }
        text += held.text;
    }
    return text;
}

} // namespace

void add_help_index_blocks(const HelpPageModel& page, std::size_t page_section, std::span<const std::size_t> opens,
                           HelpIndexSource& source) {
    std::size_t at = page_section;
    const stxlib::Optional<std::size_t> every_run{};
    for (std::size_t b = 0U; b < page.blocks.size(); ++b) {
        const HelpPageBlock& block = page.blocks[b];
        const std::size_t opened = b < opens.size() ? opens[b] : help_no_section;
        if (opened == help_index_skip_block) {
            continue;
        }
        if (opened != help_no_section) {
            at = opened;
            if (block.kind != HelpPageBlockKind::signature) {
                continue;
            }
        }
        HelpIndexBlock made{};
        switch (block.kind) {
        case HelpPageBlockKind::rule:
        case HelpPageBlockKind::card:
            continue;
        case HelpPageBlockKind::list_item:
            made.kind = HelpIndexTextKind::item;
            made.name = decimal(block.level);
            append_run_pieces(page, block.first_run, block.run_count, every_run, made.pieces);
            break;
        case HelpPageBlockKind::code:
            made.kind = HelpIndexTextKind::code;
            append_run_pieces(page, block.first_run, block.run_count, every_run, made.pieces);
            break;
        case HelpPageBlockKind::signature:
            made.kind = HelpIndexTextKind::sig;
            append_run_pieces(page, block.first_run, block.run_count, every_run, made.pieces);
            break;
        case HelpPageBlockKind::table_row:
            made.kind = HelpIndexTextKind::row;
            append_cell_pieces(page, block, made.pieces);
            break;
        case HelpPageBlockKind::term:
            made.kind = HelpIndexTextKind::member;
            made.name = block.anchor;
            append_run_pieces(page, block.first_run, block.run_count, every_run, made.pieces);
            break;
        case HelpPageBlockKind::image: {
            made.kind = HelpIndexTextKind::figure;
            if (block.image.present() && *block.image.value() < page.images.size()) {
                made.name = page.images[*block.image.value()].source;
                append_run_pieces(page, block.first_run, block.run_count, block.image, made.pieces);
            }
            break;
        }
        case HelpPageBlockKind::heading:
        case HelpPageBlockKind::paragraph:
        case HelpPageBlockKind::definition:
        case HelpPageBlockKind::caption:
        default:
            made.kind = HelpIndexTextKind::para;
            append_run_pieces(page, block.first_run, block.run_count, every_run, made.pieces);
            break;
        }
        if (block.callout != HelpCalloutKind::none && made.kind == HelpIndexTextKind::para) {
            made.kind = HelpIndexTextKind::note;
            made.name = std::string(help_callout_name(block.callout));
        }
        if (made.pieces.empty() || at == help_no_section) {
            continue;
        }
        made.section = at;
        source.blocks.push_back(std::move(made));
    }
}

namespace {

// Adds record `record`'s page to `source` below the section at
// `page_section` (already added, at `depth`): each heading of levels 1 to 3
// with an anchor is a section below the page's, which it opens, and the
// blocks are read in place. A body the compile kept parses; one that does
// not gives the title only, which indexes nothing more.
void add_record_page(const HelpBookSection& section, std::size_t record, std::size_t page_section, std::size_t depth,
                     HelpPageModel& page, std::vector<std::size_t>& opens, HelpIndexSource& source) {
    static_cast<void>(build_help_page(section, record, page));
    opens.assign(page.blocks.size(), help_no_section);
    for (std::size_t b = 0U; b < page.blocks.size(); ++b) {
        const HelpPageBlock& block = page.blocks[b];
        if (block.kind != HelpPageBlockKind::heading || block.level < 1U || block.level > 3U ||
            block.anchor.empty()) {
            continue;
        }
        HelpIndexSectionRow heading{};
        heading.depth = depth + (block.level <= 2U ? 1U : 2U);
        heading.address = page.stable_id + "#" + block.anchor;
        heading.page = page.stable_id;
        heading.anchor = block.anchor;
        heading.kind = "heading";
        heading.title = runs_text(page, block.first_run, block.run_count);
        source.sections.push_back(std::move(heading));
        opens[b] = source.sections.size() - 1U;
    }
    add_help_index_blocks(page, page_section, opens, source);
}

} // namespace

HelpIndexSource help_index_source(const HelpBookSection& section) {
    HelpIndexSource source{};
    source.generation = section.language + "+" + decimal(section.catalog_revision) + "+v" +
                        decimal(section.format_major);
    source.plural_suffixes = section.plural_suffixes;
    HelpPageModel page{};
    std::vector<std::size_t> opens;
    for (const HelpContentsNode& node : section.contents.nodes) {
        const stxlib::Optional<std::size_t> record = section.find(node.stable_id);
        HelpIndexSectionRow row{};
        row.depth = node.depth;
        row.address = node.stable_id;
        row.page = node.stable_id;
        row.kind = node.topic ? "topic" : "page";
        row.title = node.title;
        if (row.title.empty() && record.present()) {
            row.title = section.records[*record.value()].title;
        }
        if (row.title.empty()) {
            row.title = node.stable_id;
        }
        source.sections.push_back(std::move(row));
        const std::size_t page_section = source.sections.size() - 1U;
        if (record.absent()) {
            continue;
        }
        add_record_page(section, *record.value(), page_section, node.depth, page, opens, source);
    }
    // A record with a body outside the contents (the structure the compile
    // saw did not hold it: a dialog not built yet, or no structure at all)
    // is still a page the viewer opens, so it is searched: a section of its
    // own after the contents, in record order.
    for (std::size_t index = 0U; index < section.records.size(); ++index) {
        const HelpBookRecord& record = section.records[index];
        if (record.help.empty() || record.contents_node != help_no_parent) {
            continue;
        }
        HelpIndexSectionRow row{};
        row.depth = 0U;
        row.address = record.stable_id;
        row.page = record.stable_id;
        row.kind = "page";
        row.title = record.title.empty() ? record.stable_id : record.title;
        source.sections.push_back(std::move(row));
        add_record_page(section, index, source.sections.size() - 1U, 0U, page, opens, source);
    }
    for (const HelpKeywordEntry& entry : section.keywords) {
        if (entry.record >= section.records.size()) {
            continue;
        }
        HelpPhrasingRow row{};
        row.say = entry.subkeyword.empty() ? entry.keyword : entry.keyword + " " + entry.subkeyword;
        row.means = section.records[entry.record].stable_id;
        row.via = "keyword";
        source.phrasing.push_back(std::move(row));
    }
    return source;
}

} // namespace gui_forms
