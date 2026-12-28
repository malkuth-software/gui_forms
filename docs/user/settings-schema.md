# Settings schemas

`gui_forms::Settings` keeps a program's preferences in a roaming file
through `stxlib::settings`. A settings schema declares those preferences once,
in a `.settings` document. The form compiler then generates two things from it:

- a typed class over
  {cpp:class}`SettingsFields <gui_forms::SettingsFields>`, with one
  getter and one setter per setting;
- a settings form, with one `pair` per setting. Each pair has the setting's
  caption as its lead and an editor bound to the setting by its key, so the
  form needs no handler code.

This plays the part of the Windows Forms `ApplicationSettingsBase` with its
designer-bound `PropertyBinding`. The difference is that the declaration is a
document checked at build time, not attributes on properties.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- settings/editor.settings -->
<settings xmlns="urn:gui-forms:settings:1">
  <setting key="editor.auto-save" type="bool" default="true"
      label="_Save automatically" description="Saves open files every minute."/>
  <setting key="editor.tab-width" type="integer" minimum="1" maximum="16" default="4" label="_Tab width"/>
  <setting key="view.zoom" type="number" minimum="0.5" maximum="4" default="1" decimal-places="2"
      label="_Zoom"/>
  <setting key="editor.font" type="text" default="Menlo" maximum-bytes="256" label="_Font"/>
  <setting key="view.theme" type="choice" default="system" label="T_heme">
    <option name="light" label="Light"/>
    <option name="dark" label="Dark"/>
    <option name="system" label="Same as the system"/>
  </setting>
  <setting key="view.accent" type="colour" default="#3366CC" label="_Accent"/>
  <setting key="files.projects" type="path" default="" label="_Projects folder"/>
</settings>
```

```cmake
gui_forms_add_settings(editor settings/editor.settings CLASS EditorSettings NAMESPACE editor
                       FORM_CLASS EditorSettingsForm)
```

```cpp
#include "editor_settings.hpp"        // generated: the typed class
#include "editor_settings_form.hpp"   // generated: the settings form

stxlib::OperationResult<gui_forms::SettingsPlan> plan = gui_forms::SettingsPlan::create("com.example.editor");
static_cast<void>(editor::EditorSettings::declare(*plan.value()));
stxlib::OperationResult<gui_forms::Settings> opened = gui_forms::Settings::open(std::move(*plan.value()));
editor::EditorSettings settings(*opened.value());

const std::int64_t width = settings.editor_tab_width();
static_cast<void>(settings.set_view_zoom(1.25));

// The settings form's owner holds the record the form binds, as `settings`.
std::shared_ptr<gui_forms::BindingSource> source = settings.fields().make_binding_source(window);
```

## Types

| Type | Default | Further attributes | Editor in the settings form | Kept as |
|---|---|---|---|---|
| `bool` | `true`, `false` | | `check-box`, `checked` | boolean |
| `integer` | an integer in range | `minimum`, `maximum` (within ±2^53) | `numeric-up-down`, `value`, no decimals | integer |
| `number` | a number in range | `minimum`, `maximum`, `decimal-places` (0–12, default 2) | `numeric-up-down`, `value` | real |
| `text` | the text | `maximum-bytes` (1–65536, default 1024) | `text-box`, `text` | text |
| `choice` | an option's `name` | 1–256 `option` children, each with `name` and `label` | `combo-box`, `selected-index` | choice |
| `colour` | `#RRGGBB` or `#RRGGBBAA` | | `color-value-editor`, `value` | text `#RRGGBBAA` |
| `path` | the path | `maximum-bytes` (default 4096); no control characters | `text-box`, `text` | text |

Every setting takes a `key`, a `type`, a `default` and a non-empty `label`, and
may take a `description`. In the settings form, the label is the pair lead's
caption and the description is the editor's `accessible-description`.
Any other attribute, or a type's attribute on another type (`minimum` on a
`text`), is E804. The `settings` root takes only `xmlns`.

### Value spellings

A settings schema reads its values more strictly than a form document does.

