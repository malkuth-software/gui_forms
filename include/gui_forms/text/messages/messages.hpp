#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/host/types/host_locale/host_locale.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"
#include "gui_forms/xml/types/xml_types.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// A program's messages in the user's language (the locale system; owner,
// 2026-12-06: "we should have a locale system, in the surface, to query host
// OS"). One translation format: the locale XML of the translation design
// (revision B and the decisions settled after it), the file locale_file.hpp
// reads `<controls>` from; owner, 2026-12-06: "translation file packs were
// long since supposed to move to the xml files." A message pack is the
// `<terms>` of a `locales-<tag>.xml` in a folder beside the program:
//
//   <?xml version="1.0" encoding="UTF-8"?>
//   <locale xml:lang="fr-fr" name="Français" direction="ltr">
//     <terms>
//       <term name="open-file">Ouvrir…</term>
//       <term name="saved-file">{name} enregistré</term>
//     </terms>
//   </locale>
//
// A term is keyed by its message's name, never by its English: the program
// declares each message once with its name and built-in text (Message), and
// the built-in text is compiled into the program, so a missing entry, a
// refused entry, a refused pack or a missing folder all show it. Term text is
// the element's character data, white space and line ends kept. `name` on
// `<locale>` is the language's own name; `direction` is "ltr" (the default)
// or "rtl"; `version` and `<info>`, `<conventions>` and `<controls>` belong
// to other readers and are passed over.
//
// Placeholders are `{name}` (ASCII letters, digits and '_'). A translation
// whose placeholders differ from its message's (one renamed, missing, added
// or repeated a different number of times) is refused on its own: the
// message shows its built-in text and the refusal is written to the standard
// error stream (coordinator ruling, 2026-12-06), so a user never reads a
// sentence with a hole or a stray brace where the program's value belongs.
// A message the program declared to the catalog (MessageCatalog::declare) is
// checked when the pack loads and the refusal is listed in the result; any
// other is checked when it is looked up, and logged the first time.
//
// Converting text-keyed packs (Plan Paint's former flat JSON) to this form:
// tools/message_packs.py, docs/user/message-packs-tool.md.

