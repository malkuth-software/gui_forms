#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/text/messages/messages.hpp"

#include "gui_forms/text/locale_file/locale_file.hpp"

#include "../../xml/xml_document/xml_document.hpp"
#include "../../resources/user_themes/theme_files.hpp"
#include "../../failure/proven_calls.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <optional>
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
    while (index < text.size() && placeholder_character(text[index])) {
        ++index;
    }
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
        // Text that is not UTF-8 or holds NUL (invalid_text) is refused as a
        // control character; the help field's check makes no other refusal.
        return MessageRefusal::control_character;
    }
}

// The refusal of one term's text, or none: its own faults (control
// characters, bidirectional controls, length) and, when `message` is not
// null, its placeholders against the message's.
bool refuse_text(std::string_view translation, const std::string_view* message, MessageRefusal& reason) {
    if (translation.empty()) {
        reason = MessageRefusal::empty_text;
        return true;
    }
    if (message != nullptr && !same_message_placeholders(*message, translation)) {
        reason = MessageRefusal::placeholder_mismatch;
        return true;
    }
    LocaleLimits limits{};
    limits.maximum_field_bytes[static_cast<std::size_t>(LocaleField::help)] = maximum_message_bytes;
    const stxlib::Optional<LocaleRefusal> refusal = check_locale_value(LocaleField::help, translation, limits);
    const LocaleRefusal* const refused = refusal.value();
    if (refused == nullptr) {
        return false;
    }
    reason = message_refusal_of(*refused);
    return true;
}

// The argument named `name`, or null.
const MessageArgument* argument_named(std::span<const MessageArgument> arguments, std::string_view name) noexcept {
    for (const MessageArgument& argument : arguments) {
        if (argument.name == name) {
            return &argument;
        }
    }
    return nullptr;
}

bool listed_tag(const std::vector<AvailableLanguage>& languages, std::string_view tag) noexcept {
    for (const AvailableLanguage& language : languages) {
        if (language.tag == tag) {
            return true;
        }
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
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(
            stderr, "gui-forms-messages: %s: %.*s %.*s; built-in text shown\n", language.tag.c_str(),
            static_cast<std::int32_t>(std::min<std::size_t>(rejection.name.size(), maximum_message_name_bytes)),
            rejection.name.data(),
            static_cast<std::int32_t>(std::min<std::size_t>(reason.size(), maximum_message_name_bytes)),
            reason.data()));
    }
    if (rejections.size() > shown) {
        static_cast<void>(std::fprintf(stderr, "gui-forms-messages: %s: %zu more terms refused; built-in text shown\n",
                                       language.tag.c_str(), rejections.size() - shown));
    }
}

// The XML reader's bounds for a pack: the locale file's, with room for a
// term somewhat past maximum_message_bytes, so that one long term is refused
// on its own (too_long) rather than the file.
XmlLimits message_pack_xml_limits() noexcept {
    XmlLimits limits = locale_xml_limits();
    limits.maximum_input_bytes = maximum_message_pack_bytes;
    limits.maximum_value_bytes = 2U * maximum_message_bytes;
    return limits;
}

// Reads the pack's identity from `<locale>`'s attributes into `language`, or
// the error.
MessagePackError read_identity(const stxlib::xml::Document& document, stxlib::xml::NodeRef root,
                               std::string_view built_in_tag, AvailableLanguage& language) {
    const std::optional<std::string_view> tag = detail::xml_find_attribute(document, root, "xml:lang");
    const std::optional<std::string_view> name = detail::xml_find_attribute(document, root, "name");
    const std::optional<std::string_view> direction = detail::xml_find_attribute(document, root, "direction");
    if (!tag.has_value() || !name.has_value()) {
        return MessagePackError::missing_identity;
    }
    language.tag = normalize_language_tag(*tag);
    if (language.tag.empty() || language.tag == built_in_tag) {
        return MessagePackError::invalid_language;
    }
    if ((*name).empty() || (*name).size() > maximum_language_name_bytes) {
        return MessagePackError::invalid_name;
    }
    language.name = std::string(*name);
    language.direction = HostTextDirection::left_to_right;
    if (direction.has_value()) {
        if (*direction == "rtl") {
            language.direction = HostTextDirection::right_to_left;
        } else if (*direction != "ltr") {
            return MessagePackError::invalid_direction;
        }
    }
    return MessagePackError::none;
}

