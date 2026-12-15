// A declared settings schema over gui_forms::Settings' preferences
// (settings_schema.hpp): the keys' declaration, typed reads and writes, and
// the one record a settings form binds.

#include "gui_forms/controls/settings_schema.hpp"

#include "gui_forms/binding/binding_provider/binding_provider.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/binding/binding_schema/binding_schema.hpp"
#include "gui_forms/binding/binding_source/binding_source.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/controls/color_value_editor.hpp"
#include "gui_forms/diagnostics/fail_fast/fail_fast.hpp"
#include "gui_forms/window/window.hpp"

#include "../../platform/stxlib_bridge.hpp"

#include <stxlib/capabilities.hpp>
#include <stxlib/error.hpp>
#include <stxlib/settings.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms {

namespace detail {

class SettingsFieldsProvider;

// What a SettingsFields and its providers share: the borrowed settings and
// declarations, the diagnostics of the open, and the providers to tell of
// a change (observed: each source owns its provider).
struct SettingsFieldsState final {
    Settings* settings{};
    std::span<const SettingDeclaration> declarations{};
    std::vector<SettingDiagnostic> diagnostics{};
    std::vector<std::weak_ptr<detail::SettingsFieldsProvider>> providers{};
};

} // namespace detail

namespace {

using State = detail::SettingsFieldsState;

// Colours are kept as #RRGGBBAA, nine bytes.
constexpr std::size_t colour_text_bytes = 9U;
constexpr std::size_t maximum_key_bytes = 64U;
constexpr stxlib::Operation schema_operation = "gf.settings_schema";

[[nodiscard]] stxlib::OperationStatus refusal(const stxlib::HostCode code) noexcept {
    const stxlib::ErrorDetail detail{.code = static_cast<stxlib::u32>(code)};
    const stxlib::ErrorRecord record = stxlib::ErrorRecord::make(stxlib::ErrorKind::invalid_argument,
                                                                 schema_operation, detail);
    return stxlib::OperationStatus::failure(record);
}

[[nodiscard]] bool lower_letter(const char c) noexcept {
    const bool result = c >= 'a' && c <= 'z';
    return result;
}

[[nodiscard]] bool digit(const char c) noexcept {
    const bool result = c >= '0' && c <= '9';
    return result;
}

// A key is a stable ID's spelling whose first byte is a letter, at most 64
// bytes, not in Settings' own namespaces.
[[nodiscard]] bool admitted_key(const std::string_view key) noexcept {
    if (key.empty() || key.size() > maximum_key_bytes || !lower_letter(key.front())) {
        return false;
    }
    if (key.starts_with("ribbon.") || key.starts_with("bookmarks.")) {
        return false;
    }
    bool run_open = false;
    char previous = '.';
    for (const char c : key) {
        if (lower_letter(c) || digit(c)) {
            run_open = true;
        } else if ((c == '-' || c == '.') && run_open) {
            run_open = false;
        } else {
            return false;
        }
        previous = c;
    }
    if (previous == '-' || previous == '.') {
        return false;
    }
    // stxlib never keeps a secret; its spelling of the compound words uses
    // '_', which a key cannot hold, so both spellings are refused here.
    const std::size_t dot = key.rfind('.');
    const std::string_view last = dot == std::string_view::npos ? key : key.substr(dot + 1U);
    const bool secret = last == "password" || last == "passphrase" || last == "secret" || last == "token" ||
                        last == "api-key" || last == "private-key";
    return !secret;
}

// A key this file made from a declaration (checked by admitted_key or by
// the store) as STXlib text.
[[nodiscard]] stxlib::TextView key_text(const std::string_view key GUI_FORMS_LIFETIMEBOUND) noexcept {
    const stxlib::OperationResult<stxlib::TextView> checked = platform::validated_text(key);
    const stxlib::TextView result = checked.succeeded() ? *checked.value() : stxlib::TextView();
    return result;
}

[[nodiscard]] bool holds_control_byte(const std::string_view text) noexcept {
    for (const char c : text) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte < 0x20U || byte == 0x7FU) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] stxlib::settings::Store& store_of(const State& state) noexcept {
    stxlib::settings::Store& result = (*state.settings).preferences();
    return result;
}

