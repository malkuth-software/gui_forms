#include "edits.hpp"

#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/FormatVariadic.h"
#include "llvm/Support/JSON.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/raw_ostream.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace d15 {

namespace {

// Order at one offset: closers (inner first), then openers (outer first),
// then the replacement starting there.
[[nodiscard]] unsigned role_rank(const EditRole role) noexcept {
    switch (role) {
    case EditRole::close: return 0U;
    case EditRole::open: return 1U;
    case EditRole::replace: return 2U;
    // Every role is listed; a value outside the enumeration sorts last.
    default: break;
    }
    return 3U;
}

[[nodiscard]] bool edit_less(const Edit& left, const Edit& right) noexcept {
    if (left.offset != right.offset) {
        return left.offset < right.offset;
    }
    const unsigned left_rank = role_rank(left.role);
    const unsigned right_rank = role_rank(right.role);
    if (left_rank != right_rank) {
        return left_rank < right_rank;
    }
    if (left.role == EditRole::close && left.span != right.span) {
        return left.span < right.span;
    }
    if (left.role == EditRole::open && left.span != right.span) {
        return left.span > right.span;
    }
    if (left.length != right.length) {
        return left.length < right.length;
    }
    return left.text < right.text;
}

[[nodiscard]] bool edit_equal(const Edit& left, const Edit& right) noexcept {
    const bool result = left.offset == right.offset && left.length == right.length && left.role == right.role &&
        left.span == right.span && left.text == right.text;
    return result;
}

[[nodiscard]] std::string join_path(const std::string& root, const std::string& relative) {
    llvm::SmallString<512U> path(root);
    llvm::sys::path::append(path, relative);
    const std::string result(path.str());
    return result;
}

// The include spelling of the private bridge `header` (in src/platform)
// from a file at `relative` (both relative to the source root, the bridge
// under `gui_forms`, the checkout's directory, empty when the root is the
// checkout), as GUI.Forms' sources write it.
[[nodiscard]] std::string bridge_include(const std::string& relative, const std::string& gui_forms,
                                         const char* const header) {
    std::vector<std::string> from;
    for (llvm::sys::path::const_iterator part = llvm::sys::path::begin(relative);
         part != llvm::sys::path::end(relative); ++part) {
        from.push_back(std::string(*part));
    }
    if (!from.empty()) {
        from.pop_back();
    }
    std::vector<std::string> to;
    for (llvm::sys::path::const_iterator part = llvm::sys::path::begin(gui_forms);
         !gui_forms.empty() && part != llvm::sys::path::end(gui_forms); ++part) {
        to.push_back(std::string(*part));
    }
    to.push_back("src");
    to.push_back("platform");
    to.push_back(header);
    std::size_t common = 0U;
    while (common < from.size() && common + 1U < to.size() && from[common] == to[common]) {
        ++common;
    }
    std::string spelled;
    for (std::size_t index = common; index < from.size(); ++index) {
        spelled += "../";
    }
    for (std::size_t index = common; index < to.size(); ++index) {
        spelled += to[index];
        if (index + 1U < to.size()) {
            spelled += "/";
        }
    }
    const std::string result = "#include \"" + spelled + "\"\n";
    return result;
}

struct HeaderLine final {
    std::uint32_t need;
    const char* line;
    const char* probe;
};

const HeaderLine owned_headers[] = {
    {include_fail_fast, "#include <stxlib/fail_fast.hpp>\n", "stxlib/fail_fast.hpp"},
    {include_optional, "#include <stxlib/optional.hpp>\n", "stxlib/optional.hpp"},
    {include_result, "#include <stxlib/result.hpp>\n", "stxlib/result.hpp"},
    {include_shared, "#include <stxlib/shared.hpp>\n", "stxlib/shared.hpp"},
    {include_text, "#include <stxlib/text.hpp>\n", "stxlib/text.hpp"},
    {include_text_view, "#include <stxlib/text_view.hpp>\n", "stxlib/text_view.hpp"},
    {include_unique, "#include <stxlib/unique.hpp>\n", "stxlib/unique.hpp"},
    {include_vector, "#include <stxlib/vector.hpp>\n", "stxlib/vector.hpp"},
    {include_view, "#include <stxlib/view.hpp>\n", "stxlib/view.hpp"},
};

// Byte offsets of the start of every line beginning with `prefix`.
void lines_starting_with(const std::string& text, llvm::StringRef prefix, std::vector<std::size_t>& starts) {
    std::size_t line_start = 0U;
    while (line_start < text.size()) {
        const llvm::StringRef line = llvm::StringRef(text).substr(line_start);
        if (line.starts_with(prefix)) {
            starts.push_back(line_start);
        }
        const std::size_t newline = text.find('\n', line_start);
        if (newline == std::string::npos) {
            break;
        }
        line_start = newline + 1U;
    }
}

[[nodiscard]] std::size_t line_end_after(const std::string& text, std::size_t line_start) {
    const std::size_t newline = text.find('\n', line_start);
    if (newline == std::string::npos) {
        return text.size();
    }
    return newline + 1U;
}

// True when the include line at `start` names a standard header
// (<optional>, <cstddef>: no directory and no extension).
[[nodiscard]] bool standard_header_line(const std::string& text, const std::size_t start) {
    const std::size_t open = text.find('<', start);
    const std::size_t close = text.find('>', start);
    const std::size_t end = line_end_after(text, start);
    if (open == std::string::npos || close == std::string::npos || close > end || open > close) {
        return false;
    }
    const std::string name = text.substr(open + 1U, close - open - 1U);
    const bool result = name.find('/') == std::string::npos && name.find('.') == std::string::npos;
    return result;
}

// Byte offsets of the start of every include line beginning with
// `prefix` in the file's leading include block, outside any conditional:
// the lines before the first line that is neither blank, a comment nor a
// preprocessor directive, at #if depth zero. An include further down (a
// generated table included inside an array, stock_specimens.cpp's
// stock_specimen_table.inc) or inside #if is no place for a new one (the
// 2026-11-17 V2 run put the bridge inside that array).
void leading_include_lines(const std::string& text, llvm::StringRef prefix, std::vector<std::size_t>& starts) {
    starts.clear();
    std::size_t line_start = 0U;
    unsigned depth = 0U;
    bool in_comment = false;
    while (line_start < text.size()) {
        const std::size_t line_end = line_end_after(text, line_start);
        const llvm::StringRef line = llvm::StringRef(text).slice(line_start, line_end).trim();
        if (in_comment) {
            if (line.contains("*/")) {
                in_comment = false;
            }
        } else if (line.empty() || line.starts_with("//")) {
            // Blank or a line comment: still the leading block.
        } else if (line.starts_with("/*")) {
            if (!line.contains("*/")) {
                in_comment = true;
            }
        } else if (line.starts_with("#")) {
            const llvm::StringRef directive = line.drop_front(1U).ltrim();
            // An include guard (`#ifndef NAME` then `#define NAME`) holds the
            // whole file: it opens no conditional here.
            bool guard = false;
            if (directive.starts_with("ifndef")) {
                const llvm::StringRef name = directive.drop_front(6U).trim();
                const std::size_t next_end = line_end_after(text, line_end);
                const llvm::StringRef next = llvm::StringRef(text).slice(line_end, next_end).trim();
                const std::string define = "#define " + name.str();
                guard = !name.empty() && next.starts_with(define);
            }
            if (directive.starts_with("if")) {
                if (!guard) {
                    ++depth;
                }
            } else if (directive.starts_with("endif")) {
                if (depth > 0U) {
                    --depth;
                }
            } else if (depth == 0U && llvm::StringRef(text).substr(line_start).starts_with(prefix)) {
                starts.push_back(line_start);
            }
        } else {
            break;
        }
        line_start = line_end;
    }
}

// Where an angle-bracket stxlib include goes: after the last stxlib
// include, else before the first standard-library include, else after
// the last include, else after #pragma once, else at the top (includes
// counted only in the leading block, leading_include_lines).
[[nodiscard]] std::size_t angle_include_position(const std::string& text) {
    std::vector<std::size_t> owned;
    leading_include_lines(text, "#include <stxlib/", owned);
    if (!owned.empty()) {
        return line_end_after(text, owned.back());
    }
    std::vector<std::size_t> system;
    leading_include_lines(text, "#include <", system);
    for (const std::size_t start : system) {
        if (standard_header_line(text, start)) {
            return start;
        }
    }
    std::vector<std::size_t> any;
    leading_include_lines(text, "#include", any);
    if (!any.empty()) {
        return line_end_after(text, any.back());
    }
    std::vector<std::size_t> pragma;
    lines_starting_with(text, "#pragma once", pragma);
    if (!pragma.empty()) {
        return line_end_after(text, pragma.front());
    }
    return 0U;
}

// Where the quoted bridge include goes: after the last quoted include,
// else after the last include, else where an angle include would go
// (leading block only).
[[nodiscard]] std::size_t quoted_include_position(const std::string& text) {
    std::vector<std::size_t> quoted;
    leading_include_lines(text, "#include \"", quoted);
    if (!quoted.empty()) {
        return line_end_after(text, quoted.back());
    }
    std::vector<std::size_t> any;
    leading_include_lines(text, "#include", any);
    if (!any.empty()) {
        return line_end_after(text, any.back());
    }
    const std::size_t result = angle_include_position(text);
    return result;
}

struct StandardHeader final {
    Stage stage;
    const char* line;
    const char* tokens[6];
};

// Standard headers a stage can make unused, and the names that still need
// them. Used only with --drop-standard-includes.
const StandardHeader standard_headers[] = {
    {Stage::v1_optional, "#include <optional>", {"std::optional", "std::nullopt", "std::make_optional", "std::bad_optional_access", nullptr, nullptr}},
    {Stage::v2_text_view, "#include <string_view>", {"std::string_view", "std::basic_string_view", "std::u8string_view", "std::u16string_view", "std::u32string_view", nullptr}},
    {Stage::v4_sequences, "#include <vector>", {"std::vector", nullptr, nullptr, nullptr, nullptr, nullptr}},
    {Stage::v4_sequences, "#include <span>", {"std::span", "std::dynamic_extent", "std::as_bytes", "std::as_writable_bytes", nullptr, nullptr}},
};

void drop_unused_standard_includes(std::string& text, const Stage stage) {
    for (const StandardHeader& header : standard_headers) {
        if (header.stage != stage) {
            continue;
        }
        std::vector<std::size_t> starts;
        lines_starting_with(text, header.line, starts);
        if (starts.empty()) {
            continue;
        }
        bool used = false;
        for (const char* token : header.tokens) {
            if (token == nullptr) {
                break;
            }
            if (text.find(token) != std::string::npos) {
                used = true;
            }
        }
        if (used) {
            continue;
        }
        const std::size_t start = starts.front();
        const std::size_t end = line_end_after(text, start);
        text.erase(start, end - start);
    }
}

// The site of an edit that carries no group: a replacement alone, a
// wrapper's opener and closer together (both name the wrapped range).
[[nodiscard]] std::string default_group(const Edit& edit) {
    std::uint64_t begin = edit.offset;
    std::uint64_t end = edit.offset + edit.length;
    if (edit.role == EditRole::open) {
        end = edit.offset + edit.span;
    }
    if (edit.role == EditRole::close) {
        begin = edit.offset >= edit.span ? edit.offset - edit.span : 0U;
    }
    const std::string result = std::string(edit.role == EditRole::replace ? "edit:" : "wrap:") +
        std::to_string(begin) + ":" + std::to_string(end);
    return result;
}

// Sites joined because they share an edit, by group name (union-find with
// path halving; the smaller name is the root, so the result does not
// depend on order). Owned by EditPlan::resolve for one file.
class GroupSets final {
public:
    void add(const std::string& group) {
        parents_.emplace(group, group);
    }

