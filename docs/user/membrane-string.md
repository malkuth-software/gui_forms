(membrane-string)=
# Optional values and gui_forms::String

Some of GUI.Forms' public records hold a value that may be absent: the slice
a pie chart had selected before a change, the label a list view edit ended
with, the panel that was active before another one took over. Those records
use `stxlib::Optional<T>`, STXlib's optional, and where the value is text,
the text is a `gui_forms::String`
(`#include "gui_forms/types/string/string.hpp"`). This page explains what
the two are and why the text is not a `std::string`.

## Reading and writing an optional

`stxlib::Optional<T>` is built through named factories and read through
named queries; it has no `operator bool` and no `operator*`:

```cpp
gui_forms::TreeListSelectionChange change = ...;
if (change.current_id.present()) {
    const gui_forms::String& id = *change.current_id.value();
    show(id);
}
stxlib::Optional<gui_forms::String> label = stxlib::Optional<gui_forms::String>::of("Renamed");
label.reset();                              // absent
label.set("Again");                         // present again
const gui_forms::String shown = label.value_or("(none)");
```

| `std::optional` | `stxlib::Optional` |
| --- | --- |
| `if (x)`, `x.has_value()` | `x.present()` |
| `!x` | `x.absent()` |
| `*x`, `x.value()`, `x->m` | `*x.value()`, `(*x.value()).m` (`value()` is null when absent) |
| `x = v`, `x.emplace(v)` | `x.set(v)` |
| `std::optional<T>(v)`, `std::make_optional(v)` | `stxlib::Optional<T>::of(v)` |
| `std::nullopt`, `x.reset()` | `stxlib::Optional<T>::none()`, `x.reset()` |
| `x.value_or(f)` | `x.value_or(f)` |

## Why the text is gui_forms::String

`stxlib::Optional<T>` copies only when `T`'s copy cannot throw: its copy
constructor is `noexcept`, and a copy that threw half-way would leave the
optional claiming a value it does not hold. `std::string`'s copy can throw
`std::bad_alloc`. So `stxlib::Optional<std::string>` cannot be copied, and
neither can a record that holds one: an event payload that the library
keeps a copy of (a change raised during `BeginInit`/`EndInit`, say) would
need a hand-written copy that can throw.

`gui_forms::String` is GUI.Forms' text for exactly those records. It is a
thin type over `stxlib::Utf8String` whose copy is `noexcept`: if the
allocator refuses the memory a copy needs, the process ends through
`stxlib::fail_fast` with an out-of-memory report, as STXlib's own `Vector`
and `Utf8String` copies do. A record of Strings, and an optional of one,
therefore copies as plain data. When you would rather handle exhaustion
yourself, ask for a reported copy:

```cpp
stxlib::OperationResult<gui_forms::String> copy = id.clone();
if (copy.failed()) return report((*copy.error()).kind());   // out_of_memory

stxlib::OperationResult<stxlib::Optional<gui_forms::String>> whole = change.current_id.clone();
```

`stxlib::Optional<T>::clone()` reports the failure of `T`'s own reported
copy, which `String`, `Utf8String` and `Vector` declare
(`stxlib::FallibleCopy`).

## Using a String where code expects std::string

`String` was made to slot into code written for `std::string`:

- it converts implicitly from `const char*`, `std::string_view` and
  `std::string`, so `record.id = "page.one";` and `record.id = name;` work;
- it converts implicitly to `std::string_view` without copying, and to
  `std::string` by a copy, so it can be passed to functions that take
  either;
- it compares with `String`, `std::string`, `std::string_view` and string
  literals on either side, orders with `<` (a map key), and `+` with
  standard text gives a `std::string`;
- `empty()`, `size()`, `data()` and `c_str()` work as on `std::string`.

What it does not do:

- **It holds well-formed UTF-8 only.** Converting bytes that are not UTF-8
  throws `std::invalid_argument`, as GUI.Forms' controls already refuse
  such text. `String::copy_of(text)` reports the refusal as a value instead.
- **It is not edited in place.** There is no `append`, `+=`, `insert` or
  `operator[]` on a String: build the text as a `std::string` and assign it.
- **A conditional needs one type.** `flag ? id : std::string("none")` is
  ambiguous, since each side converts to the other; write
  `flag ? id.to_std_string() : std::string("none")`.
- **A function overloaded on both `std::string` and `std::string_view`**
  cannot choose; pass `id.view()` or `id.to_std_string()`.
- **A temporary String lends no view.** `view()`, `data()`, `c_str()` and
  the `std::string_view` conversion are refused on an rvalue, so a view of
  text that ends with the statement does not compile.

## Where String is used

`String` is used only where text sits inside an optional or in a record
that is itself held in one (the 1.0.7 pilot):

| Record | Field |
| --- | --- |
| `PieSliceSelection` | `previous_id`, `current_id` (`stxlib::Optional<String>`) |
| `TreeListSelectionChange` | `previous_id`, `current_id` (`stxlib::Optional<String>`) |
| `ListViewLabelEdit` | `label` (`stxlib::Optional<String>`) |
| `TaskDialogResult` | `button_id`, `radio_button_id`, `input_text` (`TaskDialog::result()` is `stxlib::Optional<TaskDialogResult>`) |
| `DockPanelId`, `PageId` | `value` |
| `DataGridView`'s cell key (private) | `row_id` |

Everywhere else, public records keep `std::string`. The C ABI sees no
difference: a String field is the same text field a `std::string` field
was, and an optional String the same optional text.

A `TaskDialogPage` needs no optional at all: its expander is absent while
the expander's text is empty, and its text field is present only while
`TaskDialogInput::enabled` is set.