// The declaration of `key`, of `type`: a key the schema does not declare,
// or one of another type, fails fast (a defect in the program).
[[nodiscard]] std::size_t declared_index(const State& state, const std::string_view key,
                                         const SettingType type) noexcept {
    for (std::size_t index = 0U; index < state.declarations.size(); ++index) {
        const SettingDeclaration& declaration = state.declarations[index];
        if (declaration.key != key) {
            continue;
        }
        if (declaration.type != type) {
            fail_fast(schema_operation, "a setting read or written as another type");
        }
        return index;
    }
    fail_fast(schema_operation, "a setting the schema does not declare");
}

[[nodiscard]] std::size_t index_of_key(const State& state, const std::string_view key) noexcept {
    for (std::size_t index = 0U; index < state.declarations.size(); ++index) {
        if (state.declarations[index].key == key) {
            return index;
        }
    }
    fail_fast(schema_operation, "a setting the schema does not declare");
}

void notify_changed(State& state, std::size_t column);
void notify_reset(State& state);

// -- typed reads and writes, by declaration index ------------------------------

[[nodiscard]] Color colour_at(const State& state, const SettingDeclaration& declaration) noexcept {
    const stxlib::TextView kept = store_of(state).text(key_text(declaration.key));
    const stxlib::Optional<Color> parsed = ColorValueEditor::parse_value(platform::standard_text(kept));
    const Color result = parsed.present() ? *parsed.value() : declaration.colour_default;
    return result;
}

[[nodiscard]] stxlib::OperationStatus write_boolean(State& state, std::size_t index, bool value) noexcept {
    const SettingDeclaration& declaration = state.declarations[index];
    const stxlib::OperationStatus written = store_of(state).set_boolean(key_text(declaration.key), value);
    if (written.succeeded()) {
        notify_changed(state, index);
    }
    return written;
}

[[nodiscard]] stxlib::OperationStatus write_integer(State& state, std::size_t index, std::int64_t value) noexcept {
    const SettingDeclaration& declaration = state.declarations[index];
    const stxlib::OperationStatus written =
        store_of(state).set_integer(key_text(declaration.key), static_cast<stxlib::i64>(value));
    if (written.succeeded()) {
        notify_changed(state, index);
    }
    return written;
}

[[nodiscard]] stxlib::OperationStatus write_number(State& state, std::size_t index, double value) noexcept {
    const SettingDeclaration& declaration = state.declarations[index];
    const stxlib::OperationStatus written = store_of(state).set_real(key_text(declaration.key), value);
    if (written.succeeded()) {
        notify_changed(state, index);
    }
    return written;
}

// A text or a path: UTF-8, and for a path no control byte.
[[nodiscard]] stxlib::OperationStatus write_text(State& state, std::size_t index, std::string_view value) noexcept {
    const SettingDeclaration& declaration = state.declarations[index];
    if (declaration.type == SettingType::path && holds_control_byte(value)) {
        return refusal(stxlib::HostCode::invalid_value);
    }
    const stxlib::OperationResult<stxlib::TextView> checked = platform::validated_text(value);
    if (checked.failed()) {
        return refusal(stxlib::HostCode::invalid_value);
    }
    const stxlib::OperationStatus written = store_of(state).set_text(key_text(declaration.key), *checked.value());
    if (written.succeeded()) {
        notify_changed(state, index);
    }
    return written;
}

[[nodiscard]] stxlib::OperationStatus write_choice(State& state, std::size_t index, std::size_t choice) noexcept {
    const SettingDeclaration& declaration = state.declarations[index];
    if (choice >= declaration.choices.size()) {
        return refusal(stxlib::HostCode::invalid_value);
    }
    const stxlib::OperationStatus written =
        store_of(state).set_choice(key_text(declaration.key), static_cast<stxlib::usize>(choice));
    if (written.succeeded()) {
        notify_changed(state, index);
    }
    return written;
}