    [[nodiscard]] std::string root(const std::string& group) {
        std::map<std::string, std::string>::iterator found = parents_.find(group);
        if (found == parents_.end()) {
            return group;
        }
        std::string current = group;
        for (unsigned guard = 0U; guard < 4096U; ++guard) {
            std::map<std::string, std::string>::iterator node = parents_.find(current);
            if (node == parents_.end() || (*node).second == current) {
                break;
            }
            std::map<std::string, std::string>::iterator parent = parents_.find((*node).second);
            if (parent != parents_.end()) {
                (*node).second = (*parent).second;
            }
            current = (*node).second;
        }
        return current;
    }

    void join(const std::string& first, const std::string& second) {
        add(first);
        add(second);
        const std::string first_root = root(first);
        const std::string second_root = root(second);
        if (first_root == second_root) {
            return;
        }
        if (first_root < second_root) {
            parents_[second_root] = first_root;
        } else {
            parents_[first_root] = second_root;
        }
    }

private:
    std::map<std::string, std::string> parents_;
};

// A byte range an edit wraps (an opener or closer) or replaces, with the
// index of the edit, for the crossing check.
struct EditRange final {
    std::uint64_t begin{0U};
    std::uint64_t end{0U};
    std::size_t edit{0U};
};

[[nodiscard]] bool range_less(const EditRange& left, const EditRange& right) noexcept {
    if (left.begin != right.begin) {
        return left.begin < right.begin;
    }
    if (left.end != right.end) {
        return left.end > right.end;
    }
    return left.edit < right.edit;
}

// Fills `ranges` (cleared first) with every non-empty range of `edits`,
// sorted by start, longer first.
void ranges_of(const std::vector<Edit>& edits, std::vector<EditRange>& ranges) {
    ranges.clear();
    ranges.reserve(edits.size());
    for (std::size_t index = 0U; index < edits.size(); ++index) {
        const Edit& edit = edits[index];
        EditRange range;
        range.edit = index;
        if (edit.role == EditRole::replace) {
            range.begin = edit.offset;
            range.end = edit.offset + edit.length;
        } else if (edit.role == EditRole::open) {
            range.begin = edit.offset;
            range.end = edit.offset + edit.span;
        } else {
            range.begin = edit.offset >= edit.span ? edit.offset - edit.span : 0U;
            range.end = edit.offset;
        }
        if (range.end <= range.begin) {
            continue;
        }
        ranges.push_back(range);
    }
    std::sort(ranges.begin(), ranges.end(), range_less);
}

} // namespace

