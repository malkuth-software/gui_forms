# High-integrity software engineering

GUI.Forms and STXlib are written in STXC, a C++20 subset with its own
library types and a set of checkers that fail the build or the change.
STXC takes individual rules from JSF AV C++, MISRA C++:2023, AUTOSAR C++14
and SEI CERT C and C++, and adds rules for object lifetime in a program
whose interface changes while it runs. Windows Forms leaves the equivalent
questions to the CLR: memory safety to the garbage collector, failure to
exceptions, threading to `InvokeRequired`. A C++ toolkit such as Qt leaves
them to the application's discipline. STXC moves each question to the
earliest point that can decide it: the type system, the compiler, a
checker in CI, a test or a recorded review. This page describes how the
rules are arranged; [STXC rules](../user/reliability-stxc.md) lists every
rule with what enforces it.

## Four kinds of restriction

| Kind | Example in GUI.Forms | What decides it |
|---|---|---|
| Excluded construct | uninitialized variable, C-style cast, `auto`, lambda, a switch that drops an enumerator | compiler flags and STXC passes |
| Construct only through a designated interface | pointer casts through `stxlib/casts.hpp`; calls into application code through the call-out primitive; property conversions through `as_type` | static assertions, `check_casts.py`, `check_call_outs.py`, `check_value_conversions.py` |
| Construct valid under a stated condition | a property whose range depends on another property names that property; a generated FFT kernel's accesses are checked by its generator | `check_property_ranges.py`, the kernel generator |
| Construct that needs a recorded justification | a reference held across a call that can reallocate; a recursive function | a verdict per site, checked by `check_stxc_smells.py` and the code integrity checker |

STXC bounds recursion instead of forbidding it, because menus, documents
and accessibility trees are recursive data. Each function in a call-graph
cycle carries a `// recursion-bound:` comment naming its depth constant and
its stack use per level. Depth and size are limited separately: a context
menu holds at most 1,024 items (`maximum_menu_items`) and nests at most 8
deep (`maximum_menu_depth`), and only the depth decides how many frames of
the validator in {src}`src/controls/menu/menu_utilities.hpp` can be active
at once.

## Lower-diagonal dependency structure

{src}`manifests/layers.toml` orders 14 library layers, from `threading` and
`core` up to `runtime` and `abi`, and orders nine areas inside `core`:
presentation, theme, display, dispatcher, tracker, control, surface root,
window and resolver. {src}`tools/check_layers.py` reads header inclusions
and type references and fails a reference that points up the order. In the
design structure matrix below, rows are the area that uses and columns the
area used, both in layer order; read the first nine rows and columns as a
square.

![The dependency matrix of GUI.Forms. Most references lie below the diagonal. The resolver uses the theme, tracker, control, surface root and window. The few references in the reverse direction carry an exception identifier.](../user/diagrams/layer-matrix.svg)

A strictly lower-triangular matrix has no cycle: every chain of
dependencies ends. A row lists what an area needs; a column lists the
areas a change to it can affect. A cell counts distinct type names.

Two placements carry most of the structure:

- **The resolver comes last.** A theme describes how a control looks given
  its state, its ancestors and its window. Applying that description needs
  the control tree, so GUI.Forms puts the application in the resolver,
  after every area it reads, and the theme names no control, surface root,
  window or resolver.
- **The dispatcher comes before the window.** The window depends on the
  dispatcher while the dispatcher delivers work to the window: the
  direction of execution reverses without reversing the source dependency.

The manifest forbids upward references outright for the dispatcher, the
tracker and the theme. Every other upward reference is a named exception
with a fixed name list; the matrix shows the four inside `core` and toward
`controls`:

![The four exceptions visible in the matrix. E7 permits names in theme declarations, E1 connects a control to its root, E2 identifies the presenting window and E3 permits a reference to a rule set.](../user/diagrams/layer-matrix-exceptions.svg)

| Exception | From → to | Names allowed |
|---|---|---|
| E1 | control → surface root | `SurfaceRoot`, `SurfaceTreeAccess`, `SurfaceMouseRuleAccess`, `MouseRuleEvent`, `WindowOverrides` |
| E2 | control and surface root → window | `Window` |
| E3 | surface root and window → controls | `RuleSet` |
| E7 | theme → control, window | `Control`, `Window`, in the theme's public headers only |

E7 lets the theme's public declarations name `Control` while their
definitions live in the control and resolver areas, so the public API
states the relation without the theme's implementation depending on it.
{src}`manifests/layers_baseline.json` holds the remaining counted edge,
three includes from control to surface root; the count may fall and fails
when it rises. [GUI.Forms layer order](../user/layer-order.md) gives the
whole order and scope.

## Correctness by construction

