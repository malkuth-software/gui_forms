#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/help/help_contents/help_contents.hpp"
#include "gui_forms/help/help_records/help_records.hpp"
#include "gui_forms/text/markdown/markdown.hpp"

#include <stxlib/optional.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// The helpbook section (help system study, section 5): the help portion of
// one compiled language, built by the language-file compiler's help pass.
// No file carries the `.helpbook` extension; the section travels inside the
// program's text (built in for the built-in language, in the language packs
// for the others) and is rebuilt in memory for a user's locale file. It
// holds the records with their help fields, the generated contents, the
// keyword index, the link table, the language's plural suffixes and the
// search index (HelpIndex) made from them.
//
// Format 2 (the search engine of Pocket Reference, help_index.hpp): the
// search index is not stored. It is made from the records, the contents and
// the keywords when the section is compiled and again when it is read, so a
// section's bytes cannot hand the engine tables that disagree with its
// text. Format 1's term table is gone; a format 1 reader refuses format 2
// (later_major_version) and compiles from the records.

class HelpIndex;

inline constexpr std::uint16_t helpbook_format_major = 2U;
inline constexpr std::uint16_t helpbook_format_minor = 0U;

// One record of the section: its resolved fields and where they came
// from. The body is the one copy of the page's text: the viewer lays it out
// from here and the search index reads it in place (help_index_source).
struct GUI_FORMS_API HelpBookRecord final {
    std::string stable_id{};
    std::string title{};
    std::string help_line{};
    std::string help{};
    std::string keywords{};
    // The record's node in the contents, or help_no_parent.
    std::uint32_t contents_node{help_no_parent};
    // A field came from the built-in layer while a translation is in
    // force (the page marks the fallback).
    bool fallback{};
};

// One keyword of the index: folded for ordering and lookup, as written for
// showing, and the record it opens.
struct GUI_FORMS_API HelpKeywordEntry final {
    std::string folded{};
    std::string keyword{};
    std::string subkeyword{};
    std::uint32_t record{};
};

enum class HelpLinkKind : std::uint8_t {
    // A stable ID: opens the topic in the viewer.
    topic,
    // A stable ID with the title "popup": opens the topic in the paper popup.
    popup,
    // Any other destination: offered to the application as an event.
    external,
    // An image's source: a PNG resource of the program.
    image,
    // Show me (help plan 2.4): a stable ID of a control in the program's
    // structure. A link to a control that has no help page is one; the
    // title "show" makes one of a link to a control that has a page. The
    // viewer reveals the control and rings it; it never invokes it.
    show,
};

[[nodiscard]] GUI_FORMS_API std::string_view help_link_kind_name(HelpLinkKind kind) noexcept;

// One link of a body, in record and source order.
struct GUI_FORMS_API HelpLinkEntry final {
    std::uint32_t record{};
    HelpLinkKind kind{HelpLinkKind::external};
    // The stable ID (topic, popup), the destination as written (external)
    // or the image name.
    std::string target{};
    // After '#' in a topic link: the heading anchor inside the topic.
    std::string fragment{};
};

// A section owns its text once: the records' bodies, the contents' titles
// and lines. Its index reads them in place, so a section moves and is never
// copied (a copy would share an index reading the original), and its
// records and contents do not change after the index is made, unless
// make_helpbook_index is called again. Programs share a section through
// std::shared_ptr<const HelpBookSection>.
struct GUI_FORMS_API HelpBookSection final {
    HelpBookSection() = default;
    HelpBookSection(HelpBookSection&&) = default;
    HelpBookSection& operator=(HelpBookSection&&) = default;
    HelpBookSection(const HelpBookSection&) = delete;
    HelpBookSection& operator=(const HelpBookSection&) = delete;
    ~HelpBookSection() = default;

    std::uint16_t format_major{helpbook_format_major};
    std::uint16_t format_minor{helpbook_format_minor};
    std::string language{};
    // The catalog revision the section was compiled from.
    std::uint64_t catalog_revision{};
    // Sorted by stable ID.
    std::vector<HelpBookRecord> records{};
    HelpContentsTree contents{};
    // Sorted by folded keyword, then subkeyword, then record.
    std::vector<HelpKeywordEntry> keywords{};
    std::vector<HelpLinkEntry> links{};
    // The language's plural suffixes, as its locale file gives them
    // (LocaleFileInfo::plural_suffixes); empty reads every word exactly.
    std::vector<std::string> plural_suffixes{};
    // The search index of the records, the contents and the keywords,
    // reading their text in place: made by compile_helpbook_section and
    // read_helpbook_section, and read from any thread. Null for a section
    // filled by hand until make_helpbook_index is called on it. It reads the
    // section's text, so it is used only while the section lives: share it
    // apart from the section through help_section_index.
    std::shared_ptr<const HelpIndex> index{};

    // The record holding `stable_id`, or none.
    [[nodiscard]] stxlib::Optional<std::size_t> find(std::string_view stable_id) const noexcept;
    // The first keyword entry not before `folded_prefix`: the index tab's
    // type-ahead position.
    [[nodiscard]] std::size_t keyword_position(std::string_view folded_prefix) const noexcept;
};

// Folds help text for indexing and search (GAPS H2), code point by code
// point: full Unicode case folding with compatibility decomposition,
// diacritics of the Combining Diacritical Marks blocks dropped, separators
// and punctuation to a space, then canonical composition (the table and
// its rules: tools/unicode/generate_search_fold_tables.py, Unicode 17.0.0).
// So "Résumé", "RESUME" and "resume" fold alike, as do "Straße" and
// "STRASSE". Marks of other blocks (Indic vowel signs, Hebrew points) are
// kept. A byte that starts no well-formed UTF-8 sequence is kept as it is.
// Folding folded text changes nothing. `folded` is replaced; its storage is
// reused.
GUI_FORMS_API void fold_help_text(std::string_view text, std::string& folded);

