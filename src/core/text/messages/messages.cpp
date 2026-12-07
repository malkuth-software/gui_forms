#include "gui_forms/text/messages/messages.hpp"

#include "gui_forms/text/locale_file/locale_file.hpp"

#include "../../json/json_reader/json_reader.hpp"
#include "../../resources/user_themes/theme_files.hpp"

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace {

bool placeholder_character(char character) noexcept {
    const bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
    const bool digit = character >= '0' && character <= '9';
    return letter || digit || character == '_';
}

// The placeholder whose '{' is at `open`: its name's length, or 0 when the
// brace starts no placeholder.
std::size_t placeholder_length(std::string_view text, std::size_t open) noexcept {
    std::size_t index = open + 1U;
    while (index < text.size() && placeholder_character(text[index])) ++index;
    const bool closed = index < text.size() && text[index] == '}' && index > open + 1U;
    return closed ? index - open - 1U : 0U;
}

std::string utf8_of(const FilePath& path) {
    const std::u8string spelled = path.u8string();
    std::string utf8(spelled.begin(), spelled.end());
    return utf8;
}

FilePath path_of(std::string_view utf8) {
    const std::u8string spelled(utf8.begin(), utf8.end());
    const FilePath path(spelled);
    return path;
}

// The message refusal for a locale value's refusal (check_locale_value).
MessageRefusal message_refusal_of(LocaleRefusal refusal) noexcept {
    switch (refusal) {
    case LocaleRefusal::too_long:
        return MessageRefusal::too_long;
    case LocaleRefusal::unbalanced_bidi:
        return MessageRefusal::unbalanced_bidi;
    default:
        return MessageRefusal::control_character;
    }
}

// The refusal of one translation, or none. The JSON reader has already
// refused invalid UTF-8 and NUL.
bool refuse_entry(std::string_view message, std::string_view translation, MessageRefusal& reason) {
    if (!same_message_placeholders(message, translation)) {
        reason = MessageRefusal::placeholder_mismatch;
        return true;
    }
    LocaleLimits limits{};
    limits.maximum_field_bytes[static_cast<std::size_t>(LocaleField::help)] = maximum_message_bytes;
    const stxlib::Optional<LocaleRefusal> refusal = check_locale_value(LocaleField::help, translation, limits);
    const LocaleRefusal* const refused = refusal.value();
    if (refused == nullptr) return false;
    reason = message_refusal_of(*refused);
    return true;
}

// The argument named `name`, or null.
const MessageArgument* argument_named(std::span<const MessageArgument> arguments, std::string_view name) noexcept {
    for (const MessageArgument& argument : arguments) {
        if (argument.name == name) return &argument;
    }
    return nullptr;
}

bool listed_tag(const std::vector<AvailableLanguage>& languages, std::string_view tag) noexcept {
    for (const AvailableLanguage& language : languages) {
        if (language.tag == tag) return true;
    }
    return false;
}

// Whether two scripts are both known and differ.
bool scripts_differ(const std::string& left, const std::string& right) noexcept {
    return !left.empty() && !right.empty() && left != right;
}

// The refusals of one load on the standard error stream, so a translator or
// a user's support request sees them without the program reporting them.
void log_rejections(const AvailableLanguage& language, const std::vector<MessageRejection>& rejections) {
    const std::size_t shown = std::min(rejections.size(), maximum_logged_message_rejections);
    for (std::size_t index = 0U; index < shown; ++index) {
        const MessageRejection& rejection = rejections[index];
        const std::string_view reason = message_refusal_name(rejection.reason);
        std::fprintf(stderr, "gui-forms-messages: %s: \"%.*s\" %.*s; built-in text shown\n", language.tag.c_str(),
                     static_cast<int>(std::min<std::size_t>(rejection.message.size(), 120U)),
                     rejection.message.data(), static_cast<int>(reason.size()), reason.data());
    }
    if (rejections.size() > shown) {
        std::fprintf(stderr, "gui-forms-messages: %s: %zu more entries refused; built-in text shown\n",
                     language.tag.c_str(), rejections.size() - shown);
    }
}

// A metadata member's string, or null when it is absent or not a string.
const std::string* metadata_text(const detail::JsonValue& root, std::string_view name) noexcept {
    const detail::JsonValue* const member = root.find(name);
    if (member == nullptr || (*member).kind != detail::JsonKind::string) return nullptr;
    return &(*member).text;
}

detail::JsonLimits message_pack_limits() noexcept {
    detail::JsonLimits limits{};
    limits.maximum_input_bytes = maximum_message_pack_bytes;
    limits.maximum_depth = 2U;
    limits.maximum_members = static_cast<std::uint32_t>(maximum_message_pack_entries + 16U);
    limits.maximum_values = limits.maximum_members + 1U;
    limits.maximum_string_bytes = maximum_message_bytes;
    return limits;
}

// Reads the pack's identity from its metadata into `language`, or the error.
MessagePackError read_identity(const detail::JsonValue& root, std::string_view built_in_tag,
                               AvailableLanguage& language) {
    const std::string* const tag = metadata_text(root, "@language");
    const std::string* const name = metadata_text(root, "@name");
    const std::string* const direction = metadata_text(root, "@direction");
    if (tag == nullptr || name == nullptr || direction == nullptr) return MessagePackError::missing_metadata;
    const detail::JsonValue* const format = root.find("@format");
    if (format != nullptr) {
        const bool one = ((*format).kind == detail::JsonKind::number || (*format).kind == detail::JsonKind::string) &&
                         (*format).text == "1";
        if (!one) return MessagePackError::unsupported_format;
    }
    language.tag = normalize_language_tag(*tag);
    if (language.tag.empty() || language.tag == built_in_tag) return MessagePackError::invalid_language;
    if ((*name).empty() || (*name).size() > maximum_language_name_bytes) return MessagePackError::invalid_name;
    language.name = *name;
    if (*direction == "ltr") {
        language.direction = HostTextDirection::left_to_right;
    } else if (*direction == "rtl") {
        language.direction = HostTextDirection::right_to_left;
    } else {
        return MessagePackError::invalid_direction;
    }
    return MessagePackError::none;
}

// Reads one pack: its identity, the translations it gives (appended to
// `accepted` when not null) and the entries refused one by one. Nothing is
// logged here (discover_message_packs reads every pack of a folder).
MessagePackReadResult read_message_pack(std::string_view utf8, const AvailableLanguage& built_in,
                                        std::string_view expected_language,
                                        std::vector<std::pair<std::string, std::string>>* accepted) {
    MessagePackReadResult result{};
    result.language = built_in;
    // A byte order mark is allowed in a pack (editors write one).
    if (utf8.starts_with("\xEF\xBB\xBF")) utf8.remove_prefix(3U);
    if (utf8.size() > maximum_message_pack_bytes) {
        result.error = MessagePackError::too_large;
        return result;
    }
    const detail::JsonReadResult read = detail::read_json(utf8, message_pack_limits());
    if (!read || read.root.kind != detail::JsonKind::object) {
        const bool too_many = read.error == detail::JsonError::member_limit_exceeded ||
                              read.error == detail::JsonError::value_limit_exceeded;
        result.error = too_many ? MessagePackError::too_many_entries : MessagePackError::malformed;
        return result;
    }
    const detail::JsonValue& root = read.root;
    AvailableLanguage language{};
    const MessagePackError identity = read_identity(root, built_in.tag, language);
    if (identity != MessagePackError::none) {
        result.error = identity;
        return result;
    }
    if (!expected_language.empty() && normalize_language_tag(expected_language) != language.tag) {
        result.error = MessagePackError::language_mismatch;
        return result;
    }
    std::vector<std::pair<std::string, std::string>> entries{};
    std::vector<MessageRejection> rejections{};
    std::size_t messages = 0U;
    for (std::size_t index = 0U; index < root.items.size(); ++index) {
        const std::string& key = root.names[index];
        const detail::JsonValue& value = root.items[index];
        if (key.starts_with('@')) continue;
        if (value.kind != detail::JsonKind::string) {
            result.error = MessagePackError::malformed;
            return result;
        }
        if (key.empty() || value.text.empty()) {
            result.error = MessagePackError::empty_entry;
            return result;
        }
        ++messages;
        if (messages > maximum_message_pack_entries) {
            result.error = MessagePackError::too_many_entries;
            return result;
        }
        MessageRefusal reason{};
        if (refuse_entry(key, value.text, reason)) {
            rejections.push_back(MessageRejection{key, reason});
            continue;
        }
        if (accepted != nullptr) entries.emplace_back(key, value.text);
    }
    if (accepted != nullptr) *accepted = std::move(entries);
    result.language = std::move(language);
    result.rejections = std::move(rejections);
    return result;
}

// The folder's index (languages.index): appends its languages to
// `languages`; false when the folder has none.
bool read_language_index(const std::string& folder, std::vector<AvailableLanguage>& languages,
                         std::size_t maximum) {
    std::string text;
    const detail::theme_files::FileOutcome outcome =
        detail::theme_files::read_file(detail::theme_files::join_path(folder, "languages.index"), 64U * 1024U, text);
    if (outcome != detail::theme_files::FileOutcome::done) return false;
    const std::string_view built_in = languages.empty() ? std::string_view{} : std::string_view(languages[0].tag);
    std::size_t start = 0U;
    while (start < text.size() && languages.size() < maximum) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        const std::string_view line = std::string_view(text).substr(start, end - start);
        start = end + 1U;
        const std::size_t first = line.find('\t');
        const std::size_t second = first == std::string_view::npos ? std::string_view::npos : line.find('\t', first + 1U);
        if (second == std::string_view::npos) continue;
        AvailableLanguage language{};
        language.tag = normalize_language_tag(line.substr(0U, first));
        language.name = std::string(line.substr(first + 1U, second - first - 1U));
        std::string_view direction = line.substr(second + 1U);
        if (!direction.empty() && direction.back() == '\r') direction.remove_suffix(1U);
        const bool known_direction = direction == "ltr" || direction == "rtl";
        const bool listed = listed_tag(languages, language.tag);
        if (language.tag.empty() || language.tag == built_in || listed || language.name.empty() ||
            language.name.size() > maximum_language_name_bytes || !known_direction) {
            continue;
        }
        language.direction = direction == "rtl" ? HostTextDirection::right_to_left : HostTextDirection::left_to_right;
        language.file = path_of(detail::theme_files::join_path(folder, language.tag + ".json"));
        languages.push_back(std::move(language));
    }
    return true;
}