// One term as read, before its text is judged.
struct ReadTerm final {
    std::string name{};
    std::string text{};
};

bool term_before(const ReadTerm& left, const ReadTerm& right) {
    return left.name < right.name;
}

// The declared message named `name`, or null.
const Message* declared_named(const std::vector<Message>& declared, std::string_view name) noexcept {
    for (const Message& message : declared) {
        if (message.name.value() == name) {
            return &message;
        }
    }
    return nullptr;
}
const Message* declared_named(const std::vector<Message>&& declared, std::string_view name) = delete;

// Reads one pack: its identity, the terms it gives (into `accepted` when not
// null, sorted by name) and the terms refused one by one. A term of a
// message in `declared` is checked against its placeholders here. Nothing is
// logged here (discover_message_packs reads every pack of a folder).
MessagePackReadResult read_message_pack(std::string_view utf8, const AvailableLanguage& built_in,
                                        std::string_view expected_language, const std::vector<Message>& declared,
                                        std::vector<ReadTerm>* accepted) {
    MessagePackReadResult result{};
    result.language = built_in;
    // A byte order mark is allowed in a pack (editors write one).
    if (utf8.starts_with("\xEF\xBB\xBF")) {
        utf8.remove_prefix(3U);
    }
    if (utf8.size() > maximum_message_pack_bytes) {
        result.error = MessagePackError::too_large;
        return result;
    }
    // Held on the locale reader's storage (high integrity) until this
    // function returns: every value kept is copied out first.
    detail::XmlHeldDocument held{};
    const detail::XmlDocumentRead read =
        detail::read_xml_document(detail::XmlReader::locale, utf8, message_pack_xml_limits(), held);
    if (!read.succeeded()) {
        result.error = MessagePackError::xml;
        result.xml_error = detail::public_xml_error(read);
        result.position = read.position;
        return result;
    }
    const stxlib::xml::Document& document = held.document();
    const stxlib::xml::NodeRef root = document.root();
    if (detail::xml_name(document, root) != "locale") {
        result.error = MessagePackError::wrong_root;
        return result;
    }
    AvailableLanguage language{};
    const MessagePackError identity = read_identity(document, root, built_in.tag, language);
    if (identity != MessagePackError::none) {
        result.error = identity;
        return result;
    }
    if (!expected_language.empty() && normalize_language_tag(expected_language) != language.tag) {
        result.error = MessagePackError::language_mismatch;
        return result;
    }
    std::vector<ReadTerm> terms{};
    std::vector<MessageRejection> rejections{};
    std::size_t count = 0U;
    for (std::optional<stxlib::xml::NodeRef> section = detail::xml_first_element(document, root); section.has_value();
         section = detail::xml_next_element(document, *section)) {
        if (detail::xml_name(document, *section) != "terms") {
            continue;
        }
        for (std::optional<stxlib::xml::NodeRef> term = detail::xml_first_element(document, *section);
             term.has_value(); term = detail::xml_next_element(document, *term)) {
            if (detail::xml_name(document, *term) != "term") {
                continue;
            }
            ++count;
            if (count > maximum_message_pack_entries) {
                result.error = MessagePackError::too_many_entries;
                return result;
            }
            const std::optional<std::string_view> name = detail::xml_find_attribute(document, *term, "name");
            const std::optional<std::string_view> form = detail::xml_find_attribute(document, *term, "form");
            const std::string written = name.has_value() ? std::string(*name) : std::string();
            if (!name.has_value() || !valid_message_name(*name)) {
                rejections.push_back(MessageRejection{written, MessageRefusal::invalid_name});
                continue;
            }
            const bool long_form = !form.has_value() || *form == "long";
            if (!long_form || detail::xml_has_element_children(document, *term)) {
                rejections.push_back(MessageRejection{written, MessageRefusal::unsupported_form});
                continue;
            }
            terms.push_back(ReadTerm{written, std::string(detail::xml_element_text(document, *term))});
        }
    }
    // Sorted with document order kept among equal names: a repeated name
    // refuses the file (the translation design: "repeated name+form rejects
    // the file").
    std::stable_sort(terms.begin(), terms.end(), term_before);
    for (std::size_t index = 1U; index < terms.size(); ++index) {
        if (terms[index].name == terms[index - 1U].name) {
            result.error = MessagePackError::duplicate_term;
            return result;
        }
    }
    std::vector<ReadTerm> kept{};
    kept.reserve(terms.size());
    for (ReadTerm& term : terms) {
        const Message* const message = declared_named(declared, term.name);
        const std::string_view* const built_in_text = message == nullptr ? nullptr : &(*message).text;
        MessageRefusal reason{};
        if (refuse_text(term.text, built_in_text, reason)) {
            rejections.push_back(MessageRejection{term.name, reason});
            continue;
        }
        kept.push_back(std::move(term));
    }
    if (accepted != nullptr) {
        *accepted = std::move(kept);
    }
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
    if (outcome != detail::theme_files::FileOutcome::done) {
        return false;
    }
    // A copy: the list grows below, and a view of its first tag would dangle.
    const std::string built_in = languages.empty() ? std::string{} : languages[0].tag;
    std::size_t start = 0U;
    while (start < text.size() && languages.size() < maximum) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        const std::string_view line = std::string_view(text).substr(start, end - start);
        start = end + 1U;
        const std::size_t first = line.find('\t');
        const std::size_t second = first == std::string_view::npos ? std::string_view::npos : line.find('\t', first + 1U);
        if (second == std::string_view::npos) {
            continue;
        }
        AvailableLanguage language{};
        language.tag = normalize_language_tag(line.substr(0U, first));
        language.name = std::string(line.substr(first + 1U, second - first - 1U));
        std::string_view direction = line.substr(second + 1U);
        if (!direction.empty() && direction.back() == '\r') {
            direction.remove_suffix(1U);
        }
        const bool known_direction = direction == "ltr" || direction == "rtl";
        const bool listed = listed_tag(languages, language.tag);
        if (language.tag.empty() || language.tag == built_in || listed || language.name.empty() ||
            language.name.size() > maximum_language_name_bytes || !known_direction) {
            continue;
        }
        language.direction = direction == "rtl" ? HostTextDirection::right_to_left : HostTextDirection::left_to_right;
        language.file = path_of(detail::theme_files::join_path(folder, message_pack_file_name(language.tag)));
        languages.push_back(std::move(language));
    }
    return true;
}