| Value | Accepted | Refused (E807) |
|---|---|---|
| `bool` default | `true`, `false` | `True`, `yes`, `1` |
| `colour` default | `#RRGGBB` or `#RRGGBBAA`, hex digits in either case (`#3366CC`, `#3366cc80`) | `#36C`, `#36C8` (three or four digits, which a form's color admits), `rgb(...)`, a color name |
| `integer` `default`, `minimum`, `maximum` | an optional `-` and decimal digits, `minimum` below `maximum`, both within ±2^53 (9007199254740992) | `+4`, `4.0`, ` 4`, `1e3`, a bound past 2^53 |
| `number` `default`, `minimum`, `maximum` | a finite decimal number: `1`, `0.5`, `.5`, `4.`, `+1`, `5e-1`; `minimum` below `maximum` | a space before or after (`1 `), `inf`, `nan` |
| `decimal-places`, `maximum-bytes` | an integer, as for `integer` | outside 0 to 12, or 1 to 65536 |
| `choice` default | the `name` of one of its options | a label, or a name no option has |

`type` is spelled `colour`; `color` is E807. A form document's color property
takes `#` with three, four, six or eight hex digits ([Forms](forms.md)); a
settings `colour` takes six or eight.

An option's `name` is lowercase letters and digits joined by single `-`,
beginning with a letter, at most 64 bytes: `light`, `high-contrast`, `x2`.
`Dark`, `high_contrast` and `2-up` are E807. Its `label` is not empty (E807).
A name is used once in its setting (E803). An `option` holds nothing: an
element inside one is E809.

```xml
<settings xmlns="urn:gui-forms:settings:1">
  <setting key="view.theme" type="choice" default="Dark" label="Theme">
    <option name="Dark" label="Dark"/>
    <option name="high_contrast" label="High contrast"/>
    <option name="light" label="Light"/>
  </setting>
</settings>
```

```text
theme.settings:3:13: error: E807 form_value_invalid: option name: an option's name is lowercase letters and digits joined by '-', beginning with a letter: Dark
theme.settings:4:13: error: E807 form_value_invalid: option name: an option's name is lowercase letters and digits joined by '-', beginning with a letter: high_contrast
theme.settings:2:43: error: E807 form_value_invalid: setting default: a choice's default names one of its options: Dark
```

A key is made of dotted segments. Each segment is lowercase letters and digits,
joined by `-`. The first segment begins with a letter, and the whole key is at
most 64 bytes. Two kinds of key are refused:

- keys under `ribbon.`, which `Settings` uses itself, and
  under `gui-forms.`, which the settings layer uses;
- keys whose last segment names a secret, such as `password` or `token`.
  Settings files are not a secret store.

The secret names are `password`, `passphrase`, `secret`, `token`, `api-key`
and `private-key` (and `api_key`, `private_key`).

The C++ member name is the key with `.` and `-` written as `_`. Each setting
takes two members, the getter `<member>` and the setter `set_<member>`, and no
member may be spelled twice or reserved. E803 refuses:

- two keys with one member: `view.tab-width` and `view-tab.width` are both
  `view_tab_width`;
- a key whose member is another key's setter: with a key `zoom` (members `zoom`
  and `set_zoom`), the key `set.zoom` (member `set_zoom`) is refused. The later
  key in the document is the one reported;
- a key whose member is `declarations`, `declare` or `fields`, the generated
  class's own members;
- a key whose member is a C++ keyword: the keys `class` and `delete`.

```xml
<settings xmlns="urn:gui-forms:settings:1">
  <setting key="zoom" type="number" minimum="0.5" maximum="4" default="1" label="Zoom"/>
  <setting key="set.zoom" type="bool" default="true" label="Remember zoom"/>
</settings>
```

```text
view.settings:3:12: error: E803 form_identity_repeated: set.zoom key: the key's C++ members (set_zoom, set_set_zoom) are reserved or spell another key's
```

A keyword member, an integer written with `+` and a three-digit color:

```xml
<settings xmlns="urn:gui-forms:settings:1">
  <setting key="delete" type="bool" default="true" label="Delete"/>
  <setting key="view.tab-width" type="integer" minimum="1" maximum="16" default="+4" label="Tab width"/>
  <setting key="view.accent" type="colour" default="#36C" label="Accent"/>
</settings>
```

```text
misc.settings:2:12: error: E803 form_identity_repeated: delete key: the key's C++ members (delete, set_delete) are reserved or spell another key's
misc.settings:3:73: error: E807 form_value_invalid: setting default: an integer's default is an integer within its range: +4
misc.settings:4:44: error: E807 form_value_invalid: setting default: a colour's default is #RRGGBB or #RRGGBBAA: #36C
```

## Loading, defaults and diagnostics

Defaults are not stored (`stxlib::settings` writes no line for a key at its
default). A setting that holds its default has no line in the file and reads as
its declared default. Setting a value equal to the default,
or calling `reset`, removes the line. After any sequence of writes the file
holds exactly the settings whose values differ from their defaults. Changing a
default in the schema therefore moves every user who has not changed that
setting.

