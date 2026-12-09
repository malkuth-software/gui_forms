# optional_rewrite: std::optional to stxlib::Optional, text included

This tool finishes the move of GUI.Forms' public records from `std::optional`
to `stxlib::Optional` in one pass over every repository that uses them. The
owner asked for it on 2026-11-28: the remaining `std::optional` uses in
gui_forms' public headers (about 196, 52 of them `std::optional<std::string>`)
are to move "procedurally in one swoop and test-built proven safe".

| written | becomes |
|---|---|
| `std::optional<T>`, where T's copy, move and destructor cannot throw | `stxlib::Optional<T>` |
| `std::optional<std::string>` | `stxlib::Optional<gui_forms::String>` |
| `std::optional<T>`, where T's copy can throw (T holds `std::string` or `std::vector`) | `stxlib::Optional<T>`, copied through STXlib's guarded copy |
| `std::optional<T>`, where T's copy is deleted (T holds a `unique_ptr`) | `stxlib::Optional<T>`, move-only |
| `std::optional<T>`, where T is or holds one of the 13 in `the_13.txt` | unchanged, with an "excluded until" residue line |

The rule for the last three rows is the owner's of 2026-11-28: "we can do
(b) for now, temporarily ... we fix up the rule and the 9, and then we
think carefully about the 13 because they do cross the ABI". (b) is the
guarded copy STXlib added for it (decision
2026-11-28-optional-guarded-copy, amended "they should share one
behavior"): the copy goes to one guard compiled in STXlib, the same in
builds with and without exceptions; a failed copy stops the program, and
`clone()` reports it instead. The 13
and what a later pass would involve are in `THE_13.md`. In every case T's
move and destructor must still be nothrow.

`gui_forms::String` is the membrane's text. Its copy cannot throw, so an
optional of it copies as plain data (`docs/user/membrane-string.md`).

Every use is rewritten by its type, not by text:

| use | becomes |
|---|---|
| `x.has_value()`, `if (x)` | `x.present()` |
| `!x` | `x.absent()` |
| `*x` | `(*x.value())` |
| `x->m` | `(*x.value()).m` |
| `x = v`, `x.emplace(v)` | `x.set(v)` |
| `x = std::nullopt` | `x.reset()` |
| `std::nullopt` passed or returned | `stxlib::Optional<T>::none()` |
| a plain value passed or returned | `stxlib::Optional<T>::of(v)` |
| `std::make_optional(v)` | `stxlib::Optional<T>::of(v)` |
| a value compared with an optional | `stxlib::Optional<T>::of(v)` |

The headers each rewritten file needs are added: `<stxlib/optional.hpp>` and,
for text, `"gui_forms/types/string/string.hpp"`.

## What it is

It is not a separate program. It is the D15 V1 rewriter
(`tools/d15_rewrite`, a Clang 23 LibTooling tool with full type information)
run with these options added for this job:

- `--optional-text gui_forms::String`: makes `std::optional<std::string>`
  eligible and respells it, so D15 no longer refuses it for its throwing
  copy. `--optional-text-header` names the include (the default is
  `gui_forms/types/string/string.hpp`).
- `--guarded-copy`: a value type whose copy can throw is eligible; the
  converted optional copies it through STXlib's guarded copy.
- `--move-only-values`: a value type whose copy is deleted (a user-declared
  move, a deleted copy, a `unique_ptr` or `stxlib::Unique` member) is
  eligible, and the optional is move-only.
- `--exclude-value-type NAME` (repeatable) and `--exclude-value-types FILE`
  (one qualified name per line, `#` comments): an optional whose value type
  is, or holds through fields, bases, arrays or template arguments, one of
  these stays standard and is listed in the residue. `the_13.txt` is the
  list the script passes.
- `--gui-forms-dir gui_forms`: the source root is a workspace that holds
  several checkouts side by side. The gui_forms defaults (the seeds
  `include/gui_forms`, the C ABI exclusion `include/gui_forms/c`, and the
  private bridge) move under this directory. Nothing outside the gui_forms
  checkout is given the private bridge.
- `--path-map FROM=TO`: some consumers compile against an installed
  GUI.Forms package rather than the checkout (swiftedit, and plan-paint in
  its SDK mode). This option reads headers under the installed include
  directory FROM as the checkout's files under TO. The rewriter then sees
  one declaration, not two, and its edits land in the checkout. A mapped
  file must be byte-identical to its checkout file. One that differs is
  reported (`the installed copy ... differs from the checkout`) and nothing
  is planned from it.
- `--preview-dir DIR`: in check mode, writes each file that would change
  under DIR instead of nowhere. This is the dry run's diff.

The rest is D15 V1 as `tools/d15_rewrite/README.md` describes it: plan,
closure and rewrite; strict and soft edges; residue; edits resolved
deterministically; idempotence; the textual scan of sources no
configuration compiles (the Windows host).

`optional_rewrite.sh` wraps the tool with these arguments fixed. Its
subcommands are `plan`, `edits`, `dry-run`, `apply` and `check`, and it
takes the list of checkouts from `OPTIONAL_REWRITE_REPOS`. `RUN.md` is the
integration run, step by step.

## Running it

Everything runs on the M4, never on the laptop. The sequence, in short:

1. Lay the checkouts out side by side in one workspace directory.
2. Build each repository once against that workspace's gui_forms, with
   `CMAKE_EXPORT_COMPILE_COMMANDS=ON`.
3. Plan each build tree, then make its edits from all the plans together.
4. Look at the dry run, apply once, rebuild, and check that a second run
   finds nothing to change.

`RUN.md` has the exact commands.

To run one stage by hand:

```sh
export OPTIONAL_REWRITE_WORKSPACE=/path/to/workspace     # holds gui_forms, gui_forms_tests, plan-paint, ...
tools/refactor/optional_rewrite/optional_rewrite.sh plan  <build-dir> <name>   # once per build tree
tools/refactor/optional_rewrite/optional_rewrite.sh edits <build-dir> <name>   # once per build tree, after every plan
tools/refactor/optional_rewrite/optional_rewrite.sh dry-run <any-build-dir>    # writes .optional-rewrite/dry-run.diff
tools/refactor/optional_rewrite/optional_rewrite.sh apply   <any-build-dir>
```

## Reading the residue

Every site the tool did not rewrite, or rewrote but could not make
compile, is one line in `.optional-rewrite/residue.txt`:

```
path:line:column: V1: reason
```

The path is relative to the workspace. The lines fall into three groups.

**Declarations left standard.** These keep `std::optional` and are
correct as written, so nothing needs fixing unless the declaration is on
the public surface:

- `the value type's copy can throw (or is deleted), so stxlib::Optional of
  it would not copy`: an optional of a record holding `std::string`,
  `std::vector` or a variant (`BindingValue`, `WindowCapture`, ...). The
  owner limited `gui_forms::String` to the pilot records and the
  optional-bearing sites, so these wait for a decision. Bring each public
  one to the coordinator; do not convert the record's fields.
- `inside a template`, `declared inside a macro`, `the type is not written
  where it is declared`, `a lambda's parameter or return`, `outside the
  rewrite scope`: D15's standing refusals.
- An entity blocked by one of these: the closure reports the blocker.

**Boundaries.** Each is one statement to fix by hand:

- Outside the public headers a standard optional of text and a converted
  one meet through `src/platform/optional_text_bridge.hpp`
  (`standard_optional_text`, `membrane_optional_text`), which the tool
  writes and includes: an event's payload, a Delegate's argument and a
  property view's value stay `std::optional<std::string>`. In a public
  header there is no bridge, so the line reads `(no bridge)`: convert the
  other side, or move the code into a source file.
- `the function's address is taken`, `reaches the standard ... of a template
  through its instantiation`, `receives a standard value from a template
  through its instantiation`, `flows into an element of a braced ...`: the
  declaration stays standard because a Delegate, a capability template or a
  braced standard list in a public header fixes its type. Nothing to fix,
  except that a public header function reported as `the function's address
  is taken` goes into `fixed_boundaries.txt`: a consumer built against the
  installed headers never compiles the bind, and every tree must decide the
  declaration the same way (`a fixed standard boundary` in its residue).
- `a converted value flows into a standard declaration in a public header
  (no bridge)` and the other D15 boundary lines.

**Uses of the text that will not compile.** The declaration was
rewritten, but `gui_forms::String` is not a `std::string`. Each reason
names the remedy:

- `std::string::NAME() on the optional's text`: use `view().NAME(...)` for
  a read (`find`, `substr`, `starts_with`), or `to_std_string()`.
  `length()` is `size()`.
- `edited or indexed in place`: build a `std::string`, then `set()` it.
- `bound to a non-const std::string&`, `passed to a non-const std::string&
  parameter`: copy it into a `std::string` local, then set it back.
- `a conditional mixes the optional's text with std::string`: write
  `.to_std_string()` on the String side.
- `streamed with <<`: stream `view()`.

After the apply, the rebuild finds anything the residue missed. Known gaps
below; each one shows up as a compile error at the site.

## Coverage and known gaps

Covered:

- Declarations (fields, variables, parameters, returns, aliases, `auto`
  locals) in gui_forms, gui_forms_tests, gui_forms_devkit, the applications
  and pocket_reference.
- Every typed use listed above, across repositories, by USR. A field
  declared in gui_forms and read in plan-paint is one entity.
- Values flowing between converted declarations. A local or helper that
  exchanges a value with a converted declaration converts with it (V1 flow
  edges).
- Overload collisions. A parameter whose rewrite would give the function
  the signature of a sibling overload is refused, including a sibling that
  already takes `stxlib::Optional<gui_forms::String>`.
- The pilot records already converted by hand (PieSliceSelection and the
  rest) are destinations like any other stxlib::Optional.
- Idempotence: a second run finds nothing to change.

Gaps (each one is a compile error or a residue line, never a silent
change):

- An `auto` copy of the text (`auto name = *x;`) becomes a
  `gui_forms::String`. Its later `std::string` uses are not traced.
- A function template that deduces `std::string` from the text (a
  formatter, `std::hash<std::string>`) no longer deduces. Only the direct
  uses above are checked.
- Text of ill-formed UTF-8 that used to sit in a `std::optional<std::string>`
  now throws `std::invalid_argument` when it is set. Tests that store
  arbitrary bytes there fail at run time, not compile time.
- Template-dependent code, macro bodies and units no configuration
  compiles are D15's limits (`tools/d15_rewrite/README.md`, "Known
  limits"). The Windows host gets the textual scan only.
- A consumer built from an installed package needs its `--path-map`. Without
  one, the installed declarations count as outside the scope, and they
  block the conversion of everything they touch, reported as `outside the
  rewrite scope`.

## Fixtures

`tests/fixtures/` holds the fixtures for this mode, in the d15 format
(`tools/d15_rewrite/README.md`, "Fixtures"). They run through the d15
runner:

```sh
m4ws integration sh -c 'python3 -B tools/d15_rewrite/tests/run_fixtures.py \
    --fixtures tools/refactor/optional_rewrite/tests/fixtures \
    --tool .build/d15-rewrite/gui_forms_d15_rewrite \
    --stxlib-include "$(dirname "$(find .build/native-macos-arm64 -path "*/stx/include/stxlib" -type d | head -n 1)")" \
    --extra-arg=-resource-dir=$(/opt/homebrew/opt/llvm@23/bin/clang -print-resource-dir) \
    --extra-arg=-isysroot$(xcrun --show-sdk-path) --compile-results'
```

| fixture | covers |
|---|---|
| `text_basics` | `std::optional<std::string>` fields, returns, parameters and locals becoming `stxlib::Optional<gui_forms::String>`; `std::optional<int>` beside them; `present`/`absent`, `->`, `*`, `value_or`, `set`, `reset`, `::of`/`::none()` with literals; both includes; idempotence; the result compiles |
| `text_residue` | the text-use residue (a `std::string` method, `+=`, a non-const reference, a conditional, `<<`, `length()`); a standard optional of text flowing in from vendored code is bridged |
| `guarded_and_excluded` | `--guarded-copy`, `--move-only-values` and `--exclude-value-type`: a record with a string and a vector and a record with a `unique_ptr` become `stxlib::Optional`; an excluded record, a record holding it and an excluded variant alias stay standard, with their residue lines |
| `optional_elements` | a `std::array` and a `std::vector` of optionals: a function returning a reference into the array, and an inline header function copying a vector element, stay standard with their holders, each with a "receives a std::optional that is not converted with it" residue line (the 2026-11-28 sweep's `LocaleRecord::fields`) |
| `converted_boundaries` | the 2026-11-28 rebuild's gaps: an event's payload and a refused function's text cross through `optional_text_bridge.hpp` (`standard_optional_text`, `membrane_optional_text`); a Delegate's target keeps its signature; functions a capability template reads and writes through its declaring class stay standard; the elements of a braced `std::array` are bridged in a source file, and keep their source standard in a public header |
| `second_pass` | an already swept tree is left as it is (the 2026-11-29 idempotence run): property-view hooks (`write_view`, `read_view` taking their `PropertyView` cell) keep the standard optional text with no unit instantiating their capability, and `optional_text_bridge.hpp`'s functions are never converted, so their calls are not wrapped again |
| `header_only_boundary` | a consumer that sees only a header: a Delegate target listed in `--fixed-declarations` stays standard although no unit of the tree binds it, and the rest of the class converts |
| `text_workspace` | a workspace root (`--gui-forms-dir`) with an application compiled against an installed copy (`--path-map`): the checkout is rewritten, and the installed copy is not |

The fixtures include a stand-in `gui_forms::String`, so they do not depend
on the library being built.

The expected trees were written by hand, from the d15 fixtures' patterns,
without running the tool (workers do not build). A first failure that
differs only in include placement or spacing is a fixture to correct, not
a defect in the tool.