bool tag_before(const AvailableLanguage& left, const AvailableLanguage& right) {
    return left.tag < right.tag;
}

std::string_view primary_of(std::string_view tag GUI_FORMS_LIFETIMEBOUND) noexcept {
    return text_slice(tag, 0U, tag.find('-'));
}

constexpr std::string_view pack_prefix = "locales-";
constexpr std::string_view pack_suffix = ".xml";

} // namespace

namespace detail {
void message_name_literal_is_not_lowercase_dash_words() noexcept {}
} // namespace detail

MessageName MessageName::from_text(std::string_view name) {
    if (!valid_message_name(name)) {
        throw std::invalid_argument("MessageName: not a message name");
    }
    const MessageName checked(Checked{}, name);
    return checked;
}

std::vector<std::string> message_placeholders(std::string_view text) {
    std::vector<std::string> names;
    for (std::size_t open = text.find('{'); open != std::string_view::npos; open = text.find('{', open + 1U)) {
        const std::size_t length = placeholder_length(text, open);
        if (length != 0U) {
            names.emplace_back(text.substr(open + 1U, length));
        }
    }
    return names;
}

namespace {

// How many placeholders named `name` `text` holds.
std::size_t placeholder_count(std::string_view text, std::string_view name) noexcept {
    std::size_t count = 0U;
    for (std::size_t open = text.find('{'); open != std::string_view::npos; open = text.find('{', open + 1U)) {
        const std::size_t length = placeholder_length(text, open);
        if (length != 0U && text_slice(text, open + 1U, length) == name) {
            ++count;
        }
    }
    return count;
}

// Whether every placeholder of `from` occurs in `to` as often as in `from`.
bool placeholders_within(std::string_view from, std::string_view to) noexcept {
    for (std::size_t open = from.find('{'); open != std::string_view::npos; open = from.find('{', open + 1U)) {
        const std::size_t length = placeholder_length(from, open);
        if (length == 0U) {
            continue;
        }
        const std::string_view name = text_slice(from, open + 1U, length);
        if (placeholder_count(from, name) != placeholder_count(to, name)) {
            return false;
        }
    }
    return true;
}

} // namespace