void line_and_column(const std::string& text, const std::uint64_t offset, unsigned& line, unsigned& column) {
    line = 1U;
    column = 1U;
    const std::size_t limit = std::min<std::size_t>(static_cast<std::size_t>(offset), text.size());
    for (std::size_t index = 0U; index < limit; ++index) {
        if (text[index] == '\n') {
            ++line;
            column = 1U;
        } else {
            ++column;
        }
    }
}

bool read_file(const std::string& path, std::string& text) {
    llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>> buffer = llvm::MemoryBuffer::getFile(path);
    if (!buffer) {
        return false;
    }
    text = std::string((*(*buffer)).getBuffer());
    return true;
}

void EditPlan::merge(const TranslationUnitHarvest& harvest) {
    for (const std::pair<const std::string, std::vector<Edit>>& file : harvest.edits) {
        std::vector<Edit>& target = edits_[file.first];
        target.insert(target.end(), file.second.begin(), file.second.end());
    }
    for (const std::pair<const std::string, std::uint32_t>& file : harvest.includes) {
        includes_[file.first] |= file.second;
    }
}

void EditPlan::resolve(const std::string& source_root, std::vector<Residue>& residue) {
    for (std::pair<const std::string, std::vector<Edit>>& file : edits_) {
        std::vector<Edit>& edits = file.second;
        // An empty insertion changes nothing; an edit without a group (an
        // older edits file) is its own site, a wrapper's two halves one.
        std::vector<Edit> live;
        live.reserve(edits.size());
        for (Edit& edit : edits) {
            if (edit.length == 0U && edit.text.empty()) {
                continue;
            }
            if (edit.group.empty()) {
                edit.group = default_group(edit);
            }
            live.push_back(edit);
        }
        std::sort(live.begin(), live.end(), edit_less);

        // Merge: identical edits (a header seen by several units, or two
        // rules writing the same text) are applied once, and their sites
        // stand or fall together.
        GroupSets groups;
        std::vector<Edit> merged;
        merged.reserve(live.size());
        for (const Edit& edit : live) {
            if (!merged.empty() && edit_equal(merged.back(), edit)) {
                groups.join(merged.back().group, edit.group);
                continue;
            }
            groups.add(edit.group);
            merged.push_back(edit);
        }

        // One range wrapped twice by different openers whose closers merged
        // (two rules bridging one name: `standard_text(standard_text_copy(id)`
        // with one `)`, the 2026-11-17 V2 run). The bridge's copy and view of
        // the same text merge into the copy, which converts to a view where
        // one is taken; any other such pair is a conflict. Wrappers with a
        // closer each nest as written.
        const std::string copy_opener = "gui_forms::platform::standard_text_copy(";
        const std::string view_opener = "gui_forms::platform::standard_text(";
        std::vector<bool> dropped(merged.size(), false);
        std::vector<std::string> doubled;
        for (std::size_t first = 0U; first < merged.size(); ++first) {
            if (merged[first].role != EditRole::open || dropped[first]) {
                continue;
            }
            for (std::size_t second = first + 1U; second < merged.size(); ++second) {
                if (merged[second].offset != merged[first].offset) {
                    break;
                }
                if (merged[second].role != EditRole::open || merged[second].span != merged[first].span) {
                    continue;
                }
                if (dropped[second]) {
                    continue;
                }
                std::size_t closers = 0U;
                const std::uint64_t closing = merged[first].offset + merged[first].span;
                for (const Edit& edit : merged) {
                    if (edit.role == EditRole::close && edit.offset == closing && edit.span == merged[first].span) {
                        ++closers;
                    }
                }
                if (closers >= 2U) {
                    continue;
                }
                const bool first_copy = merged[first].text == copy_opener && merged[second].text == view_opener;
                const bool second_copy = merged[second].text == copy_opener && merged[first].text == view_opener;
                if (first_copy || second_copy) {
                    dropped[first_copy ? second : first] = true;
                    groups.join(merged[first].group, merged[second].group);
                    continue;
                }
                doubled.push_back(merged[first].group);
                doubled.push_back(merged[second].group);
            }
        }
        std::vector<Edit> single;
        single.reserve(merged.size());
        for (std::size_t index = 0U; index < merged.size(); ++index) {
            if (!dropped[index]) {
                single.push_back(merged[index]);
            }
        }
        merged = single;

        // Conflicts: a replacement overlapping another (or two insertions
        // by replacement at one offset with different text), an insertion
        // strictly inside a replacement, or two wrapped or replaced ranges
        // that cross (a < b < c < d). Every edit of a conflicting site is
        // dropped: a site is applied whole or not at all.
        std::vector<bool> conflicting(merged.size(), false);
        for (std::size_t first = 0U; first < merged.size(); ++first) {
            if (merged[first].role != EditRole::replace) {
                continue;
            }
            const std::uint64_t first_end = merged[first].offset + merged[first].length;
            for (std::size_t second = first + 1U; second < merged.size(); ++second) {
                const Edit& other = merged[second];
                const bool same_point = merged[first].length == 0U && other.length == 0U &&
                    other.role == EditRole::replace && other.offset == merged[first].offset;
                if (!same_point && other.offset >= first_end) {
                    break;
                }
                const bool overlapping_replace = other.role == EditRole::replace;
                const bool inside = other.offset > merged[first].offset;
                if (overlapping_replace || inside) {
                    conflicting[first] = true;
                    conflicting[second] = true;
                }
            }
        }
        std::vector<EditRange> ranges;
        ranges_of(merged, ranges);
        for (std::size_t first = 0U; first < ranges.size(); ++first) {
            for (std::size_t second = first + 1U; second < ranges.size(); ++second) {
                if (ranges[second].begin >= ranges[first].end) {
                    break;
                }
                const bool crossing = ranges[second].begin > ranges[first].begin &&
                    ranges[second].end > ranges[first].end;
                if (!crossing) {
                    continue;
                }
                conflicting[ranges[first].edit] = true;
                conflicting[ranges[second].edit] = true;
            }
        }
        std::set<std::string> refused;
        for (std::size_t index = 0U; index < merged.size(); ++index) {
            if (conflicting[index]) {
                refused.insert(groups.root(merged[index].group));
            }
        }
        for (const std::string& group : doubled) {
            refused.insert(groups.root(group));
        }
        if (refused.empty()) {
            edits = merged;
            continue;
        }
        std::string text;
        const bool readable = read_file(join_path(source_root, file.first), text);
        std::vector<Edit> kept;
        std::map<std::string, Residue> reported;
        for (const Edit& edit : merged) {
            const std::string root = groups.root(edit.group);
            if (refused.find(root) == refused.end()) {
                kept.push_back(edit);
                continue;
            }
            std::map<std::string, Residue>::iterator found = reported.find(root);
            if (found == reported.end()) {
                Residue item;
                item.path = file.first;
                if (readable) {
                    line_and_column(text, edit.offset, item.line, item.column);
                }
                item.reason = "conflicting edits from different rules or configurations; this site was left unchanged";
                item.snippet = edit.text;
                reported.emplace(root, item);
                continue;
            }
            (*found).second.snippet += " ... " + edit.text;
        }
        for (const std::pair<const std::string, Residue>& item : reported) {
            residue.push_back(item.second);
        }
        edits = kept;
    }
}

