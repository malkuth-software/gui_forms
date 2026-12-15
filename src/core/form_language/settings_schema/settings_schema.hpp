#pragma once

// A settings schema document (`.settings`; docs/user/settings-schema.md):
// a program's own preferences, read with the form documents' XML reader,
// located and refused with the same E8xx diagnostics, and generated into a
// typed class over gui_forms::SettingsFields
// (gui_forms/controls/settings_schema.hpp) and a settings form document
// whose pairs bind each field by its key. The form compiler's --settings
// mode is the program (tools/form_compiler/form_compiler.cpp); CMake's
// gui_forms_add_settings runs it. Internal.
//
//   <?xml version="1.0" encoding="UTF-8"?>
//   <settings xmlns="urn:gui-forms:settings:1">
//     <setting key="editor.auto-save" type="bool" default="true"
//         label="_Save automatically" description="Saves every minute."/>
//     <setting key="editor.tab-width" type="integer" minimum="1" maximum="16"
//         default="4" label="_Tab width"/>
//     <setting key="view.zoom" type="number" minimum="0.5" maximum="4"
//         default="1" decimal-places="2" label="_Zoom"/>
//     <setting key="editor.font" type="text" default="Menlo" maximum-bytes="256"
//         label="_Font"/>
//     <setting key="view.theme" type="choice" default="system" label="T_heme">
//       <option name="light" label="Light"/>
//       <option name="dark" label="Dark"/>
//       <option name="system" label="Same as the system"/>
//     </setting>
//     <setting key="view.accent" type="colour" default="#3366CC" label="_Accent"/>
//     <setting key="files.projects" type="path" default="" label="_Projects"/>
//   </settings>
//
// - `key` (required): dotted segments of lowercase letters and digits
//   joined by '-', the first beginning with a letter, at most 64 bytes; not
//   under `ribbon.` or `bookmarks.` (gui_forms::Settings' own), and no last
//   segment naming a secret (password, passphrase, secret, token, api-key,
//   private-key). Its C++ member is the key with '.' and '-' spelled '_'
//   (`editor_tab_width`, `set_editor_tab_width`).
// - `type` (required): bool, integer, number, text, choice, colour, path.
// - `default` (required): bool `true` or `false`; integer and number one
//   number within the range; text and path the text (path: no control
//   character); choice an option's name; colour `#RRGGBB` or `#RRGGBBAA`.
// - `label` (required, not empty) and `description`: the pair lead's
//   caption and the field's description in the settings form.
// - integer and number: `minimum` and `maximum` (required, minimum below
//   maximum; integers within plus or minus 2^53); number: `decimal-places`
//   (0 to 12, default 2).
// - text and path: `maximum-bytes` (1 to 65536; default 1024 for text,
//   4096 for a path).
// - choice: one to 256 `option` elements, each a `name` (a key's segment
//   spelling, used once) and a `label` (not empty).
// No element holds text. Refusals: E821 for XML outside the subset, a wrong
// namespace or text inside an element; E801 for another root; E802 for an
// unknown element (or an option outside a choice); E804 for an attribute
// the element or the type does not take; E807 for a missing or malformed
// attribute or a default outside its range; E803 for a key written twice or
// two keys whose members are spelled alike.

#include "../../theme_language/diagnostics/theme_diagnostics.hpp"
#include "../../theme_language/source_text/theme_source_text.hpp"

#include "gui_forms/types/paint_types/paint_types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::form_language {

// The default namespace a settings schema's root declares.
inline constexpr std::string_view settings_schema_namespace = "urn:gui-forms:settings:1";

// What a setting holds (gui_forms::SettingType, which the generated code
// names; the core keeps its own spelling).
enum class SchemaSettingType : std::uint8_t {
    boolean,
    integer,
    number,
    text,
    choice,
    colour,
    path,
};

struct SchemaSettingOption final {
    std::string name{};
    std::string label{};
};

// One setting as read: the fields of its type are set, the others hold
// their defaults.
struct SchemaSetting final {
    std::string key{};
    SchemaSettingType type{SchemaSettingType::boolean};
    std::string label{};
    std::string description{};
    bool boolean_default{};
    std::int64_t integer_minimum{};
    std::int64_t integer_maximum{};
    std::int64_t integer_default{};
    double number_minimum{};
    double number_maximum{};
    double number_default{};
    std::uint32_t decimal_places{2U};
    std::string text_default{};
    std::size_t maximum_bytes{};
    std::vector<SchemaSettingOption> options{};
    std::size_t choice_default{};
    Color colour_default{};
    // Where its element begins.
    theme_language::SourcePosition position{};
};

// A read schema. Caller-owned: replaced whole by a read that succeeds, left
// as it was by one that refuses.
struct SettingsSchemaDocument final {
    std::vector<SchemaSetting> settings{};
};

enum class SettingsSchemaOutcome : std::uint8_t {
    read,
    // At least one error, every one found reported in document order;
    // `document` is unchanged.
    refused,
};

// Reads the schema `source` holds (its text, and its file for the
// diagnostics). Borrowed for the call.
[[nodiscard]] SettingsSchemaOutcome read_settings_schema(const theme_language::ThemeSource& source,
                                                         SettingsSchemaDocument& document,
                                                         theme_language::ThemeDiagnosticList& diagnostics);

// The C++ member a key reads as: '.' and '-' spelled '_'.
[[nodiscard]] std::string setting_member_name(std::string_view key);

struct SettingsGeneratorOptions final {
    // The generated class's name: a form identifier (form_generator.hpp).
    std::string class_name{};
    // Its namespace, `::`-separated identifiers; empty for the global one.
    std::string namespace_name{};
    // The schema's name as the outputs' first comment cites it.
    std::string source_name{};
    // The settings form's root stable ID; each setting's field is
    // `<root>.<key>` and its lead `<root>.<key>.caption`.
    std::string form_root_id{"settings"};
    // The owner member the form's bindings read (`to`): the program's
    // std::shared_ptr<gui_forms::BindingSource>, which
    // SettingsFields::make_binding_source makes.
    std::string form_source{"settings"};
};

// The typed class: static declarations, declare(SettingsPlan&), a
// constructor over gui_forms::Settings, a getter and a setter per setting,
// and fields() for the form. Deterministic, LF line ends, the house style.
// Throws std::invalid_argument for options naming no valid class,
// namespace, root ID or source, before anything is written; `generated` is
// replaced whole otherwise.
void generate_settings_cpp(const SettingsSchemaDocument& document, const SettingsGeneratorOptions& options,
                           std::string& generated);

// The settings form document: a grid panel of two tracks holding one
// `pair` per setting (form layout item 18), its lead a label with the
// setting's caption and its subject the setting's editor, bound two way to
// the setting's field: a CheckBox, a NumericUpDown, a TextBox, a ComboBox
// or a ColorValueEditor. Compiled like any form (gui_forms_add_form), with
// the program as the owner holding the source. Same rules as above.
void generate_settings_form(const SettingsSchemaDocument& document, const SettingsGeneratorOptions& options,
                            std::string& generated);

} // namespace gui_forms::form_language