bool same_message_placeholders(std::string_view message, std::string_view translation) noexcept {
    return placeholders_within(message, translation) && placeholders_within(translation, message);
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
    case MessagePackError::xml:
        return "xml";
    case MessagePackError::wrong_root:
        return "wrong_root";
    case MessagePackError::missing_identity:
        return "missing_identity";
    case MessagePackError::invalid_language:
        return "invalid_language";
    case MessagePackError::invalid_name:
        return "invalid_name";
    case MessagePackError::invalid_direction:
        return "invalid_direction";
    case MessagePackError::too_many_entries:
        return "too_many_entries";
    case MessagePackError::duplicate_term:
        return "duplicate_term";
    case MessagePackError::language_mismatch:
        return "language_mismatch";
    }
    return {};
}

std::string_view message_refusal_name(MessageRefusal refusal) noexcept {
    switch (refusal) {
    case MessageRefusal::invalid_name:
        return "invalid_name";
    case MessageRefusal::empty_text:
        return "empty_text";
    case MessageRefusal::unsupported_form:
        return "unsupported_form";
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

std::string message_pack_file_name(std::string_view tag) {
    std::string name;
    name.reserve(pack_prefix.size() + tag.size() + pack_suffix.size());
    name.append(pack_prefix).append(tag).append(pack_suffix);
    return name;
}

// --- MessageCatalog ------------------------------------------------------------

MessageCatalog::MessageCatalog(AvailableLanguage built_in) : built_in_(std::move(built_in)) {
    built_in_.tag = normalize_language_tag(built_in_.tag);
    if (built_in_.tag.empty()) {
        throw std::invalid_argument("MessageCatalog: the built-in language is not a tag");
    }
    built_in_.file.clear();
}

MessageCatalog::~MessageCatalog() = default;
MessageCatalog::MessageCatalog(MessageCatalog&& other) noexcept = default;
MessageCatalog& MessageCatalog::operator=(MessageCatalog&& other) noexcept = default;

namespace {

// Orders declared messages (indexes into the declaration) by built-in text.
struct DeclaredTextOrder final {
    const std::vector<Message>* declared{};
    bool operator()(std::size_t left, std::size_t right) const noexcept {
        return (*declared)[left].text < (*declared)[right].text;
    }
};

} // namespace

void MessageCatalog::declare(std::span<const Message> messages) {
    std::vector<Message> declared(messages.begin(), messages.end());
    std::vector<std::size_t> by_text(declared.size());
    for (std::size_t index = 0U; index < by_text.size(); ++index) {
        by_text[index] = index;
    }
    std::stable_sort(by_text.begin(), by_text.end(), DeclaredTextOrder{&declared});
    declared_ = std::move(declared);
    by_text_ = std::move(by_text);
}

MessagePackReadResult MessageCatalog::load(std::string_view utf8, std::string_view expected_language) {
    clear();
    std::vector<ReadTerm> accepted{};
    MessagePackReadResult result = read_message_pack(utf8, built_in_, expected_language, declared_, &accepted);
    if (!result) {
        return result;
    }
    std::vector<Entry> entries{};
    entries.reserve(accepted.size());
    for (ReadTerm& term : accepted) {
        entries.push_back(Entry{std::move(term.name), std::move(term.text)});
    }
    std::unique_ptr<std::atomic<bool>[]> logged = std::make_unique<std::atomic<bool>[]>(entries.size());
    entries_ = std::move(entries);
    logged_ = std::move(logged);
    pack_ = result.language;
    translated_ = true;
    if (!result.rejections.empty()) {
        log_rejections(pack_, result.rejections);
    }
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
    logged_.reset();
    pack_ = AvailableLanguage{};
    translated_ = false;
}

const MessageCatalog::Entry* MessageCatalog::find(std::string_view name) const noexcept {
    std::size_t low = 0U;
    std::size_t high = entries_.size();
    while (low < high) {
        const std::size_t middle = low + (high - low) / 2U;
        if (entries_[middle].name < name) {
            low = middle + 1U;
        } else {
            high = middle;
        }
    }
    const bool found = low < entries_.size() && entries_[low].name == name;
    return found ? &entries_[low] : nullptr;
}

std::string_view MessageCatalog::text(const Message& message) const& noexcept {
    const Entry* const entry = find(message.name.value());
    if (entry == nullptr) {
        return message.text;
    }
    const std::string_view translation = (*entry).text;
    // A message the program did not declare meets its translation here
    // first: a placeholder mismatch shows the built-in text, logged once.
    if (same_message_placeholders(message.text, translation)) {
        return translation;
    }
    const std::size_t index = static_cast<std::size_t>(entry - entries_.data());
    if (!logged_[index].exchange(true)) {
        const std::string_view name = message.name.value();
        const std::size_t shown_name = std::min<std::size_t>(name.size(), maximum_message_name_bytes);
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr,
                                       "gui-forms-messages: %s: %.*s placeholder_mismatch; built-in text shown\n",
                                       pack_.tag.c_str(), static_cast<std::int32_t>(shown_name), name.data()));
    }
    return message.text;
}

