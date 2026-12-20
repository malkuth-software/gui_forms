# Locale and languages

GUI.Forms reads the user's locale from the host OS in the surface layer and
gives it to the toolkit and to programs as one record, `gui_forms::HostLocale`
(`gui_forms/host/types/host_locale/host_locale.hpp`). A program's own
sentences are shown in the user's language through `gui_forms::MessageCatalog`
(`gui_forms/text/messages/messages.hpp`). Where Windows Forms reads
`CultureInfo.CurrentUICulture` and loads satellite assemblies keyed by
resource name, GUI.Forms reads the host's preferred languages and loads one
locale XML file per language, its `<terms>` keyed by message name.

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

- `Application::host_locale()`: the host's record at the moment of the call, before `create` and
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
messages.declare(value_messages);  // the messages that arrive as values, below
for (const gf::AvailableLanguage& language : languages) {
    if (language.tag == tag && !language.file.empty()) static_cast<void>(messages.load_file(language.file, tag));
}
const gf::Message open_file{"open-file", "Open…"};
label.set_text(std::string(messages.text(open_file)));
const gf::Message saved_file{"saved-file", "Saved {name}"};
const gf::MessageArgument name{"name", file_name};
status.set_text(messages.format(saved_file, std::span<const gf::MessageArgument>(&name, 1U)));
```

`choose_language` takes the user's own choice when there is one ("system" or
empty follows the host). `match_language` tries, for each preference in
order: the same tag; the built-in language for any region of its language;
the same language and script ("zh-hant-hk" finds "zh-tw", "pa-arab-pk" finds
"pa-pk"); the same language unless the scripts are known to differ. Nothing
found shows the built-in language.

## Messages

A `gf::Message` is a name and the built-in text, declared together where the
program shows it. The name is one or more words of lower-case ASCII letters
and digits joined by `-` (`gf::MessageName`); a literal is checked when the
program is compiled. A translation is found by name, so editing the built-in
text does not lose it, and two messages with the same English ("Open" the
verb, "Open" the state) can be translated apart.

Text that reaches a control as a value (a table of names, a form file's
label, an exception's text) has no call site to carry a name. The program
declares those messages to the catalog (`MessageCatalog::declare`), and
`MessageCatalog::text_for` translates a value through the one declared message
with that text. A text declared under two names is shown as it came: which
translation was meant is unknown.

## Message packs

One locale file per language, `locales-<tag>.xml`, in a folder the program
names (Plan Paint: `languages/` beside the executable, `Resources/languages`
in a macOS bundle). It is GUI.Forms' locale XML: the `<terms>`
section is the program's messages, and `<controls>` (stable-ID records,
`locale_file.hpp`) may share the file.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<locale xml:lang="fr-fr" name="Français">
  <terms>
    <term name="open-file">Ouvrir…</term>
    <term name="saved-file">{name} enregistré</term>
  </terms>
</locale>
```

`xml:lang` and `name` (the language's own name) are required; `direction`
is `ltr` (the default) or `rtl`. A term's text is the element's content,
white space and line ends kept. The file is read by GUI.Forms' bounded XML
reader on STXlib's `stxlib::xml` (no DTD, the five entities, no markup in a
term), in a high-integrity build into the locale reader's fixed storage.
`locales-<built-in>.xml` is the program's source pack: every message with
its built-in text, the template a translator copies; discovery does not list
it again. A folder may carry `languages.index` (tag, name, direction per
line, tab-separated) so a list is shown without reading every pack; the web
copy of a program uses it and fetches the chosen pack on demand.

The built-in text is compiled in and cannot be removed. A pack is refused
whole when the XML reader refuses it, when its root is not `<locale>`, its
identity is missing or wrong, it holds two terms with one name or more than
8,192 terms, or it passes 1 MiB. One term is refused on its own, and its
built-in text shown, when its name is not a message name, it is empty, it
uses a CSL form or a plural, which the reader does not read, its `{placeholders}` are not the
message's (renamed, missing, added or repeated a different number of times),
it holds a control character other than tab and line feed, its bidirectional
controls are unbalanced, or it passes 64 KiB. A declared message's term is
judged at load and listed in the result; any other is judged when it is
looked up. Each refusal is written to the standard error stream once
(`gui-forms-messages: <tag>: <name> placeholder_mismatch; built-in text
shown`). Substituted values are never read for placeholders.

Programs whose packs are keyed by their English text move across with
`tools/message_packs.py` ([Message packs tool](message-packs-tool.md)).