[[nodiscard]] stxlib::OperationStatus write_colour(State& state, std::size_t index, Color value) noexcept {
    const SettingDeclaration& declaration = state.declarations[index];
    const std::string text = ColorValueEditor::format_value(value);
    const stxlib::OperationResult<stxlib::TextView> checked = platform::validated_text(text);
    if (checked.failed()) {
        return refusal(stxlib::HostCode::invalid_value);
    }
    const stxlib::OperationStatus written = store_of(state).set_text(key_text(declaration.key), *checked.value());
    if (written.succeeded()) {
        notify_changed(state, index);
    }
    return written;
}

// -- the open's checks ----------------------------------------------------------

// The store's refusals of declared keys' values, one diagnostic each.
void collect_store_diagnostics(State& state) {
    const stxlib::View<stxlib::settings::Diagnostic> found = store_of(state).diagnostics();
    for (stxlib::usize index = 0U; index < found.count(); ++index) {
        const stxlib::settings::Diagnostic& diagnostic = found[index];
        const bool refused_value = diagnostic.issue == stxlib::settings::Issue::invalid_value ||
                                   diagnostic.issue == stxlib::settings::Issue::duplicate_key ||
                                   diagnostic.issue == stxlib::settings::Issue::too_many_items;
        if (!refused_value) {
            continue;
        }
        const std::string_view key = platform::standard_text(diagnostic.key.view());
        for (const SettingDeclaration& declaration : state.declarations) {
            if (declaration.key == key) {
                state.diagnostics.push_back(SettingDiagnostic{.key = std::string(key),
                                                              .issue = SettingIssue::invalid_value});
                break;
            }
        }
    }
}

// A kept colour or path that does not read goes back to its default: a
// change the next save writes, so the bad value leaves the file.
void check_kept_texts(State& state) {
    stxlib::settings::Store& store = store_of(state);
    for (const SettingDeclaration& declaration : state.declarations) {
        const bool colour = declaration.type == SettingType::colour;
        const bool path = declaration.type == SettingType::path;
        if (!colour && !path) {
            continue;
        }
        const stxlib::TextView key = key_text(declaration.key);
        const std::string_view kept = platform::standard_text(store.text(key));
        bool readable = true;
        if (colour) {
            readable = ColorValueEditor::parse_value(kept).present();
        } else {
            readable = !holds_control_byte(kept);
        }
        if (readable) {
            continue;
        }
        // A read-only store (a newer program's file) keeps it; the setting
        // still reads as its default.
        static_cast<void>(store.reset(key));
        const SettingIssue issue = colour ? SettingIssue::not_a_colour : SettingIssue::not_a_path;
        state.diagnostics.push_back(SettingDiagnostic{.key = std::string(declaration.key), .issue = issue});
    }
}

[[nodiscard]] BindingValueKind field_kind(const SettingType type) noexcept {
    switch (type) {
    case SettingType::boolean:
        return BindingValueKind::boolean;
    case SettingType::integer:
    case SettingType::number:
        return BindingValueKind::number;
    case SettingType::text:
    case SettingType::path:
        return BindingValueKind::text;
    case SettingType::choice:
        return BindingValueKind::signed_integer;
    case SettingType::colour:
        return BindingValueKind::color;
    default:
        break;
    }
    return BindingValueKind::null;
}

} // namespace

namespace detail {

// The one record a form binds: a field per declared key, read from and
// written to the store. Owned by its BindingSource.
class SettingsFieldsProvider final : public BindingProvider {
public:
    explicit SettingsFieldsProvider(std::shared_ptr<State> state) : state_(std::move(state)) {}

    [[nodiscard]] BindingSchema schema() const override {
        std::vector<BindingColumn> columns{};
        columns.reserve((*state_).declarations.size());
        for (const SettingDeclaration& declaration : (*state_).declarations) {
            columns.push_back(BindingColumn{.name = std::string(declaration.key),
                                            .kind = field_kind(declaration.type), .read_only = false});
        }
        BindingSchema result(std::move(columns));
        return result;
    }

    [[nodiscard]] std::size_t row_count() override { return 1U; }