bool tag_before(const AvailableLanguage& left, const AvailableLanguage& right) {
    return left.tag < right.tag;
}

std::string_view primary_of(std::string_view tag) noexcept {
    return tag.substr(0U, tag.find('-'));
}

} // namespace

std::vector<std::string> message_placeholders(std::string_view text) {
    std::vector<std::string> names;
    for (std::size_t open = text.find('{'); open != std::string_view::npos; open = text.find('{', open + 1U)) {
        const std::size_t length = placeholder_length(text, open);
        if (length != 0U) names.emplace_back(text.substr(open + 1U, length));
    }
    return names;
}

bool same_message_placeholders(std::string_view message, std::string_view translation) {
    std::vector<std::string> expected = message_placeholders(message);
    std::vector<std::string> found = message_placeholders(translation);
    std::sort(expected.begin(), expected.end());
    std::sort(found.begin(), found.end());
    return expected == found;
}

std::string format_message(std::string_view text, std::span<const MessageArgument> arguments) {
    std::string result;
    result.reserve(text.size());
    std::size_t index = 0U;
    while (index < text.size()) {
        const std::size_t length = text[index] == '{' ? placeholder_length(text, index) : 0U;
        if (length != 0U) {
            const std::string_view name = text.substr(index + 1U, length);
            const MessageArgument* const found = argument_named(arguments, name);
            if (found != nullptr) {
                result.append((*found).value);
                index += length + 2U;
                continue;
            }
        }
        result.push_back(text[index]);
        ++index;
    }
    return result;
}

