#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/settings.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <stxlib/result.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

class BindingSource;
class Window;

namespace detail {
struct SettingsFieldsState;
} // namespace detail

// A declared settings schema (KDE's KConfigXT, Qt's QSettings with a
// schema): a program's own preferences declared in a `.settings` document,
// which the form compiler turns into a typed class and a settings form
// (docs/user/settings-schema.md; gui_forms_add_settings in CMake). The
// declarations below are what the generated class holds; a program may
// also write them by hand.
//
// Each setting is kept in the preferences file of gui_forms::Settings
// (settings.hpp, over stxlib::settings), as one line of text or none.
// Defaults are not stored: a setting set to its default (or reset) has no
// line, so a later default reaches it. Opening checks every stored value
// against the current declarations, whatever the preferences version: a
// value whose key and type still match and which still reads (its range,
// its choices, its bound) is kept; a value of a setting whose type changed,
// or which no longer reads, is dropped with one diagnostic, as is a setting
// the earlier declarations named and these do not. Keys a newer schema added
// read as their defaults. Raising the version (SettingsPlan::create) never
// loses the values that still read: declare_settings adds a step from every
// older version that keeps the file's entries.
//
// A form binds a control to a setting by its key, with no handler code:
// the key is the field of one record a SettingsFields serves
// (`<bind property="checked" to="settings" field="editor.auto-save"/>`).
//
// Threads: the UI thread, as Settings.

// What a setting holds, and how it is kept and edited.
enum class SettingType : std::uint8_t {
    boolean = 0, // kept as a boolean; a CheckBox's checked
    integer = 1, // a signed integer within its range; a NumericUpDown's value
    number = 2,  // a finite number within its range; a NumericUpDown's value
    text = 3,    // UTF-8 of at most maximum_bytes; a TextBox's text
    choice = 4,  // one of its choices, kept by name; a ComboBox's selected_index
    colour = 5,  // kept as "#RRGGBBAA" text; a ColorValueEditor's value
    path = 6,    // UTF-8 of at most maximum_bytes, no control bytes; a TextBox's text
};

// One choice of a choice setting: the name kept in the file (a key's
// spelling) and the text the form shows.
struct GUI_FORMS_API SettingChoice final {
    std::string_view name{};
    std::string_view label{};
};

// The bounds a settings schema reader admits.
inline constexpr std::size_t setting_text_default_bytes = 1024U;
inline constexpr std::size_t setting_path_default_bytes = 4096U;
// An integer setting is edited as a number, so its range is held to the
// integers a double represents exactly.
inline constexpr std::int64_t setting_integer_limit = std::int64_t{1} << 53U;

// One setting. The texts and the choices are borrowed: static storage in a
// generated class. Only the fields of the setting's type are read.
struct GUI_FORMS_API SettingDeclaration final {
    // Dotted segments of lowercase letters and digits joined by '-', the
    // first beginning with a letter, at most 64 bytes: a stable ID's
    // spelling (`editor.tab-width`). Not under "ribbon." or "bookmarks."
    // (Settings' own), and no last segment naming a secret (stxlib).
    std::string_view key{};
    SettingType type{SettingType::boolean};
    // The caption the settings form shows in the setting's pair lead (with
    // its mnemonic, `_Tab width`), and the field's description.
    std::string_view label{};
    std::string_view description{};
    bool boolean_default{};
    std::int64_t integer_minimum{};
    std::int64_t integer_maximum{};
    std::int64_t integer_default{};
    double number_minimum{};
    double number_maximum{};
    double number_default{};
    // The places a number's editor shows, at most 12.
    std::uint32_t decimal_places{2U};
    // A text or path's default and its bound in bytes.
    std::string_view text_default{};
    std::size_t maximum_bytes{setting_text_default_bytes};
    std::span<const SettingChoice> choices{};
    std::size_t choice_default{};
    Color colour_default{};
};

// Declares `declarations` among `plan`'s preferences
// (SettingsPlan::preferences), before Settings::open, once per plan: each
// key as a list of at most one text (the stored value, or none for the
// default), and "gui-forms.setting-types", the declared types a later
// schema compares with. These keys are SettingsFields' own: read and write
// them through it, not through Settings::preferences(). Adds a migration
// step that keeps every entry from each version below the plan's, except a
// version whose step the program added first (add_migration before this
// call). Fails with invalid_argument before anything is added:
// invalid_name for a key that is not a stable ID's spelling, is repeated,
// names a secret or lies under "ribbon.", "bookmarks." or "gui-forms.";
// invalid_value for a default outside its range or bound, an integer range
// past setting_integer_limit, or a choice list that is empty or repeats a
// name. Then fails as the schema's add_text_list fails.
[[nodiscard]] GUI_FORMS_API stxlib::OperationStatus declare_settings(SettingsPlan& plan,
                                                                     std::span<const SettingDeclaration> declarations);