    bool read_cell(std::size_t row, std::size_t column, BindingValue& value) override {
        if (row != 0U || column >= (*state_).declarations.size()) {
            return false;
        }
        const State& state = *state_;
        const SettingDeclaration& declaration = state.declarations[column];
        const stxlib::settings::Store& store = store_of(state);
        const stxlib::TextView key = key_text(declaration.key);
        switch (declaration.type) {
        case SettingType::boolean:
            value = BindingValue{store.boolean(key)};
            return true;
        case SettingType::integer:
            value = BindingValue{static_cast<double>(store.integer(key))};
            return true;
        case SettingType::number:
            value = BindingValue{store.real(key)};
            return true;
        case SettingType::text:
        case SettingType::path:
            value = BindingValue{std::string(platform::standard_text(store.text(key)))};
            return true;
        case SettingType::choice:
            value = BindingValue{static_cast<std::int64_t>(store.choice(key))};
            return true;
        case SettingType::colour:
            value = BindingValue{colour_at(state, declaration)};
            return true;
        default:
            break;
        }
        return false;
    }

    bool read_stable_id(std::size_t row, std::string& stable_id) override {
        if (row != 0U) {
            return false;
        }
        stable_id = "settings";
        return true;
    }

    BindingWriteResult write_cell(std::size_t row, std::size_t column, const BindingValue& value) override {
        if (row != 0U || column >= (*state_).declarations.size()) {
            const BindingWriteResult result{.status = BindingWriteStatus::unavailable, .reason = {}};
            return result;
        }
        const SettingDeclaration& declaration = (*state_).declarations[column];
        const stxlib::OperationStatus written = write_value(column, declaration, value);
        if (written.failed()) {
            const BindingWriteResult result{.status = BindingWriteStatus::out_of_range,
                                            .reason = "outside the setting's type or range"};
            return result;
        }
        const BindingWriteResult result{.status = BindingWriteStatus::accepted, .reason = {}};
        return result;
    }

    void attach(const BindingProviderLink& link) override { link_ = link; }

    void detach() noexcept override { link_ = BindingProviderLink(); }

    void changed(std::size_t column) const { link_.changed(0U, column); }

    void reset() const { link_.reset(); }

private:
    [[nodiscard]] stxlib::OperationStatus write_value(std::size_t column, const SettingDeclaration& declaration,
                                                      const BindingValue& value) {
        State& state = *state_;
        switch (declaration.type) {
        case SettingType::boolean: {
            const bool* flag = std::get_if<bool>(&value);
            if (flag == nullptr) {
                break;
            }
            const stxlib::OperationStatus written = write_boolean(state, column, *flag);
            return written;
        }
        case SettingType::integer: {
            const double* number = std::get_if<double>(&value);
            const bool whole = number != nullptr && std::isfinite(*number) && std::floor(*number) == *number &&
                               *number >= static_cast<double>(declaration.integer_minimum) &&
                               *number <= static_cast<double>(declaration.integer_maximum);
            if (!whole) {
                break;
            }
            const stxlib::OperationStatus written = write_integer(state, column, static_cast<std::int64_t>(*number));
            return written;
        }
        case SettingType::number: {
            const double* number = std::get_if<double>(&value);
            if (number == nullptr) {
                break;
            }
            const stxlib::OperationStatus written = write_number(state, column, *number);
            return written;
        }
        case SettingType::text:
        case SettingType::path: {
            const std::string* text = std::get_if<std::string>(&value);
            if (text == nullptr) {
                break;
            }
            const stxlib::OperationStatus written = write_text(state, column, *text);
            return written;
        }
        case SettingType::choice: {
            const std::int64_t* index = std::get_if<std::int64_t>(&value);
            if (index == nullptr || *index < 0) {
                break;
            }
            const stxlib::OperationStatus written = write_choice(state, column, static_cast<std::size_t>(*index));
            return written;
        }
        case SettingType::colour: {
            const Color* colour = std::get_if<Color>(&value);
            if (colour == nullptr) {
                break;
            }
            const stxlib::OperationStatus written = write_colour(state, column, *colour);
            return written;
        }
        default:
            break;
        }
        return refusal(stxlib::HostCode::invalid_value);
    }

    std::shared_ptr<State> state_;
    BindingProviderLink link_{};
};

} // namespace detail