std::string_view MessageCatalog::text_for(std::string_view built_in_text) const& noexcept {
    std::size_t low = 0U;
    std::size_t high = by_text_.size();
    while (low < high) {
        const std::size_t middle = low + (high - low) / 2U;
        if (declared_[by_text_[middle]].text < built_in_text) {
            low = middle + 1U;
        } else {
            high = middle;
        }
    }
    if (low >= by_text_.size() || declared_[by_text_[low]].text != built_in_text) {
        return built_in_text;
    }
    const Message& message = declared_[by_text_[low]];
    for (std::size_t next = low + 1U; next < by_text_.size() && declared_[by_text_[next]].text == built_in_text;
         ++next) {
        // Declared under two names: which translation is meant is unknown.
        if (!(declared_[by_text_[next]].name == message.name)) {
            return built_in_text;
        }
    }
    return text(message);
}

std::string MessageCatalog::format(const Message& message, std::span<const MessageArgument> arguments) const {
    const std::string formatted = format_message(text(message), arguments);
    return formatted;
}

const AvailableLanguage& MessageCatalog::language() const& noexcept {
    const AvailableLanguage& shown = translated_ ? pack_ : built_in_;
    return shown;
}

XmlWriteResult write_message_pack(const AvailableLanguage& language, std::span<const Message> messages) {
    detail::XmlHeldWriter held(detail::XmlWriterKind::locale, XmlWriteOptions{}, locale_xml_limits());
    stxlib::xml::Writer& writer = held.writer();
    detail::xml_start(writer, "locale");
    detail::xml_attribute(writer, "xml:lang", language.tag);
    detail::xml_attribute(writer, "name", language.name);
    if (language.direction == HostTextDirection::right_to_left) {
        detail::xml_attribute(writer, "direction", "rtl");
    }
    detail::xml_start(writer, "terms");
    for (const Message& message : messages) {
        detail::xml_start(writer, "term");
        detail::xml_attribute(writer, "name", message.name.value());
        if (!message.text.empty()) {
            detail::xml_text(writer, message.text);
        }
        writer.end_element();
    }
    writer.end_element();
    writer.end_element();
    XmlWriteResult result{};
    const detail::XmlDocumentRead finished = held.finish();
    if (!finished.succeeded()) {
        result.error = detail::public_xml_error(finished);
        return result;
    }
    result.text = std::string(held.output());
    return result;
}