// Splits folded text into search words: maximal runs of ASCII letters and
// digits and of non-ASCII bytes (folding has already turned non-ASCII
// separators and punctuation into spaces). Each word is a view into `text`;
// `words` is cleared first.
GUI_FORMS_API void split_help_words(std::string_view text, std::vector<std::string_view>& words);

// The index of `section`, sharing the section's ownership (an aliasing
// std::shared_ptr), so the text the index reads lives as long as the
// pointer does. Null when `section` or its index is.
[[nodiscard]] GUI_FORMS_API std::shared_ptr<const HelpIndex> help_section_index(
    const std::shared_ptr<const HelpBookSection>& section) noexcept;

// Makes `section`'s search index from its records, contents, keywords and
// plural suffixes (help_index_source), replacing the one it had. The index
// reads the records and contents in place: call it again after changing
// them.
GUI_FORMS_API void make_helpbook_index(HelpBookSection& section);

// What a link destination is in a help body: a valid
// stable ID, optionally with '#' and an anchor, is a topic link (a popup
// when `title` is "popup", a Show me link when it is "show"); anything else
// is external. The help pass makes a topic link to a control without a
// page a Show me link too.
struct GUI_FORMS_API HelpLinkTarget final {
    HelpLinkKind kind{HelpLinkKind::external};
    std::string target{};
    std::string fragment{};
};

[[nodiscard]] GUI_FORMS_API HelpLinkTarget classify_help_link(std::string_view destination, std::string_view title);

struct GUI_FORMS_API HelpBookCompileOptions final {
    // The PNG resources an image may name, by name ("name.png"). Any order.
    std::span<const std::string> image_names{};
    // The language's plural suffixes (LocaleCatalog::plural_suffixes).
    std::span<const std::string> plural_suffixes{};
    MarkdownLimits markdown{};
    // Whether the skeleton is the program's whole structure, so a Show me
    // link naming no node of it is broken: true for the build pass (the
    // helpbook compiler's --structure file). False for a pass over what a
    // running program's windows hold now, which lacks its dialogs and the
    // commands of tabs not built yet: there a Show me link is kept, and
    // Show me says when its control is not on screen.
    bool structure_is_complete = true;
    // Whether the pass makes the section's search index from its records
    // (make_helpbook_index). False leaves `index` null for a program that
    // gives the section an index of its own source (Pocket Reference, whose
    // index is its book's address table), so it is not built twice.
    bool make_index = true;
};

struct GUI_FORMS_API HelpBookCompileResult final {
    HelpBookSection section{};
    // Every field the pass rejected: a body that does not parse, links to
    // records that do not exist, Show me links to stable IDs that are not
    // in the program's structure, images that are not resources. A rejected
    // body is left out of the section; the record's other fields stay.
    std::vector<HelpEntryRejection> rejections{};

    // The build-time pass fails on any rejection; a run-time pass over a
    // user's file keeps what passed.
    [[nodiscard]] bool succeeded() const noexcept { return rejections.empty(); }
};

// The help pass over one language's catalog: validates every help body
// (markdown, topic links, images), resolves every record, generates the
// contents from `skeleton` and `topics`, and builds the keyword index, the
// link table and the search index. A topic link may name any record in the
// catalog or any node of the skeleton; a Show me link only a node of the
// skeleton.
[[nodiscard]] GUI_FORMS_API HelpBookCompileResult compile_helpbook_section(const HelpCatalog& catalog,
                                                             std::span<const HelpSkeletonNode> skeleton,
                                                             std::span<const HelpTopicPlacement> topics,
                                                             const HelpBookCompileOptions& options = {});

// The section's bytes (little-endian): the magic "GFHB", the format's major
// and minor version, then sub-sections, each a tag, its own version and its
// byte length. `bytes` is replaced.
GUI_FORMS_API void write_helpbook_section(const HelpBookSection& section, std::vector<std::byte>& bytes);

enum class HelpBookReadError : std::uint8_t {
    none,
    // The bytes do not start with the magic.
    not_a_section,
    // The section's major version is later than this reader's: the viewer
    // rebuilds the section from the records instead.
    later_major_version,
    // A length, count or index is out of range, a string is not UTF-8, or a
    // required sub-section is missing.
    malformed,
    // A count passes HelpBookReadLimits.
    limit_exceeded,
};

[[nodiscard]] GUI_FORMS_API std::string_view helpbook_read_error_name(HelpBookReadError error) noexcept;

struct GUI_FORMS_API HelpBookReadLimits final {
    std::size_t maximum_bytes{64U * 1024U * 1024U};
    std::size_t maximum_records{100000U};
    std::size_t maximum_entries{4U * 1024U * 1024U};
};

struct GUI_FORMS_API HelpBookReadResult final {
    HelpBookReadError error{HelpBookReadError::none};
    // The section on success; empty on failure.
    HelpBookSection section{};

    [[nodiscard]] explicit operator bool() const noexcept { return error == HelpBookReadError::none; }
};

// Reads bytes write_helpbook_section wrote. Every length, count and index is
// checked before use; unknown sub-sections are skipped; a later major
// version is refused with its own error. Expected faults never throw.
[[nodiscard]] GUI_FORMS_API HelpBookReadResult read_helpbook_section(std::span<const std::byte> bytes,
                                                       const HelpBookReadLimits& limits = {});

} // namespace gui_forms