std::string_view message_pack_error_name(MessagePackError error) noexcept {
    switch (error) {
    case MessagePackError::none:
        return "none";
    case MessagePackError::unreadable:
        return "unreadable";
    case MessagePackError::too_large:
        return "too_large";
    case MessagePackError::malformed:
        return "malformed";
    case MessagePackError::empty_entry:
        return "empty_entry";
    case MessagePackError::too_many_entries:
        return "too_many_entries";
    case MessagePackError::missing_metadata:
        return "missing_metadata";
    case MessagePackError::invalid_language:
        return "invalid_language";
    case MessagePackError::invalid_name:
        return "invalid_name";
    case MessagePackError::invalid_direction:
        return "invalid_direction";
    case MessagePackError::unsupported_format:
        return "unsupported_format";
    case MessagePackError::language_mismatch:
        return "language_mismatch";
    }
    return {};
}

std::string_view message_refusal_name(MessageRefusal refusal) noexcept {
    switch (refusal) {
    case MessageRefusal::placeholder_mismatch:
        return "placeholder_mismatch";
    case MessageRefusal::control_character:
        return "control_character";
    case MessageRefusal::unbalanced_bidi:
        return "unbalanced_bidi";
    case MessageRefusal::too_long:
        return "too_long";
    }
    return {};
}