// Why a kept value of a declared setting was not used.
enum class SettingIssue : std::uint8_t {
    // The store refused it: outside its type or range, a name that is no
    // choice, a repeated key (stxlib::settings::Issue).
    invalid_value = 0,
    // A colour's text that is not #RRGGBB or #RRGGBBAA.
    not_a_colour = 1,
    // A path holding a control byte.
    not_a_path = 2,
    // The setting's type differs from the one the earlier declarations
    // recorded; its stored value is dropped.
    type_changed = 3,
    // The earlier declarations named this key and these do not; its line,
    // if any, is no longer read (stxlib keeps a key it does not declare).
    removed = 4,
};

// One refused kept value: the setting reads as its default (for removed,
// the key is no longer declared).
struct GUI_FORMS_API SettingDiagnostic final {
    std::string key{};
    SettingIssue issue{SettingIssue::invalid_value};
};

// The declared settings of one open Settings, as typed values and as the
// fields of one record a form binds. Move-only.
//
// Opening (the constructor) checks every stored value once against its
// declaration (above). A dropped value is a change the next save writes,
// so it leaves the file; every dropped value and removed key is one
// diagnostic.
//
// The record (make_binding_source) has one field per key, named by the key:
// boolean a boolean, integer and number a number, text and path text,
// choice the choice's index (a signed integer), colour a colour. A control
// bound two way writes its value into the store (in memory, until
// Settings::save); a value outside the setting's type or range is refused
// (BindingWriteStatus::out_of_range) and the store keeps its value. A
// program's own set_* is shown by every bound control at once.
class GUI_FORMS_API SettingsFields final {
public:
    // Borrows `settings` and `declarations` (static storage); both outlive
    // this and every source it made. The declarations must be those
    // declare_settings added to the plan `settings` opened with: a key the
    // store does not declare fails fast (stxlib::settings::Store's rule).
    // A read-only store (a newer program's file) keeps what it cannot drop;
    // those settings read as their defaults all the same.
    // Throws std::bad_alloc.
    SettingsFields(Settings& settings, std::span<const SettingDeclaration> declarations);

    SettingsFields(SettingsFields&&) noexcept;
    SettingsFields& operator=(SettingsFields&&) noexcept;
    SettingsFields(const SettingsFields&) = delete;
    SettingsFields& operator=(const SettingsFields&) = delete;
    ~SettingsFields();

    [[nodiscard]] std::span<const SettingDeclaration> declarations() const noexcept;

    // Reads. A key that is not declared, or one of another type, fails fast
    // (gui_forms::fail_fast): a defect in the program.
    [[nodiscard]] bool boolean(std::string_view key) const;
    [[nodiscard]] std::int64_t integer(std::string_view key) const;
    [[nodiscard]] double number(std::string_view key) const;
    // Borrowed until the next change of this key.
    [[nodiscard]] std::string_view text(std::string_view key) const&;
    std::string_view text(std::string_view key) const&& = delete;
    // The index of the choice among the declaration's choices.
    [[nodiscard]] std::size_t choice(std::string_view key) const;
    [[nodiscard]] Color colour(std::string_view key) const;
    // Borrowed until the next change of this key.
    [[nodiscard]] std::string_view path(std::string_view key) const&;
    std::string_view path(std::string_view key) const&& = delete;

    // Changes, kept until Settings::save. A value outside the setting's
    // range or type fails with invalid_argument (invalid_value), changing
    // nothing; text that is not UTF-8, a path with a control byte or a
    // choice index past the choices too. A value equal to the default
    // removes the stored value, as reset() does: after any sequence of
    // writes the store holds exactly the settings that differ from their
    // defaults.
    [[nodiscard]] stxlib::OperationStatus set_boolean(std::string_view key, bool value);
    [[nodiscard]] stxlib::OperationStatus set_integer(std::string_view key, std::int64_t value);
    [[nodiscard]] stxlib::OperationStatus set_number(std::string_view key, double value);
    [[nodiscard]] stxlib::OperationStatus set_text(std::string_view key, std::string_view value);
    [[nodiscard]] stxlib::OperationStatus set_choice(std::string_view key, std::size_t index);
    [[nodiscard]] stxlib::OperationStatus set_colour(std::string_view key, Color value);
    [[nodiscard]] stxlib::OperationStatus set_path(std::string_view key, std::string_view value);
    [[nodiscard]] stxlib::OperationStatus reset(std::string_view key);

    // A new BindingSource of `window` holding the one record, its current
    // row set. Each source a call makes follows every change made here.
    // Throws std::bad_alloc.
    [[nodiscard]] std::shared_ptr<BindingSource> make_binding_source(Window& window);

    // Tells every source to read the record again: after
    // Settings::reload_if_changed adopted another copy's values.
    void refresh();

    // The kept values not used since opening, one per refused value.
    [[nodiscard]] std::span<const SettingDiagnostic> diagnostics() const& noexcept;
    std::span<const SettingDiagnostic> diagnostics() const&& = delete;

private:
    std::shared_ptr<detail::SettingsFieldsState> state_;
};

} // namespace gui_forms