std::size_t EditPlan::pending_edits() const noexcept {
    std::size_t count = 0U;
    for (const std::pair<const std::string, std::vector<Edit>>& file : edits_) {
        count += file.second.size();
    }
    return count;
}

bool EditPlan::save(const std::string& path, const std::vector<Residue>& residue,
                    const std::set<std::string>& files_seen) const {
    std::error_code error;
    llvm::raw_fd_ostream output(path, error);
    if (error) {
        return false;
    }
    llvm::json::Array file_records;
    for (const std::pair<const std::string, std::vector<Edit>>& file : edits_) {
        llvm::json::Array edit_records;
        for (const Edit& edit : file.second) {
            llvm::json::Object record;
            record["offset"] = static_cast<std::int64_t>(edit.offset);
            record["length"] = static_cast<std::int64_t>(edit.length);
            record["text"] = edit.text;
            record["role"] = static_cast<std::int64_t>(edit.role);
            record["span"] = static_cast<std::int64_t>(edit.span);
            record["group"] = edit.group;
            edit_records.push_back(llvm::json::Value(std::move(record)));
        }
        llvm::json::Object record;
        record["path"] = file.first;
        record["edits"] = std::move(edit_records);
        file_records.push_back(llvm::json::Value(std::move(record)));
    }
    llvm::json::Array include_records;
    for (const std::pair<const std::string, std::uint32_t>& file : includes_) {
        llvm::json::Object record;
        record["path"] = file.first;
        record["needs"] = static_cast<std::int64_t>(file.second);
        include_records.push_back(llvm::json::Value(std::move(record)));
    }
    llvm::json::Array residue_records;
    for (const Residue& item : residue) {
        llvm::json::Object record;
        record["path"] = item.path;
        record["line"] = static_cast<std::int64_t>(item.line);
        record["column"] = static_cast<std::int64_t>(item.column);
        record["reason"] = item.reason;
        record["snippet"] = item.snippet;
        residue_records.push_back(llvm::json::Value(std::move(record)));
    }
    llvm::json::Array seen_records;
    for (const std::string& seen : files_seen) {
        seen_records.push_back(seen);
    }
    llvm::json::Object root;
    root["schema"] = "gui.forms.d15-rewrite-edits/v1";
    root["files"] = std::move(file_records);
    root["includes"] = std::move(include_records);
    root["residue"] = std::move(residue_records);
    root["seen"] = std::move(seen_records);
    output << llvm::formatv("{0:2}\n", llvm::json::Value(std::move(root)));
    return true;
}