// Whether `name` is a message name: one or more words of ASCII lower-case
// letters and digits joined by single '-' ("open-file", "zoom-200"), at most
// maximum_message_name_bytes.
inline constexpr std::size_t maximum_message_name_bytes = 128U;
[[nodiscard]] constexpr bool valid_message_name(std::string_view name) noexcept {
    if (name.empty() || name.size() > maximum_message_name_bytes) {
        return false;
    }
    char previous = '-';
    for (const char character : name) {
        const bool word = (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9');
        if (!word && !(character == '-' && previous != '-')) {
            return false;
        }
        previous = character;
    }
    return previous != '-';
}

namespace detail {
// Not constexpr: calling it from MessageName's literal constructor makes an
// invalid literal fail to compile.
GUI_FORMS_API void message_name_literal_is_not_lowercase_dash_words() noexcept;
} // namespace detail

// A message's name. A literal is checked when the program is compiled and
// borrows its static storage; from_text checks a name at run time and
// borrows the caller's text, which must outlive every use.
class GUI_FORMS_API MessageName final {
public:
    template <std::size_t Size>
    consteval MessageName(const char (&literal)[Size]) : value_(literal, Size - 1U) {
        if (literal[Size - 1U] != '\0' || !valid_message_name(value_)) {
            detail::message_name_literal_is_not_lowercase_dash_words();
        }
    }
    // Throws std::invalid_argument when `name` is not a message name.
    [[nodiscard]] static MessageName from_text(std::string_view name);

    [[nodiscard]] constexpr std::string_view value() const& noexcept { return value_; }
    std::string_view value() const&& = delete;

    friend constexpr bool operator==(const MessageName& left, const MessageName& right) noexcept {
        return left.value_ == right.value_;
    }

private:
    struct Checked final {};
    constexpr MessageName(Checked, std::string_view name) noexcept : value_(name) {}

    std::string_view value_;
};

// One message a program shows: its name and its built-in text, written once
// where the program declares it (`gf::Message{"open-file", "Open…"}`). Both
// borrow: from literals in practice.
struct GUI_FORMS_API Message final {
    MessageName name;
    std::string_view text{};
};

// One `{name}` substitution (format_message): the placeholder's name, without
// braces, and the text put in its place, which is never read for
// placeholders itself. Both borrow the caller's strings.
struct GUI_FORMS_API MessageArgument final {
    std::string_view name{};
    std::string_view value{};
};

// The placeholders of `text` in the order they occur, repeats kept: each
// `{name}` whose name is one or more ASCII letters, digits or '_'. Other
// braces are text.
[[nodiscard]] GUI_FORMS_API std::vector<std::string> message_placeholders(std::string_view text);

// Whether `translation` has the same placeholders as `message`, each the same
// number of times (in any order).
[[nodiscard]] GUI_FORMS_API bool same_message_placeholders(std::string_view message,
                                                         std::string_view translation) noexcept;

// `text` with each placeholder an argument names replaced by its value, in
// one pass: a value is never searched for placeholders, and a placeholder no
// argument names stays as written.
[[nodiscard]] GUI_FORMS_API std::string format_message(std::string_view text,
                                                       std::span<const MessageArgument> arguments);

// Why a whole pack was refused; none when it was read (some entries may still
// have been refused, MessageRejection).
enum class MessagePackError : std::uint8_t {
    none,
    // The file could not be read, is not a regular file, or is a link
    // (MessageCatalog::load_file).
    unreadable,
    // Larger than maximum_message_pack_bytes.
    too_large,
    // The XML reader refused the file (MessagePackReadResult::xml_error).
    xml,
    // The root element is not `<locale>`.
    wrong_root,
    // `xml:lang` or `name` is missing.
    missing_identity,
    // `xml:lang` is not a language tag, or is the built-in language.
    invalid_language,
    // `name` is empty or longer than maximum_language_name_bytes.
    invalid_name,
    // `direction` is neither "ltr" nor "rtl".
    invalid_direction,
    // More than maximum_message_pack_entries terms.
    too_many_entries,
    // Two terms with the same name (and form): the translator's file is
    // ambiguous, so none of it is guessed at.
    duplicate_term,
    // The pack is for another language than the one asked for.
    language_mismatch,
};

[[nodiscard]] GUI_FORMS_API std::string_view message_pack_error_name(MessagePackError error) noexcept;

// Why one term was refused; its message shows its built-in text.
enum class MessageRefusal : std::uint8_t {
    // `name` is missing or not a message name (valid_message_name).
    invalid_name,
    // The term has no text.
    empty_text,
    // A CSL form other than "long" (`form="short"`) or plural children
    // (`<single>`, `<multiple>`): not read yet.
    unsupported_form,
    // The translation's placeholders are not the message's
    // (same_message_placeholders).
    placeholder_mismatch,
    // A C0 control other than tab and line feed, or DEL.
    control_character,
    // A bidirectional embedding, override or isolate left open in its line,
    // or a closing control with nothing to close.
    unbalanced_bidi,
    // Longer than maximum_message_bytes.
    too_long,
};

[[nodiscard]] GUI_FORMS_API std::string_view message_refusal_name(MessageRefusal refusal) noexcept;

struct GUI_FORMS_API MessageRejection final {
    // The term's name as written (empty when it had none).
    std::string name{};
    MessageRefusal reason{MessageRefusal::placeholder_mismatch};
};

inline constexpr std::size_t maximum_message_pack_bytes = 1024U * 1024U;
inline constexpr std::size_t maximum_message_pack_entries = 8192U;
inline constexpr std::size_t maximum_message_bytes = 64U * 1024U;
inline constexpr std::size_t maximum_language_name_bytes = 160U;
// The most refusals one load writes to the standard error stream; the rest
// are counted in one line.
inline constexpr std::size_t maximum_logged_message_rejections = 16U;

// A message pack's file name for a language tag: "locales-<tag>.xml".
[[nodiscard]] GUI_FORMS_API std::string message_pack_file_name(std::string_view tag);

// A language a program can show: the built-in one, or a pack.
struct GUI_FORMS_API AvailableLanguage final {
    // normalize_language_tag's spelling ("fr-fr").
    std::string tag{};
    // The language's own name ("Français").
    std::string name{};
    HostTextDirection direction{HostTextDirection::left_to_right};
    // The pack, or empty for the built-in language. On the web a listed pack
    // may not have arrived yet (discover_message_packs).
    FilePath file{};

    friend bool operator==(const AvailableLanguage& left, const AvailableLanguage& right) {
        return left.tag == right.tag && left.name == right.name && left.direction == right.direction &&
               left.file == right.file;
    }
};

struct GUI_FORMS_API MessagePackReadResult final {
    MessagePackError error{MessagePackError::none};
    // The XML reader's error and where it was found, for MessagePackError::xml.
    XmlError xml_error{XmlError::none};
    XmlSourcePosition position{};
    // The pack's language; on a refused pack, the built-in language.
    AvailableLanguage language{};
    // The terms refused one by one. Empty on a refused pack.
    std::vector<MessageRejection> rejections{};

    [[nodiscard]] explicit operator bool() const noexcept { return error == MessagePackError::none; }
};

// A program's messages in one language: the built-in text and, over it, the
// terms of at most one pack. The program owns it (one per program, or one per
// language it shows). Lookups are const and may come from any thread once no
// declare or load runs; declare and load need the only reference. A refused
// load leaves the built-in language (the earlier pack is gone either way, so
// a failed switch never leaves a half-loaded pack).
class GUI_FORMS_API MessageCatalog final {
public:
    // `built_in` is the language the program's source is written in; its
    // tag must normalize (std::invalid_argument otherwise) and is stored
    // normalized, its file left empty.
    explicit MessageCatalog(AvailableLanguage built_in = {"en", "English", HostTextDirection::left_to_right, {}});
    ~MessageCatalog();
    MessageCatalog(MessageCatalog&& other) noexcept;
    MessageCatalog& operator=(MessageCatalog&& other) noexcept;
    MessageCatalog(const MessageCatalog&) = delete;
    MessageCatalog& operator=(const MessageCatalog&) = delete;

    // The messages whose text reaches the program as a value (a table of
    // names, a form file's label, an exception's text), so text_for finds
    // them by their built-in text, and whose terms load checks. Replaces the
    // earlier declarations. The messages' strings must outlive the catalog
    // (literals). Throws nothing but std::bad_alloc.
    void declare(std::span<const Message> messages);

    // Replaces the pack with `utf8`'s terms. `expected_language`, when not
    // empty, must be the pack's `xml:lang` (both normalized). Expected faults
    // never throw; allocation failure propagates as std::bad_alloc.
    MessagePackReadResult load(std::string_view utf8, std::string_view expected_language = {});
    // As load, with the bytes of the regular file `file` (not a link, at
    // most maximum_message_pack_bytes). The result's language names `file`.
    MessagePackReadResult load_file(const FilePath& file, std::string_view expected_language = {});
    // Drops the pack: the built-in language shows.
    void clear() noexcept;

    // The message's translation, or its built-in text when the pack has none
    // or its translation is refused. Borrows this catalog or `message`'s
    // text; a temporary catalog is refused.
    [[nodiscard]] std::string_view text(const Message& message) const& noexcept;
    std::string_view text(const Message& message) const&& = delete;
    // The translation of the declared message whose built-in text is
    // `built_in_text`, or `built_in_text` itself when no declared message, or
    // more than one, has that text (an ambiguous text is never guessed at).
    // Borrows this catalog or `built_in_text`.
    [[nodiscard]] std::string_view text_for(std::string_view built_in_text) const& noexcept;
    std::string_view text_for(std::string_view built_in_text) const&& = delete;
    // format_message of text(message).
    [[nodiscard]] std::string format(const Message& message, std::span<const MessageArgument> arguments) const;

    // The pack's language, or the built-in one while none is loaded.
    [[nodiscard]] const AvailableLanguage& language() const& noexcept;
    const AvailableLanguage& language() const&& = delete;
    [[nodiscard]] const AvailableLanguage& built_in() const& noexcept { return built_in_; }
    const AvailableLanguage& built_in() const&& = delete;
    // Whether a pack is loaded.
    [[nodiscard]] bool translated() const noexcept { return translated_; }
    // The terms in force.
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }

private:
    struct Entry final {
        std::string name{};
        std::string text{};
    };
    // The entry named `name`, or null.
    [[nodiscard]] const Entry* find(std::string_view name) const noexcept;

    AvailableLanguage built_in_{};
    AvailableLanguage pack_{};
    // Sorted by name, each once.
    std::vector<Entry> entries_{};
    // One flag per entry: whether its placeholder refusal at lookup was
    // logged, so a refused translation is written to the standard error
    // stream once per load, not at every lookup.
    std::unique_ptr<std::atomic<bool>[]> logged_{};
    std::vector<Message> declared_{};
    // Indexes into declared_, sorted by built-in text.
    std::vector<std::size_t> by_text_{};
    bool translated_{};
};

