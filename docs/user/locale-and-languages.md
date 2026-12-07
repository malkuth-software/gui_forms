# Locale and languages

GUI.Forms reads the user's locale from the host OS in the surface layer and
gives it to the toolkit and to programs as one record, `gui_forms::HostLocale`
(`gui_forms/host/types/host_locale/host_locale.hpp`). A program's own
sentences are shown in the user's language through `gui_forms::MessageCatalog`
(`gui_forms/text/messages/messages.hpp`). Where Windows Forms reads
`CultureInfo.CurrentUICulture` and loads satellite assemblies, GUI.Forms reads
the host's preferred languages and loads one flat message pack per language.

## What the host reports

| Field | macOS | Windows | Linux (X11) | Web |
| --- | --- | --- | --- | --- |
| `languages` (preferred, most first) | `CFLocaleCopyPreferredLanguages` | `GetUserPreferredUILanguages` | `LANGUAGE`, then `LC_ALL`, `LC_MESSAGES` or `LANG` | `navigator.languages` |
| `region` | the locale's country code | `LOCALE_SISO3166CTRYNAME` | from the locale name | `Intl.Locale.maximize().region` |
| `direction` | `CFLocaleGetLanguageCharacterDirection` | `LOCALE_IREADINGLAYOUT` | from the first language | from the first language |
| dates, times, names | CFDateFormatter | `GetLocaleInfoEx` | `nl_langinfo` | portable default |
| number separators, first day | CFLocale, CFCalendar | `GetLocaleInfoEx` | `nl_langinfo` | `Intl.NumberFormat`, `Intl.Locale` week info |
| change reported while running | `NSCurrentLocaleDidChangeNotification` | `WM_SETTINGCHANGE` "intl", `WM_INPUTLANGCHANGE` | no (the environment is fixed for the process) | `languagechange` |

Language tags are spelled one way: lower case, subtags joined by `-`
(`normalize_language_tag`: "FR_ca.UTF-8", "fr-CA" and "fr_CA" are all
"fr-ca"). A high-integrity build reads no user setting: the host reports no
locale and every program starts from `portable_host_locale()`.

## Reading it

- `Application::host_locale()`: the host's record now, before `create` and
  before any window. Use it to choose a language at start-up.
- `ApplicationResources::host_locale()`: the record as the host last
  reported it, kept by the resources every window shares.
- `ApplicationResources::host_locale_changed()`: raised once per change the
  host reports after the first, whatever the number of windows. Reload
  messages here; nothing is laid out per event.
- `ApplicationResources::locale()`: the locale the controls format with. The
  host's seeds it once, at the first window's attach; `set_locale` replaces
  it. `follow_host_locale(true)` makes it take each later change (one layout
  per change); following is off unless the program asks, and `set_locale`
  ends it.

## Choosing a language

```cpp
const gf::AvailableLanguage built_in{"en-us", "English (built in)", gf::HostTextDirection::left_to_right, {}};
const std::vector<gf::AvailableLanguage> languages = gf::discover_message_packs(folder, built_in);
const std::string tag = gf::choose_language(settings.language, gf::Application::host_locale(), languages, built_in.tag);
gf::MessageCatalog messages(built_in);
for (const gf::AvailableLanguage& language : languages) {
    if (language.tag == tag && !language.file.empty()) static_cast<void>(messages.load_file(language.file, tag));
}
label.set_text(std::string(messages.text("Open…")));
const gf::MessageArgument name{"name", file_name};
status.set_text(messages.format("Saved {name}", std::span<const gf::MessageArgument>(&name, 1U)));
```

`choose_language` takes the user's own choice when there is one ("system" or
empty follows the host). `match_language` tries, for each preference in
order: the same tag; the built-in language for any region of its language;
the same language and script ("zh-hant-hk" finds "zh-tw", "pa-arab-pk" finds
"pa-pk"); the same language unless the scripts are known to differ. Nothing
found shows the built-in language.

## Message packs

One UTF-8 JSON object per language, `<tag>.json`, in a folder the program
names (Plan Paint: `languages/` beside the executable, `Resources/languages`
in a macOS bundle). Keys are the program's built-in text exactly as in its
source; values are translations. `@language`, `@name` and `@direction` are
required; `@format` is 1 when present. A folder may carry `languages.index`
(tag, name, direction per line, tab-separated) so a list is shown without
reading every pack; the web copy of a program uses it and fetches the chosen
pack on demand.

The built-in text is compiled in and cannot be removed. A pack is refused
whole for broken structure (bad JSON, invalid UTF-8, a NUL, a repeated or
empty entry, a value that is not a string, more than 8,192 messages, more than
1 MiB, wrong or missing identity). One entry is refused on its own, and its
built-in text shown, when its translation's `{placeholders}` are not the
message's (renamed, missing, added or repeated a different number of times),
when it holds a control character other than tab and line feed, when its
bidirectional controls are unbalanced, or when it passes 64 KiB. Each refusal
is listed in the load's result and written to the standard error stream
(`gui-forms-messages: <tag>: "<message>" placeholder_mismatch; built-in text
shown`). Substituted values are never read for placeholders.

Controls' own text (stable-ID records, the template export and the way back to
the built-in language) is the locale XML of `locale_file.hpp`.
