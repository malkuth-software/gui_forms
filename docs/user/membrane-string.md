(membrane-string)=
# The membrane: std types, Optional and gui_forms::String

GUI.Forms stands inside STXlib's membrane: the boundary between GUI.Forms
and the program, the host's libraries and the operating system
([Built on STXlib](built-on-stxlib.md)). This page states how that boundary
treats standard types, and the two STXlib-side types GUI.Forms' public
records use: `stxlib::Optional<T>` and `gui_forms::String`
(`#include "gui_forms/types/string/string.hpp"`). It is the one home of
these rules; other pages link here.

## The rule: the membrane reflects types

GUI.Forms' public signatures use standard types: `std::string`,
`std::vector`, `std::variant`, `std::function`, `std::shared_ptr`. The
membrane reflects each to GUI.Forms' own handling. GUI.Forms is built with
its pinned libc++ and allocates through STXlib's allocator, and the module
or the shield ([Consume the SDK](consume-the-sdk.md#without-modules-the-shield))
keeps its side apart from the program's. A `std::string` in a signature
names the type; what such a value is and how it is handled inside is
GUI.Forms'. The program's `std::string` and GUI.Forms' need not mean
exactly the same thing, because GUI.Forms' use of it is on its own side.

So public standard types are not swapped for STXlib types. An STXlib type
appears in a public signature only where it states something the standard
type does not: `stxlib::Optional` (named queries, a copy that never throws),
`stxlib::OperationResult` (a result that is its value or its failure), and
`gui_forms::String` for text in records GUI.Forms copies and keeps.

Windows Forms has no counterpart: its public surface is .NET types end to
end, with one runtime on both sides of every call.

## Optional at the C++ surface

Public records and results use `stxlib::Optional<T>` for a value that may
be absent (the slice a pie chart had selected before a change, the label a
list view edit ended with), except for the 13 types below.

### Reading and writing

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

### Copying an optional

`stxlib::Optional<T>` copies any `T` that has a copy constructor, and its
copy, copy assignment and `value_or` are `noexcept` in every build:

- When `T`'s copy cannot throw, the copy is plain (and trivial for a
  trivially copyable `T`).
- When it can (a record holding `std::string`, `std::vector` or
  `std::variant`), the copy is handed to one guarded copy compiled inside
  STXlib (`stxlib::detail::optional_guarded_copy`). A
  copy that fails (`std::bad_alloc`) ends the process through STXlib's
  fail-fast path with an out-of-memory record; nothing is half-built, since
  presence is set only after the copy returns.
- `clone()` is the copy whose failure is reported: it returns
  `stxlib::OperationResult<stxlib::Optional<T>>`, through `T`'s own
  reported copy where `T` declares one (`stxlib::FallibleCopy`), else
  through the reporting form of the guarded copy
  (`stxlib::detail::optional_guarded_clone`).

## Why text is gui_forms::String

Text held inside a `stxlib::Optional`, or in a record that is itself held
in one (an event payload the library keeps a copy of, a selection change, a
dialog's result), is a `gui_forms::String`. Other public text is
`std::string`.

`String` is a thin type over `stxlib::Utf8String` whose own copy is
`noexcept`: an allocation the copy cannot have ends the process through
`stxlib::fail_fast` with an out-of-memory report, as STXlib's `Vector` and
`Utf8String` copies do. A record of Strings, and an optional of one,
therefore copies as plain data, without the guarded copy, and its text is
well-formed UTF-8 by invariant. To handle exhaustion yourself, ask for a
reported copy:

```cpp
stxlib::OperationResult<gui_forms::String> copy = id.clone();
if (copy.failed()) return report((*copy.error()).kind());   // out_of_memory

stxlib::OperationResult<stxlib::Optional<gui_forms::String>> whole = change.current_id.clone();
```

### Using a String where code expects std::string

`String` slots into code written for `std::string`:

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

## The 13 types that use std::optional

Thirteen value types use `std::optional`, and so does any optional of a
type that holds one of them:

| Type | Holds |
|---|---|
| `BindingValue` | an alias of `std::variant` over scalars, `std::string`, `FontSpec` and the property object and collection values |
| `BindingRow` | `std::string`, `std::vector<BindingValue>` |
| `PropertyDescriptor` | strings, `std::optional<BindingValue>`, `std::vector<BindingValue>` |
| `SurfaceMaterial`, `MaterialFillLayer`, `MaterialClipPath` | `std::vector` layers, stops, verbs and points |
| `ControlVisualRecipe`, `ControlStateRecipes` | a `SurfaceMaterial` |
| `WindowCapture`, `HostImage` | `std::vector<std::byte>` pixels |
| `ResolvedTextLayout` | `std::string`, `std::vector` of font runs |
| `DockWorkspace::CloseRequest` (private) | `std::vector` of panels and edits |
| `MaskedTextProvider` | `std::string`, `std::vector` slots |

Their copy can throw, and the members it throws through are standard types
the membrane reflects, not types to replace; `BindingValue` is an alias of
`std::variant` and has no constructors of its own. A `std::optional` of one
of them is the C++ standard's optional, as everywhere in the program.

The C ABI never sees a C++ optional. A record crosses it as named
`gf_value` fields: an optional member becomes its value's fields plus an
optional mark (present or absent), the same for a `std::optional` member as
for a `stxlib::Optional` one, and `BindingValue` converts to and from
`gf_value` (`gf_value_kind` in `gf_abi.h`). C and C# programs see no
difference between the two optionals.