Beside the settings, the file keeps one line per setting under
`gui-forms.setting-types`, naming its declared type. It is written once a
setting holds a value, and again when the declarations change. A later schema
compares its own types with it.

Opening checks every stored value against the current declarations. A value is
kept when its key and type still match and the value still passes the
setting's checks: its range, its options, its byte bound. Otherwise the value
is dropped, and the setting reads as its default. Each dropped value is one
{cpp:class}`SettingDiagnostic <gui_forms::SettingDiagnostic>` in
`SettingsFields::diagnostics()`:

| Issue | Cause |
|---|---|
| `invalid_value` | an integer or number out of range or malformed, a choice that names no option, a text past its bound |
| `not_a_colour` | a colour that is not `#RRGGBB` or `#RRGGBBAA` |
| `not_a_path` | a path holding a control character |
| `type_changed` | a setting whose declared type changed (an `integer` that became a `text`, for example) |
| `removed` | a key the earlier declarations named, these do not, and the file held a value for |

A dropped value or removed key is a change, so the next save removes its line
from the file. A key removed before the file ever held a value for it gets no
diagnostic.

Writes are checked the same way. A setter, or an editor's write through the
binding, outside the type or range returns a failure (`out_of_range` for a
binding write) and the stored value stays unchanged. Reading or writing a key
the schema does not declare, or as another type, is a defect in the program,
and it fails fast.

None of this depends on the version. Adding, removing or retyping a setting,
or narrowing its range, needs no version change. Raising the
`preferences_version` of `SettingsPlan::create` keeps every value that still
passes its checks. For each older version, `declare_settings` adds a migration
step that carries the file's entries forward. A program that renames a key
adds its own step (`Schema::add_migration`) before `declare_settings`, which
then fills in only the versions without one.

## Refusals