bool EditPlan::load(const std::string& path, std::vector<Residue>& residue, std::set<std::string>& files_seen,
                    std::string& error) {
    std::string text;
    if (!read_file(path, text)) {
        error = "cannot read " + path;
        return false;
    }
    llvm::Expected<llvm::json::Value> parsed = llvm::json::parse(text);
    if (!parsed) {
        error = llvm::toString(parsed.takeError());
        return false;
    }
    const llvm::json::Object* const root = (*parsed).getAsObject();
    if (root == nullptr || (*root).getString("schema").value_or("") != "gui.forms.d15-rewrite-edits/v1") {
        error = path + " is not a d15_rewrite edits file";
        return false;
    }
    const llvm::json::Array* const files = (*root).getArray("files");
    if (files != nullptr) {
        for (const llvm::json::Value& value : *files) {
            const llvm::json::Object* const record = value.getAsObject();
            if (record == nullptr) {
                continue;
            }
            const std::string file((*record).getString("path").value_or(""));
            const llvm::json::Array* const edits = (*record).getArray("edits");
            if (file.empty() || edits == nullptr) {
                continue;
            }
            std::vector<Edit>& target = edits_[file];
            for (const llvm::json::Value& edit_value : *edits) {
                const llvm::json::Object* const edit_record = edit_value.getAsObject();
                if (edit_record == nullptr) {
                    continue;
                }
                Edit edit;
                edit.offset = static_cast<std::uint64_t>((*edit_record).getInteger("offset").value_or(0));
                edit.length = static_cast<std::uint64_t>((*edit_record).getInteger("length").value_or(0));
                edit.text = std::string((*edit_record).getString("text").value_or(""));
                const std::int64_t role = (*edit_record).getInteger("role").value_or(0);
                edit.role = role == 1 ? EditRole::open : role == 2 ? EditRole::close : EditRole::replace;
                edit.span = static_cast<std::uint64_t>((*edit_record).getInteger("span").value_or(0));
                edit.group = std::string((*edit_record).getString("group").value_or(""));
                target.push_back(edit);
            }
        }
    }
    const llvm::json::Array* const includes = (*root).getArray("includes");
    if (includes != nullptr) {
        for (const llvm::json::Value& value : *includes) {
            const llvm::json::Object* const record = value.getAsObject();
            if (record == nullptr) {
                continue;
            }
            const std::string file((*record).getString("path").value_or(""));
            includes_[file] |= static_cast<std::uint32_t>((*record).getInteger("needs").value_or(0));
        }
    }
    const llvm::json::Array* const residue_records = (*root).getArray("residue");
    if (residue_records != nullptr) {
        for (const llvm::json::Value& value : *residue_records) {
            const llvm::json::Object* const record = value.getAsObject();
            if (record == nullptr) {
                continue;
            }
            Residue item;
            item.path = std::string((*record).getString("path").value_or(""));
            item.line = static_cast<unsigned>((*record).getInteger("line").value_or(0));
            item.column = static_cast<unsigned>((*record).getInteger("column").value_or(0));
            item.reason = std::string((*record).getString("reason").value_or(""));
            item.snippet = std::string((*record).getString("snippet").value_or(""));
            residue.push_back(item);
        }
    }
    const llvm::json::Array* const seen = (*root).getArray("seen");
    if (seen != nullptr) {
        for (const llvm::json::Value& value : *seen) {
            const std::optional<llvm::StringRef> file = value.getAsString();
            if (file) {
                files_seen.insert(std::string(*file));
            }
        }
    }
    return true;
}