// --- MessageCatalog ------------------------------------------------------------

std::size_t MessageCatalog::TextHash::operator()(std::string_view text) const noexcept {
    const std::size_t hash = std::hash<std::string_view>{}(text);
    return hash;
}

MessageCatalog::MessageCatalog(AvailableLanguage built_in) : built_in_(std::move(built_in)) {
    built_in_.tag = normalize_language_tag(built_in_.tag);
    if (built_in_.tag.empty()) throw std::invalid_argument("MessageCatalog: the built-in language is not a tag");
    built_in_.file.clear();
}

MessagePackReadResult MessageCatalog::load(std::string_view utf8, std::string_view expected_language) {
    clear();
    std::vector<std::pair<std::string, std::string>> accepted{};
    MessagePackReadResult result = read_message_pack(utf8, built_in_, expected_language, &accepted);
    if (!result) return result;
    entries_.reserve(accepted.size());
    for (std::pair<std::string, std::string>& entry : accepted) entries_.emplace(std::move(entry.first), std::move(entry.second));
    pack_ = result.language;
    translated_ = true;
    if (!result.rejections.empty()) log_rejections(pack_, result.rejections);
    return result;
}

MessagePackReadResult MessageCatalog::load_file(const FilePath& file, std::string_view expected_language) {
    std::string bytes;
    const detail::theme_files::FileOutcome outcome =
        detail::theme_files::read_file(utf8_of(file), maximum_message_pack_bytes + 3U, bytes);
    if (outcome != detail::theme_files::FileOutcome::done) {
        clear();
        MessagePackReadResult refused{};
        refused.language = built_in_;
        refused.error = outcome == detail::theme_files::FileOutcome::over_limit ? MessagePackError::too_large
                                                                                 : MessagePackError::unreadable;
        return refused;
    }
    MessagePackReadResult result = load(bytes, expected_language);
    if (result) {
        pack_.file = file;
        result.language.file = file;
    }
    return result;
}

void MessageCatalog::clear() noexcept {
    entries_.clear();
    pack_ = AvailableLanguage{};
    translated_ = false;
}

std::string_view MessageCatalog::text(std::string_view message) const& noexcept {
    const std::unordered_map<std::string, std::string, TextHash, std::equal_to<>>::const_iterator found =
        entries_.find(message);
    if (found == entries_.end()) return message;
    const std::string_view translation = (*found).second;
    return translation;
}