The reader uses the [form documents' diagnostics](forms.md#refusals):

| Code | Refuses |
|---|---|
| E821 | XML outside the subset, a root without the settings namespace, text inside an element |
| E801 | a root other than `settings` |
| E802 | an element other than `setting`, or an `option` outside a choice |
| E804 | an attribute the element or its type does not take |
| E807 | a missing or malformed attribute, a default outside its range, a key outside the rules above |
| E803 | a key or an option name written twice, two keys whose members are spelled alike, or a key whose member is reserved |
| E809 | an element inside an `option` |

The form compiler's settings mode,
`gui_forms_form_compiler <document> --settings --class <Name> --output <header> --form <form>
[--namespace <a::b>] [--form-root <id>] [--form-source <member>]`,
writes both outputs only when their bytes change. With `--check`, it fails when
either output is stale. A schema with no `setting` is admitted and generates a
class with no members of its own.

## CMake

```cmake
gui_forms_add_settings(<target> <document> CLASS <Name>
                       [NAMESPACE <a::b>] [OUTPUT <header>] [FORM_CLASS <Name>]
                       [FORM_ROOT <id>] [FORM_SOURCE <member>] [USED_BY <source>...] [COMPILER <target>])
```

| Argument | Meaning | Default |
|---|---|---|
| `<target>` | the target whose sources include the headers | |
| `<document>` | the `.settings` file, relative to the current source directory | |
| `CLASS` | the settings class's name (required) | |
| `NAMESPACE` | the namespace of the settings class and of the form class | the global namespace |
| `OUTPUT` | the class header's path; the form document is written beside it as `<stem>_settings.form` | `<binary dir>/gui_forms_settings/<stem>_settings.hpp`, a `-` in the stem written `_` |
| `FORM_CLASS` | when given, the settings form is compiled too (`gui_forms_add_form`), into `<stem>_settings_form.hpp` beside the class header | not compiled |
| `FORM_ROOT` | the form's root stable ID (`--form-root`) | `settings` |
| `FORM_SOURCE` | the owner member the form's bindings read (`--form-source`) | `settings` |
| `USED_BY` | the sources that include the headers, so a changed schema rebuilds only those | every source of the target |
| `COMPILER` | the form compiler target | `GUIForms::form_compiler` |

## What the compiler generates

### The class

| Type | Getter | Setter parameter | `SettingsFields` calls |
|---|---|---|---|
| `bool` | `bool <member>() const` | `bool` | `boolean`, `set_boolean` |
| `integer` | `std::int64_t <member>() const` | `std::int64_t` | `integer`, `set_integer` |
| `number` | `double <member>() const` | `double` | `number`, `set_number` |
| `text` | `std::string_view <member>() const&` (deleted on an rvalue) | `std::string_view` | `text`, `set_text` |
| `choice` | `std::size_t <member>() const`, the option's position | `std::size_t` | `choice`, `set_choice` |
| `colour` | `gui_forms::Color <member>() const` | `gui_forms::Color` | `colour`, `set_colour` |
| `path` | `std::string_view <member>() const&` (deleted on an rvalue) | `std::string_view` | `path`, `set_path` |

Every setter is `[[nodiscard]] stxlib::OperationStatus set_<member>(<parameter> value)`.
For the schema at the top of this page,
`--class EditorSettings --namespace editor` writes (two settings shown; the
others follow the same shape):

```cpp
namespace editor {

class EditorSettings final {
public:
    // Every setting's declaration, in document order.
    [[nodiscard]] static std::span<const gui_forms::SettingDeclaration> declarations() noexcept;

    // Declares every setting among `plan`'s preferences, before Settings::open.
    [[nodiscard]] static stxlib::OperationStatus declare(gui_forms::SettingsPlan& plan);

    // Borrows `settings`, opened with a plan declare() filled; it outlives this.
    explicit EditorSettings(gui_forms::Settings& settings) : fields_(settings, declarations()) {}

    // editor.auto-save: Saves open files every minute.
    [[nodiscard]] bool editor_auto_save() const {
        const bool result = fields_.boolean("editor.auto-save");
        return result;
    }
    [[nodiscard]] stxlib::OperationStatus set_editor_auto_save(bool value) {
        const stxlib::OperationStatus result = fields_.set_boolean("editor.auto-save", value);
        return result;
    }

    // editor.font
    [[nodiscard]] std::string_view editor_font() const& {
        const std::string_view result = fields_.text("editor.font");
        return result;
    }
    std::string_view editor_font() const&& = delete;
    [[nodiscard]] stxlib::OperationStatus set_editor_font(std::string_view value) {
        const stxlib::OperationStatus result = fields_.set_text("editor.font", value);
        return result;
    }

    // The record a settings form binds (SettingsFields::make_binding_source).
    [[nodiscard]] gui_forms::SettingsFields& fields() & noexcept { return fields_; }
    gui_forms::SettingsFields& fields() && = delete;

private:
    static constexpr std::array<gui_forms::SettingChoice, 3> view_theme_choices_{{...}};
    static constexpr std::array<gui_forms::SettingDeclaration, 7> declared_{{...}};

    gui_forms::SettingsFields fields_;
};

} // namespace editor
```

The bodies of `declarations()` and `declare()` are shortened here. Each
getter's comment is the key and, when written, the description.

### The settings form

The form document's root is a `grid-panel` whose stable ID is `FORM_ROOT`,
with two tracks: `grid-template-columns: auto 1fr; column-gap: 0.5rem;
row-gap: 0.25rem`. Each setting is one `pair`, in document order: a `label`
with ID `<root>.<key>.caption` and the setting's `label` as its text, and the
editor with ID `<root>.<key>`, bound two way to the `FORM_SOURCE` member by the
setting's key. The description, when written, is the editor's
`accessible-description`. With the defaults, the first two settings above
become:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<grid-panel xmlns="urn:gui-forms:form:1" id="settings"
    style="grid-template-columns: auto 1fr; column-gap: 0.5rem; row-gap: 0.25rem">
  <pair>
    <label id="settings.editor.auto-save.caption" text="_Save automatically"/>
    <check-box id="settings.editor.auto-save" accessible-description="Saves open files every minute.">
      <bind property="checked" to="settings" field="editor.auto-save"/>
    </check-box>
  </pair>
  <pair>
    <label id="settings.editor.tab-width.caption" text="_Tab width"/>
    <numeric-up-down id="settings.editor.tab-width" minimum="1" maximum="16" decimal-places="0">
      <bind property="value" to="settings" field="editor.tab-width"/>
    </numeric-up-down>
  </pair>
</grid-panel>
```

A `number` editor carries its `minimum`, `maximum` and `decimal-places`; a
`choice` editor is a `combo-box` whose `items` are the options' labels, quoted.
With `FORM_ROOT prefs` and `FORM_SOURCE store`, the IDs begin `prefs.` and every
bind reads `to="store"`. The compiled form class reads the source as
`owner.<FORM_SOURCE>`, so the owner holds the
`std::shared_ptr<gui_forms::BindingSource>` that
`SettingsFields::make_binding_source` makes under that name.