namespace {

// Tells every live provider; a provider whose source let it go is dropped.
void notify_changed(State& state, const std::size_t column) {
    std::vector<std::weak_ptr<detail::SettingsFieldsProvider>> live{};
    live.reserve(state.providers.size());
    for (const std::weak_ptr<detail::SettingsFieldsProvider>& observed : state.providers) {
        const std::shared_ptr<detail::SettingsFieldsProvider> provider = observed.lock();
        if (!provider) {
            continue;
        }
        (*provider).changed(column);
        live.push_back(observed);
    }
    state.providers = std::move(live);
}

void notify_reset(State& state) {
    for (const std::weak_ptr<detail::SettingsFieldsProvider>& observed : state.providers) {
        const std::shared_ptr<detail::SettingsFieldsProvider> provider = observed.lock();
        if (provider) {
            (*provider).reset();
        }
    }
}

} // namespace

// -- declaration --------------------------------------------------------------

stxlib::OperationStatus declare_settings(SettingsPlan& plan, const std::span<const SettingDeclaration> declarations) {
    for (const SettingDeclaration& declaration : declarations) {
        if (!admitted_key(declaration.key)) {
            return refusal(stxlib::HostCode::invalid_name);
        }
    }
    stxlib::settings::Schema& schema = plan.preferences();
    for (const SettingDeclaration& declaration : declarations) {
        const stxlib::TextView key = key_text(declaration.key);
        stxlib::OperationStatus added = stxlib::OperationStatus::success();
        switch (declaration.type) {
        case SettingType::boolean:
            added = schema.add_boolean(key, declaration.boolean_default);
            break;
        case SettingType::integer:
            added = schema.add_integer(key, static_cast<stxlib::i64>(declaration.integer_minimum),
                                       static_cast<stxlib::i64>(declaration.integer_maximum),
                                       static_cast<stxlib::i64>(declaration.integer_default));
            break;
        case SettingType::number:
            added = schema.add_real(key, declaration.number_minimum, declaration.number_maximum,
                                    declaration.number_default);
            break;
        case SettingType::text:
        case SettingType::path: {
            const stxlib::OperationResult<stxlib::TextView> fallback =
                platform::validated_text(declaration.text_default);
            if (fallback.failed()) {
                return refusal(stxlib::HostCode::invalid_value);
            }
            added = schema.add_text(key, static_cast<stxlib::usize>(declaration.maximum_bytes), *fallback.value());
            break;
        }
        case SettingType::choice: {
            std::vector<stxlib::TextView> names{};
            names.reserve(declaration.choices.size());
            for (const SettingChoice& choice : declaration.choices) {
                names.push_back(key_text(choice.name));
            }
            const std::span<const stxlib::TextView> listed(names);
            added = schema.add_choice(key, platform::stxlib_view(listed),
                                      static_cast<stxlib::usize>(declaration.choice_default));
            break;
        }
        case SettingType::colour: {
            const std::string fallback = ColorValueEditor::format_value(declaration.colour_default);
            const stxlib::OperationResult<stxlib::TextView> checked = platform::validated_text(fallback);
            if (checked.failed()) {
                return refusal(stxlib::HostCode::invalid_value);
            }
            added = schema.add_text(key, static_cast<stxlib::usize>(colour_text_bytes), *checked.value());
            break;
        }
        default:
            added = refusal(stxlib::HostCode::invalid_value);
            break;
        }
        if (added.failed()) {
            return added;
        }
    }
    return stxlib::OperationStatus::success();
}

// -- SettingsFields --------------------------------------------------------------

SettingsFields::SettingsFields(Settings& settings, const std::span<const SettingDeclaration> declarations)
    : state_(std::make_shared<State>()) {
    State& state = *state_;
    state.settings = &settings;
    state.declarations = declarations;
    collect_store_diagnostics(state);
    check_kept_texts(state);
}

SettingsFields::SettingsFields(SettingsFields&&) noexcept = default;
SettingsFields& SettingsFields::operator=(SettingsFields&&) noexcept = default;
SettingsFields::~SettingsFields() = default;

std::span<const SettingDeclaration> SettingsFields::declarations() const noexcept {
    return (*state_).declarations;
}

bool SettingsFields::boolean(const std::string_view key) const {
    const State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::boolean);
    const bool result = store_of(state).boolean(key_text(state.declarations[index].key));
    return result;
}