void EditPlan::apply(const Options& options, const bool write, std::vector<FileOutcome>& outcomes,
                     std::vector<Residue>& residue) const {
    for (const std::pair<const std::string, std::vector<Edit>>& file : edits_) {
        if (file.second.empty()) {
            continue;
        }
        const std::string absolute = join_path(options.source_root, file.first);
        std::string original;
        if (!read_file(absolute, original)) {
            Residue item;
            item.path = file.first;
            item.reason = "cannot read the file to rewrite it";
            residue.push_back(item);
            continue;
        }
        std::vector<Edit> edits = file.second;

        // The headers the rewritten declarations and helpers need.
        std::map<std::string, std::uint32_t>::const_iterator needed = includes_.find(file.first);
        const std::uint32_t needs = needed == includes_.end() ? include_none : (*needed).second;
        for (const HeaderLine& header : owned_headers) {
            if ((needs & header.need) == 0U) {
                continue;
            }
            if (original.find(header.probe) != std::string::npos) {
                continue;
            }
            Edit insertion;
            insertion.offset = angle_include_position(original);
            insertion.text = header.line;
            insertion.role = EditRole::open;
            edits.push_back(insertion);
        }
        if ((needs & include_bridge) != 0U && original.find("platform/stxlib_bridge.hpp") == std::string::npos) {
            Edit insertion;
            insertion.offset = quoted_include_position(original);
            insertion.text = bridge_include(file.first, options.gui_forms_directory, "stxlib_bridge.hpp");
            insertion.role = EditRole::open;
            edits.push_back(insertion);
        }
        // optional_rewrite: the optional text forms (standard_optional_text,
        // membrane_optional_text), apart so the general bridge stays free of
        // gui_forms::String.
        if ((needs & include_text_bridge) != 0U &&
            original.find("platform/optional_text_bridge.hpp") == std::string::npos) {
            Edit insertion;
            insertion.offset = quoted_include_position(original);
            insertion.text = bridge_include(file.first, options.gui_forms_directory, "optional_text_bridge.hpp");
            insertion.role = EditRole::open;
            edits.push_back(insertion);
        }
        // optional_rewrite: the membrane's text (gui_forms::String), quoted
        // as the public headers include one another.
        if ((needs & include_membrane_text) != 0U && !options.optional_text_header.empty() &&
            original.find(options.optional_text_header) == std::string::npos) {
            Edit insertion;
            insertion.offset = quoted_include_position(original);
            insertion.text = "#include \"" + options.optional_text_header + "\"\n";
            insertion.role = EditRole::open;
            edits.push_back(insertion);
        }
        std::stable_sort(edits.begin(), edits.end(), edit_less);

        std::string rewritten;
        rewritten.reserve(original.size() + 256U);
        std::uint64_t cursor = 0U;
        bool out_of_range = false;
        for (const Edit& edit : edits) {
            if (edit.offset < cursor || edit.offset + edit.length > original.size()) {
                out_of_range = true;
                break;
            }
            rewritten.append(original, static_cast<std::size_t>(cursor),
                             static_cast<std::size_t>(edit.offset - cursor));
            rewritten.append(edit.text);
            cursor = edit.offset + edit.length;
        }
        if (out_of_range) {
            Residue item;
            item.path = file.first;
            item.reason = "edits do not fit the file (it changed since it was parsed); nothing written";
            residue.push_back(item);
            continue;
        }
        rewritten.append(original, static_cast<std::size_t>(cursor), std::string::npos);
        if (options.drop_standard_includes) {
            drop_unused_standard_includes(rewritten, options.stage);
        }

        FileOutcome outcome;
        outcome.path = file.first;
        outcome.edit_count = file.second.size();
        outcome.changed = rewritten != original;
        if (write && outcome.changed) {
            const std::string temporary = absolute + ".d15-rewrite";
            std::error_code error;
            {
                llvm::raw_fd_ostream stream(temporary, error);
                if (!error) {
                    stream << rewritten;
                    stream.close();
                    if (stream.has_error()) {
                        error = stream.error();
                    }
                }
            }
            if (!error) {
                error = llvm::sys::fs::rename(temporary, absolute);
            }
            if (error) {
                Residue item;
                item.path = file.first;
                item.reason = "cannot write the rewritten file: " + error.message();
                residue.push_back(item);
                outcome.changed = false;
            }
        }
        if (!write && outcome.changed && !options.preview_directory.empty()) {
            // Dry run with a preview: the file as the apply would write it,
            // at its relative path under the preview directory, for a diff.
            const std::string preview = join_path(options.preview_directory, file.first);
            std::error_code error = llvm::sys::fs::create_directories(llvm::sys::path::parent_path(preview));
            if (!error) {
                llvm::raw_fd_ostream stream(preview, error);
                if (!error) {
                    stream << rewritten;
                    stream.close();
                    if (stream.has_error()) {
                        error = stream.error();
                    }
                }
            }
            if (error) {
                Residue item;
                item.path = file.first;
                item.reason = "cannot write the preview: " + error.message();
                residue.push_back(item);
            }
        }
        outcomes.push_back(outcome);
    }
}

} // namespace d15