std::string MessageCatalog::format(std::string_view message, std::span<const MessageArgument> arguments) const {
    const std::string formatted = format_message(text(message), arguments);
    return formatted;
}

const AvailableLanguage& MessageCatalog::language() const& noexcept {
    const AvailableLanguage& shown = translated_ ? pack_ : built_in_;
    return shown;
}

// --- Choosing a language --------------------------------------------------------

std::string match_language(std::span<const std::string> preferences, std::span<const AvailableLanguage> available,
                           std::string_view built_in_language) {
    const std::string built_in = normalize_language_tag(built_in_language);
    const std::string built_in_script = language_tag_script(built_in);
    for (const std::string& preference : preferences) {
        const std::string tag = normalize_language_tag(preference);
        if (tag.empty()) continue;
        if (tag == built_in) return built_in;
        for (const AvailableLanguage& language : available) {
            if (language.tag == tag) return language.tag;
        }
        const std::string_view primary = primary_of(tag);
        const std::string script = language_tag_script(tag);
        if (primary == primary_of(built_in) && !scripts_differ(script, built_in_script)) return built_in;
        for (const AvailableLanguage& language : available) {
            if (primary_of(language.tag) != primary) continue;
            const std::string other = language_tag_script(language.tag);
            if (!script.empty() && other == script) return language.tag;
        }
        for (const AvailableLanguage& language : available) {
            if (primary_of(language.tag) != primary) continue;
            if (!scripts_differ(script, language_tag_script(language.tag))) return language.tag;
        }
    }
    return built_in;
}

std::string choose_language(std::string_view user_choice, const HostLocale& host,
                            std::span<const AvailableLanguage> available, std::string_view built_in_language) {
    std::vector<std::string> preferences{};
    if (user_choice.empty() || user_choice == "system") {
        preferences = host_preferred_languages(host);
    } else {
        preferences.emplace_back(user_choice);
    }
    std::string chosen = match_language(preferences, available, built_in_language);
    return chosen;
}

std::vector<AvailableLanguage> discover_message_packs(const FilePath& folder, const AvailableLanguage& built_in) {
    static constexpr std::size_t maximum_languages = 128U;
    static constexpr std::size_t maximum_entries = 1024U;
    std::vector<AvailableLanguage> languages{};
    AvailableLanguage first = built_in;
    first.tag = normalize_language_tag(first.tag);
    first.file.clear();
    languages.push_back(std::move(first));
    const std::string root = utf8_of(folder);
    if (root.empty()) return languages;
    if (!read_language_index(root, languages, maximum_languages)) {
        std::vector<detail::theme_files::FolderEntry> entries{};
        const detail::theme_files::FileOutcome listed =
            detail::theme_files::list_folder(root, false, maximum_entries, entries);
        if (listed != detail::theme_files::FileOutcome::done) return languages;
        for (const detail::theme_files::FolderEntry& entry : entries) {
            if (languages.size() >= maximum_languages) break;
            if (entry.kind != detail::theme_files::EntryKind::file || !entry.path.ends_with(".json")) continue;
            const std::string_view stem = std::string_view(entry.path).substr(0U, entry.path.size() - 5U);
            const std::string path = detail::theme_files::join_path(root, entry.path);
            std::string bytes;
            if (detail::theme_files::read_file(path, maximum_message_pack_bytes + 3U, bytes) !=
                detail::theme_files::FileOutcome::done) {
                continue;
            }
            MessagePackReadResult read = read_message_pack(bytes, languages[0], stem, nullptr);
            if (!read || listed_tag(languages, read.language.tag)) continue;
            read.language.file = path_of(path);
            languages.push_back(std::move(read.language));
        }
    }
    std::sort(languages.begin() + 1, languages.end(), tag_before);
    return languages;
}

} // namespace gui_forms