// --- Choosing a language --------------------------------------------------------

std::string match_language(std::span<const std::string> preferences, std::span<const AvailableLanguage> available,
                           std::string_view built_in_language) {
    const std::string built_in = normalize_language_tag(built_in_language);
    const std::string built_in_script = language_tag_script(built_in);
    for (const std::string& preference : preferences) {
        const std::string tag = normalize_language_tag(preference);
        if (tag.empty()) {
            continue;
        }
        if (tag == built_in) {
            return built_in;
        }
        for (const AvailableLanguage& language : available) {
            if (language.tag == tag) {
                return language.tag;
            }
        }
        const std::string_view primary = primary_of(tag);
        const std::string script = language_tag_script(tag);
        if (primary == primary_of(built_in) && !scripts_differ(script, built_in_script)) {
            return built_in;
        }
        for (const AvailableLanguage& language : available) {
            if (primary_of(language.tag) != primary) {
                continue;
            }
            const std::string other = language_tag_script(language.tag);
            if (!script.empty() && other == script) {
                return language.tag;
            }
        }
        for (const AvailableLanguage& language : available) {
            if (primary_of(language.tag) != primary) {
                continue;
            }
            if (!scripts_differ(script, language_tag_script(language.tag))) {
                return language.tag;
            }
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
    if (root.empty()) {
        return languages;
    }
    if (!read_language_index(root, languages, maximum_languages)) {
        std::vector<detail::theme_files::FolderEntry> entries{};
        const detail::theme_files::FileOutcome listed =
            detail::theme_files::list_folder(root, false, maximum_entries, entries);
        if (listed != detail::theme_files::FileOutcome::done) {
            return languages;
        }
        const std::vector<Message> no_declarations{};
        for (const detail::theme_files::FolderEntry& entry : entries) {
            if (languages.size() >= maximum_languages) {
                break;
            }
            const std::string_view file = entry.path;
            if (entry.kind != detail::theme_files::EntryKind::file || !file.starts_with(pack_prefix) ||
                !file.ends_with(pack_suffix) || file.size() <= pack_prefix.size() + pack_suffix.size()) {
                continue;
            }
            const std::string_view tag =
                file.substr(pack_prefix.size(), file.size() - pack_prefix.size() - pack_suffix.size());
            // The built-in language's own file is its source pack, the
            // template a translator starts from; the language is listed.
            if (normalize_language_tag(tag) == languages[0].tag) {
                continue;
            }
            const std::string path = detail::theme_files::join_path(root, entry.path);
            std::string bytes;
            if (detail::theme_files::read_file(path, maximum_message_pack_bytes + 3U, bytes) !=
                detail::theme_files::FileOutcome::done) {
                continue;
            }
            MessagePackReadResult read = read_message_pack(bytes, languages[0], tag, no_declarations, nullptr);
            if (!read || listed_tag(languages, read.language.tag)) {
                continue;
            }
            read.language.file = path_of(path);
            languages.push_back(std::move(read.language));
        }
    }
    std::sort(languages.begin() + 1, languages.end(), tag_before);
    return languages;
}

} // namespace gui_forms