std::int64_t SettingsFields::integer(const std::string_view key) const {
    const State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::integer);
    const stxlib::TextView declared = key_text(state.declarations[index].key);
    const std::int64_t result = static_cast<std::int64_t>(store_of(state).integer(declared));
    return result;
}

double SettingsFields::number(const std::string_view key) const {
    const State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::number);
    const double result = store_of(state).real(key_text(state.declarations[index].key));
    return result;
}

std::string_view SettingsFields::text(const std::string_view key) const& {
    const State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::text);
    const stxlib::TextView declared = key_text(state.declarations[index].key);
    const std::string_view result = platform::standard_text(store_of(state).text(declared));
    return result;
}

std::size_t SettingsFields::choice(const std::string_view key) const {
    const State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::choice);
    const stxlib::TextView declared = key_text(state.declarations[index].key);
    const std::size_t result = static_cast<std::size_t>(store_of(state).choice(declared));
    return result;
}

Color SettingsFields::colour(const std::string_view key) const {
    const State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::colour);
    const Color result = colour_at(state, state.declarations[index]);
    return result;
}

std::string_view SettingsFields::path(const std::string_view key) const& {
    const State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::path);
    const stxlib::TextView declared = key_text(state.declarations[index].key);
    const std::string_view result = platform::standard_text(store_of(state).text(declared));
    return result;
}

stxlib::OperationStatus SettingsFields::set_boolean(const std::string_view key, const bool value) {
    State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::boolean);
    const stxlib::OperationStatus result = write_boolean(state, index, value);
    return result;
}

stxlib::OperationStatus SettingsFields::set_integer(const std::string_view key, const std::int64_t value) {
    State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::integer);
    const stxlib::OperationStatus result = write_integer(state, index, value);
    return result;
}

stxlib::OperationStatus SettingsFields::set_number(const std::string_view key, const double value) {
    State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::number);
    const stxlib::OperationStatus result = write_number(state, index, value);
    return result;
}

stxlib::OperationStatus SettingsFields::set_text(const std::string_view key, const std::string_view value) {
    State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::text);
    const stxlib::OperationStatus result = write_text(state, index, value);
    return result;
}

stxlib::OperationStatus SettingsFields::set_choice(const std::string_view key, const std::size_t index) {
    State& state = *state_;
    const std::size_t declared = declared_index(state, key, SettingType::choice);
    const stxlib::OperationStatus result = write_choice(state, declared, index);
    return result;
}

stxlib::OperationStatus SettingsFields::set_colour(const std::string_view key, const Color value) {
    State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::colour);
    const stxlib::OperationStatus result = write_colour(state, index, value);
    return result;
}

stxlib::OperationStatus SettingsFields::set_path(const std::string_view key, const std::string_view value) {
    State& state = *state_;
    const std::size_t index = declared_index(state, key, SettingType::path);
    const stxlib::OperationStatus result = write_text(state, index, value);
    return result;
}

stxlib::OperationStatus SettingsFields::reset(const std::string_view key) {
    State& state = *state_;
    const std::size_t index = index_of_key(state, key);
    const stxlib::OperationStatus result = store_of(state).reset(key_text(state.declarations[index].key));
    if (result.succeeded()) {
        notify_changed(state, index);
    }
    return result;
}

std::shared_ptr<BindingSource> SettingsFields::make_binding_source(Window& window) {
    const std::shared_ptr<detail::SettingsFieldsProvider> provider =
        gui_forms::detail::make_library_shared<detail::SettingsFieldsProvider>(state_);
    const std::shared_ptr<BindingSource> source = gui_forms::detail::make_library_shared<BindingSource>(window);
    // Observed before the source takes it, so no change is missed.
    (*state_).providers.push_back(provider);
    (*source).set_provider(provider);
    static_cast<void>((*source).move_first());
    return source;
}

void SettingsFields::refresh() {
    notify_reset(*state_);
}

std::span<const SettingDiagnostic> SettingsFields::diagnostics() const& noexcept {
    const std::span<const SettingDiagnostic> result((*state_).diagnostics);
    return result;
}

} // namespace gui_forms
