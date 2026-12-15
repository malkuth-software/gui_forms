# Settings schemas

`gui_forms::Settings` keeps a program's preferences in a roaming file
through `stxlib::settings`. A settings schema declares those preferences once,
in a `.settings` document. The form compiler then generates two things from it:

- a typed class over
  [`SettingsFields`](../api/generated/gui_forms.SettingsFields.rst), with one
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

A key is made of dotted segments. Each segment is lowercase letters and digits,
joined by `-`. The first segment begins with a letter, and the whole key is at
most 64 bytes. Two kinds of key are refused:

- keys under `ribbon.` or `bookmarks.`, which `Settings` uses itself;
- keys whose last segment names a secret, such as `password` or `token`.
  Settings files are not a secret store.

The C++ member name is the key with `.` and `-` written as `_`. Two keys whose
member names come out the same are refused.

## Loading, defaults and diagnostics

Only changed values are written. A setting that was never changed has no line
in the file and reads as its declared default. Changing the default in the
schema therefore moves every user who has not changed that setting.

A stored value outside its declared type or range is refused when the file is
loaded. That setting then reads as its default, and the refusal is reported as
one [`SettingDiagnostic`](../api/generated/gui_forms.SettingDiagnostic.rst) in
`SettingsFields::diagnostics()`. This covers three cases:

- an integer out of range or not an integer;
- a choice that names no option;
- a colour or path the settings layer cannot read.

A colour or path that cannot be read is also reset, so the next save removes
it from the file.

Writes are checked the same way. A setter, or an editor's write through the
binding, outside the type or range returns a failure (`out_of_range` for a
binding write) and the stored value stays unchanged. Reading or writing a key
the schema does not declare, or as another type, is a defect in the program,
and it fails fast.

Adding a setting needs no version change. A file saved before the setting
existed keeps all its other values, and the new setting reads as its default.
Removing or renaming a setting, or changing its type, is a migration: raise the
`preferences_version` of `SettingsPlan::create` and add the step
(`Schema::add_migration`). If you raise the version without a step, older files
are refused and their values are lost.

## Refusals

The reader uses the [form documents' diagnostics](forms.md#refusals):

| Code | Refuses |
|---|---|
| E821 | XML outside the subset, a root without the settings namespace, text inside an element |
| E801 | a root other than `settings` |
| E802 | an element other than `setting`, or an `option` outside a choice |
| E804 | an attribute the element or its type does not take |
| E807 | a missing or malformed attribute, a default outside its range, a key outside the rules above |
| E803 | a key or an option name written twice, or two keys whose member names are the same |

The form compiler's settings mode,
`gui_forms_form_compiler <document> --settings --class <Name> --output <header> --form <form>`,
writes both outputs only when their bytes change. With `--check`, it fails when
either output is stale.