| Technique | GUI.Forms instance |
|---|---|
| One value or one error | `stxlib::OperationResult<T>`, built only through named factories |
| Presence as a query | `stxlib::Optional<T>`: `present()`, `value()`, no `operator bool` ([membrane](../user/membrane-string.md)) |
| Conversions split by validity | `as_type(gui_forms::types::string)` returns a value; the run-time form returns an empty result when the data decides ([properties](../user/properties.md#types-and-conversions-as_type)) |
| Borrows that refuse temporaries | `String::view()` and member views delete their rvalue overloads |
| Generation-checked handles | every C ABI handle is a slot and a generation ([state and lifecycle](../user/reliability-state.md)) |
| Generated contracts | a `.ic.toml` declaration generates header annotations, argument predicates and test sequences ({src}`include/gui_forms/c/gf_abi_windows.ic.toml`) |

## Memory, threads and arithmetic

| Subject | Rule | Home |
|---|---|---|
| Allocation | `stx_minmallocpp` validates every release against two bitmaps outside the page, in every build; the page protocol has an inductive proof | [Memory and the allocator](../user/reliability-memory.md) |
| Fixed memory | one block of `GUI_FORMS_HIGH_INTEGRITY_MEMORY_BYTES`, refused when full | [bounded memory](strict_forms.md) |
| Threads | every thread is an STXlib thread, 4 MiB stack by default, identities never reused | [Built on STXlib](../user/built-on-stxlib.md) |
| Waits | a wait takes a named predicate, checked under the lock before sleeping and after every wake; a timed wait reports expiry only when the predicate is still false | `stxlib/threads.hpp` |
| Posted work | at most 4,096 pending callbacks, at most 1,024 per turn; publication and cancellation model-checked under RC11 and IMM | [GUI.Forms threading](../user/threading.md) |
| I/O | all stream memory allocated at loop creation; a full window pauses reads | [STXlib I/O loop](../user/bounded-io.md) |
| Arithmetic | no contraction, no fast-math, STXlib's own `sin` and `cos` on every host | [Reproducible floating point](../user/reliability-math.md) |
| Failure | results at refusals, fail-fast at defects, exceptions stopped at declared edges | [GUI.Forms error handling](../user/reliability-errors.md) |

The dispatcher's limits bound the queue and the callbacks per turn, not
elapsed time: a turn takes as long as the callbacks it runs.

## High-integrity configuration

`GUI_FORMS_HIGH_INTEGRITY=ON` compiles out every entry that takes outside
bytes or reaches outside the program unasked, fixes one implementation of
STXlib's mathematics and CRC-32C, and gives XML fixed storage. A
compiled-out entry stays absent whatever the program calls; an entry that
is only pruned by the linker returns when the program calls it. [Check a
build](../user/reliability-evidence.md) lists both sets and the symbol
check that tells them apart.

## Verification methods

| Method | What it establishes | GUI.Forms instance |
|---|---|---|
| Type system | programs that break the encoded constraint do not compile | deleted rvalue borrows, `casts.hpp` static assertions |
| Static analysis | properties of the source, within the analysis's reach | Clang analyzer (`check_analyzer.py`), thread-safety analysis, STXC passes |
| Generated verification | declarations, generated checks and tests agree | `tools/ic_declarations.py check` |
| Instrumented runs | violations on the paths that ran | ASan, UBSan, LSan, TSan, checked borrows |
| Exhaustive enumeration | behavior over a finite domain | FFT kernel generator's access check |
| Model checking | properties over every explored interleaving under a memory model | GenMC models in {src}`tools/ic/model_checks.toml` |
| Deductive proof | properties from stated premises over unbounded runs | STXlib's [allocator page proof][page-proof] |
| Binary inspection | what the linked program defines and imports | {src}`cmake/CheckSystemImports.cmake`, {src}`cmake/CheckObjectSurface.cmake` |

Each model and proof record names its declaration and source files and
their hashes; a change to an input reopens the obligation.
[GUI.Forms evidence](../user/why-trust-gui-forms.md) gives the premises
of each result.

## Assurance standards

GUI.Forms holds no DO-178C, IEC 61508 or Common Criteria certificate. The
table maps Common Criteria assurance components to the GUI.Forms artifact
that supplies the matching evidence; Common Criteria Part 3 adds the
obligations on the security target, delivery, independent testing and
vulnerability assessment.

| Component | Requirement | GUI.Forms artifact |
|---|---|---|
| `ATE_COV.1` | tests correspond to the functional specification | windows declaration generates valid and invalid call sequences |
| `ATE_COV.2`, `ATE_DPT.1` | coverage and design-level testing | declared state tables with generated fuzz sequences; hostile handler suite |
| `ADV_TDS.3`, `ADV_IMP.1` | modular design traced to implementation | layer manifest and `check_layers.py` |
| `ADV_FSP.5`, `ADV_TDS.4` | semi-formal interface specification | `.ic.toml` declarations, including error precedence |
| `ADV_SPM.1` | formal model | allocator page proof (a memory model, not a security policy model) |

Sources: [DO-178C guidance][air], [IEC 61508][iec], [Common Criteria
assurance packages][packages], [Common Criteria Part 3][requirements].
For display behavior across applications, see the
[ARINC 661 study](arinc-661.md) and the [OpenBridge study](openbridge.md).

[page-proof]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/proofs/ic/allocator.obligations.json
[air]: https://www.faa.gov/documentLibrary/media/Advisory_Circular/AC_20-115D.pdf
[iec]: https://webstore.iec.ch/en/publication/5517
[packages]: https://www.commoncriteriaportal.org/files/ccfiles/CC2022PART5R1.pdf#page=13
[requirements]: https://www.commoncriteriaportal.org/files/ccfiles/CC2022PART3R1.pdf