// Writes `messages` as a message pack MessageCatalog reads: a `<locale>`
// for `language` (xml:lang, name, and direction when right to left) with one
// `<term>` per message in the given order. The program's own messages with
// their built-in text are its source pack, the template a translator starts
// from. The result's error is the XML writer's.
[[nodiscard]] GUI_FORMS_API XmlWriteResult write_message_pack(const AvailableLanguage& language,
                                                              std::span<const Message> messages);

// The language a program shows, chosen from `available` for the user's
// preferences, most preferred first (host_preferred_languages, or one
// language the user chose). For each preference in order: a language with
// the same tag; the built-in language when the preference is its language
// (any region); a language with the same language and script
// (language_tag_script: "zh-hant-hk" finds "zh-tw", "pa-arab-pk" finds
// "pa-pk"); a language with the same language whose script is not known to
// differ. Nothing found for any preference gives the built-in language.
// Returns the chosen tag. `available` need not list the built-in language.
[[nodiscard]] GUI_FORMS_API std::string match_language(std::span<const std::string> preferences,
                                                       std::span<const AvailableLanguage> available,
                                                       std::string_view built_in_language);

// The user's choice over the host's: `user_choice` is a language tag the
// user picked in the program, or empty or "system" to follow the host
// (host_preferred_languages of `host`). match_language of that.
[[nodiscard]] GUI_FORMS_API std::string choose_language(std::string_view user_choice, const HostLocale& host,
                                                        std::span<const AvailableLanguage> available,
                                                        std::string_view built_in_language);

// The languages a program can show: `built_in` first, then the packs in
// `folder` sorted by tag, at most 128 in all. A folder holding
// `languages.index` (one language a line: tag, name and "ltr" or "rtl"
// separated by tabs; its pack `locales-<tag>.xml` beside it, which on the
// web may arrive later) is read from the index alone; otherwise every
// `locales-<tag>.xml` that loads (MessageCatalog::load_file with its tag as
// the expected language) is listed, links skipped and at most 1024 entries
// looked at. The built-in language's own file (its source pack) is not
// listed again. A missing folder lists the built-in language only.
[[nodiscard]] GUI_FORMS_API std::vector<AvailableLanguage> discover_message_packs(const FilePath& folder,
                                                                                  const AvailableLanguage& built_in);

} // namespace gui_forms
