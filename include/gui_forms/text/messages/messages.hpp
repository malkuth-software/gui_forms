#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/host/types/host_locale/host_locale.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gui_forms {

// A program's messages in the user's language (the locale system; owner,
// 2026-12-06: "we should have a locale system, in the surface, to query host
// OS"). Lifted from Plan Paint, whose packs load unchanged.
//
// A message pack is one flat UTF-8 JSON object per language, named after its
// tag (`fr-fr.json`), in a folder beside the program:
//
//   {
//     "@language": "fr-fr",
//     "@name": "Français",
//     "@direction": "ltr",
//     "Open…": "Ouvrir…",
//     "Saved {name}": "{name} enregistré"
//   }
//
// Keys are the program's own built-in messages, exactly as written in its
// source; values are their translations. `@`-prefixed members are metadata:
// `@language`, `@name` and `@direction` are required, `@format` (1, the
// default) is optional, and other `@` members are ignored. The built-in text
// is compiled into the program and can never be removed: a missing entry, a
// refused entry, a refused pack or a missing folder all show it.
//
// Placeholders are `{name}` (ASCII letters, digits and '_'). A translation
// whose placeholders differ from its message's (one renamed, missing, added
// or repeated a different number of times) is refused on its own: the
// message shows its built-in text, and the refusal is listed and written to
// the standard error stream (coordinator ruling, 2026-12-06), so a user never
// reads a sentence with a hole or a stray brace where the program's value
// belongs.
//
// The identifier-keyed locale XML (locale_file.hpp: `<controls>` today,
// `<terms>` later) is the toolkit's form for controls; a message pack is the
// form for a program's own sentences.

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
[[nodiscard]] GUI_FORMS_API bool same_message_placeholders(std::string_view message, std::string_view translation);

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
    // Not one JSON object of strings (bad JSON, invalid UTF-8, a NUL, a
    // lone surrogate, a repeated key, a value that is not a string, trailing
    // data).
    malformed,
    // An empty key or an empty translation.
    empty_entry,
    // More than maximum_message_pack_entries messages.
    too_many_entries,
    // `@language`, `@name` or `@direction` missing.
    missing_metadata,
    // `@language` is not a language tag, or is the built-in language.
    invalid_language,
    // `@name` is empty or longer than maximum_language_name_bytes.
    invalid_name,
    // `@direction` is neither "ltr" nor "rtl".
    invalid_direction,
    // `@format` is not 1.
    unsupported_format,
    // The pack is for another language than the one asked for.
    language_mismatch,
};

[[nodiscard]] GUI_FORMS_API std::string_view message_pack_error_name(MessagePackError error) noexcept;

// Why one entry was refused; the message shows its built-in text.
enum class MessageRefusal : std::uint8_t {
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
    // The message (the built-in text) whose translation was refused.
    std::string message{};
    MessageRefusal reason{MessageRefusal::placeholder_mismatch};
};

inline constexpr std::size_t maximum_message_pack_bytes = 1024U * 1024U;
inline constexpr std::size_t maximum_message_pack_entries = 8192U;
inline constexpr std::size_t maximum_message_bytes = 64U * 1024U;
inline constexpr std::size_t maximum_language_name_bytes = 160U;
// The most refusals one load writes to the standard error stream; the rest
// are counted in one line.
inline constexpr std::size_t maximum_logged_message_rejections = 16U;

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
    // The pack's language; on a refused pack, the built-in language.
    AvailableLanguage language{};
    // The entries refused one by one. Empty on a refused pack.
    std::vector<MessageRejection> rejections{};

    [[nodiscard]] explicit operator bool() const noexcept { return error == MessagePackError::none; }
};

// A program's messages in one language: the built-in text and, over it, the
// entries of at most one pack. The program owns it (one per program, or one
// per language it shows); reads are const and may come from any thread once
// no load runs, a load needs the only reference. A refused load leaves the
// built-in language (the earlier pack is gone either way, so a failed
// switch never leaves a half-loaded pack).
class GUI_FORMS_API MessageCatalog final {
public:
    // `built_in` is the language the program's source is written in; its
    // tag must normalize (std::invalid_argument otherwise) and is stored
    // normalized, its file left empty.
    explicit MessageCatalog(AvailableLanguage built_in = {"en", "English", HostTextDirection::left_to_right, {}});

    // Replaces the pack with `utf8`'s entries. `expected_language`, when not
    // empty, must be the pack's `@language` (both normalized). Expected
    // faults never throw; allocation failure propagates as std::bad_alloc.
    MessagePackReadResult load(std::string_view utf8, std::string_view expected_language = {});
    // As load, with the bytes of the regular file `file` (not a link, at
    // most maximum_message_pack_bytes). The result's language names `file`.
    MessagePackReadResult load_file(const FilePath& file, std::string_view expected_language = {});
    // Drops the pack: the built-in language shows.
    void clear() noexcept;

    // The message's translation, or `message` itself when the pack has none
    // or refused it. Borrows this catalog or `message`; a temporary catalog
    // is refused.
    [[nodiscard]] std::string_view text(std::string_view message) const& noexcept;
    std::string_view text(std::string_view message) const&& = delete;
    // format_message of text(message).
    [[nodiscard]] std::string format(std::string_view message, std::span<const MessageArgument> arguments) const;

    // The pack's language, or the built-in one while none is loaded.
    [[nodiscard]] const AvailableLanguage& language() const& noexcept;
    const AvailableLanguage& language() const&& = delete;
    [[nodiscard]] const AvailableLanguage& built_in() const& noexcept { return built_in_; }
    const AvailableLanguage& built_in() const&& = delete;
    // Whether a pack is loaded.
    [[nodiscard]] bool translated() const noexcept { return translated_; }
    // The translations in force.
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }

private:
    struct TextHash final {
        using is_transparent = void;
        [[nodiscard]] std::size_t operator()(std::string_view text) const noexcept;
    };
    AvailableLanguage built_in_{};
    AvailableLanguage pack_{};
    std::unordered_map<std::string, std::string, TextHash, std::equal_to<>> entries_{};
    bool translated_{};
};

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
// separated by tabs; its pack `<tag>.json` beside it, which on the web may
// arrive later) is read from the index alone; otherwise every `<tag>.json`
// that loads (MessageCatalog::load_file with its stem as the expected
// language) is listed, links skipped and at most 1024 entries looked at. A
// missing folder lists the built-in language only.
[[nodiscard]] GUI_FORMS_API std::vector<AvailableLanguage> discover_message_packs(const FilePath& folder,
                                                                                  const AvailableLanguage& built_in);

} // namespace gui_forms
